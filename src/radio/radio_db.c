/* SPDX-License-Identifier: GPL-3.0-or-later
 * C11 reader for the G6SB v1 little-endian record format.
 * Police cue fallback adapted from RageTracker::police_line in
 * bemfavivaEC807E52/gtavi-ps5-native-subs v1.0.3, src/ps5/rage_tracker.cpp.
 * No serialized object is cast to a C struct. Offsets are validated before
 * arithmetic and all text returned to the caller owns its storage. */
#include "radio_db.h"
#include <limits.h>
#include <string.h>

enum {
    HEADER = 96, KEY = 16, TRACK = 24, CUE = 20, META = 24,
    RADIO = 1, MUSIC = 2, POLICE = 3, SPEECH = 1,
    PAGE = sizeof(((RadioDb *)0)->pages[0]),
    SLOTS = sizeof(((RadioDb *)0)->pages) / PAGE
};

typedef struct Key {
    uint32_t mode, id, duration, track, channel;
    int32_t index;
} Key;

static uint32_t u16(const unsigned char *p) {
    return p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t u32(const unsigned char *p) {
    return u16(p) | (u16(p + 2) << 16);
}

static int fail(RadioDb *db, enum RadioDbError error) {
    db->error = error;
    return 0;
}

/* A short read, including a truncation after open, is an error. */
static int bytes(RadioDb *db, uint32_t at, void *out, uint32_t n) {
    unsigned char *dst = out;
    if (at > db->length || n > db->length - at) return fail(db, RADIO_DB_INDEX);
    while (n) {
        const uint32_t base = at - at % PAGE;
        unsigned k = 0;
        while (k < SLOTS && (!db->page_length[k] || db->page_base[k] != base)) ++k;
        if (k == SLOTS) {
            k = db->replace++ % SLOTS;
            uint32_t len = db->length - base;
            if (len > PAGE) len = PAGE;
            db->page_length[k] = 0;
            if (fseek(db->file, (long)base, SEEK_SET) ||
                fread(db->pages[k], 1, len, db->file) != len) return fail(db, RADIO_DB_IO);
            db->page_base[k] = base;
            db->page_length[k] = len;
        }
        uint32_t take = db->page_length[k] - (at - base);
        if (take > n) take = n;
        memcpy(dst, db->pages[k] + (at - base), take);
        dst += take;
        at += take;
        n -= take;
    }
    return 1;
}

/* CRC-32/ISO-HDLC over the payload only, immediately after reading its header. */
static int validate_crc(RadioDb *db) {
    uint32_t table[256], crc = UINT32_MAX;
    for (unsigned i = 0; i < 256; ++i) {
        uint32_t v = i;
        for (unsigned j = 0; j < 8; ++j)
            v = (v >> 1) ^ ((v & 1u) ? 0xedb88320u : 0);
        table[i] = v;
    }
    uint32_t left = db->length - HEADER;
    while (left) {
        uint32_t n = left < PAGE ? left : PAGE;
        if (fread(db->pages[0], 1, n, db->file) != n) return fail(db, RADIO_DB_IO);
        for (uint32_t i = 0; i < n; ++i)
            crc = (crc >> 8) ^ table[(crc ^ db->pages[0][i]) & 255u];
        left -= n;
    }
    return (~crc == db->content_crc) || fail(db, RADIO_DB_CRC);
}

static int section(uint32_t *end, uint32_t limit, uint32_t at, uint32_t count, uint32_t width) {
    if (at % 4 || at < *end || at > limit || count > (limit - at) / width) return 0;
    *end = at + count * width;
    return 1;
}

static int header(RadioDb *db) {
    unsigned char h[HEADER];
    if (fseek(db->file, 0, SEEK_END)) return fail(db, RADIO_DB_IO);
    long size = ftell(db->file);
    if (size < 0 || fseek(db->file, 0, SEEK_SET)) return fail(db, RADIO_DB_IO);
    if (size < HEADER || (uint64_t)size > UINT32_MAX) return fail(db, RADIO_DB_FORMAT);
    if (fread(h, 1, HEADER, db->file) != HEADER) return fail(db, RADIO_DB_IO);
    db->length = (uint32_t)size;
    db->flags = u32(h + 8);
    db->content_crc = u32(h + 16);
    db->tolerance_ms = u32(h + 84);
    if (memcmp(h, "G6SB", 4) || u16(h + 4) != 1 || u16(h + 6) != HEADER ||
        (db->flags & ~0x77u) || (db->flags & 3u) == 3u || u32(h + 12) != db->length ||
        db->tolerance_ms > 1000 || u32(h + 88) || u32(h + 92)) return fail(db, RADIO_DB_FORMAT);
    if (u32(h + 20) != 0x01002001u || memcmp(h + 24, "PPSA38500\0\0", 12))
        return fail(db, RADIO_DB_TARGET);
    db->nkeys = u32(h + 40);   db->keys = u32(h + 44);
    db->ntracks = u32(h + 48); db->tracks = u32(h + 52);
    db->ncues = u32(h + 56);   db->cues = u32(h + 60);
    db->npolice = u32(h + 64); db->police = u32(h + 68);
    db->strings = u32(h + 72); db->string_size = u32(h + 76);
    uint32_t end = HEADER;
    if (!db->string_size || db->string_size > 64u * 1024u * 1024u ||
        db->string_size != u32(h + 80) ||
        !section(&end, db->length, db->keys, db->nkeys, KEY) ||
        !section(&end, db->length, db->tracks, db->ntracks, TRACK) ||
        !section(&end, db->length, db->cues, db->ncues, CUE) ||
        !section(&end, db->length, db->police, db->npolice, META) ||
        !section(&end, db->length, db->strings, db->string_size, 1))
        return fail(db, RADIO_DB_FORMAT);
    return 1;
}

static int valid_channel(uint32_t ch) {
    return ch >= RADIO && ch <= POLICE;
}

static int read_key(RadioDb *db, uint32_t i, Key *k) {
    unsigned char r[KEY];
    if (!bytes(db, db->keys + i * KEY, r, KEY)) return 0;
    k->mode = r[0];
    k->channel = r[1];
    k->index = (int32_t)u16(r + 2);
    if (k->index > INT16_MAX) k->index -= 65536;
    k->id = u32(r + 4);
    k->duration = u32(r + 8);
    k->track = u32(r + 12);
    if (k->mode > SPEECH || !valid_channel(k->channel) || k->index < -1 ||
        (!k->mode && k->index) || k->id > 0x1fffffffu || !k->duration ||
        k->track >= db->ntracks) return fail(db, RADIO_DB_INDEX);
    return 1;
}

static int before(const Key *a, const Key *b) {
    if (a->mode != b->mode) return a->mode < b->mode;
    if (a->id != b->id) return a->id < b->id;
    if (a->index != b->index) return a->index < b->index;
    if (a->duration != b->duration) return a->duration < b->duration;
    return a->track < b->track;
}

static int read_track(RadioDb *db, uint32_t i, unsigned char *r) {
    if (i >= db->ntracks) return fail(db, RADIO_DB_INDEX);
    if (!bytes(db, db->tracks + i * TRACK, r, TRACK)) return 0;
    uint32_t start = u32(r + 4), police = u32(r + 20);
    if (!valid_channel(r[0]) || start > db->ncues || u16(r + 2) > db->ncues - start ||
        !u32(r + 8) || u32(r + 12) >= db->string_size || u32(r + 16) >= db->string_size ||
        (police != UINT32_MAX && (police >= db->npolice || r[0] != POLICE)))
        return fail(db, RADIO_DB_INDEX);
    return 1;
}

static int read_cue(RadioDb *db, uint32_t i, unsigned char *r) {
    if (i >= db->ncues) return fail(db, RADIO_DB_INDEX);
    if (!bytes(db, db->cues + i * CUE, r, CUE)) return 0;
    if (u32(r) >= u32(r + 4) || u32(r + 8) >= db->string_size ||
        u32(r + 12) >= db->string_size || r[16] > 8 || u16(r + 18))
        return fail(db, RADIO_DB_INDEX);
    return 1;
}

static int read_meta(RadioDb *db, uint32_t i, unsigned char *r) {
    if (i >= db->npolice) return fail(db, RADIO_DB_INDEX);
    if (!bytes(db, db->police + i * META, r, META)) return 0;
    for (unsigned j = 0; j < 20; j += 4)
        if (u32(r + j) >= db->string_size) return fail(db, RADIO_DB_INDEX);
    if (r[20] > 3 || r[21] > 5 || u16(r + 22)) return fail(db, RADIO_DB_INDEX);
    return 1;
}

/* Validate table structure sequentially without allocating an index per row.
 * Cross-table channel equality and UTF-8 boundaries are checked on use. */
static int validate_tables(RadioDb *db) {
    unsigned char t[TRACK], c[CUE], p[META], first, last;
    if (!bytes(db, db->strings, &first, 1) ||
        !bytes(db, db->strings + db->string_size - 1, &last, 1)) return 0;
    if (first || last) return fail(db, RADIO_DB_STRING);
    Key prev = {0}, key;
    for (uint32_t i = 0; i < db->nkeys; ++i) {
        if (!read_key(db, i, &key)) return 0;
        if (i && before(&key, &prev)) return fail(db, RADIO_DB_INDEX);
        ++db->prefix[key.mode][1 + (key.id >> 17)];
        prev = key;
    }
    for (unsigned mode = 0; mode < 2; ++mode) {
        if (mode) db->prefix[mode][0] = db->prefix[mode-1][4096];
        for (unsigned j = 1; j <= 4096; ++j)
            db->prefix[mode][j] += db->prefix[mode][j-1];
    }
    uint32_t next = 0;
    for (uint32_t i = 0; i < db->ntracks; ++i) {
        if (!read_track(db, i, t)) return 0;
        if (!u16(t + 2)) continue;
        if (u32(t + 4) != next) return fail(db, RADIO_DB_INDEX);
        uint32_t prior = 0;
        for (uint32_t j = 0; j < u16(t + 2); ++j) {
            if (!read_cue(db, next++, c)) return 0;
            if (u32(c) < prior) return fail(db, RADIO_DB_INDEX);
            prior = u32(c);
        }
    }
    if (next != db->ncues) return fail(db, RADIO_DB_INDEX);
    for (uint32_t i = 0; i < db->npolice; ++i)
        if (!read_meta(db, i, p)) return 0;
    return 1;
}

void radio_db_close(RadioDb *db) {
    if (!db) return;
    if (db->file) fclose(db->file);
    memset(db, 0, sizeof(*db));
}

int radio_db_open(RadioDb *db, const char *path) {
    if (!db) return 0;
    radio_db_close(db);
    if (!path || !(db->file = fopen(path, "rb"))) return fail(db, RADIO_DB_IO);
    if (header(db) && validate_crc(db) && validate_tables(db)) return 1;
    fclose(db->file);
    db->file = NULL;
    return 0;
}

/* Offsets must start immediately after a NUL. Check each UTF-8 scalar,
 * including any suffix omitted from a fixed-size display field. */
static int text_field(RadioDb *db, uint32_t off, char *dst, size_t cap, RadioMatch *m) {
    if (!off) return 1;
    if (off >= db->string_size) return fail(db, RADIO_DB_STRING);
    unsigned char prev;
    if (!bytes(db, db->strings + off - 1, &prev, 1)) return 0;
    if (prev) return fail(db, RADIO_DB_STRING);
    size_t used = 0;
    unsigned left = 0, low = 128, high = 191;
    int fits = 1;
    unsigned char block[128];
    while (off < db->string_size) {
        uint32_t n = db->string_size - off;
        if (n > sizeof(block)) n = sizeof(block);
        if (!bytes(db, db->strings + off, block, n)) return 0;
        for (uint32_t i = 0; i < n; ++i) {
            unsigned ch = block[i];
            if (left) {
                if (ch < low || ch > high) return fail(db, RADIO_DB_STRING);
                --left;
                low = 128;
                high = 191;
            } else {
                if (!ch) { dst[used] = 0; return 1; }
                if (ch >= 128 && (ch < 194 || ch > 244)) return fail(db, RADIO_DB_STRING);
                left = ch < 128 ? 0 : ch < 224 ? 1 : ch < 240 ? 2 : 3;
                if (ch == 224) low = 160;
                if (ch == 237) high = 159;
                if (ch == 240) low = 144;
                if (ch == 244) high = 143;
                if (used + left + 1 >= cap) { fits = 0; m->truncated = 1; }
            }
            if (fits) dst[used++] = (char)ch;
        }
        off += n;
    }
    return fail(db, RADIO_DB_STRING);
}

static int match_track(RadioDb *db, const RadioQuery *q, RadioMatch *m) {
    unsigned char t[TRACK], p[META], c[CUE];
    if (!read_track(db, m->track, t)) return 0;
    if (t[0] != q->channel) return fail(db, RADIO_DB_INDEX);
    m->channel = t[0];
    m->track_flags = t[1];
    m->duration_ms = u32(t + 8);
    m->cue = UINT32_MAX;
#define FIELD(pos, name) text_field(db, u32(pos), m->name, sizeof(m->name), m)
    if (!FIELD(t + 12, title) || !FIELD(t + 16, artist)) return 0;
    if (u32(t + 20) != UINT32_MAX) {
        if (!read_meta(db, u32(t + 20), p) || !FIELD(p, code) || !FIELD(p + 4, unit) ||
            !FIELD(p + 8, vehicle) || !FIELD(p + 12, color) || !FIELD(p + 16, location))
            return 0;
        m->priority = p[20];
        m->category = p[21];
    }
    const uint32_t first = u32(t + 4), limit = first + u16(t + 2);
    uint32_t lo = first, hi = limit;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2;
        if (!read_cue(db, mid, c)) return 0;
        if (u32(c) > q->position_ms) hi = mid;
        else lo = mid + 1;
    }
    if (lo > first || (m->channel == POLICE && first < limit)) {
        /* A short radio call can be sampled entirely in its lead-in or
         * trailing silence. Hold the first line until another starts, then
         * keep the last started line through gaps. Media retains true gaps. */
        const uint32_t index = lo > first ? lo - 1 : first;
        if (!read_cue(db, index, c)) return 0;
        if (m->channel == POLICE || q->position_ms < u32(c + 4)) {
            m->cue = index;
            m->start_ms = u32(c);
            m->end_ms = u32(c + 4);
            m->role = c[16];
            m->cue_flags = (uint32_t)c[17] << 8;
            if (!FIELD(c + 8, original) || !FIELD(c + 12, zh)) return 0;
            if (m->channel == MUSIC) {
                /* Never cross a track boundary, including when seeking into
                 * the middle of a track. Cache these strings with this cue. */
                if (index > first && (!read_cue(db, index - 1, c) ||
                    !FIELD(c + 8, lyrics.prev_original) || !FIELD(c + 12, lyrics.prev_zh))) return 0;
                if (index + 1 < limit) {
                    if (!read_cue(db, index + 1, c) || !FIELD(c + 8, lyrics.next_original) ||
                        !FIELD(c + 12, lyrics.next_zh)) return 0;
                    if (u32(c) < m->end_ms) m->end_ms = u32(c);
                }
            } else if (m->channel == POLICE) {
                /* Cache only the interval where this line wins, including
                 * gaps and excluding the next line even if cues overlap. */
                if (index == first) m->start_ms = 0;
                if (index + 1 < limit) {
                    if (!read_cue(db, index + 1, c)) return 0;
                    m->end_ms = u32(c);
                } else {
                    m->end_ms = q->duration_ms ? q->duration_ms : m->duration_ms;
                }
            }
        }
    }
    if (m->channel == MUSIC && m->cue == UINT32_MAX) {
        /* Cache silence only until the next cue, not across a backwards seek. */
        if (lo > first) {
            m->start_ms = u32(c + 4);
            if (!FIELD(c + 8, lyrics.prev_original) || !FIELD(c + 12, lyrics.prev_zh)) return 0;
        }
        if (lo < limit) {
            if (!read_cue(db, lo, c) || !FIELD(c + 8, lyrics.next_original) ||
                !FIELD(c + 12, lyrics.next_zh)) return 0;
            m->end_ms = u32(c);
        } else m->end_ms = m->duration_ms;
    }
#undef FIELD
    return 1;
}

/* Different recordings can carry exactly the same subtitle. No string
 * allocation: require matching single-speaker cues, both text offsets and
 * the same metadata. A tie between such takes is still provisional. */
static int same_police_line(RadioDb *db, uint32_t a, uint32_t b) {
    unsigned char x[TRACK], y[TRACK], first[CUE], second[CUE];
    if (!read_track(db,a,x) || !read_track(db,b,y)) return -1;
    if (x[0]!=POLICE || y[0]!=POLICE || u16(x+2)!=1 || u16(y+2)!=1 ||
        u32(x+20)!=u32(y+20)) return 0;
    if (!read_cue(db,u32(x+4),first) || !read_cue(db,u32(y+4),second)) return -1;
    return first[16]==second[16] && u32(first+8)==u32(second+8) && u32(first+12)==u32(second+12);
}

/* Search the wildcard and exact index ranges separately. Distinct keys
 * referring to the same canonical track do not introduce ambiguity. */
static int find_key(RadioDb *db, const RadioQuery *q, RadioKeyMatch *m) {
    uint32_t tol = db->tolerance_ms;
    if (q->channel != POLICE && tol < 15) tol = 15;
    uint32_t best = UINT32_MAX;
    int32_t from = q->mode == SPEECH ? -1 : q->stream_index;
    for (;;) {
        Key needle = { .mode = q->mode, .id = q->stream_id, .index = from,
            .duration = q->duration_ms > tol ? q->duration_ms - tol : 0 };
        uint32_t bucket = q->stream_id >> 17;
        uint32_t lo = db->prefix[q->mode][bucket], hi = db->prefix[q->mode][bucket+1];
        const uint32_t limit = hi;
        Key k;
        while (lo < hi) {
            uint32_t mid = lo + (hi - lo) / 2;
            if (!read_key(db, mid, &k)) return -1;
            if (before(&k, &needle)) lo = mid + 1;
            else hi = mid;
        }
        for (; lo < limit; ++lo) {
            if (!read_key(db, lo, &k)) return -1;
            if (k.mode != q->mode || k.id != q->stream_id || k.index != from) break;
            const uint32_t diff = k.duration > q->duration_ms ?
                k.duration - q->duration_ms : q->duration_ms - k.duration;
            if (q->duration_ms && diff > tol) break;
            if (k.channel != q->channel) continue;
            if (m->track != UINT32_MAX && k.track != m->track) {
                if (!q->duration_ms) return 0;
                m->ambiguous = 1;
            }
            if (diff < best) {
                best = diff;
                m->track = k.track;
                m->tied = 0;
            } else if (diff == best && k.track != m->track) {
                if (!m->tied) {
                    int same = q->channel==POLICE ? same_police_line(db,k.track,m->track) : 0;
                    if (same<0) return -1;
                    m->tied = !same;
                }
                if (k.track < m->track) m->track = k.track;
            }
        }
        if (from == q->stream_index) break;
        from = q->stream_index;
    }
    m->exact = best == 0 && !m->tied;
    return m->track != UINT32_MAX;
}

int radio_db_identify(RadioDb *db, const RadioQuery *q, RadioKeyMatch *out) {
    if (out) memset(out, 0, sizeof(*out));
    if (!db) return -1;
    db->error = RADIO_DB_OK;
    if (!db->file || !q || !out || !valid_channel(q->channel) || q->mode > SPEECH ||
        q->stream_id > 0x1fffffffu || q->stream_index < -1 || q->stream_index > INT16_MAX ||
        (!q->mode && q->stream_index) ||
        (!q->duration_ms && (q->channel != POLICE || q->mode != SPEECH))) {
        db->error = RADIO_DB_QUERY;
        return -1;
    }
    out->track = UINT32_MAX;
    int result = find_key(db, q, out);
    if (result <= 0) *out = (RadioKeyMatch){.track=UINT32_MAX};
    return result;
}

int radio_db_single_role(RadioDb *db, uint32_t track) {
    unsigned char t[TRACK], c[CUE];
    if (!db || !db->file || !read_track(db, track, t)) return -1;
    if (t[0] != POLICE || u16(t + 2) != 1) return 0;
    if (!read_cue(db, u32(t + 4), c)) return -1;
    return c[16];
}

int radio_db_lookup(RadioDb *db, const RadioQuery *q, RadioMatch *out) {
    RadioKeyMatch key;
    if (out) memset(out, 0, sizeof(*out));
    int result = radio_db_identify(db, q, out ? &key : NULL);
    if (result < 0) return -1;
    if (result > 0) {
        out->track = key.track;
        out->ambiguous = key.ambiguous;
        out->candidate = !q->duration_ms;
        if (match_track(db, q, out)) return 1;
        result = -1;
    }
    memset(out, 0, sizeof(*out));
    return result;
}
