/* Host-only G6SB fixtures. No game data or playback needed. Optional argv[1]
 * checks a local raw database, without printing any text fields. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include "radio_db.h"

enum { KEYS = 96, TRACKS = KEYS + 7 * 16, CUES = TRACKS + 5 * 24,
       META = CUES + 5 * 20, STRINGS = META + 24, LEN = 9216 };
static unsigned char image[LEN];
static unsigned used;
static RadioDb db;
static RadioMatch m;
static char path[128];

static void put16(unsigned pos, unsigned x) {
    image[pos] = (unsigned char)x;
    image[pos + 1] = (unsigned char)(x >> 8);
}

static void put32(unsigned pos, uint32_t x) {
    put16(pos, x);
    put16(pos + 2, x >> 16);
}

static unsigned add(const char *s) {
    const unsigned start = used;
    size_t n = strlen(s) + 1;
    assert(STRINGS + used + n <= LEN);
    memcpy(image + STRINGS + used, s, n);
    used += (unsigned)n;
    return start;
}

static void wave(unsigned k, unsigned channel, int idx, unsigned id, unsigned dur, unsigned tr) {
    unsigned pos = KEYS + 16 * k;
    image[pos] = k ? 1 : 0;
    image[pos + 1] = (unsigned char)channel;
    put16(pos + 2, (unsigned)idx);
    put32(pos + 4, id);
    put32(pos + 8, dur);
    put32(pos + 12, tr);
}

static void track(unsigned tr, unsigned channel, unsigned first, unsigned count, unsigned dur) {
    unsigned pos = TRACKS + 24 * tr;
    image[pos] = (unsigned char)channel;
    image[pos + 1] = channel == 3 ? 16 : channel == 1 ? 4 : 2;
    put16(pos + 2, count);
    put32(pos + 4, first);
    put32(pos + 8, dur);
    put32(pos + 20, tr == 1 ? 0 : UINT32_MAX);
}

static void cue(unsigned n, unsigned a, unsigned b, unsigned role, const char *text) {
    unsigned pos = CUES + n * 20;
    put32(pos, a);
    put32(pos + 4, b);
    put32(pos + 8, add(text));
    put32(pos + 12, add("TEST-ZH"));
    put16(pos + 16, role);
}

static void checksum(void) {
    uint32_t x = UINT32_MAX;
    for (unsigned i = 96; i < LEN; ++i) {
        x ^= image[i];
        for (int b = 0; b < 8; ++b) x = (x >> 1) ^ ((x & 1) ? 0xedb88320u : 0);
    }
    put32(16, ~x);
}

static void fixture(void) {
    memset(image, 0, sizeof(image));
    used = 1;
    memcpy(image, "G6SB", 4);
    put16(4, 1);
    put16(6, 96);
    put32(8, 0x75);
    put32(12, LEN);
    put32(20, 0x01002001u);
    memcpy(image + 24, "PPSA38500", 9);
    put32(40, 7); put32(44, KEYS);
    put32(48, 5); put32(52, TRACKS);
    put32(56, 5); put32(60, CUES);
    put32(64, 1); put32(68, META);
    put32(72, STRINGS); put32(76, LEN - STRINGS); put32(80, LEN - STRINGS);
    put32(84, 4);
    wave(0, 2, 0, 11, 2000, 0);
    wave(1, 3, -1, 44, 1000, 1);
    wave(2, 3, -1, 44, 1002, 1);
    wave(3, 1, 2, 44, 1000, 2);
    wave(4, 3, -1, 55, 998, 1);
    wave(5, 3, -1, 55, 1002, 3);
    wave(6, 3, -1, 66, 1300, 4);
    track(0, 2, 0, 0, 2000);
    track(1, 3, 0, 1, 1000);
    track(2, 1, 1, 2, 1000);
    track(3, 3, 3, 1, 1002);
    track(4, 3, 4, 1, 1300);
    put32(TRACKS + 12, add("TEST-ITEM"));
    put32(TRACKS + 16, add("TEST-OWNER"));
    put32(TRACKS + 2 * 24 + 16, add("TEST-CHANNEL"));
    cue(0, 0, 1000, 6, "TEST-DESK");
    cue(1, 5, 100, 1, "TEST-A");
    cue(2, 130, 170, 0x401, "TEST-B");
    cue(3, 0, 1002, 7, "TEST-UNIT");
    cue(4, 0, 1300, 8, "TEST-AIR");
    put32(META, add("T-10"));
    put32(META + 4, add("UNIT"));
    put32(META + 8, add("CAR"));
    put32(META + 12, add("RED"));
    used = 8190 - STRINGS;
    put32(META + 16, add("ZONE-42"));
    image[META + 20] = 2;
    image[META + 21] = 4;
    checksum();
}

static int open_image(void) {
    radio_db_close(&db);
    FILE *fp = fopen(path, "wbx");
    assert(fp);
    assert(fwrite(image, 1, LEN, fp) == LEN);
    assert(fclose(fp) == 0);
    return radio_db_open(&db, path);
}

static void cleanup(void) {
    radio_db_close(&db);
    assert(remove(path) == 0);
}

static void reject(enum RadioDbError error) {
    if (error != RADIO_DB_CRC) checksum();
    assert(!open_image() && db.error == error && !db.file);
    cleanup();
    fixture();
}

static void test_channels(void) {
    fixture();
    assert(open_image());
    RadioQuery q = {2, 0, 11, 2015, 1000, 0};
    assert(radio_db_lookup(&db, &q, &m) == 1);
    assert(!strcmp(m.title, "TEST-ITEM") && !strcmp(m.artist, "TEST-OWNER"));
    assert(!m.zh[0] && m.cue == UINT32_MAX && m.track == 0 && !m.ambiguous);
    q.duration_ms++;
    assert(!radio_db_lookup(&db, &q, &m) && !m.title[0]);
    q.duration_ms = 0;
    assert(radio_db_lookup(&db, &q, &m) == -1 && db.error == RADIO_DB_QUERY);
    q = (RadioQuery){1, 1, 44, 999, 5, 2};
    assert(radio_db_lookup(&db, &q, &m) == 1 && !strcmp(m.original, "TEST-A"));
    assert(m.cue == 1 && m.start_ms == 5 && m.end_ms == 100 && m.role == 1);
    q.position_ms = 100;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == UINT32_MAX);
    assert(!m.original[0] && !strcmp(m.artist, "TEST-CHANNEL"));
    q.position_ms = 155;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == 2 && m.cue_flags == 0x400);
    q.stream_index = 3;
    assert(!radio_db_lookup(&db, &q, &m));
    q = (RadioQuery){3, 1, 44, 1006, 75, 2};
    assert(radio_db_lookup(&db, &q, &m) == 1 && !m.ambiguous && m.role == 6);
    assert(radio_db_single_role(&db, m.track) == 6);
    assert(!strcmp(m.location, "ZONE-42") && !strcmp(m.code, "T-10"));
    assert(!strcmp(m.unit, "UNIT") && !strcmp(m.color, "RED") && !strcmp(m.vehicle, "CAR"));
    assert(!strcmp(m.zh, "TEST-ZH") && m.priority == 2 && m.category == 4);
    q.duration_ms++;
    assert(!radio_db_lookup(&db, &q, &m));
    q.duration_ms = 0;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.candidate && !m.ambiguous);
    q.stream_id = 55;
    assert(radio_db_lookup(&db, &q, &m) == 0 && !m.candidate && !m.original[0]);
    q.duration_ms = 1000;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.ambiguous && m.track == 1);
    RadioKeyMatch key;
    assert(radio_db_identify(&db, &q, &key)==1 && key.ambiguous && key.tied && !key.exact);
    q.duration_ms = 1001;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.ambiguous && m.role == 7);
    assert(radio_db_single_role(&db, m.track) == 7);
    assert(radio_db_identify(&db,&q,&key)==1 && key.ambiguous && !key.tied && !key.exact);
    q.duration_ms = 1002;
    assert(radio_db_identify(&db,&q,&key)==1 && key.ambiguous && !key.tied && key.exact);
    assert(key.track==3);
    q.stream_id = 44;
    assert(radio_db_identify(&db,&q,&key)==1 && !key.ambiguous && !key.tied && key.exact);
    q.duration_ms = 1300;
    q.stream_id = 66;
    assert(radio_db_lookup(&db, &q, &m) == 1 && !m.ambiguous && m.role == 8);
    assert(radio_db_single_role(&db, m.track) == 8);
    q.stream_id = UINT32_MAX;
    assert(radio_db_lookup(&db, &q, &m) == -1);
    cleanup();
    assert(radio_db_lookup(&db, &q, &m) == -1);
}

static void test_song_window(void) {
    fixture();
    /* Reuse the first three synthetic records as a single vocal track. */
    track(0, 2, 0, 3, 2000);
    image[TRACKS + 1] = 1;
    track(1, 3, 3, 0, 1000);
    track(2, 1, 3, 0, 1000);
    put32(CUES, 2);
    put32(CUES + 4, 20);  /* overlaps the second line */
    for (unsigned i=0;i<3;++i) image[CUES + 20*i + 16] = 3;
    checksum();
    assert(open_image());
    RadioQuery q = {2, 0, 11, 2000, 0, 0};
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == UINT32_MAX);
    assert(!m.start_ms && m.end_ms == 2 && !m.lyrics.prev_zh[0]);
    assert(!strcmp(m.lyrics.next_original, "TEST-DESK"));
    q.position_ms = 4;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == 0 && m.end_ms == 5);
    assert(!m.lyrics.prev_original[0] && !strcmp(m.lyrics.next_original, "TEST-A"));
    q.position_ms = 5;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == 1);
    assert(!strcmp(m.lyrics.prev_original, "TEST-DESK") && !strcmp(m.original, "TEST-A"));
    assert(!strcmp(m.lyrics.next_original, "TEST-B") && !strcmp(m.lyrics.next_zh, "TEST-ZH"));
    q.position_ms = 115;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == UINT32_MAX);
    assert(m.start_ms == 100 && m.end_ms == 130 && !m.zh[0]);
    assert(!strcmp(m.lyrics.prev_original, "TEST-A") && !strcmp(m.lyrics.next_original, "TEST-B"));
    q.position_ms = 130;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == 2);
    assert(!strcmp(m.lyrics.prev_original, "TEST-A") && !m.lyrics.next_original[0]);
    q.position_ms = 170;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == UINT32_MAX);
    assert(m.start_ms == 170 && m.end_ms == 2000 && !m.lyrics.next_zh[0]);
    cleanup();
}

static void test_police_gaps(void) {
    fixture();
    /* One dispatch fragment whose text begins late and ends early. */
    put32(CUES, 125);
    put32(CUES + 4, 185);
    /* Join the last two police cues into one track and leave one empty. */
    track(3, 3, 3, 2, 1002);
    track(4, 3, 5, 0, 1300);
    put32(CUES + 3 * 20, 80);
    put32(CUES + 3 * 20 + 4, 200);
    put32(CUES + 4 * 20, 610);
    put32(CUES + 4 * 20 + 4, 770);
    checksum();
    assert(open_image());
    RadioQuery q = {3, 1, 44, 1000, 0, -1};
    const unsigned sample[] = {0, 124, 125, 184, 185, 999};
    for (unsigned i = 0; i < sizeof(sample) / sizeof(sample[0]); ++i) {
        q.position_ms = sample[i];
        assert(radio_db_lookup(&db, &q, &m) == 1);
        assert(m.cue == 0 && m.role == 6 && !strcmp(m.original, "TEST-DESK"));
        assert(m.start_ms == 0 && m.end_ms == 1000 && !m.candidate && !m.ambiguous);
    }
    q.duration_ms = 0;
    q.position_ms = 0;
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.candidate && m.cue == 0);
    q = (RadioQuery){3, 1, 55, 1003, 0, -1};
    const unsigned changes[] = {0, 80, 200, 609, 610, 770, 1002, 609};
    for (unsigned i = 0; i < sizeof(changes) / sizeof(changes[0]); ++i) {
        q.position_ms = changes[i];
        int second = q.position_ms >= 610;
        assert(radio_db_lookup(&db, &q, &m) == 1 && m.track == 3 && !m.ambiguous);
        assert(m.cue == (second ? 4u : 3u) && m.role == (second ? 8u : 7u));
        assert(m.start_ms == (second ? 610u : 0u) && m.end_ms == (second ? 1003u : 610u));
    }
    q = (RadioQuery){3, 1, 66, 1300, 100, -1};
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.cue == UINT32_MAX && !*m.original);
    cleanup();
}

static void test_invalid(void) {
    fixture();
    put32(20, 1);                      reject(RADIO_DB_TARGET);
    put32(8, 0x7d);                    reject(RADIO_DB_FORMAT);
    put32(40, UINT32_MAX);             reject(RADIO_DB_FORMAT);
    put32(52, KEYS);                   reject(RADIO_DB_FORMAT);
    put32(72, STRINGS + 4);            reject(RADIO_DB_FORMAT);
    image[STRINGS + 3] ^= 1;           reject(RADIO_DB_CRC);
    image[LEN - 1] = 1;                reject(RADIO_DB_STRING);
    put32(KEYS + 12, 5);               reject(RADIO_DB_INDEX);
    put32(KEYS + 6 * 16 + 4, 20);      reject(RADIO_DB_INDEX);
    put32(TRACKS + 24 + 4, 5);         reject(RADIO_DB_INDEX);
    put32(TRACKS + 24 + 20, 1);        reject(RADIO_DB_INDEX);
    put32(CUES + 40, 4);               reject(RADIO_DB_INDEX);
    put32(CUES + 4, 0);                reject(RADIO_DB_INDEX);
    put32(META, LEN - STRINGS);        reject(RADIO_DB_INDEX);
    image[META + 21] = 6;              reject(RADIO_DB_INDEX);
    RadioQuery q = {2, 0, 11, 2000, 0, 0};
    put32(TRACKS + 12, 2); /* mid-string */
    checksum();
    assert(open_image());
    assert(radio_db_lookup(&db, &q, &m) == -1 && db.error == RADIO_DB_STRING);
    assert(!m.title[0]);
    cleanup();
    fixture();
    image[STRINGS + 1] = 0x80;
    checksum();
    assert(open_image());
    assert(radio_db_lookup(&db, &q, &m) == -1 && db.error == RADIO_DB_STRING);
    cleanup();
    fixture();
    put32(TRACKS + 12, 1000);
    memset(image + STRINGS + 1000, 'a', 190);
    memcpy(image + STRINGS + 1190, "\xe4\xb8\xad", 4);
    checksum();
    assert(open_image());
    assert(radio_db_lookup(&db, &q, &m) == 1 && m.truncated && strlen(m.title) == 190);
    cleanup();
}

int main(int argc, char **argv) {
    snprintf(path, sizeof(path), "peo-radio-%lu-%lu.tmp",
             (unsigned long)time(NULL), (unsigned long)clock());
    test_channels();
    test_song_window();
    test_police_gaps();
    test_invalid();
    if (argc > 1) {
        if (!radio_db_open(&db, argv[1])) {
            fprintf(stderr, "Metadata validation failed with error %d\n", (int)db.error);
            return 1;
        }
        printf("Validated metadata: %u keys, %u tracks, %u cues, %u police records\n",
               db.nkeys, db.ntracks, db.ncues, db.npolice);
        radio_db_close(&db);
    }
    printf("Radio database tests passed, %zu bytes of reader state\n", sizeof(db));
    return 0;
}
