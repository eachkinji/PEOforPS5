/* In-process HUD transport fixture. No filesystem writes or game dependencies. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "peo_ipc.h"
#include "hud_packs.h"
#include "hud_atlas_dds.h"
#include "bodycam_overlay_dds.h"
#include "bodycam_badges.h"
#include "duty_font_dds.h"

#define PEO_HUD_RETRY_COOLDOWN_MS 3000U
#define peo_memcpy memcpy
typedef struct { unsigned submitted, ready; uint32_t last_try_ms; } HudAtlasSlot;
static PeoControlPage ctrl;
static PeoControlPage *peo_ctrl(void) { return &ctrl; }
static PeoPackReader reader;
static HudAtlasSlot slots[PEO_ASSET_COUNT], *blocked;
static const char missing[] = "build/no-such-hud-stream-fixture/assets";

static int sheet_ready(HudAtlasSlot *slot, const char *name, const uint8_t *dds, uint32_t now) {
    (void)now;
    assert(name && *name && !memcmp(dds, "DDS ", 4));
    slot->submitted = 1;
    slot->ready = slot != blocked;
    return slot->ready;
}

#include "hud_asset_cache.h"

static const uint8_t *expected(unsigned page) {
    static HudTexture radio;
    if (page == PEO_ASSET_HUD) return g_peo_hud_atlas_dds;
    if (page == PEO_ASSET_CAMERA) return g_peo_bodycam_overlay_dds;
    if (page < PEO_ASSET_DUTY) return g_peo_badges_dds[page-PEO_ASSET_BADGE];
    const uint8_t (*strips)[PEO_ASSET_MASK_PART]=page < PEO_ASSET_RADIO ?
        duty_alpha[page-PEO_ASSET_DUTY] : radio_alpha[page-PEO_ASSET_RADIO];
    for (unsigned i=0;i<3;++i) assert(radio_expand_strip(&radio,strips[i],i));
    return (const uint8_t *)&radio;
}

static uint32_t request(unsigned page, uint32_t now) {
    assert(!hud_sheet_ready(&slots[page], "fixture", page, now));
    uint32_t t = ctrl.tel.hud_ticket;
    assert(t && peo_asset_page(t) == page && !(t & 3));
    return t;
}

static void reply(uint32_t ticket, uint32_t now) {
    assert(peo_pack_reply(&reader, missing, ticket, &ctrl.hud.asset));
    hud_cache_poll(now);
}

static void transfer(unsigned page, uint32_t now) {
    uint32_t t = request(page, now);
    reply(t, now + 1);
    assert(!slots[page].submitted && ctrl.tel.hud_ticket == t+1);
    reply(t+1, now + 2);
    if (page >= PEO_ASSET_DUTY) {
        assert(!slots[page].submitted && ctrl.tel.hud_ticket == t+2);
        reply(t+2, now + 3);
    }
    assert(!ctrl.tel.hud_ticket && slots[page].submitted);
    assert(slots[page].ready == (&slots[page] != blocked));
    unsigned bytes=page<PEO_ASSET_DUTY ? 65664 : 262272;
    assert(peo_dds_bytes(hud_bytes(page))==bytes);
    assert(!memcmp(hud_bytes(page), expected(page), bytes));
}

static void test_retry(void) {
    hud_cache_reset();
    memset(slots, 0, sizeof(slots));
    uint32_t t = request(0, 100);
    PeoHudChunk *part = &ctrl.hud.asset;
    assert(peo_pack_reply(&reader, missing, t, part));
    part->end = 0;
    hud_cache_poll(101);
    assert(ctrl.tel.hud_ticket == t && !slots[0].submitted);
    part->begin = 0;
    part->end = t;
    hud_cache_poll(102);
    assert(ctrl.tel.hud_ticket == t && !slots[0].submitted);
    reply(t, 103);
    assert(ctrl.tel.hud_ticket == t+1);
    hud_cache_poll(3103);
    assert(!ctrl.tel.hud_ticket && !slots[0].submitted);
    assert(!hud_sheet_ready(&slots[0], "fixture", 0, 6102) && !ctrl.tel.hud_ticket);
    uint32_t retry = request(0, 6103);
    assert(retry != t);
    reply(t+1, 6104);
    assert(ctrl.tel.hud_ticket == retry && !slots[0].submitted);
    reply(retry, 6105);
    reply(t+1, 6106);
    assert(ctrl.tel.hud_ticket == retry+1 && !slots[0].submitted);
    reply(retry+1, 6107);
    assert(slots[0].ready && !memcmp(hud_bytes(0), expected(0), PEO_ASSET_DDS_BYTES));
}

static void test_banks(void) {
    hud_cache_reset();
    memset(slots, 0, sizeof(slots));
    unsigned first = PEO_ASSET_RADIO, next = first + 1;
    blocked = &slots[first];
    transfer(first, 7000);
    /* A different caption replaces the original while the decoder is busy. */
    assert(!hud_sheet_ready(&slots[next], "next", next, 7010) && !ctrl.tel.hud_ticket);
    assert(!hud_sheet_ready(&slots[PEO_ASSET_DUTY], "duty", PEO_ASSET_DUTY, 7015));
    transfer(PEO_ASSET_HUD, 7020);
    assert(!slots[first].ready && !memcmp(hud_bytes(first), expected(first), PEO_ASSET_FONT_DDS_BYTES));
    blocked = NULL;
    hud_cache_poll(7030);
    assert(slots[first].ready);
    transfer(PEO_ASSET_DUTY, 7035);
    transfer(next, 7040);
    uint32_t t = request(PEO_ASSET_CAMERA, 7050);
    hud_cache_reset();
    reply(t, 7051);
    assert(!ctrl.tel.hud_ticket && !slots[PEO_ASSET_CAMERA].submitted);
    for (unsigned b = 0; b < 2; ++b) assert(!hud_banks[b].cached && !hud_banks[b].pending);
}

static void test_font_retry(void) {
    hud_cache_reset();
    memset(slots, 0, sizeof(slots));
    const unsigned page=PEO_ASSET_COUNT-1;
    uint32_t t=request(page, 8000);
    reply(t, 8001);
    reply(t+1, 8002);
    assert(ctrl.tel.hud_ticket==t+2);
    assert(peo_pack_reply(&reader, missing, t+2, &ctrl.hud.asset));
    ctrl.hud.asset.words[0]=0;
    hud_cache_poll(8003);
    assert(!ctrl.tel.hud_ticket && !slots[page].submitted);
    assert(!hud_sheet_ready(&slots[page], "retry", page, 11002) && !ctrl.tel.hud_ticket);
    t=request(page, 11003);
    reply(t+1,11004);
    assert(ctrl.tel.hud_ticket==t);
    reply(t,11005);
    reply(t+1,11006);
    reply(t+2,11007);
    assert(slots[page].ready && !memcmp(hud_bytes(page),expected(page),PEO_ASSET_FONT_DDS_BYTES));
}

int main(void) {
    hud_cache_reset();
    assert(!hud_sheet_ready(slots, "bad", PEO_ASSET_COUNT, 1) && !ctrl.tel.hud_ticket);
    const uint32_t invalid[] = {0, 2, 128, 258, 256 | (PEO_ASSET_COUNT << 2), 259 | (PEO_ASSET_RADIO << 2), ~0U};
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i)
        assert(!peo_pack_reply(&reader, missing, invalid[i], &ctrl.hud.asset));
    for (unsigned i = 0; i < PEO_ASSET_COUNT; ++i) transfer(i, 1+4*i);
    test_retry();
    test_banks();
    test_font_retry();
    puts("PASS 36 HUD sheets, split replies, stale and torn updates, retry and decoder isolation");
    return 0;
}
