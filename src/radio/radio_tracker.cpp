// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from RageTracker::observe in bemfavivaEC807E52/gtavi-ps5-native-subs
// v1.0.3 (fc29ad8ff851813d2be588b9cb969448c4a18da8). The PEO worker keeps
// its own paged G6SB database, display clock, and caption transport.
#include "radio_tracker.h"
#include "radio_gates.h"

namespace subs {

// A weak scanner reply may lack pad-speaker confirmation. Keep it explicitly
// uncertain, and only while the same single officer track advances on the
// same linked police output across consecutive observations.
struct QuietReply {
    uint32_t slot, track, bus, position, time, stream, duration;
    int32_t index;
};
static QuietReply preceding[PEO_RADIO_MAX_EVENTS];
static unsigned npreceding;
static RadioGateStats gates[4];

static unsigned bucket(unsigned role) { return role >= 6 && role <= 8 ? role-6 : 3; }
extern "C" RadioGateStats radio_gate_stats(unsigned role) { return gates[bucket(role)]; }
extern "C" void radio_gate_forget(void) { npreceding = 0; }
extern "C" void radio_gate_restart(void) {
    radio_gate_forget();
    for (auto &g : gates) g = {};
}

static unsigned weak_scanner(const WaveObs &o) {
    if (!o.valid || !o.same || !o.traced || o.pad_audio || o.linked_voices != 1 || o.mode != 1)
        return 0;
    for (unsigned i = 0; i < o.nvoices; ++i) {
        const VoiceObs &v = o.voice[i];
        if (!v.linked || v.count != 1 || v.nsends != 1) continue;
        const SendObs &s = v.send[0];
        // Positive, finite, plausible radio level [0.25, 1.0). Never admit
        // street speech, non-terminal sends or a silent/virtual channel.
        if (s.bus >= 119 && s.bus <= 126 && s.mid < 0 && s.end < 0 && s.refs[0] &&
            s.peak_bits >= 0x3e800000u && s.peak_bits < 0x3f800000u) return unsigned(s.bus);
    }
    return 0;
}

static bool follows(const QuietReply &reply) {
    for (unsigned j=0; j<npreceding; ++j) {
        const auto &p = preceding[j];
        if (p.slot == reply.slot && p.track == reply.track && p.bus == reply.bus &&
            p.stream == reply.stream && p.duration == reply.duration && p.index == reply.index &&
            reply.time - p.time <= 1200 && reply.position > p.position &&
            reply.position - p.position <= 1200) return true;
    }
    return false;
}

static PeoRadioEvent event(const WaveObs &w, uint32_t channel) {
    return {channel, w.mode, w.stream_id, w.duration_ms, w.pos_ms, w.stream_index};
}

void collect_audio(RadioDb *db, WaveObs *obs, uint32_t n, RageReader *reader,
                   const PeoRadioSettings& cfg, PeoRadioBatch& out) {
    out.native_audio = 1;
    out.count = out.ambiguous_mask = 0;
    if (!db || !db->file || !obs || !peo_radio_valid(&cfg) || out.suspended || out.paused) {
        radio_gate_forget();
        return;
    }
    QuietReply pending[PEO_RADIO_MAX_EVENTS];
    unsigned npending = 0;
    uint32_t police[PEO_RADIO_MAX_EVENTS];
    const SendObs *path = nullptr;
    PeoRadioEvent best[2]{};
    int rank[2] = {-1,-1};
    bool split = false, tie[2]{};
    for (uint32_t i = 0; i < n; ++i) {
        WaveObs &o = obs[i];
        if (!o.timed || !o.stream_id || o.stream_id > 0x1fffffffu || !o.duration_ms ||
            o.pos_ms >= o.duration_ms || o.mode > 1 || o.stream_index < -1 ||
            o.stream_index > INT16_MAX || (!o.mode && o.stream_index) || o.nvoices > WaveObs::kVoices)
            continue;
        RadioQuery q{3, o.mode, o.stream_id, o.duration_ms, o.pos_ms, o.stream_index};
        RadioKeyMatch pk{}, rk{}, mk{};
        int kp = radio_db_identify(db, &q, &pk);
        if (kp < 0) return;
        if (kp && (!cfg.police || out.count == PEO_RADIO_MAX_EVENTS)) continue;
        if (!kp && !cfg.radio && !cfg.music) continue;
        q.channel = 1;
        int kr = radio_db_identify(db, &q, &rk);
        if (kr < 0) return;
        q.channel = 2;
        int km = radio_db_identify(db, &q, &mk);
        if (km < 0) return;
        if (kp) {
            const uint32_t pt = pk.track;
            int role = radio_db_single_role(db, pt);
            if (role < 0) return;
            RadioGateStats &stats = gates[bucket(role)];
            ++stats.matches;
            if (reader) reader->trace(o);
            bool uncertain = pk.ambiguous || kr || km;
            // The database breaks equal-distance ties by track number,
            // which is not evidence for either sentence.
            if (pk.tied) { ++stats.tied; continue; }
            if (is_audible_police(o)) {
                ++stats.audible;
            } else {
                if (!o.linked_voices) { ++stats.unlinked; continue; }
                unsigned bus = weak_scanner(o);
                if (!bus) { ++stats.off_route; continue; }
                ++stats.weak;
                // Several distinct officer takes often share an ID within
                // the G6SB tolerance. A single exact duration may qualify
                // for a provisional line, never for a confirmed report.
                if (role != 7 || kr || km || (pk.ambiguous && !pk.exact) ||
                    npending == PEO_RADIO_MAX_EVENTS) continue;
                QuietReply reply{o.slot, pt, bus, o.pos_ms, out.now_ms,
                                 o.stream_id, o.duration_ms, o.stream_index};
                pending[npending++] = reply;
                if (!follows(reply)) { ++stats.awaiting; continue; }
                uncertain = true;
                if (pk.ambiguous) ++stats.exact_nearby;
                ++stats.candidates;
            }
            uint32_t at = 0;
            while (at < out.count && police[at] != pt) ++at;
            if (at != out.count) {
                if (uncertain || !(out.ambiguous_mask & (1u << at))) continue;
                out.ambiguous_mask &= ~(1u << at);
                out.events[at] = event(o, 3);
                continue;
            }
            if (uncertain) out.ambiguous_mask |= 1u << at;
            police[at] = pt;
            out.events[out.count++] = event(o, 3);
            continue;
        }
        if (kr + km != 1 || rk.ambiguous || mk.ambiguous ||
            (kr && !cfg.radio) || (km && !cfg.music)) continue;
        uint16_t group = reader ? reader->player_radio_group() : RageReader::kGroupUnchecked;
        if (group == RageReader::kGroupOff) continue;
        if (reader) reader->trace(o);
        if (group != RageReader::kGroupUnchecked && o.group != group) continue;
        if (!((o.format >> 16) & 3u) || classify_media(o) != MS_CONNECTED) continue;
        const SendObs *sp = nullptr;
        for (uint32_t v = 0; v < o.nvoices && !sp; ++v)
            if (o.voice[v].linked) sp = &o.voice[v].send[0];
        if (!sp) continue;
        if (path && (sp->bus != path->bus || sp->mid != path->mid || sp->end != path->end)) split = true;
        path = sp;
        q.channel = kr ? 1u : 2u;
        RadioMatch m{};
        if (radio_db_lookup(db, &q, &m) != 1) return;
        // A presenter can talk over a song on the same radio path.
        // Resolve ambiguity within each channel, never across two paths.
        const unsigned k = q.channel-1;
        int score = m.cue != UINT32_MAX;
        if (score > rank[k]) {
            best[k] = event(o, q.channel);
            rank[k] = score;
            tie[k] = false;
        } else if (score == rank[k]) tie[k] = true;
    }
    npreceding = npending;
    for (unsigned i=0; i<npending; ++i) preceding[i] = pending[i];
    for (unsigned k=0; !split && k<2 && out.count<PEO_RADIO_MAX_EVENTS; ++k)
        if (rank[k]>=0 && !tie[k]) out.events[out.count++] = best[k];
}
} // namespace subs
