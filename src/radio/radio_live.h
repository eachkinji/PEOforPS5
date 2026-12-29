/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "radio_db.h"
#include "peo_radio.h"
#include <pthread.h>

struct Ps5DbgClient;
typedef struct RadioSession {
    struct Ps5DbgClient *client;
    pthread_mutex_t *lock;
    volatile int *stop;
} RadioSession;
typedef struct RadioAudioStats {
    uint32_t status, active, timed, events, duration_ms;
} RadioAudioStats;
enum { RADIO_IDLE, RADIO_LISTENING, RADIO_UNAVAILABLE, RADIO_LATE };

#ifdef __cplusplus
extern "C" {
#endif
void radio_live_reset(void);
RadioAudioStats radio_live_sample(const RadioSession *session, RadioDb *db,
                                  const PeoRadioSettings *cfg, PeoRadioBatch *out);
#ifdef __cplusplus
}
#endif
