// SPDX-License-Identifier: GPL-3.0-or-later
// PEO adapter for the PS5 Native Subtitles v1.0.3 audio reader.
#include "radio_live.h"
#include "radio_tracker.h"
#include "ps5_offsets.h"
#include <time.h>
extern "C" {
#include "../loader/ps5dbg.h"
}

namespace {
// One worker, one reader, the same observation capacity as upstream.
subs::RageReader reader;
subs::WaveObs observations[128];
bool initialized;
uint64_t retry_after;

uint64_t micros() {
    struct timespec t{};
    if (clock_gettime(CLOCK_MONOTONIC, &t)) return 0;
    return uint64_t(t.tv_sec) * 1000000u + t.tv_nsec / 1000u;
}

struct AudioPass {
    const RadioSession *session;
    uint64_t deadline;
    bool late;
};
AudioPass pass;
}

extern "C" void radio_live_reset(void) {
    initialized = false;
    retry_after = 0;
    pass = {};
}

extern "C" RadioAudioStats radio_live_sample(const RadioSession *session, RadioDb *db,
                                             const PeoRadioSettings *cfg, PeoRadioBatch *out) {
    RadioAudioStats result{};
    out->count = out->ambiguous_mask = 0;
    out->native_audio = 1;
    if (!session || !db || !db->file || !peo_radio_valid(cfg) ||
        !(cfg->police || cfg->radio || cfg->music) || out->suspended) {
        radio_live_reset();
        return result;
    }
    const uint64_t start = micros();
    result.status = RADIO_UNAVAILABLE;
    if (!start || start < retry_after) return result;
    pass = {session, start + 300000u, false};
    if (!initialized) {
        subs::RageLayout game{};
        game.base = PS5_EBOOT_BASE;
        subs::GameMem audio{};
        audio.ctx = &pass;
        // Only the built-in, fixed-version audio reader supplies requests.
        // Reuse PEO's already-bound local game session, one operation per
        // critical section. Never hold the session lock over a DB lookup.
        audio.read = [](void *ctx, uint64_t at, void *dst, uint32_t bytes) -> bool {
            auto &p = *static_cast<AudioPass *>(ctx);
            if (p.late || !bytes || bytes > 0x73e0u || !p.session) return false;
            const RadioSession &s = *p.session;
            if (__atomic_load_n(s.stop, __ATOMIC_ACQUIRE)) return false;
            if (micros() >= p.deadline) { p.late = true; return false; }
            pthread_mutex_lock(s.lock);
            bool ok = !__atomic_load_n(s.stop, __ATOMIC_ACQUIRE) &&
                      ps5dbg_read(s.client, at, dst, bytes) == 0;
            pthread_mutex_unlock(s.lock);
            return ok;
        };
        initialized = reader.init(audio, game);
        if (!initialized) {
            retry_after = start + 2000000u;
            return result;
        }
    }
    const auto failures = reader.stats().layout_failures;
    uint32_t n = reader.snapshot(start, observations, sizeof(observations) / sizeof(*observations));
    if (failures != reader.stats().layout_failures) {
        initialized = false;
        retry_after = start + 1000000u;
        return result;
    }
    result.active = reader.stats().active;
    result.timed = reader.stats().timed;
    if (!pass.late) subs::collect_audio(db, observations, n, &reader, *cfg, *out);
    result.duration_ms = uint32_t((micros() - start) / 1000u);
    if (pass.late || result.duration_ms > 300u) {
        out->count = out->ambiguous_mask = 0;
        result.status = RADIO_LATE;
        return result;
    }
    result.status = RADIO_LISTENING;
    result.events = out->count;
    return result;
}
