// Extracted from bemfavivaEC807E52/gtavi-ps5-native-subs v1.0.3
// fc29ad8ff851813d2be588b9cb969448c4a18da8, src/ps5/rage_tracker.{h,cpp}
// SPDX-License-Identifier: GPL-3.0-or-later
// PEO changes: retain the audio reader and audibility predicates. Database
// access and HUD presentation use the PEO worker rather than SubsChannel.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace subs
{
enum { G6SB_MODE_STEM = 0, G6SB_MODE_SPEECH = 1 };

// ---- game memory access ----
struct GameMem
{
    void *ctx = nullptr;
    // copies n bytes at game address va into dst; false (dst unspecified) when any byte is not readable
    bool (*read)(void *ctx, uint64_t va, void *dst, uint32_t n) = nullptr;
    // optional: called at the start of each observation pass (a region cache may drop its entries)
    void (*begin_pass)(void *ctx) = nullptr;

    bool get(uint64_t va, void *dst, uint32_t n) const
    {
        return read && va && read(ctx, va, dst, n);
    }
};

// eboot base plus the RVAs the loader verified (gtavi_handoff.h)
struct RageLayout
{
    uint64_t base = 0;
    uint32_t wave_pool = 0x0DD33F80u, active_mask = 0x0DD2CBB0u, cursors = 0x0DD2EF58u, bank_pool = 0x0DD79E00u;
    uint32_t mixer = 0x0E7BB860u, routes = 0x0DD0A530u;
    uint32_t radio_mgr = 0x0DCEC6C0u; // g_RadioAudioEntity* (PPSA38500 01.002.001)
};

constexpr uint32_t kWaveSlots = 1280u;
constexpr uint32_t kWaveStride = 0x2F0u;
constexpr uint32_t kBankStride = 0x870u;
constexpr uint32_t kBankMax = 1024u; // bank slots the reader follows (the probes saw 393..457)
constexpr uint32_t kRouteCount = 4096u;
constexpr uint32_t kVoiceMax = 256u, kBusMax = 256u, kSendMax = 24u;

struct SendObs
{
    uint16_t edge;      // route table index
    uint32_t packed;    // the route word (+0x18): source bits 0..15, destination 16..23, bit 31 voice send
    uint32_t peak_bits; // largest |coefficient| bits of the first 16 floats
    int16_t bus, mid, end;
    bool path;          // the observed radio topology: 2 edges -> 1 edge -> terminal
    uint32_t refs[3];   // downstream reference counts (+0x7E0) of bus, mid, end
};

struct VoiceObs
{
    uint16_t voice;
    uint8_t channel;
    uint16_t output;
    uint32_t state, count;
    bool linked;
    uint8_t nsends; // stable sends recorded (<= kVoiceSends)
    static constexpr uint32_t kVoiceSends = 4u;
    SendObs send[kVoiceSends];
};

struct WaveObs
{
    uint16_t slot;
    uint8_t mode;          // G6SB_MODE_*
    uint32_t stream_id;    // & 0x1FFFFFFF
    int32_t stream_index;  // the query index: the raw index for speech, 0 for stems
    uint32_t total, from, to, format; // cursor samples and packed format
    uint32_t duration_ms, pos_ms;
    bool valid, same, timed; // probe semantics: cursor valid, identity stable, advancing at the declared rate
    uint8_t nvoices;         // voices recorded; traced only for media candidates
    uint8_t linked_voices;   // linked voices found (may exceed nvoices)
    uint16_t group;          // wave +0x34 station/group id (filled by trace(); 0xFFFF when unread)
    bool pad_audio;          // live DualSense speaker hardware output (bus 128 "Pad" / M+0x3CD48) & bus PCM active
    bool traced;
    static constexpr uint32_t kVoices = 8u;
    VoiceObs voice[kVoices];
};

struct ReaderStats
{
    uint64_t passes = 0, read_failures = 0, layout_failures = 0;
    uint32_t active = 0, assigned = 0, adat = 0, keys = 0, timed = 0, changed = 0, unsupported = 0;
    uint64_t reads = 0;
};

class RageReader
{
  public:
    // checks the wave pool header (capacity 1280, stride 0x2F0, plausible objects pointer) and the bank pointer
    bool init(const GameMem &mem, const RageLayout &lay);
    // one pass at now_us: every active slot with an ADAT key, timed against the previous pass; returns the count
    uint32_t snapshot(uint64_t now_us, WaveObs *obs, uint32_t max_obs);
    // fills o.voice[] and o.group from the mixer graph (Phase 2B trace); the graph is read once per pass, on first use
    void trace(WaveObs &o);
    // active player radio/headphone station group id (cur +0x08 == wave +0x34); cached once per pass.
    // Returns kGroupOff when the player radio/headphones are off, or kGroupUnchecked if unavailable/unverified.
    static constexpr uint16_t kGroupUnchecked = 0xFFFEu;
    static constexpr uint16_t kGroupOff = 0xFFFFu;
    uint16_t player_radio_group();
    const ReaderStats &stats() const
    {
        return st_;
    }
    bool ready() const
    {
        return ready_;
    }

  private:
    struct Bank
    {
        uint32_t pass;
        bool ok;
        uint64_t resource, directory;
        uint32_t h[16];
    };
    struct Prev
    {
        bool valid;
        uint16_t bank, index;
        uint64_t resource, directory;
        uint32_t h[16];
        uint32_t total, format, current;
    };
    struct Voice
    {
        uint16_t slot, channel;
        uint32_t output, state, count;
        uint64_t sends;
        bool ok;
    };
    struct Node
    {
        uint32_t pass;
        bool loaded, failed;
        uint16_t outgoing[16];
        uint32_t count, index, refs;
    };

    bool rd(uint64_t va, void *dst, uint32_t n);
    bool pcm_has_signal(uint64_t pcm_va);
    bool pad_speaker_active();
    const Bank *bank(uint32_t slot);
    bool load_graph();
    int next_bus(int index);
    bool edge(uint32_t k, uint8_t e[32]);

    GameMem mem_ = {};
    RageLayout lay_ = {};
    bool ready_ = false;
    uint64_t objects_ = 0, banks_ = 0;
    uint32_t pass_ = 0;
    uint64_t prev_us_ = 0;
    ReaderStats st_ = {};
    uint8_t region_[0x73E0] = {}; // mask .. wave pool header
    Prev prev_[kWaveSlots] = {};
    Bank bank_[kBankMax] = {};
    // mixer graph of the current pass
    uint32_t graph_pass_ = 0;
    bool graph_ok_ = false;
    uint32_t pad_pass_ = 0;
    bool pad_active_ = false;
    uint32_t radio_pass_ = 0;
    uint16_t radio_group_ = kGroupUnchecked;
    uint64_t mixer_ = 0;
    uint64_t bus_data_ = 0, voice_data_ = 0;
    uint32_t nbus_ = 0, nvoice_ = 0;
    Voice voices_[kVoiceMax] = {};
    Node nodes_[kBusMax] = {};
};

enum MediaStatus : uint8_t
{
    MS_UNTIMED = 0,
    MS_DISPATCH,         // a timed police match
    MS_UNMATCHED,
    MS_AMBIGUOUS,        // more than one track (any channel) matched
    MS_NO_COMPLETE_VOICE,
    MS_NO_SINGLE_SEND,
    MS_NO_COMPLETE_PATH,
    MS_SPLIT,
    MS_NO_DOWNSTREAM_REFS,
    MS_PARTIAL,
    MS_CONNECTED
};

MediaStatus classify_media(const WaveObs &o);
bool is_audible_police(const WaveObs &o);
} // namespace subs
