/* Link against the production display object without a police or report writer. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "crime_search.h"
#include "law_events.h"
#include "mod_hud_gfx.h"

_Static_assert(LAW_POSITION_UPDATE_MS == 500U, "expected two position updates per second");

enum { MAX_HANDLES = 64 };
static int alive[MAX_HANDLES], moves[MAX_HANDLES], blue[MAX_HANDLES], created, removed, refuse_remove;
static PeoVec3 center[MAX_HANDLES];
static float radii[MAX_HANDLES];
static uint32_t now, written[MAX_HANDLES], closed_incident;
static unsigned totals[PEO_HUD_WANTED_ROWS];
static const PeoConfig defaults = {.crime_wanted_blip_enabled=1, .crime_blip_lost_grace_ms=500};

static void expect_totals(unsigned a, unsigned b, unsigned c, unsigned d, unsigned e) {
    const unsigned expected[PEO_HUD_WANTED_ROWS] = {a,b,c,d,e};
    if (memcmp(expected, totals, sizeof(totals)))
        fprintf(stderr, "t=%u wanted [%u %u %u %u %u], got [%u %u %u %u %u]\n",
                now, a,b,c,d,e, totals[0],totals[1],totals[2],totals[3],totals[4]);
    assert(!memcmp(expected, totals, sizeof(totals)));
}

static void update(const PeoFrameCtx *frame, const PeoConfig *cfg, const CrimeContact *contacts) {
    now = frame->now_ms;
    crime_search_update(frame, cfg, contacts);
}

static void finish(int lost_handles) {
    crime_search_reset(1);
    crime_search_reset(1);
    assert(created == removed + lost_handles);
    expect_totals(0,0,0,0,0);
    for (int h = 1; h <= created; ++h) assert(!alive[h] && blue[h] == 1);
    created = removed = 0;
}

void *peo_memset(void *p, int c, size_t n) { return memset(p, c, n); }
void peo_logf(const char *fmt, ...) {}
float peo_fabsf(float n) { return n < 0 ? -n : n; }
int peo_law_case_closed(PeoEntityRef ref, uint32_t id) { return closed_incident && id == closed_incident; }
int32_t peo_blip_add_radius(uint32_t style, PeoVec3 pos, float radius) {
    assert(style == PEO_BLIP_STYLE_RADIUS && (radius == 22.5f || radius == 15.f));
    assert(isfinite(pos.x) && isfinite(pos.y) && isfinite(pos.z));
    ++created;
    assert(created < MAX_HANDLES);
    center[created] = pos;
    radii[created] = radius;
    written[created] = now;
    moves[created] = blue[created] = 0;
    alive[created] = 1;
    return created;
}
int peo_blip_exists(int32_t h) { return h > 0 && h < MAX_HANDLES && alive[h]; }
void peo_blip_set_coords(int32_t h, PeoVec3 pos) {
    assert(peo_blip_exists(h) && now - written[h] >= LAW_POSITION_UPDATE_MS);
    assert(isfinite(pos.x) && isfinite(pos.y) && isfinite(pos.z));
    center[h] = pos;
    written[h] = now;
    ++moves[h];
}
void peo_blip_add_modifier(int32_t h, uint32_t mod) {
    assert(peo_blip_exists(h) && mod == PEO_BLIP_MOD_BLUE);
    ++blue[h];
}
void peo_blip_remove(int32_t h) {
    assert(peo_blip_exists(h));
    if (refuse_remove) { --refuse_remove; return; }
    alive[h] = 0;
    ++removed;
}
/* No global native blip pool or in-place radius writer is available here. */
void mod_hud_gfx_set_wanted(unsigned stars, unsigned count) {
    assert(stars >= 1 && stars <= PEO_HUD_WANTED_ROWS && count <= PEO_MAX_SCANNED_PEDS);
    totals[stars-1U] = count;
}

static void test_contact_lifecycle(void) {
    PeoFrameCtx f = {.ped_count=1, .peds={{.ref={2,1}, .slot=2, .pos={.y=9},
                        .wanted_level=1, .incident_id=11}}};
    PeoConfig cfg = defaults;
    CrimeContact contact = {.state=CRIME_CONTACT_OWNED, .stars=1, .pos={.y=7}};
    update(&f, &cfg, &contact);
    assert(alive[1] && center[1].y == 7 && radii[1] == 22.5f && !moves[1]);
    expect_totals(1,0,0,0,0);
    assert(crime_search_tracks(2));
    cfg.crime_blip_live = 1;
    f.now_ms = 499;
    update(&f, &cfg, &contact);
    assert(center[1].y == 7 && !moves[1]);
    ++f.now_ms;
    update(&f, &cfg, &contact);
    assert(center[1].y == 9 && moves[1] == 1);
    cfg.crime_blip_live = 0;
    f.now_ms += 500;
    update(&f, &cfg, &contact);
    assert(center[1].y == 7);
    contact.seen = 1;
    update(&f, &cfg, &contact);
    expect_totals(1,0,0,0,0);
    f.ped_count = 0;
    update(&f, &cfg, &contact);
    f.now_ms += 500;
    update(&f, &cfg, &contact);
    assert(!alive[1] && !crime_search_tracks(2) && moves[1] == 2);
    expect_totals(0,0,0,0,0);
    crime_search_reset(1);
    puts("PASS independent map object, read-only case data and expiry");

    /* Two distinct, unbound cases retain independent coordinates and handles. */
    f.now_ms = UINT32_MAX - 20U;
    f.ped_count = 2;
    f.peds[0].incident_id = PEO_INCIDENT_NONE;
    f.peds[1] = (PeoPedSnap){.ref={3,1}, .slot=3, .pos={.y=79}, .incident_id=PEO_INCIDENT_NONE};
    CrimeContact pair[2] = {
        {.state=CRIME_CONTACT_PENDING, .reported_ms=f.now_ms, .stars=1, .pos={.y=3}},
        {.state=CRIME_CONTACT_PENDING, .reported_ms=f.now_ms, .stars=1, .pos={.y=5}}};
    update(&f, &cfg, pair);
    assert(created == 3 && center[2].y == 3 && center[3].y == 5);
    expect_totals(0,0,0,0,0);
    f.now_ms += 50;
    pair[0].pos.y = 3.125f;
    pair[0].seen = 1;
    f.peds[0].pos.y = 3.125f;
    f.peds[1].pos.y = 80;
    update(&f, &cfg, pair);
    assert(center[2].y == 3 && center[3].y == 5 && !moves[2]);
    expect_totals(0,0,0,0,0);
    f.now_ms += 50;
    pair[0].state = CRIME_CONTACT_OWNED;
    pair[0].seen = 0;
    f.peds[0].incident_id = 44;
    f.peds[0].pos.y = 80;
    update(&f, &cfg, pair);
    assert(created == 3 && center[2].y == 3 && !moves[2]);
    expect_totals(1,0,0,0,0);
    f.now_ms += 400;
    update(&f, &cfg, pair);
    assert(created == 3 && removed == 1 && center[2].y == 3.125f && moves[2] == 1);
    f.now_ms += 3499;
    pair[1].seen = 1;
    pair[1].pos.y = 80;
    update(&f, &cfg, pair);
    assert(alive[3] && center[3].y == 80);
    expect_totals(1,0,0,0,0);
    ++f.now_ms;
    update(&f, &cfg, pair);
    assert(alive[3]); /* LAW can extend a pending case while a receipt progresses. */
    pair[1].state = CRIME_CONTACT_HIDE;
    update(&f, &cfg, pair);
    assert(alive[2] && !alive[3] && !crime_search_tracks(3));
    pair[1].state = CRIME_CONTACT_PENDING;
    pair[1].reported_ms = f.now_ms;
    update(&f, &cfg, pair);
    assert(alive[4]);
    pair[1].state = CRIME_CONTACT_EXTERNAL;
    f.peds[1].incident_id = 55;
    update(&f, &cfg, pair);
    assert(!alive[4] && alive[5] && alive[2]);
    expect_totals(2,0,0,0,0);
    finish(0);
    puts("PASS independent pending rings, last sight, binding, timeout and unrelated case");
}

/* The crew shares a vehicle trajectory. LAW retains each seat's last sighting. */
static void drive(PeoFrameCtx *f, CrimeContact crew[3], uint32_t elapsed, float x, unsigned seen) {
    f->now_ms = UINT32_MAX - 74U + elapsed;
    for (int i = 0; i < 3; ++i) {
        f->peds[i].pos = (PeoVec3){x, 100.f + i, 3.f};
        crew[i].seen = !!(seen & (1U << i));
        if (crew[i].seen) crew[i].pos = f->peds[i].pos;
    }
    update(f, &defaults, crew);
    assert(created == 3 && !removed);
    for (int h = 1; h <= 3; ++h)
        assert(alive[h] && center[h].y == 99.f + h && radii[h] == 22.5f);
}

static void test_moving_crew(void) {
    PeoFrameCtx f = {.ped_count=3};
    CrimeContact crew[3];
    for (unsigned i = 0; i < 3; ++i) {
        f.peds[i] = (PeoPedSnap){.ref={2+i,1}, .slot=2+i, .incident_id=11+i,
                                 .in_vehicle=1, .wanted_level=3};
        crew[i] = (CrimeContact){.state=CRIME_CONTACT_OWNED, .stars=3};
    }
    drive(&f, crew, 0, 10, 7);
    drive(&f, crew, 50, 11, 7);
    drive(&f, crew, 499, 12, 7);
    for (int h = 1; h <= 3; ++h) assert(!moves[h] && center[h].x == 10);
    drive(&f, crew, 500, 13, 7);
    for (int h = 1; h <= 3; ++h) assert(moves[h] == 1 && center[h].x == 13);

    /* Two occupants disappear at different times inside one 500 ms interval. */
    drive(&f, crew, 550, 13.125f, 7);
    drive(&f, crew, 875, 13.25f, 6);
    drive(&f, crew, 999, 14, 4);
    for (int h = 1; h <= 3; ++h) assert(moves[h] == 1 && center[h].x == 13);
    drive(&f, crew, 1000, 15, 4);
    assert(center[1].x == 13.125f && center[2].x == 13.25f && center[3].x == 15);
    for (int h = 1; h <= 3; ++h) assert(moves[h] == 2);
    drive(&f, crew, 1500, 18, 4);
    drive(&f, crew, 2000, 40, 4);
    assert(moves[1] == 2 && moves[2] == 2 && moves[3] == 4);
    expect_totals(0,0,3,0,0);
    assert(center[1].x == 13.125f && center[2].x == 13.25f && center[3].x == 40);
    drive(&f, crew, 2050, 41, 6);
    assert(center[1].x == 13.125f && center[2].x == 41 && center[3].x == 40);
    drive(&f, crew, 2100, 42, 7);
    assert(center[1].x == 42 && center[2].x == 41 && center[3].x == 40);
    assert(moves[1] == 3 && moves[2] == 3 && moves[3] == 4);

    /* Changing stars preserves the handle, rendered position and movement deadline. */
    f.now_ms += 100;
    f.peds[1].wanted_level = crew[1].stars = 4;
    update(&f, &defaults, crew);
    assert(created == 3 && !removed && alive[1] && alive[2] && alive[3]);
    expect_totals(0,0,2,1,0);
    assert(radii[2] == 22.5f && center[2].x == 41 && center[2].y == 101 && moves[2] == 3);
    f.now_ms += 349;
    update(&f, &defaults, crew);
    assert(created == 3 && !removed && moves[1] == 3 && moves[2] == 3 && moves[3] == 5);
    ++f.now_ms;
    update(&f, &defaults, crew);
    assert(center[2].x == 42 && moves[2] == 4 && center[3].x == 42);
    PeoConfig disabled = defaults;
    disabled.crime_wanted_blip_enabled = 0;
    update(&f, &disabled, crew);
    assert(removed == 3);
    expect_totals(0,0,0,0,0);
    for (unsigned slot = 2; slot <= 4; ++slot) assert(!crime_search_tracks(slot));
    finish(0);
    puts("PASS three moving rings, throttle across wrap, lost sight, reacquisition and individual upgrade");
}

static void test_small_displacements(void) {
    PeoFrameCtx f = {.ped_count=1, .peds={{.ref={2,1}, .slot=2, .incident_id=11}}};
    CrimeContact c = {.state=CRIME_CONTACT_OWNED, .seen=1, .stars=1, .pos={.x=10}};
    update(&f, &defaults, &c);
    f.now_ms = 100;
    c.pos.x = 10.125f;
    update(&f, &defaults, &c);
    f.now_ms = 250;
    c.pos.x = 10.25f;
    update(&f, &defaults, &c);
    assert(!moves[1] && center[1].x == 10);
    f.now_ms = 499;
    c.pos.x = 10.375f;
    update(&f, &defaults, &c);
    assert(!moves[1] && center[1].x == 10);
    ++f.now_ms;
    update(&f, &defaults, &c);
    assert(moves[1] == 1 && center[1].x == 10.375f);
    f.now_ms = 750;
    c.pos.x += .25f;
    update(&f, &defaults, &c);
    f.now_ms = 999;
    c.pos.x += .25f;
    update(&f, &defaults, &c);
    assert(moves[1] == 1 && center[1].x == 10.375f);
    ++f.now_ms;
    update(&f, &defaults, &c);
    assert(moves[1] == 2 && center[1].x == 10.875f);
    f.now_ms = 1500;
    update(&f, &defaults, &c);
    assert(moves[1] == 2);
    finish(0);
    puts("PASS small and large movements share the 500 ms interval without redundant writes");
}

static void test_external_last_sight(void) {
    PeoFrameCtx f = {.ped_count=1, .peds={{.ref={2,1}, .slot=2, .incident_id=11}}};
    CrimeContact c = {.state=CRIME_CONTACT_EXTERNAL, .seen=1, .stars=1};
    update(&f, &defaults, &c);
    for (unsigned ms = 1; ms <= 500; ++ms) {
        f.now_ms = ms;
        c.pos.x = (float)ms;
        c.seen = ms != 500;
        update(&f, &defaults, &c);
        if (ms < 500) assert(!moves[1] && center[1].x == 0);
    }
    assert(moves[1] == 1 && center[1].x == 499);
    f.now_ms = 550;
    c.seen = 1;
    c.pos.x = 550;
    update(&f, &defaults, &c);
    assert(moves[1] == 1 && center[1].x == 499);
    f.now_ms = 1000;
    c.pos.x = 1000;
    update(&f, &defaults, &c);
    assert(moves[1] == 2 && center[1].x == 1000);
    finish(0);
    puts("PASS external case records the last visible frame and resumes on the next interval");
}

static void test_invalid_positions_and_lost_handle(void) {
    PeoFrameCtx f = {.ped_count=1, .peds={{.ref={2,1}, .slot=2, .incident_id=11}}};
    CrimeContact c = {.state=CRIME_CONTACT_OWNED, .seen=1, .stars=1};
    const PeoVec3 bad[] = {{NAN,1,2}, {1,INFINITY,2}, {1,2,-INFINITY}};
    for (unsigned i = 0; i < 3; ++i) {
        c.pos = bad[i];
        update(&f, &defaults, &c);
        assert(!created);
        f.now_ms += 100;
    }
    c.pos = (PeoVec3){5,6,7};
    update(&f, &defaults, &c);
    assert(created == 1 && alive[1] && !moves[1]);
    for (unsigned i = 0; i < 3; ++i) {
        f.now_ms += 250;
        c.pos = bad[i];
        update(&f, &defaults, &c);
        assert(alive[1] && !moves[1] && !removed && created == 1);
        assert(center[1].x == 5 && center[1].y == 6 && center[1].z == 7);
    }
    f.now_ms += 100;
    c.pos = (PeoVec3){8,9,10};
    update(&f, &defaults, &c);
    assert(moves[1] == 1 && center[1].x == 8);
    alive[1] = 0; /* The game retired the handle during the throttle interval. */
    f.now_ms += 500;
    c.pos.x = 12;
    update(&f, &defaults, &c);
    assert(created == 2 && !removed && alive[2] && center[2].x == 12 && !moves[2]);
    f.now_ms += 499;
    c.pos.x = 14;
    update(&f, &defaults, &c);
    assert(center[2].x == 12 && !moves[2]);
    ++f.now_ms;
    update(&f, &defaults, &c);
    assert(center[2].x == 14 && moves[2] == 1);
    finish(1);
    puts("PASS non-finite coordinates and blue ring replacement after handle loss");
}

static void test_delayed_resize(void) {
    PeoConfig smaller = defaults;
    smaller.crime_blip_radius = 15.f;
    PeoFrameCtx f = {.ped_count=1, .peds={{.ref={2,1}, .slot=2, .incident_id=11}}};
    CrimeContact c = {.state=CRIME_CONTACT_OWNED, .seen=1, .stars=1};
    update(&f, &defaults, &c);
    refuse_remove = 1;
    f.now_ms = 100;
    c.stars = 3;
    update(&f, &smaller, &c);
    assert(!refuse_remove && created == 1 && !removed);
    f.now_ms = 599;
    c.pos.x = 5;
    update(&f, &smaller, &c);
    assert(created == 1 && !removed && center[1].x == 5);
    f.now_ms = 600;
    c.pos.x = 6;
    update(&f, &smaller, &c);
    assert(created == 2 && removed == 1 && !alive[1] && alive[2]);
    assert(center[2].x == 5 && radii[2] == 15.f);
    written[2] = written[1];
    f.now_ms = 1099;
    update(&f, &smaller, &c);
    assert(center[2].x == 6 && moves[2] == 1);
    finish(0);
    puts("PASS delayed radius change keeps one moving ring until removal succeeds");
}

static void test_wanted_counts(void) {
    PeoFrameCtx f = {.ped_count=12, .now_ms=UINT32_MAX-100U};
    CrimeContact c[PEO_MAX_SCANNED_PEDS];
    for (unsigned i = 0; i < PEO_MAX_SCANNED_PEDS; ++i) {
        f.peds[i] = (PeoPedSnap){.slot=i+1, .ref={i+1,1}, .incident_id=91, .wanted_level=3};
        c[i] = (CrimeContact){.state=CRIME_CONTACT_OWNED, .stars=3};
    }
    update(&f, &defaults, c);
    expect_totals(0,0,12,0,0);
    f.ped_count = 18;
    const unsigned levels[] = {1,2,2,2,4,4,5};
    for (unsigned i = 0; i < 7; ++i)
        f.peds[11+i].wanted_level = c[11+i].stars = levels[i];
    f.peds[17].slot = 257; /* Same lookup bucket as the first person. */
    f.peds[17].incident_id = 92;
    c[17].state = CRIME_CONTACT_EXTERNAL;
    update(&f, &defaults, c);
    expect_totals(1,3,11,2,1);
    assert(created == 16 && !removed && crime_search_tracks(17) && crime_search_tracks(257));

    f.ped_count = 19;
    PeoPedSnap saved = f.peds[18];
    f.peds[18] = f.peds[0];
    c[18] = c[0];
    update(&f, &defaults, c);
    expect_totals(1,3,11,2,1);
    f.peds[18] = saved;
    f.ped_count = 16;
    update(&f, &defaults, c);
    expect_totals(1,3,11,2,1);
    f.now_ms += 499;
    closed_incident = 92;
    update(&f, &defaults, c);
    expect_totals(1,3,11,2,0);
    assert(!crime_search_tracks(257) && crime_search_tracks(1));
    closed_incident = 0;
    ++f.now_ms;
    update(&f, &defaults, c);
    expect_totals(1,3,11,1,0);
    assert(!crime_search_tracks(17));

    f.ped_count = 18;
    update(&f, &defaults, c);
    expect_totals(1,3,11,2,1);
    c[16].state = CRIME_CONTACT_HIDE; /* Death or custody beyond the ring cap. */
    c[17].state = CRIME_CONTACT_SKIP;
    ++f.peds[17].ref.hi; /* Slot reassigned. Never inherit another person's grace. */
    update(&f, &defaults, c);
    expect_totals(1,3,11,1,0);
    assert(!crime_search_tracks(17) && !crime_search_tracks(257));
    assert(created == 16 && !removed);

    f.ped_count = PEO_MAX_SCANNED_PEDS;
    for (unsigned i = 0; i < PEO_MAX_SCANNED_PEDS; ++i) {
        c[i].state = CRIME_CONTACT_EXTERNAL;
        f.peds[i].wanted_level = c[i].stars = 5;
    }
    update(&f, &defaults, c);
    expect_totals(0,0,0,0,PEO_MAX_SCANNED_PEDS);
    assert(created == 16 && !removed);
    c[17].state = CRIME_CONTACT_PENDING;
    update(&f, &defaults, c);
    expect_totals(0,0,0,0,PEO_MAX_SCANNED_PEDS-1);
    finish(0);
    assert(!crime_search_tracks(PEO_MAX_SCANNED_PEDS));
    puts("PASS full scan wanted counts independent of ring cap, receipt, grace, reuse and closure");
}

int main(void) {
    test_wanted_counts();
    test_contact_lifecycle();
    test_moving_crew();
    test_small_displacements();
    test_external_last_sight();
    test_invalid_positions_and_lost_handle();
    test_delayed_resize();
}
