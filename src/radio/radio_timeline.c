#include "radio_timeline.h"
#include "radio_catalog.h"
#include "radio_context.h"
#include "radio_intel.h"
#include <string.h>

/* All source strings have been validated by radio_db. Keep a partial
 * multibyte character out of the bounded HUD fields. */
static void append(char *dst, size_t size, const char *s) {
    size_t at = strlen(dst), n = strlen(s);
    if (n >= size - at) {
        n = size - at - 1;
        while (n && ((unsigned char)s[n] & 0xc0) == 0x80) --n;
    }
    memcpy(dst + at, s, n);
    dst[at+n] = 0;
}

static const char *line_text(const char *zh, const char *original, uint32_t language) {
    return ((language == 2 && *original) || !*zh) ? original : zh;
}

static const char *primary(const RadioMatch *m, uint32_t language) {
    return line_text(m->zh, m->original, language);
}

static int bilingual(const RadioMatch *m, uint32_t language) {
    return language == 1 && *m->zh && *m->original && strcmp(m->zh, m->original);
}

static int same_source(const PeoRadioEvent *a, const PeoRadioEvent *b) {
    return a->channel == b->channel && a->mode == b->mode && a->stream_id == b->stream_id &&
           a->duration_ms == b->duration_ms && a->stream_index == b->stream_index;
}

/* A caption may span hundreds of updates. Do no file I/O over that interval.
 * Channel zero means media of unknown kind; never guess across two matches. */
static const RadioMatch *resolve(RadioTimeline *t, RadioDb *db, const PeoRadioEvent *e) {
    RadioCachedEvent *slot = NULL;
    for (unsigned i = 0; i < PEO_RADIO_MAX_EVENTS; ++i) {
        RadioCachedEvent *item = &t->cache[i];
        if (!item->state || !same_source(&item->event, e)) continue;
        if (item->state < 0) return NULL;
        const RadioMatch *m = &item->match;
        if (item->event.position_ms == e->position_ms ||
            (m->start_ms <= e->position_ms && e->position_ms < m->end_ms) ||
            (m->track_flags & 2u)) return m;
        slot = item;
        break;
    }
    if (!slot) slot = &t->cache[t->replace++ % PEO_RADIO_MAX_EVENTS];
    slot->event = *e;
    slot->state = 0;
    RadioQuery q = {e->channel, e->mode, e->stream_id, e->duration_ms,
                    e->position_ms, e->stream_index};
    if (!db || !db->file) {
        if (e->channel == 3 && e->mode == 1 && !e->duration_ms &&
            radio_context_summary(e->stream_id, &slot->match)) slot->state = 1;
        else slot->state = -1;
    } else if (!e->channel) {
        RadioMatch other;
        q.channel = 1;
        int r = radio_db_lookup(db, &q, &slot->match);
        if (r < 0) return NULL;
        q.channel = 2;
        int s = radio_db_lookup(db, &q, &other);
        if (s < 0) return NULL;
        if (s) slot->match = other;
        slot->state = r + s == 1 && !slot->match.ambiguous ? 1 : -1;
    } else {
        int r = radio_db_lookup(db, &q, &slot->match);
        if (r < 0) return NULL;
        if (!e->duration_ms && e->channel == 3 && e->mode == 1) {
            if (!r || (!*slot->match.zh && !*slot->match.original))
                r = radio_context_summary(e->stream_id, &slot->match);
            /* An officer's context alone cannot identify central dispatch. */
            if (r && slot->match.role == 6) slot->match.role = 7;
        }
        slot->state = r ? 1 : -1;
    }
    return slot->state == 1 ? &slot->match : NULL;
}

static int contains(const uint32_t *ids, uint32_t count, uint32_t id) {
    for (uint32_t i = 0; i < count; ++i) if (ids[i] == id) return 1;
    return 0;
}

/* Keep live confirmed replies ahead of old holds or an ambiguous match when
 * more than four voices compete. Stable input order resolves equal ranks. */
static unsigned retention(const RadioMatch *m, int live) {
    return (live ? 4u : 0u) + (m->candidate || m->ambiguous ? 0u :
        (m->role == 7 || m->role == 8 ? 2u : 1u));
}

/* The viewer can fit three voices. Do not let a held line (or a second
 * dispatch feed) hide a live officer just because that track was first
 * detected a few samples ago. Keep order stable within each class. */
static unsigned voice_class(const RadioTimeline *t, unsigned i) {
    const RadioPoliceLine *p=&t->police[i];
    return p->last_ms!=t->clock_ms ? 0u : (p->match.ambiguous || p->match.candidate ? 1u : 2u);
}

static void focus_voices(RadioTimeline *t) {
    if (!t->native_audio || t->npolice<2) return;
    for (unsigned i=1;i<t->npolice;++i) {
        unsigned j=i,rank=voice_class(t,i);
        while (j && voice_class(t,j-1)<rank) --j;
        if (j==i) continue;
        RadioPoliceLine line=t->police[i];
        memmove(t->police+j+1,t->police+j,(i-j)*sizeof(line));
        t->police[j]=line;
    }
    if (t->npolice!=4 || !voice_class(t,3)) return;
    unsigned missing=t->police[3].match.role;
    for (unsigned i=0;i<3;++i) if (t->police[i].match.role==missing) return;
    for (unsigned i=3;i-- > 1;) {
        if (voice_class(t,i)>voice_class(t,3)) break;
        for (unsigned j=0;j<i;++j) if (t->police[j].match.role==t->police[i].match.role) {
            RadioPoliceLine line=t->police[i];
            memmove(t->police+i,t->police+i+1,(3-i)*sizeof(line));
            t->police[3]=line;
            return;
        }
    }
}

static void remember(RadioTimeline *t, const RadioMatch *m) {
    if (!*m->zh && !*m->original) return;
    unsigned i = 0;
    while (i < t->npolice && t->police[i].match.track != m->track) ++i;
    if (i == t->npolice) {
        if (t->npolice < 4) {
            ++t->npolice;
        } else {
            i = t->npolice - 1;
            if (t->native_audio) {
                unsigned lowest = retention(m, 1);
                int found = 0;
                for (unsigned j=t->npolice; j-- > 0;) {
                    const RadioPoliceLine *p = &t->police[j];
                    unsigned rank = retention(&p->match, p->last_ms == t->clock_ms);
                    if (rank < lowest) {
                        lowest = rank;
                        i = j;
                        found = 1;
                    }
                }
                if (!found) return;
            }
        }
        memmove(t->police + 1, t->police, i * sizeof(t->police[0]));
        i = 0;
    } else if ((t->native_audio || t->police[i].last_ms == t->clock_ms) &&
               (m->candidate || m->ambiguous) && !t->police[i].match.candidate &&
               !t->police[i].match.ambiguous) {
        return;
    }
    t->police[i].match = *m;
    t->police[i].last_ms = t->clock_ms;
}

/* Wait for two consistent samples with a moving cursor. In particular,
 * switching stations can briefly leave the previous song's text keys set.
 * Reprocessing a snapshot after a preferences change is not a new sample. */
static int vehicle_event(RadioTimeline *t, const PeoRadioBatch *in, PeoRadioEvent *event) {
    const PeoRadioTuning *n = &in->tuning;
    const PeoRadioTuning *p = &t->tuned;
    if (t->tuning_seq != in->seq) {
        int same = p->station == n->station && p->title == n->title && p->artist == n->artist &&
                   p->duration_ms == n->duration_ms;
        if (!same || p->position_ms > n->position_ms) {
            t->previous.channel = t->media.channel = t->music.channel = 0;
            t->advancing = 0;
        } else if (p->position_ms < n->position_ms) t->advancing = 1;
        t->tuned = *n;
        t->tuning_seq = in->seq;
    }
    if (!t->advancing || !radio_station_name(n->station)) return 0;
    if (n->title || n->artist) {
        if (!radio_catalog_event(n->title, n->artist, n->position_ms, event)) return 0;
        uint32_t a = n->duration_ms, b = event->duration_ms;
        return !a || ((a > b ? a-b : b-a) <= 250u && n->position_ms < a);
    }
    return radio_program_candidate(n->station, n->duration_ms, n->position_ms, event);
}

static void update(RadioTimeline *t, RadioDb *db, const PeoRadioSettings *s,
                   const PeoRadioBatch *in) {
    uint32_t seen[PEO_RADIO_MAX_EVENTS], count = 0;
    /* One program and one song may be audible at the same time. Never
     * merge two ambiguous matches or borrow the other channel's cursor. */
    unsigned wanted = s->radio | (s->music << 1), got = 0;
    PeoRadioEvent car;
    int same_station = in->native_audio && in->tuning.station &&
        in->tuning.station == t->tuned.station && in->tuning.title == t->tuned.title &&
        in->tuning.artist == t->tuned.artist && in->tuning.position_ms >= t->tuned.position_ms;
    if (in->native_audio) t->tuned = in->tuning;
    unsigned media_observed = 0;
    int tuned = !in->native_audio && vehicle_event(t, in, &car) && in->count < PEO_RADIO_MAX_EVENTS;
    for (unsigned i = 0; i < in->count + tuned; ++i) {
        const PeoRadioEvent *e = i == in->count ? &car : &in->events[i];
        if (e->channel != 3) media_observed = 1;
        int candidate = (e == &car && e->channel == 1) || (in->ambiguous_mask & (1u << i));
        if (e->channel > 3 || (e->channel == 3 && !s->police) ||
            (e->channel != 3 && !(wanted & ~got & (e->channel ? e->channel : 3u))) ||
            (!e->duration_ms && (e->channel != 3 || e->mode != 1)) ||
            (e->duration_ms && e->position_ms >= e->duration_ms)) continue;
        const RadioMatch *m = resolve(t, db, e);
        if (!m) continue;
        if (m->channel == 3) {
            if (candidate) {
                RadioMatch uncertain = *m;
                uncertain.ambiguous = 1;
                remember(t, &uncertain);
            } else remember(t, m);
        } else if (m->ambiguous || !(wanted & ~got & m->channel)) {
            continue;
        } else if (m->channel == 2) {
            if (candidate || m->candidate) continue;
            t->music = *m;
            t->music_position_ms = e->position_ms;
            got |= 2;
        } else {
            int same = t->media.channel == m->channel && t->media.track == m->track;
            if (!same || e->position_ms < t->media_position || m->cue == UINT32_MAX) {
                t->previous.channel = 0;
            } else if (m->cue != t->media.cue) {
                if (t->media.cue != UINT32_MAX && t->media.cue + 1 == m->cue)
                    t->previous = t->media;
                else t->previous.channel = 0;
            }
            t->media = *m;
            if (candidate) t->media.candidate = 1;
            t->media_position = e->position_ms;
            got |= 1;
        }
        if (candidate || m->candidate || m->ambiguous || contains(seen, count, m->track)) continue;
        /* A settings refresh can replay this very batch with a different
         * channel mask. Re-enabling a line is not another playback. */
        if (!contains(t->credited, t->ncredited, m->track)) {
            if (!contains(t->seen, t->nseen, m->track)) ++t->hits;
            if (t->ncredited < PEO_RADIO_MAX_EVENTS) t->credited[t->ncredited++] = m->track;
        }
        seen[count++] = m->track;
    }
    focus_voices(t);
    if (got) t->media_ms=t->clock_ms;
    /* Bridge a missing sample only while the same station remains tuned.
     * A different stream, an explicit ambiguous event, off, seek or retune
     * clears at once. Never advance the cursor or extend the good timestamp. */
    if (!media_observed && same_station && t->clock_ms-t->media_ms<300u) {
        const RadioMatch *playing[]={&t->media,&t->music};
        for (unsigned i=0;i<2;++i) {
            const RadioMatch *m=playing[i];
            if (!m->channel || m->ambiguous || m->candidate) continue;
            uint32_t pos=i?t->music_position_ms:t->media_position;
            if (m->end_ms>pos && t->clock_ms-t->media_ms>=m->end_ms-pos) continue;
            got|=m->channel;
            if (count<PEO_RADIO_MAX_EVENTS && !contains(seen,count,m->track)) seen[count++]=m->track;
        }
    }
    memcpy(t->seen, seen, count * sizeof(*seen));
    t->nseen = count;
    if (!(got & 1)) t->media.channel = t->previous.channel = 0;
    if (!(got & 2)) t->music.channel = 0;
}

static void render_song(const RadioTimeline *t, uint32_t language, const char *station,
                        PeoRadioSong *song) {
    const RadioMatch *m = &t->music;
    if (!m->channel) return;
    song->active = 1;
    song->track = m->track;
    song->cue = m->cue;
    song->position_ms = t->music_position_ms;
    song->start_ms = m->start_ms;
    song->end_ms = m->end_ms;
    append(song->title, sizeof(song->title), m->title);
    append(song->artist, sizeof(song->artist), m->artist);
    if (station && !t->media.channel) append(song->station, sizeof(song->station), station);
    if (m->cue != UINT32_MAX) {
        append(song->current, sizeof(song->current), primary(m, language));
        if (bilingual(m, language)) append(song->original, sizeof(song->original), m->original);
    }
    append(song->previous, sizeof(song->previous),
           line_text(m->lyrics.prev_zh, m->lyrics.prev_original, language));
    append(song->next, sizeof(song->next),
           line_text(m->lyrics.next_zh, m->lyrics.next_original, language));
}

static void render_media(const RadioTimeline *t, const PeoRadioSettings *s, PeoRadioFrame *out) {
    uint32_t language = s->language;
    /* Keep the original single-channel fields useful for status consumers.
     * When a program is present its captions always own those fields. */
    const RadioMatch *m = t->media.channel ? &t->media : &t->music;
    const char *station = s->radio ? radio_station_name(t->tuned.station) : NULL;
    render_song(t, language, station, &out->song);
    if (m->channel && m->candidate)
        append(out->title, sizeof(out->title), language == 2 ? "POSSIBLE " : "候选 ");
    if (m->channel == 1 && m->cue != UINT32_MAX) {
        const char *role = m->role == 1 ? (language == 2 ? "HOST  " : "主持  ") :
                           m->role == 2 ? (language == 2 ? "GUEST  " : "嘉宾  ") :
                           m->role == 5 ? (language == 2 ? "AD  " : "广告  ") : NULL;
        if (role) append(out->title, sizeof(out->title), role);
    }
    if (station) {
        out->media_channel = 1;
        append(out->title, sizeof(out->title), station);
        if (m->channel && (*m->title || *m->artist)) append(out->title, sizeof(out->title), " / ");
    }
    if (!m->channel) return;
    out->media_channel = m->channel;
    append(out->title, sizeof(out->title), m->title);
    if (*m->artist) {
        if (*m->title) append(out->title, sizeof(out->title), " / ");
        append(out->title, sizeof(out->title), m->artist);
    }
    if (m->cue == UINT32_MAX) return;
    size_t cap = sizeof(out->media[0]);
    if (bilingual(m, language)) {
        append(out->media[0], cap, m->zh);
        append(out->media[1], cap, m->original);
    } else if (t->previous.channel && s->radio_position == PEO_SHOW_RIGHT) {
        append(out->media[0], cap, primary(&t->previous, language));
        append(out->media[1], cap, primary(m, language));
    } else {
        append(out->media[0], cap, primary(m, language));
    }
}

static void render_police(const RadioMatch *m, uint32_t language, char *dst, size_t cap) {
    const int en = language == 2;
    if (m->candidate || m->ambiguous) append(dst, cap, en ? "POSSIBLE " : "候选 ");
    const char *role = m->role == 6 ? (en ? "DISPATCH" : "调度中心") :
                       m->role == 7 ? (en ? "OFFICER" : "警员") :
                       m->role == 8 ? (en ? "AIR" : "空中支援") : (en ? "POLICE" : "警频");
    append(dst, cap, role);
    if (*m->code) { append(dst, cap, " "); append(dst, cap, m->code); }
    append(dst, cap, "  ");
    append(dst, cap, primary(m, language));
    if (bilingual(m, language)) {
        append(dst, cap, "\n");
        append(dst, cap, m->original);
    } else if (!en) {
        const char *extra[] = {m->unit, m->location, m->color, m->vehicle};
        int first = 1;
        for (unsigned i = 0; i < 4; ++i) if (*extra[i]) {
            append(dst, cap, first ? "\n" : " ");
            append(dst, cap, extra[i]);
            first = 0;
        }
    }
}

static void reset_playback(RadioTimeline *t) {
    const uint32_t hits = t->hits;
    memset(t, 0, sizeof(*t));
    t->hits = hits;
}

static void expire(RadioTimeline *t, const PeoRadioSettings *s, uint32_t clock) {
    if (!s->police) t->npolice = 0;
    if (!s->radio) t->media.channel = t->previous.channel = 0;
    if (!s->music) t->music.channel = 0;
    unsigned kept = 0;
    for (unsigned i = 0; i < t->npolice; ++i) {
        if (clock - t->police[i].last_ms >= s->hold_ms) continue;
        if (kept != i) t->police[kept] = t->police[i];
        ++kept;
    }
    t->npolice = kept;
}

static void render(const RadioTimeline *t, const PeoRadioSettings *s, PeoRadioFrame *out) {
    out->size = s->size;
    render_media(t, s, out);
    out->police_count = t->npolice;
    for (unsigned i = 0; i < t->npolice; ++i) {
        const RadioMatch *m = &t->police[i].match;
        render_police(m, s->language, out->police[i], sizeof(out->police[i]));
        if (!m->candidate && !m->ambiguous) peo_radio_intel(&out->intel[i], m, s->language);
    }
}

/* A missed sampling deadline is neither confirmed silence nor a disconnect.
 * Never consume the incomplete batch. Age the previous lines from the last
 * good pass, without extending their lifetimes on successive slow passes. */
void radio_timeline_late(RadioTimeline *t, const RadioDb *db, const PeoRadioSettings *s,
                         const PeoRadioBatch *in, PeoRadioFrame *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!t || !t->started) return;
    if (!db || !db->file || db->content_crc != t->generation || !peo_radio_valid(s) ||
        !in || !in->native_audio || !t->native_audio || in->suspended || in->paused) {
        reset_playback(t);
        return;
    }
    uint32_t gap = in->now_ms - t->last_ms;
    if (gap >= 1500u && gap >= s->hold_ms) {
        reset_playback(t);
        return;
    }
    if (gap >= 1500u || t->clock_ms+gap-t->media_ms >= 1500u ||
        t->tuned.station != in->tuning.station || t->tuned.title != in->tuning.title ||
        t->tuned.artist != in->tuning.artist || in->tuning.position_ms < t->tuned.position_ms)
        t->media.channel = t->previous.channel = t->music.channel = 0;
    t->tuned = gap < 1500u ? in->tuning : (PeoRadioTuning){0};
    expire(t, s, t->clock_ms + gap);
    render(t, s, out);
}

void radio_timeline_step(RadioTimeline *t, RadioDb *db, const PeoRadioSettings *s,
                         const PeoRadioBatch *in, PeoRadioFrame *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    if (!t) return;
    if (!peo_radio_valid(s) || !in ||
        in->count > PEO_RADIO_MAX_EVENTS || in->paused > 1) {
        if (t->started) reset_playback(t);
        return;
    }
    uint32_t elapsed = in->now_ms - t->last_ms;
    uint32_t generation = db && db->file ? db->content_crc : 0;
    if (t->started && (generation != t->generation || elapsed > INT32_MAX ||
                       in->native_audio != t->native_audio))
        reset_playback(t);
    if (t->started && !t->paused && !in->paused) t->clock_ms += elapsed;
    if (t->last_seq != in->seq || t->last_ms != in->now_ms) t->ncredited = 0;
    t->last_seq = in->seq;
    t->started = 1;
    t->generation = generation;
    t->native_audio = in->native_audio;
    t->paused = in->paused;
    t->last_ms = in->now_ms;
    expire(t, s, t->clock_ms);
    if (!in->paused) update(t, db, s, in);
    render(t, s, out);
}
