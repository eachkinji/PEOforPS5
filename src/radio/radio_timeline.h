#ifndef PEO_RADIO_TIMELINE_H
#define PEO_RADIO_TIMELINE_H

#include "peo_radio.h"
#include "radio_db.h"

typedef struct RadioCachedEvent {
    int state; /* 0 empty, -1 known miss, 1 valid match */
    PeoRadioEvent event;
    RadioMatch match;
} RadioCachedEvent;

typedef struct RadioPoliceLine {
    RadioMatch match;
    uint32_t last_ms;
} RadioPoliceLine;

/* Single-threaded worker state. Zero-initialize before the first step. */
typedef struct RadioTimeline {
    uint32_t hits, started, generation, clock_ms, last_ms, paused;
    uint32_t seen[PEO_RADIO_MAX_EVENTS], nseen, replace;
    uint32_t credited[PEO_RADIO_MAX_EVENTS], ncredited, last_seq;
    uint32_t media_position, music_position_ms, media_ms, npolice, native_audio;
    PeoRadioTuning tuned;
    uint32_t advancing, tuning_seq;
    RadioMatch media, previous, music;
    RadioPoliceLine police[4];
    RadioCachedEvent cache[PEO_RADIO_MAX_EVENTS];
} RadioTimeline;

/* Pass NULL input on source disconnect. A valid zero-event batch ends live
 * playback and ages recent police lines. The caller assigns out->serial. */
#ifdef __cplusplus
extern "C"
#endif
void radio_timeline_step(RadioTimeline *t, RadioDb *db, const PeoRadioSettings *settings,
                         const PeoRadioBatch *input, PeoRadioFrame *out);

/* Incomplete/temporarily unavailable sample with a live game heartbeat.
 * No new observations are evaluated. A disconnect uses a NULL input. */
#ifdef __cplusplus
extern "C"
#endif
void radio_timeline_late(RadioTimeline *t, const RadioDb *db, const PeoRadioSettings *settings,
                         const PeoRadioBatch *input, PeoRadioFrame *out);

#endif
