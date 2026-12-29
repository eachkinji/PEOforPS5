#include "radio_service.h"
#include "radio_timeline.h"
#include "radio_clock.h"
#include "radio_gates.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#ifndef PEO_RADIO_DB
#define PEO_RADIO_DB PEO_RADIO_DIR "/radio/subs.raw.bin"
#endif
#ifndef PEO_RADIO_LEGACY_DB
#define PEO_RADIO_LEGACY_DB "/data/gtavi-subs/subs.raw.bin"
#endif

static pthread_mutex_t radio_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t radio_thread;
static int running, stopping;
static PeoRadioBatch inbox;
static PeoRadioFrame posted;
static RadioDb db;
static RadioTimeline timeline;
static RadioSession game;

static uint32_t time_ms(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return (uint32_t)((uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static void read_preferences(PeoRadioSettings *cfg) {
    PeoRadioSettings next = {0};
    FILE *f = fopen(PEO_RADIO_CONFIG, "rb");
    if (!f) return;
    unsigned bytes = (unsigned)fread(&next, 1, sizeof(next), f);
    if (fgetc(f) == EOF && !ferror(f) && peo_radio_decode(&next, bytes)) *cfg = next;
    fclose(f);
}

static void publish_status(const PeoRadioStatus *status) {
    const char *tmp = PEO_RADIO_STATE ".new";
    FILE *f = fopen(tmp, "wb");
    if (!f) return;
    int ok = fwrite(status, 1, sizeof(*status), f) == sizeof(*status);
    if (fclose(f) || !ok || rename(tmp, PEO_RADIO_STATE)) remove(tmp);
}

static uint32_t open_database(void) {
    const char *path = PEO_RADIO_DB;
    if (access(path, F_OK)) path = PEO_RADIO_LEGACY_DB;
    if (access(path, F_OK)) return PEO_RADIO_MISSING;
    if (radio_db_open(&db, path)) return PEO_RADIO_READY;
    radio_db_close(&db);
    return PEO_RADIO_ERROR;
}

static int copy_batch(PeoRadioBatch *batch) {
    pthread_mutex_lock(&radio_lock);
    *batch = inbox;
    int ok = !stopping;
    pthread_mutex_unlock(&radio_lock);
    return ok;
}

static void post_frame(PeoRadioFrame *frame, int heartbeat) {
    pthread_mutex_lock(&radio_lock);
    frame->serial = posted.serial;
    if (heartbeat || memcmp(frame, &posted, sizeof(posted))) {
        if (!++frame->serial) ++frame->serial;
        posted = *frame;
    }
    pthread_mutex_unlock(&radio_lock);
}

/* Counts cover every slot, including a reply behind another transmission.
 * "shown" counts distinct appearances in the outgoing frame, not scan passes
 * and not proof that a particular in-game screen was visible. */
typedef struct {
    uint32_t good, late, shown[3], possible[3], previous[4], previous_mask, count;
} RadioTotals;

static uint32_t note_lines(RadioTotals *totals, const RadioTimeline *t) {
    uint32_t mask = 0, uncertain = 0;
    for (unsigned i=0; i<t->npolice; ++i) {
        const RadioMatch *m=&t->police[i].match;
        if (m->role < 6 || m->role > 8) continue;
        unsigned role=m->role-6, maybe=m->ambiguous || m->candidate;
        mask |= 1u << (role + 3*maybe);
        uncertain |= maybe << i;
        unsigned j=0;
        while (j<totals->count && (totals->previous[j] != m->track ||
               ((totals->previous_mask >> j)&1u) != maybe)) ++j;
        if (j==totals->count) ++(maybe ? totals->possible : totals->shown)[role];
    }
    totals->count=t->npolice;
    totals->previous_mask=uncertain;
    for (unsigned i=0; i<t->npolice; ++i) totals->previous[i]=t->police[i].match.track;
    return mask;
}

static void log_totals(FILE *log, uint32_t ms, const RadioTotals *totals) {
    static const char *roles[]={"dispatch","officer","air"};
    for (unsigned i=0; i<3; ++i) {
        RadioGateStats g=radio_gate_stats(6+i);
        fprintf(log,"gate ms=%u role=%s passes=%u late=%u matched=%u unlinked=%u rejected=%u "
                "weak=%u candidate_samples=%u audible=%u shown=%u possible=%u "
                "awaiting=%u exact_nearby=%u tied=%u\n",
                ms,roles[i],totals->good,totals->late,g.matches,g.unlinked,g.off_route,
                g.weak,g.candidates,g.audible,totals->shown[i],totals->possible[i],
                g.awaiting,g.exact_nearby,g.tied);
    }
    fflush(log);
}

static void *radio_loop(void *unused) {
    (void)unused;
    PeoRadioSettings cfg;
    peo_radio_defaults(&cfg);
    read_preferences(&cfg);
    PeoRadioStatus state = {PEO_RADIO_STATUS_MAGIC, PEO_RADIO_VERSION, cfg.serial,
                            PEO_RADIO_LOADING, 0, 0};
    publish_status(&state);
    uint32_t start = time_ms();
    uint32_t db_state = open_database();
    /* This short per-session diagnostic contains no audio or caption text. */
    FILE *log = fopen(PEO_RADIO_DIR "/radio.log", "w");
    unsigned log_rows = 0, audio_rows = 0;
    RadioTotals totals = {0};
    uint32_t last_totals = start, last_mask = 0;
    uint32_t last_audio = start - 5000u, last_role = 0, last_track = UINT32_MAX, seq = 0;
    radio_live_reset();
    radio_gate_restart();
    PeoRadioTuning logged = {0};
    if (log) {
        fprintf(log, "db=%u crc=%08X open_ms=%u reader=%zu timeline=%zu\n",
                db_state, db.content_crc, time_ms() - start, sizeof(db), sizeof(timeline));
        fflush(log);
    }
    uint32_t last_open = time_ms(), last_cfg = last_open - 250, last_state = last_open - 1000;
    uint32_t last_display = last_state;
    RadioClock timer = {.last_preview = cfg.preview};
    PeoRadioBatch batch;
    while (copy_batch(&batch)) {
        uint32_t now = time_ms();
        if (now - last_cfg >= 200) {
            last_cfg = now;
            read_preferences(&cfg);
        }
        int live = radio_clock_step(&timer, now, &cfg, &batch);
        int previewing = timer.previewing;
        if (db_state != PEO_RADIO_READY && now - last_open >= 30000 && !previewing) {
            last_open = now;
            db_state = open_database();
        }
        RadioAudioStats audio = {0};
        batch.count = 0;
        batch.native_audio = 1;
        if (live && !previewing && db_state == PEO_RADIO_READY) {
            batch.now_ms = now;
            audio = radio_live_sample(&game, &db, &cfg, &batch);
            batch.now_ms = time_ms();
            batch.seq = ++seq;
        } else {
            radio_live_reset();
        }
        PeoRadioFrame frame = {0};
        if (audio.status != RADIO_LISTENING) radio_gate_forget();
        if (live && !previewing && (audio.status == RADIO_LATE || audio.status == RADIO_UNAVAILABLE)) {
            if (audio.status == RADIO_LATE) ++totals.late;
            radio_timeline_late(&timeline, &db, &cfg, &batch, &frame);
        } else {
            int listening = live && !previewing && audio.status == RADIO_LISTENING;
            if (listening) ++totals.good;
            radio_timeline_step(&timeline, db_state == PEO_RADIO_READY ? &db : NULL, &cfg,
                                listening ? &batch : NULL, &frame);
        }
        if (db_state == PEO_RADIO_READY && db.error && db.error != RADIO_DB_QUERY) {
            radio_db_close(&db);
            db_state = PEO_RADIO_ERROR;
            last_open = now;
            radio_timeline_step(&timeline, NULL, &cfg, NULL, &frame);
        }
        if (previewing) radio_make_preview(&frame, &cfg);
        frame.channels = cfg.radio | (cfg.music << 1) | (cfg.police << 2);
        frame.language = cfg.language;
        frame.card_mode = cfg.card_mode;
        frame.music_position = cfg.music_position;
        frame.radio_position = cfg.radio_position;
        int active = frame.police_count || frame.song.active || frame.media_channel || frame.title[0] ||
                     frame.media[0][0] || frame.media[1][0];
        /* Status changes (especially alternating late/on-time passes) must
         * not keep postponing the HUD's independent freshness heartbeat. */
        int heartbeat = now - last_display >= 1000u;
        post_frame(&frame, heartbeat && (active || (live && cfg.police && cfg.card_mode != PEO_CARD_OFF)));
        if (heartbeat) last_display = now;
        uint32_t status = db_state;
        if (previewing) status = PEO_RADIO_PREVIEW;
        else if (db_state == PEO_RADIO_READY && audio.status == RADIO_UNAVAILABLE) status = PEO_RADIO_NO_AUDIO;
        else if (db_state == PEO_RADIO_READY && audio.status == RADIO_LATE) status = PEO_RADIO_SLOW;
        else if (db_state == PEO_RADIO_READY && active) {
            if (timeline.music.channel) status = PEO_RADIO_MUSIC;
            else if (timeline.media.channel && timeline.media.candidate) status = PEO_RADIO_CANDIDATE;
            else if (frame.police_count && (timeline.police[0].match.candidate || timeline.police[0].match.ambiguous))
                status = PEO_RADIO_CANDIDATE;
            else if (timeline.media.channel || frame.police_count) status = PEO_RADIO_PLAYING;
            else status = PEO_RADIO_STATION;
        }
        PeoRadioStatus next = {PEO_RADIO_STATUS_MAGIC, PEO_RADIO_VERSION, cfg.serial, status,
                               frame.channels, timeline.hits};
        PeoRadioTuning track = live ? batch.tuning : (PeoRadioTuning){0};
        const RadioMatch *police = timeline.npolice ? &timeline.police[0].match : NULL;
        uint32_t role = police ? police->role : 0;
        uint32_t id = police ? police->track : UINT32_MAX;
        uint32_t mask = note_lines(&totals, &timeline);
        if (log && now-last_totals >= 30000u) {
            last_totals = now;
            log_totals(log, now-start, &totals);
        }
        if (log && audio_rows < 640 && !previewing &&
            (role != last_role || id != last_track || mask != last_mask || now - last_audio >= 5000u)) {
            ++audio_rows;
            last_mask = mask;
            last_role = role;
            last_track = id;
            last_audio = now;
            fprintf(log, "audio ms=%u source=%u scan_ms=%u active=%u timed=%u selected=%u role=%u track=%u ambiguous=%u roles=%u possible=%u\n",
                    now - start, audio.status, audio.duration_ms, audio.active, audio.timed,
                    audio.events, role, id, police ? police->ambiguous : 0u, mask & 7u, mask >> 3);
            fflush(log);
        }
        if (log && log_rows < 256 &&
            (next.status != state.status || next.hits != state.hits || logged.station != track.station ||
             logged.title != track.title || logged.artist != track.artist || logged.duration_ms != track.duration_ms)) {
            ++log_rows;
            logged = track;
            fprintf(log, "ms=%u state=%u station=%08X title=%08X artist=%08X pos=%u len=%u police=%u hits=%u\n",
                    now - start, status, track.station, track.title, track.artist, track.position_ms,
                    track.duration_ms, previewing ? 0u : frame.police_count, timeline.hits);
            fflush(log);
        }
        if (now - last_state >= 1000u || memcmp(&next, &state, sizeof(state))) {
            state = next;
            last_state = now;
            publish_status(&state);
        }
        uint32_t elapsed = time_ms() - now;
        uint32_t period = audio.status == RADIO_LISTENING ? 110u : 100u;
        usleep(elapsed < period ? (period - elapsed) * 1000u : 10000u);
    }
    if (log) {
        log_totals(log, time_ms()-start, &totals);
        fclose(log);
    }
    radio_db_close(&db);
    state.status = PEO_RADIO_OFFLINE;
    publish_status(&state);
    return NULL;
}

int radio_service_start(RadioSession session) {
    if (running) return 1;
    if (!session.client || !session.lock || !session.stop) return 0;
    game = session;
    memset(&timeline, 0, sizeof(timeline));
    memset(&inbox, 0, sizeof(inbox));
    memset(&posted, 0, sizeof(posted));
    stopping = 0;
    running = pthread_create(&radio_thread, NULL, radio_loop, NULL) == 0;
    return running;
}

int radio_service_poll(const PeoRadioBatch *batch, uint32_t acknowledged, PeoRadioFrame *frame) {
    if (!running || !batch || !frame) return 0;
    pthread_mutex_lock(&radio_lock);
    inbox = *batch;
    int changed = posted.serial && posted.serial != acknowledged;
    if (changed) *frame = posted;
    pthread_mutex_unlock(&radio_lock);
    return changed;
}

void radio_service_stop(void) {
    if (!running) return;
    pthread_mutex_lock(&radio_lock);
    stopping = 1;
    pthread_mutex_unlock(&radio_lock);
    pthread_join(radio_thread, NULL);
    radio_live_reset();
    game = (RadioSession){0};
    running = 0;
}
