/* In-memory gallery fixture. No game code or live texture addresses. */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "game_api.h"
#include "ps5_offsets.h"

static uintptr_t mapped(uint32_t rva);
#undef PS5_VA
#define PS5_VA(rva) mapped(rva)
#include "mod_hud_gfx.c"

static _Alignas(8) uint8_t manager[0x8000], entry[PEO_HUD_GALLERY_STRIDE];
static void *mgr = manager, *companion = entry;
static uint32_t txd_buckets = 4, txd_capacity = 4;
static int32_t txd_heads[4] = { -1, 0, -1, -1 }; /* 17 % 4 == 1 */
static uint8_t txd_nodes[4 * 16];
static int32_t txd_heads_arr_ready = 0;
static int32_t *txd_heads_ptr = txd_heads;
static uint8_t *txd_nodes_ptr = txd_nodes;
static int32_t sprite_write_idx = 0;
static uint8_t sprite_queue[2 * 0x7D08];
static int32_t gfx_rt = 0;
static uint8_t gfx_align[2] = { 0x4C, 0x54 };
static uint32_t gfx_draw_order = 0x04U;
static int last_draw_order = -1;
static int max_draw_order = -1;
static unsigned polls, locks, draws;
typedef struct ScreenRect { float x, y, w, h; } ScreenRect;
static ScreenRect quads[400];
typedef struct Sprite { int r,g,b,a; float u,v,u2,v2; } Sprite;
static Sprite sprites[400];
static uint64_t sheets[400];
static void take(void *lock) { (void)lock; ++locks; ++polls; }
static void drop(void *lock) { (void)lock; assert(locks); --locks; }

static void init_txd_hit(uint64_t dict_key) {
    if (!txd_heads_arr_ready) {
        memset(txd_nodes, 0, sizeof(txd_nodes));
        txd_heads_arr_ready = 1;
    }
    for (int i = 0; i < 4; ++i) txd_heads[i] = -1;
    txd_heads[dict_key % txd_buckets] = 0;
    *(uint64_t *)(txd_nodes + 0) = dict_key;
    *(int32_t *)(txd_nodes + 12) = -1;
}

static uintptr_t mapped(uint32_t rva) {
    switch (rva) {
        case PS5_RVA_GALLERY_MGR: return (uintptr_t)&mgr;
        case PS5_RVA_GALLERY_COMPANION: return (uintptr_t)&companion;
        case PS5_RVA_NATIVE_LOCK: return (uintptr_t)manager;
        case PS5_RVA_NATIVE_LOCK_FN: return (uintptr_t)take;
        case PS5_RVA_NATIVE_UNLOCK_FN: return (uintptr_t)drop;
        case PS5_RVA_TXD_BUCKETS: return (uintptr_t)&txd_buckets;
        case PS5_RVA_TXD_HEADS: return (uintptr_t)&txd_heads_ptr;
        case PS5_RVA_TXD_NODES: return (uintptr_t)&txd_nodes_ptr;
        case PS5_RVA_TXD_CAPACITY: return (uintptr_t)&txd_capacity;
        case PS5_RVA_SPRITE_WRITE_IDX: return (uintptr_t)&sprite_write_idx;
        case PS5_RVA_SPRITE_QUEUE: return (uintptr_t)sprite_queue;
        case PS5_RVA_GFX_RENDER_TARGET: return (uintptr_t)&gfx_rt;
        case PS5_RVA_GFX_ALIGN_XY: return (uintptr_t)gfx_align;
        case PS5_RVA_GFX_DRAW_ORDER: return (uintptr_t)&gfx_draw_order;
        default: assert(0); return 0;
    }
}
void *peo_memset(void *p, int v, size_t n) { return memset(p, v, n); }
uint32_t peo_joaat(const char *s) { (void)s; return 1; }
void peo_logf(const char *fmt, ...) { (void)fmt; }
int peo_snprintf(char *buf, size_t size, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int n = vsnprintf(buf, size, fmt, args);
    va_end(args);
    return n;
}
float peo_fabsf(float x) { return x < 0 ? -x : x; }
void peo_gfx_set_draw_order(int order) {
    last_draw_order = order;
    if (order > max_draw_order) max_draw_order = order;
    gfx_draw_order = (uint32_t)order;
}
void peo_gfx_draw_sprite_uv(uint64_t dict, uint32_t hash, float x, float y, float w, float h,
                            float rot, int r, int g, int b, int a, float u, float v, float u2, float v2) {
    assert(!locks && ((dict == 17 && hash == 23) || (dict == 18 && hash == 24) || (dict >= 19 && dict <= 22 && hash == dict+6)));
    assert(draws < 400);
    sheets[draws] = dict;
    assert(rot == 0.f && x > 0.f && x < 1.f && y > 0.f && y < 1.f && w > 0.f && h > 0.f);
    assert(draws < sizeof(quads) / sizeof(quads[0]));
    assert(u >= 0.f && v >= 0.f && u < u2 && v < v2 && u2 <= 1.f && v2 <= 1.f);
    quads[draws] = (ScreenRect){x, y, w, h};
    sprites[draws] = (Sprite){r,g,b,a,u,v,u2,v2};
    ++draws;
    uint32_t *qcnt = (uint32_t *)(sprite_queue + (size_t)sprite_write_idx * 0x7D08U + 0x7D00U);
    if (*qcnt < 400U) (*qcnt)++;
}

static void mark_slot_ready(void) {
    *(uint32_t *)(entry + 0x00U) = 9U;
    *(uint32_t *)(entry + 0x04U) = 2U;
    *(uint32_t *)(entry + 0x90U) = 0x101U;
    *(void **)(entry + 0xD8U)    = entry;
    *(uint32_t *)(entry + 0xE0U) = 0x62U;
    *(uint32_t *)(entry + 0xE4U) = 256U;
    *(uint32_t *)(entry + 0xE8U) = 256U;
    *(uint32_t *)(entry + 0xECU) = 1U;
    *(uint32_t *)(entry + 0xF8U) = 0U;
    entry[0x104U] = 0U;
    entry[0x105U] = 1U;
    init_txd_hit(g_atlas.dict_key);
}

static void pending(uint32_t start) {
    mod_hud_gfx_init();
    polls = 0;
    last_draw_order = -1;
    max_draw_order = -1;
    gfx_draw_order = 0x04U;
    memset(sprite_queue, 0, sizeof(sprite_queue));
    memset(entry, 0, sizeof(entry));
    g_atlas = (HudAtlasSlot){ .submitted = 1, .owned = 1, .mgr = mgr, .companion = companion,
        .entries = entry, .last_try_ms = start, .dict_key = 17, .tex_hash = 23 };
    *(uint32_t *)(manager + 0x3B8C) = PEO_HUD_GALLERY_SLOTS;
    *(uint8_t **)(manager + 0x3B90) = entry;
    *(uint32_t *)entry = 2;
    *(uint64_t *)(entry + 8) = g_atlas.dict_key;
    *(const uint8_t **)(entry + 0x98) = g_peo_hud_atlas_dds;
    *(uint32_t *)(entry + 0xA0U) = PEO_HUD_ATLAS_DDS_SIZE;
    entry[0x105U] = 1U;
}

static void test_stable_geometry(void) {
    pending(100U);
    mark_slot_ready();
    ScreenRect reference[7];
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_DETECTED, 0.f, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(101U);
    assert(draws == 3);
    assert(sprites[0].v2 == 120.f/256 && sprites[2].v == 136.f/256);
    assert(sprites[2].v2 == 248.f/256 && sprites[2].u2 == 124.f/256);
    assert(sprites[1].u == 160.f/256.f && sprites[1].u2 == 224.f/256.f);
    assert(sprites[1].v == 24.f/256.f && sprites[1].v2 == 104.f/256.f);
    memcpy(reference, quads, 3 * sizeof(ScreenRect));
    uint32_t *queue = (uint32_t *)(sprite_queue + (size_t)sprite_write_idx * 0x7D08U + 0x7D00U);
    float previous_width = 0.f;
    for (unsigned i = 1; i <= 50; ++i) {
        mod_hud_gfx_set_scan(PEO_HUD_SCAN_ANALYZING, i / 50.f, 0);
        *queue = draws = 0;
        mod_hud_gfx_draw_frame(101U + i * 33U);
        assert(draws == 5 && !memcmp(reference, quads, 3 * sizeof(ScreenRect)));
        assert(sprites[3].u == 194.f/256.f && sprites[4].v == 246.f/256.f);
        assert(quads[4].w >= previous_width);
        assert(peo_fabsf(quads[4].x - 0.5f * quads[4].w - 894.f/1920.f) < 0.000001f);
        previous_width = quads[4].w;
    }
    *queue = 396;
    draws = 0;
    mod_hud_gfx_draw_frame(1779U);
    assert(!draws && *queue == 396);
    *queue = 397;
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_SELECTED, 1.f, 2);
    draws = 0;
    mod_hud_gfx_draw_frame(1800U);
    assert(draws == 3 && *queue == 400 && !memcmp(reference, quads, 3 * sizeof(ScreenRect)));
    *queue = 0;
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_NONE, 0.f, 0);
    for (int i = 0; i < 100; ++i) {
        mod_hud_gfx_set_call((PeoHudCallState)(PEO_HUD_CALL_DIALING + i / 20), (i % 20) * 24U);
        draws = 0;
        mod_hud_gfx_draw_frame(1810U + i * 24U);
        assert(draws == 7);
        assert(sprites[6].u == 194.f/256.f && sprites[6].v == 246.f/256.f);
        if (!i) memcpy(reference, quads, sizeof(reference));
        else assert(!memcmp(reference, quads, sizeof(reference)));
    }
    mod_hud_gfx_set_call(PEO_HUD_CALL_HANGUP, 520U);
    draws = 0;
    mod_hud_gfx_draw_frame(4500U);
    assert(!draws);
    puts("PASS fixed scan and phone sprite geometry, left-anchored progress and hangup fade");
}

static void expect_count_glyph(unsigned at, int u, int v) {
    assert(at < draws && sprites[at].a == 255);
    assert(sprites[at].u == u/256.f && sprites[at].v == v/256.f);
    assert(sprites[at].u2 == (u + 12)/256.f && sprites[at].v2 == (v + 16)/256.f);
}

static void test_wanted_rows(void) {
    pending(100U);
    mark_slot_ready();
    mod_hud_gfx_set_wanted(0, 1);
    mod_hud_gfx_set_wanted(6, 2);
    assert(!mod_hud_gfx_is_active());

    const unsigned counts[5] = {1,3,11,2,1};
    for (unsigned i = 0; i < 5; ++i) mod_hud_gfx_set_wanted(i+1, counts[i]);
    draws = 0;
    mod_hud_gfx_draw_frame(120U);
    mod_hud_gfx_draw_frame(120U);
    assert(draws == 26 && polls == 2);
    unsigned at = 0;
    for (unsigned i = 0; i < 5; ++i) {
        float y = (746.f - i * 32.f)/1080.f;
        for (unsigned j = 0; j <= i; ++j, ++at) {
            assert(quads[at].y == y && (!j || quads[at].x > quads[at-1].x));
            assert(sprites[at].u == 192.f/256.f && sprites[at].v == 200.f/256.f);
            assert(sprites[at].u2 == 220.f/256.f && sprites[at].v2 == 228.f/256.f);
            assert(sprites[at].a == 255 && sprites[at].b == 255 && sprites[at].r < 150);
        }
        assert(quads[at].x == 282.f/1920.f && quads[at].y == y);
        unsigned digit = counts[i] % 10;
        expect_count_glyph(at++, 220 + (digit % 3) * 12, 200 + (digit / 3) * 16);
        if (counts[i] == 11) expect_count_glyph(at++, 232, 200);
        assert(quads[at].x < quads[at-1].x && quads[at].y == y);
        expect_count_glyph(at++, 204, 228); /* x */
    }
    assert(at == draws);

    mod_hud_gfx_set_scan(PEO_HUD_SCAN_DETECTED, 0, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(121U);
    assert(draws == 3);
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_NONE, 0, 0);
    mod_hud_gfx_set_call(PEO_HUD_CALL_GANG, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(122U);
    assert(draws == 7);
    for (unsigned i = 1; i < 5; ++i) mod_hud_gfx_set_wanted(i, 0);
    mod_hud_gfx_set_wanted(5, 109);
    mod_hud_gfx_set_call(PEO_HUD_CALL_NONE, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(123U);
    assert(draws == 9 && polls == 2);
    assert(quads[0].y == 618.f/1080.f && quads[8].x > quads[4].x + quads[4].w);
    expect_count_glyph(5, 192, 228); /* 9 */
    expect_count_glyph(6, 220, 200); /* 0 */
    expect_count_glyph(7, 232, 200); /* 1 */
    expect_count_glyph(8, 204, 228);
    for (int i = 6; i < 9; ++i) assert(quads[i].x < quads[i-1].x);

    uint32_t *queue = (uint32_t *)(sprite_queue + (size_t)sprite_write_idx * 0x7D08U + 0x7D00U);
    *queue = 392;
    draws = 0;
    mod_hud_gfx_draw_frame(124U);
    assert(!draws && *queue == 392); /* Do not show a partial row. */
    *queue = 391;
    mod_hud_gfx_draw_frame(125U);
    assert(draws == 9 && *queue == 400);
    *queue = 0;
    for (unsigned i = 1; i <= 5; ++i) mod_hud_gfx_set_wanted(i, 1000);
    draws = 0;
    mod_hud_gfx_draw_frame(126U);
    assert(draws == 35);
    expect_count_glyph(1, 220, 200); /* 160 */
    expect_count_glyph(2, 220, 232);
    expect_count_glyph(3, 232, 200);
    mod_hud_gfx_invalidate();
    draws = 0;
    mod_hud_gfx_draw_frame(127U);
    assert(!mod_hud_gfx_is_active() && !draws && polls == 2);
    mod_hud_gfx_set_wanted(1, 1);
    mod_hud_gfx_shutdown();
    assert(!mod_hud_gfx_is_active() && !g_atlas.submitted && !locks);
    puts("PASS five fixed wanted rows, xN glyphs, queue budget, scan/call priority and cleanup");
}

static void test_fpv(void) {
    pending(100U);
    mark_slot_ready();
    mod_hud_gfx_set_fpv(4, 5, 2);
    assert(!mod_hud_gfx_is_active());
    uint32_t *q = (uint32_t *)(sprite_queue + (size_t)sprite_write_idx * 0x7D08U + 0x7D00U);
    /* Legacy picker modes cannot draw, poll the atlas, or spend queue slots. */
    *q = draws = 0;
    for (unsigned mode = 1; mode <= 2; ++mode) {
        mod_hud_gfx_set_fpv(mode, 0, 0);
        mod_hud_gfx_set_bodycam(mode, 42, 1, 2, 0, 0, (PeoBodycamInfo){0});
        mod_hud_gfx_draw_frame(100 + mode);
        assert(!mod_hud_gfx_is_active() && !draws && !*q && !polls);
    }

    mod_hud_gfx_set_fpv(PEO_HUD_FPV_FLIGHT, 0, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(104);
    mod_hud_gfx_draw_frame(104);
    assert(draws == 10 && quads[0].x == 0.5f && quads[0].y == 0.5f);
    assert(sprites[3].r < 200 && quads[1].y < 0.1f);
    expect_count_glyph(5, 220, 200);
    expect_count_glyph(8, 220, 200);
    mod_hud_gfx_set_fpv(PEO_HUD_FPV_FLIGHT, 90, -7);
    draws = 0;
    mod_hud_gfx_draw_frame(105);
    assert(draws == 12 && sprites[3].r == 255 && sprites[3].b < 100);
    expect_count_glyph(6, 192, 228); /* 9 */
    expect_count_glyph(9, 232, 232); /* 7 */
    assert(sprites[10].u == 196.f/256 && quads[10].x < quads[9].x); /* minus */
    assert(sprites[11].v == 64.f/256); /* circle */

    mod_hud_gfx_set_fpv(PEO_HUD_FPV_FLIGHT, UINT32_MAX, INT32_MIN);
    *q = 386;
    draws = 0;
    mod_hud_gfx_draw_frame(106);
    assert(!draws && *q == 386);
    *q = 385;
    mod_hud_gfx_draw_frame(107);
    assert(draws == 15 && *q == 400);
    expect_count_glyph(7, 232, 200);  /* 100 */
    expect_count_glyph(12, 232, 200); /* -100 */
    assert(sprites[13].u == 196.f/256);
    for (unsigned i = 1; i <= 5; ++i) mod_hud_gfx_set_wanted(i, 160);
    *q = draws = 0;
    mod_hud_gfx_draw_frame(108);
    assert(draws == 50 && *q == 50);
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_DETECTED, 0, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(109);
    assert(draws == 3);
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_NONE, 0, 0);
    mod_hud_gfx_set_call(PEO_HUD_CALL_GANG, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(110);
    assert(draws == 7);
    mod_hud_gfx_invalidate();
    draws = 0;
    mod_hud_gfx_draw_frame(111);
    assert(!mod_hud_gfx_is_active() && !draws && polls == 2);
    mod_hud_gfx_set_fpv(PEO_HUD_FPV_FLIGHT, 0, 0);
    mod_hud_gfx_shutdown();
    assert(!mod_hud_gfx_is_active() && !g_atlas.submitted && !locks);
    puts("PASS no wheel overlays, FPV distance warning, signed height, sprite budgets and cleanup");
}

/* Reuse this fixture for the offline preview. No console or GPU access. */
static void ready_bodycam(void) {
    pending(100U);
    mark_slot_ready();
    g_camera_sheet = (HudAtlasSlot){.submitted=1, .ready=1, .mgr=mgr, .companion=companion,
                                   .entries=entry, .dict_key=18, .tex_hash=24};
    for (unsigned j=0; j<BADGE_PAGES; ++j) {
        g_badge_sheet[j] = g_camera_sheet;
        g_badge_sheet[j].dict_key = 19+j;
        g_badge_sheet[j].tex_hash = 25+j;
    }
    draws = 0;
}

static void assert_record_badge(void) {
    assert(draws && sheets[draws-1] == 19U + g_vis.badge/4U);
    ScreenRect badge = quads[draws-1];
    assert(peo_fabsf(badge.w*1920.f - 168.f) < .01f && peo_fabsf(badge.h*1080.f - 168.f) < .01f);
    assert(badge.x + badge.w*.5f <= .95f && badge.y + badge.h*.5f <= .95f);
    for (unsigned i = 0; i < draws-1; ++i) {
        if (quads[i].h == 1.f || quads[i].y < .5f) continue;
        assert(quads[i].x + quads[i].w*.5f < badge.x - badge.w*.5f);
    }
}

static void test_vehicle_feeds(void) {
    ready_bodycam();
    uint32_t *q = (uint32_t *)(sprite_queue + (size_t)sprite_write_idx * 0x7D08U + 0x7D00U);
    BodycamLines lines;
    PeoBodycamInfo info = {.clock={2019,8,4,23,58,45}, .feed=PEO_HUD_FEED_DASH,
                           .model=0x905A787467808668ULL, .effects=1, .speed_kmh=86, .zoom_x10=25,
                           .status=OFFICER_ESCORT, .speaking=1};
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 0x10600B3U, 1, 3, 0, 1, info);
    record_labels(&lines);
    assert(!strcmp(lines.time, "08-04 23:58:45 -0500") && !strcmp(lines.device, "DASH X010600B3"));
    assert(!strcmp(lines.unit, "VCPD DASH 1/3") && !strcmp(lines.status, "86 KM/H"));
    assert(g_vis.bodycam.status == OFFICER_UNKNOWN && !g_vis.bodycam.speaking && !g_vis.bodycam.zoom_x10);
    mod_hud_gfx_draw_frame(101);
    assert(draws == *q && sheets[0] == 18 && quads[0].w == 1.f);
    assert_record_badge();
    info.speed_kmh = UINT32_MAX;
    info.model = 0;
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 8, 2, 2, 0, 0, info);
    record_labels(&lines);
    assert(!strcmp(lines.unit, "DASH 2/2") && !strcmp(lines.status, "--- KM/H"));
    assert(g_vis.badge == 16);
    *q = draws = 0;
    mod_hud_gfx_draw_frame(102);
    assert(draws && draws == *q);
    for (unsigned i = 0; i < draws; ++i) assert(sheets[i] == 18);

    info.feed = PEO_HUD_FEED_AIR;
    info.effects = 0;
    info.chinese = 1;
    info.model = 0x0919D05FDCAF3819ULL;
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 0xCAFE, 1, 1, 0, 1, info);
    assert(!g_vis.bodycam.speaking && !g_vis.bodycam.speed_kmh && g_vis.badge == 10);
    record_labels(&lines);
    assert(!strcmp(lines.time, "08-04 23:58:45 -0500") && !strcmp(lines.device, "AIR X0000CAFE"));
    assert(!strcmp(lines.unit, "VDPD AIR 1/1") && !strcmp(lines.status, "ZOOM 2.5X"));
    *q = draws = 0;
    mod_hud_gfx_draw_frame(103);
    assert_record_badge();
    unsigned dots = 0, used = draws;
    for (unsigned i = 0; i < draws; ++i) {
        assert(quads[i].w < .1f);
        if ((sprites[i].v2 - sprites[i].v) == 10.f/256.f) {
            assert(sprites[i].v == 90.f/256.f && quads[i].y > .85f);
            ++dots;
        }
    }
    assert(dots == 2 && draws == *q);
    *q = draws = 0;
    assert(draw_bodycam(used-1U) == used-1U && !draws && !*q);
    assert(!draw_bodycam(used) && draws == used && draws == *q);
    info.zoom_x10 = UINT32_MAX;
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 7, 1, 1, 0, 0, info);
    record_labels(&lines);
    assert(!strcmp(lines.status, "ZOOM 6.0X"));
    info.zoom_x10 = 0;
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 7, 1, 1, 0, 0, info);
    record_labels(&lines);
    assert(!strcmp(lines.status, "ZOOM 1.0X"));
    info.feed = PEO_HUD_FEED_BODY;
    info.chinese = 0;
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 7, 1, 1, 0, 1, info);
    record_labels(&lines);
    assert(!strcmp(lines.device, "BODY 3 X00000007") && !strcmp(lines.unit, "VDPD CAR 1/1"));
    assert(!strcmp(lines.status, "ORDER ESCORT MIC") && !g_vis.bodycam.speed_kmh && !g_vis.bodycam.zoom_x10);
    info.feed = 3;
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 7, 1, 1, 0, 1, info);
    assert(!mod_hud_gfx_is_active());
    mod_hud_gfx_shutdown();
    assert(g_vis.badge == 16 && !g_vis.bodycam.model && !g_vis.bodycam.feed && !g_vis.bodycam.speaking);
    puts("PASS body/dash/air transitions, enlarged badges, missing unit, speed, zoom, FX and queue budget");
}

static void test_bodycam(void) {
    ready_bodycam();
    PeoBodycamInfo info = {.clock={2019,8,4,23,58,45}, .chinese=1, .status=OFFICER_ESCORT,
                           .speaking=1, .model=0x905A787467808668ULL, .effects=1};
    uint32_t *q = (uint32_t *)(sprite_queue + (size_t)sprite_write_idx * 0x7D08U + 0x7D00U);
    mod_hud_gfx_set_bodycam(4, 42, 1, 2, 0, 0, info);
    assert(!mod_hud_gfx_is_active());
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 0, 1, 1, 0, 0, info);
    assert(!mod_hud_gfx_is_active());
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 42, 0, 1, 0, 0, info);
    assert(!mod_hud_gfx_is_active());
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 42, 2, 1, 0, 0, info);
    assert(!mod_hud_gfx_is_active());
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 0x10600B3U, 2, 7, 3723, 0, info);
    assert(g_vis.badge == 0);
    BodycamLines lines;
    record_labels(&lines);
    assert(!strcmp(lines.time, "08-04 23:58:45 -0500"));
    assert(!strcmp(lines.device, "BODY 3 X010600B3"));
    assert(!strcmp(lines.unit, "VCPD FOOT 2/7") && strstr(lines.status, " MIC"));
    mod_hud_gfx_draw_frame(104);
    mod_hud_gfx_draw_frame(104);
    assert(draws > 90 && draws == *q && polls == 2 && last_draw_order == 4);
    assert(sheets[0] == 18 && quads[0].w == 1.f && quads[0].h == 1.f);
    assert(sheets[draws-1] == 19 && sprites[draws-1].u == 0 && sprites[draws-1].v == 0);
    assert_record_badge();
    int apertures = 0;
    for (unsigned j = 1; j < draws-1; ++j) {
        assert(sheets[j] == 18 && quads[j].w < .06f);
        assert(quads[j].x > .59f && quads[j].x < .96f);
        assert(quads[j].y < .14f || quads[j].y > .8f);
        if (sprites[j].r == 255 && sprites[j].g == 230 && sprites[j].b == 35) ++apertures;
        else assert(sprites[j].r == sprites[j].g && sprites[j].r == sprites[j].b);
    }
    assert(apertures == 1);
    info.effects = 0;
    info.model = 0x0919D05FDCAF3819ULL;
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, UINT32_MAX, 159, 161, UINT32_MAX, 1, info);
    assert(g_vis.badge == 10);
    record_labels(&lines);
    assert(!strcmp(lines.device, "BODY 3 XFFFFFFFF") && !strcmp(lines.unit, "VDPD CAR 159/161"));
    *q = draws = 0;
    mod_hud_gfx_draw_frame(105);
    assert(quads[0].w < .1f && sheets[draws-1] == 21);
    assert(sprites[draws-1].u == 0 && sprites[draws-1].v == .5f);
    unsigned used = draws;
    *q = 401U-used;
    draws = 0;
    mod_hud_gfx_draw_frame(106);
    assert(!draws && *q == 401U-used);
    *q = 400U-used;
    mod_hud_gfx_draw_frame(107);
    assert(draws == used && *q == 400U);
    info.clock = (PeoWorldClock){0};
    info.model = 0xFFFFFFFF67808668ULL; /* low half matches VCPD */
    for (unsigned lang = 0; lang < 2; ++lang) {
        for (int status = 0; status <= OFFICER_STATUS_COUNT; ++status) {
            info.chinese = lang;
            info.status = (OfficerStatus)status;
            mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, 42, 1, 2, 0, 0, info);
            *q = draws = 0;
            assert(g_vis.badge == 16);
            record_labels(&lines);
            assert(!strcmp(lines.time, "----- --:--:--") && !strcmp(lines.unit, "FOOT 1/2"));
            unsigned left = draw_bodycam(400);
            assert(left == 400 - draws && *q == draws && draws > 55);
            for (unsigned i = 0; i < draws; ++i) assert(sheets[i] == 18);
            if (status == OFFICER_FALLEN) assert(!g_vis.bodycam.speaking && !strstr(lines.status, "MIC"));
            if (status == OFFICER_STATUS_COUNT) assert(g_vis.bodycam.status == OFFICER_UNKNOWN);
        }
    }
    for (unsigned i = 1; i <= 5; ++i) mod_hud_gfx_set_wanted(i, 160);
    used = draws;
    *q = draws = 0;
    mod_hud_gfx_draw_frame(108);
    assert(draws == used + 35 && *q == draws);
    mod_hud_gfx_set_call(PEO_HUD_CALL_DIALING, 0);
    draws = 0;
    mod_hud_gfx_draw_frame(109);
    assert(draws == 7);
    mod_hud_gfx_invalidate();
    for (unsigned i=0; i<BADGE_PAGES; ++i) assert(!g_badge_sheet[i].submitted);
    assert(!g_camera_sheet.submitted && !mod_hud_gfx_is_active());
    mod_hud_gfx_shutdown();
    assert(!g_atlas.submitted && !locks);
    puts("PASS bodycam world clock, two-pass labels, model badges, lens toggle, unknown and queue budget");
}

int main(void) {
    const uint32_t start = UINT32_MAX - 20U;
    uint32_t late = start + PEO_HUD_DECODE_TIMEOUT_MS;
    pending(start);
    assert(!atlas_ensure_ready(start) && !locks && polls == 2);
    assert(!atlas_ensure_ready(start + 50U) && polls == 2);
    assert(!atlas_ensure_ready(late) && polls == 4 && g_atlas.owned);
    assert(!atlas_ensure_ready(late + 1000U) && polls == 4);
    mark_slot_ready();
    assert(atlas_ensure_ready(late + PEO_HUD_RETRY_COOLDOWN_MS) && !locks && polls == 6);
    assert(atlas_ensure_ready(late + PEO_HUD_RETRY_COOLDOWN_MS + 1U) && polls == 6);

    /* state 6/7 解码失败绝不标 ready，应自动置 retire=1 归还 */
    for (uint32_t fail_st = 6U; fail_st <= 7U; ++fail_st) {
        pending(200U);
        *(uint32_t *)entry = fail_st;
        *(uint32_t *)(entry + 0xF8U) = 0U;
        entry[0x104U] = 0U;
        entry[0x105U] = 1U;
        assert(!atlas_ensure_ready(200U) && !g_atlas.ready && !g_atlas.submitted && entry[0x104U] == 1U);
    }
    /* Camera decode failure can precede worker shutdown by several polls. */
    for (int badge = 0; badge <= 1; ++badge) {
        pending(200U);
        HudAtlasSlot *sheet = badge ? &g_badge_sheet[3] : &g_camera_sheet;
        const uint8_t *dds = badge ? g_peo_badges_dds[3] : g_peo_bodycam_overlay_dds;
        const char *name = badge ? badge_names[3] : PEO_RECORD_SHEET;
        *sheet = g_atlas;
        *(const uint8_t **)(entry + 0x98) = dds;
        *(uint32_t *)entry = badge ? 6U : 7U;
        *(uint32_t *)(entry + 0xF8U) = 1U;
        assert(!sheet_ready(sheet, name, dds, 200U) && sheet->owned && !entry[0x104U]);
        *(uint32_t *)(entry + 0xF8U) = 0U;
        assert(!sheet_ready(sheet, name, dds, 201U) && sheet->submitted && polls == 2);
        assert(!sheet_ready(sheet, name, dds, 200U + PEO_HUD_DECODE_POLL_MS));
        assert(entry[0x104U] && !sheet->submitted && g_atlas.submitted && !locks);
    }
    /* state 8 未入库不得提前标 ready */
    pending(300U);
    mark_slot_ready();
    *(uint32_t *)entry = 8U;
    assert(!atlas_ensure_ready(300U) && !g_atlas.ready && g_atlas.submitted);

    /* 重新进入验证逻辑 */
    pending(start);
    assert(!atlas_ensure_ready(start) && !locks && polls == 2);
    assert(!atlas_ensure_ready(start + 50U) && polls == 2);
    assert(!atlas_ensure_ready(late) && polls == 4 && g_atlas.owned);
    mark_slot_ready();
    assert(atlas_ensure_ready(late + PEO_HUD_RETRY_COOLDOWN_MS) && !locks && polls == 6);

    /* After loading, the same manager may still own this slot, or the
     * slot might already belong to another texture. Check before drawing. */
    uint32_t now = late + PEO_HUD_RETRY_COOLDOWN_MS + 2U;
    mod_hud_gfx_invalidate();
    assert(!g_atlas.ready && g_atlas.owned && polls == 6);
    mod_hud_gfx_set_call(PEO_HUD_CALL_DIALING, 0);
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_DETECTED, 0, 0);
    mod_hud_gfx_draw_frame(now);
    unsigned first = draws;
    assert(first && polls == 8 && !locks && g_atlas.ready);
    assert(max_draw_order == 11 && last_draw_order == 4 && gfx_draw_order == 0x04U);
    mod_hud_gfx_draw_frame(now);
    assert(draws == first && polls == 8);
    /* 同时间戳下若精灵队列被游戏清零，必须补画不漏帧 */
    *(uint32_t *)(sprite_queue + (size_t)sprite_write_idx * 0x7D08U + 0x7D00U) = 0U;
    mod_hud_gfx_draw_frame(now);
    assert(draws > first && polls == 8);
    first = draws;
    mod_hud_gfx_invalidate();
    *(uint64_t *)(entry + 8) = 42;
    mod_hud_gfx_set_call(PEO_HUD_CALL_DIALING, 0);
    mod_hud_gfx_draw_frame(now + 1U);
    assert(draws == first && polls == 10 && !locks && !g_atlas.submitted);
    assert(*(uint64_t *)(entry + 8) == 42);

    g_atlas = (HudAtlasSlot){ .submitted = 1, .ready = 1, .slot_idx = -1 };
    mod_hud_gfx_invalidate();
    assert(!g_atlas.submitted && !g_atlas.ready && polls == 10);

    for (int reused = 0; reused < 2; ++reused) {
        pending(start);
        if (reused) *(uint64_t *)(entry + 8) = 42;
        else *(uint32_t *)entry = 10;
        uint8_t saved[sizeof entry];
        memcpy(saved, entry, sizeof saved);
        assert(!atlas_ensure_ready(late) && !g_atlas.submitted && !g_atlas.owned);
        assert(!atlas_ensure_ready(late + PEO_HUD_RETRY_COOLDOWN_MS - 1U));
        assert(!locks && polls == 2 && !memcmp(saved, entry, sizeof saved));
    }
    puts("PASS HUD decode throttling, delayed readiness, reload validation, recycled slots and retry cooldown");
    test_stable_geometry();
    test_wanted_rows();
    test_fpv();
    test_bodycam();
    test_vehicle_feeds();
    return 0;
}
