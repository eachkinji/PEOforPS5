#ifndef PEO_RADIO_DB_H
#define PEO_RADIO_DB_H

#include <stdint.h>
#include <stdio.h>

/* G6SB v1 raw subtitle database. No playback detection is performed here.
 * Use one zero-initialized database per reader, on a worker thread. Opening
 * checks the CRC and record tables. A database is not shared across threads. */
enum RadioDbError {
    RADIO_DB_OK, RADIO_DB_IO, RADIO_DB_FORMAT, RADIO_DB_TARGET, RADIO_DB_CRC,
    RADIO_DB_INDEX, RADIO_DB_STRING, RADIO_DB_QUERY
};

typedef struct RadioQuery {
    uint32_t channel;       /* 1: radio, 2: music, 3: police */
    uint32_t mode;          /* 0: stem, 1: speech */
    uint32_t stream_id;     /* 29-bit database key */
    uint32_t duration_ms;   /* 0: police speech candidate only */
    uint32_t position_ms;
    int32_t stream_index;   /* -1: only match wildcard keys */
} RadioQuery;

typedef struct RadioMatch {
    uint32_t channel, track, cue; /* zero-based, cue == UINT32_MAX in a gap */
    uint32_t role, ambiguous, start_ms, end_ms;
    uint32_t candidate;      /* inferred key only, never evidence of playback */
    uint32_t duration_ms, track_flags, cue_flags, truncated;
    char zh[512], original[512], title[192], artist[192]; /* artist or station */
    /* The G6SB format forbids police metadata on music. Reuse this space
     * for adjacent cues without growing every entry in the playback cache. */
    union {
        struct { char code[48], unit[128], vehicle[128], color[96], location[192]; };
        struct { char prev_zh[148], prev_original[148], next_zh[148], next_original[148]; } lyrics;
    };
    uint32_t priority, category;
} RadioMatch;

/* Public storage for static allocation. Only error is needed by callers. */
typedef struct RadioDb {
    FILE *file;
    enum RadioDbError error;
    uint32_t length, flags, tolerance_ms, content_crc;
    uint32_t nkeys, keys, ntracks, tracks, ncues, cues, npolice, police;
    uint32_t strings, string_size;
    /* Top 12 bits of the ADAT key. Built during index validation. */
    uint32_t prefix[2][4097];
    uint32_t page_length[8], page_base[8], replace;
    unsigned char pages[8][8192];
} RadioDb;

#ifdef __cplusplus
extern "C" {
#endif
int radio_db_open(RadioDb *db, const char *path);  /* 1 on success, 0 on error */
void radio_db_close(RadioDb *db);
/* 1: match, 0: miss, -1: error. Timed ties are marked ambiguous. Unknown
 * duration requires a unique police track and always sets candidate. */
int radio_db_lookup(RadioDb *db, const RadioQuery *q, RadioMatch *out);
/* Ambiguous means several tracks in tolerance. Tied means the nearest
 * takes disagree, exact means a zero-error result with one subtitle.
 * Matching aliases remain ambiguous and cannot feed police intel. */
typedef struct RadioKeyMatch {
    uint32_t track, ambiguous, exact, tied;
} RadioKeyMatch;
int radio_db_identify(RadioDb *db, const RadioQuery *q, RadioKeyMatch *key);
/* Fast role classification only for a single, unambiguous speaker cue.
 * Returns 0 for unknown/multi-cue tracks, -1 on an invalid database. */
int radio_db_single_role(RadioDb *db, uint32_t track);
#ifdef __cplusplus
}
#endif

#endif
