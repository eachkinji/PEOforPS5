// Host replay of synthetic WaveObs metadata. No game, device, or audio samples.
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
extern "C" {
#include "radio_timeline.h"
}
#include "rage_tracker.h"
#include "radio_tracker.h"
#include "radio_gates.h"

using subs::WaveObs;
static RadioDb db;
static RadioTimeline timeline;
static PeoRadioSettings settings;
static PeoRadioFrame frame;
static uint32_t seq;

// One of the Veyra dispatch metadata fixtures, also present in G6SB F2D7515B.
// Index 23 deliberately exercises the speech wildcard key (-1).
static WaveObs police(uint32_t key = 0x07e20e72u, uint32_t ms = 3680) {
    WaveObs w{};
    w.slot = 8;
    w.mode = 1;
    w.stream_id = key;
    w.stream_index = 23;
    w.duration_ms = ms;
    w.pos_ms = 250;
    w.format = 0x90000u | 48000u;
    w.valid = w.same = w.timed = w.traced = true;
    w.nvoices = w.linked_voices = 1;
    auto &voice = w.voice[0];
    voice.linked = true;
    voice.count = voice.nsends = 1;
    auto &send = voice.send[0];
    send.bus = 119;
    send.mid = send.end = -1;
    send.refs[0] = 1;
    send.peak_bits = 0x40400000u; // 3.0
    return w;
}

static uint32_t replay(WaveObs *waves, uint32_t count) {
    PeoRadioBatch batch{};
    batch.seq = ++seq;
    batch.now_ms = seq * 125;
    subs::collect_audio(&db, waves, count, nullptr, settings, batch);
    radio_timeline_step(&timeline, &db, &settings, &batch, &frame);
    assert(!frame.preview);
    return batch.count;
}

static void rejected(WaveObs wave) {
    assert(replay(&wave, 1) == 0);
    assert(!frame.police_count && !timeline.hits);
}

static void dispatch() {
    RadioQuery query{3, 1, 0x07e20e72u, 3680, 250, 23};
    RadioMatch match{};
    assert(radio_db_lookup(&db, &query, &match) == 1);
    assert(match.role == 6 && !match.candidate && !match.ambiguous && match.zh[0]);
    auto w = police();
    w.timed = false;
    rejected(w);
    w = police();
    w.linked_voices = 0;
    rejected(w);
    w = police();
    w.voice[0].send[0].bus = 5;
    w.voice[0].send[0].mid = 1;
    rejected(w);
    w = police();
    w.voice[0].send[0].peak_bits = 0;
    rejected(w);
    w = police();
    w.voice[0].send[0].refs[0] = 0;
    rejected(w);
    w = police();
    w.voice[0].send[0].peak_bits = 0x3f000000u; // 0.5, no controller output
    rejected(w);
    settings.police = 0;
    rejected(police());
    settings.police = 1;

    // No officer entities, speech contexts, dispatch requests or wanted state.
    WaveObs pair[] = {police(), police()};
    pair[1].slot++;
    assert(replay(pair, 2) == 1 && frame.police_count == 1 && timeline.hits == 1);
    assert(timeline.police[0].match.track == match.track);
    assert(timeline.police[0].match.channel == 3 && frame.intel[0].role == 6);
    assert(frame.intel[0].track == match.track && frame.intel[0].cue == match.cue);
    assert(strstr(frame.police[0], "调度中心") && !strstr(frame.police[0], "候选"));
    w.pad_audio = true;
    w.pos_ms += 125;
    settings.language = 2;
    assert(replay(&w, 1) == 1 && frame.police_count == 1 && timeline.hits == 1);
    assert(strstr(frame.police[0], "DISPATCH") && !strstr(frame.police[0], "POSSIBLE"));
    settings.language = 0;
    assert(replay(&w, 0) == 0 && frame.police_count == 1);
    for (unsigned i = 1; i < settings.hold_ms / 125; ++i) replay(&w, 0);
    assert(!frame.police_count && !frame.police[0][0] && timeline.hits == 1);

    WaveObs replies[] = {police(0x083efd8cu, 1609), police(0x1658ab6du, 1600)};
    replies[1].slot++;
    assert(replay(replies, 2) == 2 && frame.police_count == 2 && timeline.hits == 3);
    assert(strstr(frame.police[0], "空中支援") && strstr(frame.police[1], "警员"));
    assert(frame.intel[0].role == 8 && frame.intel[1].role == 7);
    settings.police = 0;
    assert(replay(replies, 2) == 0 && !frame.police_count && timeline.hits == 3);
    puts("PASS synthetic dispatch without officers, audio gates, duplicate slots, hold, officer and air roles");
}

static WaveObs media(uint32_t id, uint32_t duration) {
    WaveObs w{};
    w.slot = 12;
    w.stream_id = id;
    w.duration_ms = duration;
    w.pos_ms = 1000;
    w.format = 0xa0000u | 48000u;
    w.valid = w.same = w.timed = w.traced = true;
    w.nvoices = w.linked_voices = 2;
    for (unsigned i = 0; i < 2; ++i) {
        auto &v = w.voice[i];
        v.channel = i;
        v.linked = true;
        v.count = v.nsends = 1;
        auto &s = v.send[0];
        s.path = true;
        s.bus = 40;
        s.mid = 41;
        s.end = 42;
        s.refs[1] = 2;
        s.refs[2] = 1;
        s.peak_bits = 0x3f800000u;
    }
    return w;
}

static void simultaneous() {
    timeline = {};
    peo_radio_defaults(&settings);
    WaveObs waves[] = {media(0x007e6f88u, 7482), police()};
    assert(replay(waves, 2) == 2);
    assert(frame.media_channel == 1 && frame.police_count == 1 && timeline.hits == 2);
    assert(!timeline.media.candidate && !timeline.media.ambiguous);
    assert(strstr(frame.police[0], "调度中心"));
    waves[0] = media(0x045c5f28u, 183140);
    assert(replay(waves, 2) == 2 && timeline.hits == 3);
    assert(frame.media_channel == 2 && frame.police_count == 1);
    // The same stereo pair on an ambient emitter must not keep the media card.
    waves[0].voice[0].send[0].refs[2] = waves[0].voice[1].send[0].refs[2] = 2;
    assert(replay(waves, 2) == 1 && timeline.hits == 3);
    assert(!frame.media_channel && frame.police_count == 1);
    puts("PASS simultaneous dispatch and media, station change, ambient rejection");
}

static void officer_output() {
    timeline = {};
    peo_radio_defaults(&settings);
    radio_gate_restart();
    auto quiet = police(0x083efd8cu, 1609);
    quiet.voice[0].send[0].peak_bits = 0x3f000000u;
    auto street = quiet;
    street.voice[0].send[0].bus = 5;
    street.voice[0].send[0].mid = 1;
    rejected(street);
    street.pos_ms += 125;
    rejected(street);
    auto silent = quiet;
    silent.voice[0].send[0].peak_bits = 0;
    rejected(silent);
    silent.linked_voices = 0;
    rejected(silent);
    rejected(quiet);
    rejected(quiet); // repeated cursor
    quiet.pos_ms += 125;
    ++quiet.slot;
    rejected(quiet); // same track but a different slot
    ++quiet.voice[0].send[0].bus;
    quiet.pos_ms += 125;
    rejected(quiet);
    radio_gate_forget();
    quiet.pos_ms += 125;
    rejected(quiet);
    quiet.pos_ms += 125;
    assert(replay(&quiet, 1) == 1 && frame.police_count == 1 && !timeline.hits);
    assert(strstr(frame.police[0], "候选") && strstr(frame.police[0], "警员"));
    assert(!frame.intel[0].role);
    auto duplicate = quiet;
    ++duplicate.slot;
    duplicate.pad_audio = true;
    quiet.pos_ms += 125;
    WaveObs pair[] = {quiet, duplicate};
    assert(replay(pair, 2) == 1 && frame.police_count == 1 && timeline.hits == 1);
    assert(!strstr(frame.police[0], "候选") && strstr(frame.police[0], "警员"));
    assert(frame.intel[0].role == 7 && frame.intel[0].track == timeline.police[0].match.track);
    quiet.pos_ms += 125;
    assert(replay(&quiet, 1) == 1 && !strstr(frame.police[0], "候选"));
    RadioGateStats g = radio_gate_stats(7);
    assert(g.matches && g.unlinked && g.off_route && g.weak && g.candidates && g.audible);
    assert(!radio_gate_stats(6).matches && !radio_gate_stats(8).matches);
    puts("PASS officer reply continuity, inactive and street rejection, confidence upgrade and diagnostics");
}

static void shared_officer_ids() {
    timeline = {};
    peo_radio_defaults(&settings);
    radio_gate_restart();
    // Same speech key, two officer takes just one millisecond apart.
    // An exact take is usable for a candidate only after the cursor moves.
    auto quiet = police(0x46643,2980);
    quiet.voice[0].send[0].peak_bits = 0x3f000000u;
    rejected(quiet);
    quiet.pos_ms += 125;
    ++quiet.stream_index;
    rejected(quiet);
    quiet.pos_ms += 125;
    assert(replay(&quiet,1)==1 && frame.police_count==1 && !timeline.hits);
    assert(strstr(frame.police[0],"候选") && strstr(frame.police[0],"警员"));
    assert(!frame.intel[0].role && timeline.police[0].match.track==1104963);
    ++quiet.duration_ms;
    quiet.pos_ms += 125;
    assert(replay(&quiet,1)==0);
    quiet.pos_ms += 125;
    assert(replay(&quiet,1)==1 && timeline.police[0].match.track==1100195);
    assert(!frame.intel[0].role && !timeline.hits);
    timeline = {};
    quiet.duration_ms = 2982; // near two, exact for neither
    rejected(quiet);
    quiet.pos_ms += 125;
    rejected(quiet);
    quiet.duration_ms = 1503; // two records with identical duration
    rejected(quiet);
    quiet.pos_ms += 125;
    quiet.pad_audio = true;
    rejected(quiet);
    auto g=radio_gate_stats(7);
    assert(g.awaiting==3 && g.exact_nearby==2 && g.tied==2);
    // Same duration on two recordings with the same cue and metadata.
    // Their shared words are safe as a candidate, never as police evidence.
    auto alias=police(0x5e6ce3,1368);
    assert(replay(&alias,1)==1 && frame.police_count==1);
    assert(strstr(frame.police[0],"候选") && strstr(frame.police[0],"警员"));
    assert(!frame.intel[0].role && !timeline.hits);
    puts("PASS shared officer ID, adjacent exact takes, cursor continuity, ties and no provisional intel");
}

static void active_officer() {
    timeline = {};
    peo_radio_defaults(&settings);
    WaveObs waves[] = {police(0x083efd8cu,1609),police(0x35,3760),police(0x323,3960),police(0x4bd,2680)};
    for (unsigned i=0; i<4; ++i) waves[i].slot+=i;
    assert(replay(waves,4)==4 && frame.police_count==4);
    assert(frame.intel[0].role==7 || frame.intel[1].role==7 || frame.intel[2].role==7);
    waves[0].pos_ms+=125;
    assert(replay(waves,1)==1 && frame.intel[0].role==7 && timeline.hits==4);
    puts("PASS live officer remains visible with three dispatch records");
}

static WaveObs media(uint32_t key, uint32_t duration, uint32_t position) {
    auto w = police(key, duration);
    w.mode = 0;
    w.stream_index = 0;
    w.pos_ms = position;
    auto &send = w.voice[0].send[0];
    send.path = true;
    send.refs[0] = 0;
    send.refs[1] = 2;
    return w;
}

static void overlapping_media() {
    timeline = {};
    peo_radio_defaults(&settings);
    WaveObs waves[] = {media(0x879b1,14240,2000), media(0x1f8735,237254,16000),
                       media(0xb9a0a,10690,3600)};
    assert(replay(waves,2)==2);
    assert(timeline.media.channel==1 && timeline.music.channel==2);
    assert(frame.media_channel==1 && frame.song.active && frame.song.current[0]);
    assert(replay(waves,3)==1); // presenter tie leaves the unique song
    waves[1].voice[0].send[0].bus++;
    assert(!replay(waves,2)); // never combine competing paths
    settings.music=0;
    assert(replay(waves,2)==1 && frame.media_channel==1 && !frame.song.active);
    settings.music=1;
    settings.radio=0;
    assert(replay(waves,2)==1 && frame.song.active && !timeline.media.channel);
    puts("PASS same-source presenter and song, per-channel ties, separate paths and switches");
}

int main(int argc, char **argv) {
    if (argc != 2) {
        fputs("usage: dispatch_replay <G6SB v1 subs.raw.bin>\n", stderr);
        return 2;
    }
    peo_radio_defaults(&settings);
    assert(radio_db_open(&db, argv[1]));
    dispatch();
    simultaneous();
    officer_output();
    shared_officer_ids();
    active_officer();
    overlapping_media();
    radio_db_close(&db);
    return 0;
}
