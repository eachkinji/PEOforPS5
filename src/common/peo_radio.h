#pragma once
#include <stdint.h>

/* Radio owns these two files. It never changes the four v14 app indices. */
#ifndef PEO_RADIO_DIR
#define PEO_RADIO_DIR "/data/peo"
#endif
#ifndef PEO_RADIO_CONFIG
#define PEO_RADIO_CONFIG PEO_RADIO_DIR "/radio.cfg"
#endif
#ifndef PEO_RADIO_STATE
#define PEO_RADIO_STATE PEO_RADIO_DIR "/radio.v1.state"
#endif
#define PEO_RADIO_MAGIC 0x31434652U
#define PEO_RADIO_STATUS_MAGIC 0x31545352U
#define PEO_RADIO_VERSION 1U
#define PEO_RADIO_SETTINGS_VERSION 3U
#define PEO_RADIO_V1_BYTES 40U
#define PEO_RADIO_V2_BYTES 44U
enum { PEO_MUSIC_RIGHT, PEO_MUSIC_LEFT, PEO_MUSIC_TOP, PEO_MUSIC_BOTTOM };
enum { PEO_SHOW_RIGHT, PEO_SHOW_TOP, PEO_SHOW_BOTTOM };
enum { PEO_CARD_DETAIL, PEO_CARD_COMPACT, PEO_CARD_OFF };

enum PeoRadioState {
    PEO_RADIO_OFFLINE, PEO_RADIO_LOADING, PEO_RADIO_READY, PEO_RADIO_MISSING,
    PEO_RADIO_ERROR, PEO_RADIO_PLAYING, PEO_RADIO_PREVIEW, PEO_RADIO_STATION,
    PEO_RADIO_CANDIDATE, PEO_RADIO_MUSIC, PEO_RADIO_NO_AUDIO, PEO_RADIO_SLOW
};
typedef struct PeoRadioSettings {
    uint32_t magic, version, serial;
    uint32_t police, radio, music;
    uint32_t language, size, hold_ms, preview, card_mode;
    uint32_t music_position, radio_position;
} PeoRadioSettings;
typedef struct PeoRadioStatus {
    uint32_t magic, version, serial, status, channels, hits;
} PeoRadioStatus;
/* Facts only from a confirmed police transmission. No entity ID is carried
 * by G6SB, so these must not be attributed to an individual PEO suspect. */
enum { PEO_SEEN = 1, PEO_LOST, PEO_SEARCH, PEO_STOPPED };
enum { PEO_EN_ROUTE = 1, PEO_ARRIVED = 2, PEO_WITHDRAWING = 3 };
enum { PEO_AIR = 0, PEO_TACTICAL, PEO_BLOCK, PEO_PATROL, PEO_UNITS };
/* Zero means no new fact. Radio subjects refer to spoken identifiers
 * only and must never be used as indexes into the PEO case roster. */
enum { PEO_PHASE_REPORTED=1, PEO_PHASE_RESPONDING, PEO_PHASE_PURSUIT, PEO_PHASE_LOST,
       PEO_PHASE_HEAT_UNKNOWN, PEO_PHASE_HEAT_KNOWN, PEO_PHASE_INACTIVE };
enum { PEO_SEARCH_ORDERED=1, PEO_SEARCH_ACTIVE, PEO_SEARCH_STANDDOWN };
enum { PEO_LOC_TRACKER=1, PEO_LOC_CCTV, PEO_LOC_LOST };
enum { PEO_THREAT_ARMED=1, PEO_THREAT_GUN, PEO_THREAT_KNIFE, PEO_THREAT_POSSIBLE, PEO_THREAT_CLEAR };
enum { PEO_PLAN_REQUEST=1, PEO_PLAN_ORDER, PEO_PLAN_APPROVED, PEO_PLAN_RETURN, PEO_PLAN_STANDDOWN,
       PEO_PLAN_UNAVAILABLE, PEO_PLAN_REFUEL, PEO_PLAN_WITHDRAWN, PEO_PLAN_ADDITIONAL,
       PEO_PLAN_RETURN_REQUEST, PEO_PLAN_RETURN_ORDER, PEO_PLAN_RETURN_APPROVED,
       PEO_PLAN_STANDDOWN_REQUEST, PEO_PLAN_STANDDOWN_ORDER, PEO_PLAN_STANDDOWN_APPROVED };
enum { PEO_SUBJECT_A=1, PEO_SUBJECT_B, PEO_SUBJECT_JASON, PEO_SUBJECT_LUCIA, PEO_SUBJECT_UNKNOWN };
typedef struct PeoRadioLook {
    uint8_t subject, known, identified, removed; /* removed: bit per clothing slot */
    char name[32], description[48], clothing[3][40];
} PeoRadioLook;
typedef struct PeoRadioIntel {
    uint32_t track, cue;
    uint8_t role, sight, on_foot, deployment, support[PEO_UNITS];
    uint8_t suspects, gang;
    char code[20], unit[32], location[80], vehicle[64], color[24], clothing[3][56];
    uint8_t phase, traits, suspected, regained, search, source, threat, split, identified;
    uint8_t plan[PEO_UNITS]; /* Requests and orders are not actual deployments. */
    PeoRadioLook looks[2];
} PeoRadioIntel;
/* Resident-only case view. No live positions or actor handles in the radio feed. */
typedef struct PeoRadioPerson {
    uint32_t incident, slot, crime, reported_ms, last_sight_ms;
    uint8_t stars, visible, custody, in_vehicle, killed;
} PeoRadioPerson;
enum { PEO_RADIO_PERSON_CAP = 160 };
typedef struct PeoRadioSummary {
    uint32_t key, crime, active, held, killed;
} PeoRadioSummary;
typedef struct PeoRadioCase {
    uint32_t scene, count, groups;
    PeoRadioPerson people[PEO_RADIO_PERSON_CAP];
    /* The primary case key is its lead suspect's confirmed incident, never
     * a phone selection token. The player can be wanted before an ID exists. */
    uint32_t player_wanted, assigned, player_vehicle, other_stars[5], key;
    uint32_t sides, other_count;
    uint8_t faction[PEO_RADIO_PERSON_CAP]; /* aligned with people[], zero if unknown */
    PeoRadioSummary other[2];
} PeoRadioCase;
/* Rendered independently of the station/program caption. Only the worker
 * touches the subtitle file. An instrumental or a gap has no current line. */
typedef struct PeoRadioSong {
    uint32_t active, track, cue, position_ms, start_ms, end_ms;
    char title[192], artist[192], station[96];
    char previous[148], current[320], original[320], next[148];
} PeoRadioSong;
typedef struct PeoRadioFrame {
    uint32_t serial, size, preview, police_count, media_channel, channels;
    char title[192], media[2][320], police[4][256];
    PeoRadioIntel intel[4];
    uint32_t card_mode, language;
    PeoRadioSong song;
    uint32_t music_position; /* right, left, top, bottom */
    uint32_t radio_position; /* right, top, below the native dialogue band */
} PeoRadioFrame;

/* A vehicle tuning snapshot is distinct from verified audio stream IDs.
 * The worker resolves text keys and labels duration-only guesses. */
typedef struct PeoRadioTuning {
    uint32_t station, title, artist, position_ms, duration_ms;
} PeoRadioTuning;

#define PEO_RADIO_MAX_EVENTS 16U
typedef struct PeoRadioEvent {
    uint32_t channel, mode, stream_id, duration_ms, position_ms;
    int32_t stream_index;
} PeoRadioEvent;
typedef struct PeoRadioBatch {
    uint32_t seq, now_ms, paused, count, suspended;
    PeoRadioEvent events[PEO_RADIO_MAX_EVENTS];
    PeoRadioTuning tuning;
    /* Validated RAGE snapshot. A silent pass suppresses heuristic matches. */
    uint32_t native_audio, ambiguous_mask;
} PeoRadioBatch;
#ifdef __cplusplus
static_assert(sizeof(PeoRadioSettings) == 52 && sizeof(PeoRadioStatus) == 24,
              "Radio settings v3, status v1");
#else
_Static_assert(sizeof(PeoRadioSettings) == 52 && sizeof(PeoRadioStatus) == 24,
               "Radio settings v3, status v1");
#endif

static inline void peo_radio_defaults(PeoRadioSettings *s) {
    *s = (PeoRadioSettings){PEO_RADIO_MAGIC, PEO_RADIO_SETTINGS_VERSION, 0, 1, 1, 1,
                            0, 1, 5000, 0, PEO_CARD_DETAIL, PEO_MUSIC_RIGHT, PEO_SHOW_RIGHT};
}
static inline int peo_radio_valid(const PeoRadioSettings *s) {
    return s && s->magic == PEO_RADIO_MAGIC && s->version == PEO_RADIO_SETTINGS_VERSION &&
           s->card_mode <= PEO_CARD_OFF && s->music_position <= PEO_MUSIC_BOTTOM && s->radio_position <= PEO_SHOW_BOTTOM &&
           s->police <= 1 && s->radio <= 1 && s->music <= 1 && s->language <= 2 &&
           s->size <= 2 && s->hold_ms >= 1000 && s->hold_ms <= 15000 && !(s->hold_ms % 1000);
}
static inline int peo_radio_decode(PeoRadioSettings *s, unsigned bytes) {
    if (!s) return 0;
    if ((bytes == PEO_RADIO_V1_BYTES && s->version == 1) ||
        (bytes == PEO_RADIO_V2_BYTES && s->version == 2)) {
        if (s->version == 1) s->card_mode = PEO_CARD_DETAIL;
        s->version = PEO_RADIO_SETTINGS_VERSION;
        s->music_position = PEO_MUSIC_RIGHT;
        s->radio_position = PEO_SHOW_RIGHT;
    } else if (bytes != sizeof(*s)) return 0;
    return peo_radio_valid(s);
}
static inline int peo_radio_status_valid(const PeoRadioStatus *s) {
    return s && s->magic == PEO_RADIO_STATUS_MAGIC && s->version == PEO_RADIO_VERSION &&
           s->status <= PEO_RADIO_SLOW && s->channels <= 7;
}
