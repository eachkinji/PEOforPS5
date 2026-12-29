/* Session diagnostics from the single radio worker. No audio or subtitles. */
#pragma once
#include <stdint.h>

typedef struct RadioGateStats {
    uint32_t matches, unlinked, off_route, weak, candidates, audible;
    uint32_t awaiting, exact_nearby, tied;
} RadioGateStats;

#ifdef __cplusplus
extern "C" {
#endif
void radio_gate_restart(void);
void radio_gate_forget(void);
RadioGateStats radio_gate_stats(unsigned role);
#ifdef __cplusplus
}
#endif
