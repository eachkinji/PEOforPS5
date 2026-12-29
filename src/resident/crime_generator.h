/* Private world scheduler. No duty, menu, radio or dispatch-board input.
 * The background records have a place, seed and lifetime, never a fake ped,
 * LAW handle or unverified incident that could reach a player's assignment. */
#pragma once
#include "callout_places.h"

enum {
    WORLD_DISTANT_CAP = 6, WORLD_CELL_MS = 1000, WORLD_RETRY_MS = 4000,
    WORLD_AREA_MS = 150000, WORLD_GUN_MS = 360000, WORLD_GUN_AREA_MS = 720000
};
typedef struct {
    uint32_t serial, seed, began, duration;
    PeoVec3 origin;
    uint8_t id;
} WorldEvent;

typedef struct {
    PeoCalloutInfo info;
    uint32_t started, sampled, finished;
    int sampled_once;
} LocalEvent;

static LocalEvent local_events[PEO_SCENE_CAP];
static WorldEvent distant[WORLD_DISTANT_CAP];
typedef struct {
    PeoVec3 point;
    uint32_t began;
    int id;
} WorldHistory;
static struct {
    uint32_t rng, serial, last, delay, cells_ms, district_ms, join_ms, start_ms;
    WorldHistory recent[8], gun;
    uint32_t join_keys[4];
    uint8_t cursor, join_cursor, timed, cells, district, joined, started;
    PeoEntityRef player;
} generator;

static uint32_t draw(uint32_t range) {
    generator.rng = generator.rng * 1664525U + 1013904223U;
    return (generator.rng >> 8) % range;
}

static int category_on(unsigned mask, int id) {
    return id > CO_NONE && id < CO_COUNT && (mask & (1U << peo_callouts[id].family));
}

static int free_slot(void) {
    for (unsigned i = 0; i < PEO_SCENE_CAP; ++i) {
        if (local_events[i].info.serial) continue;
        callout_scene_select(i);
        if (callout_scene_available()) return (int)i;
    }
    return -1;
}

static int place_free(PeoVec3 point, int remote) {
    for (unsigned i = 0; i < PEO_SCENE_CAP; ++i) {
        const PeoCalloutInfo *c = &local_events[i].info;
        if (c->id && !c->resolved && peo_dist_sq(c->point, point) < 34.f*34.f) return 0;
    }
    if (remote) for (unsigned i = 0; i < WORLD_DISTANT_CAP; ++i)
        if (distant[i].id && peo_dist_sq(distant[i].origin, point) < 75.f*75.f) return 0;
    return 1;
}

static int gun_scene(int id) {
    return peo_callouts[id].family==CO_SHOOTOUT || id==CO_SHOOTER;
}

static int room_for(int id, uint32_t now) {
    int heavy=gun_scene(id);
    if (heavy && generator.gun.id && now-generator.gun.began<WORLD_GUN_MS) return 0;
    for (unsigned i = 0; i < PEO_SCENE_CAP; ++i) {
        const PeoCalloutInfo *c = &local_events[i].info;
        if (!c->id || c->resolved || c->id==CO_PURSUIT_JOIN) continue;
        if (c->id==id || c->stage==1 || (heavy && gun_scene(c->id))) return 0;
    }
    return 1;
}

/* Check the final actor/node position, not just the chosen map marker.
 * The dedicated gun history survives rotation through many lighter calls. */
static int quiet_area(int id, PeoVec3 point, uint32_t now) {
    if (!place_free(point,0)) return 0;
    if (gun_scene(id) && generator.gun.id && now-generator.gun.began<WORLD_GUN_AREA_MS &&
        peo_dist_sq(generator.gun.point,point)<180.f*180.f) return 0;
    for (unsigned i=0; i<8; ++i) {
        const WorldHistory *h=&generator.recent[i];
        if (h->id && now-h->began<WORLD_AREA_MS && peo_dist_sq(h->point,point)<60.f*60.f)
            return 0;
    }
    return 1;
}

/* Near and distant draws use the same catalogue, weights and time of day.
 * Every venue-dependent type can occur in either zone. A pursuit assist is
 * a join to a real fleeing driver and has a separate deduplication key. */
static int choose(const PeoFrameCtx *ctx, unsigned mask, int remote, PeoVec3 *goal) {
    const CalloutPlace *places[6] = {0};
    unsigned counts[6] = {0};
    for (unsigned i = 0; i < sizeof(dispatch_places)/sizeof(*dispatch_places); ++i) {
        const CalloutPlace *p = &dispatch_places[i];
        PeoVec3 pos = {p->x,p->y,p->z};
        float d = peo_dist_sq(ctx->player_pos, pos);
        if (remote ? !(d > 120.f*120.f && d <= 1500.f*1500.f) : !(d <= 100.f*100.f)) continue;
        if (!place_free(pos,remote)) continue;
        for (int j = 0; j < 6; ++j)
            if (p->type == (1 << j) && !draw(++counts[j])) places[j] = p;
    }
    PeoWorldClock clock;
    int night = peo_world_clock(&clock) && (clock.hour < 6 || clock.hour >= 20);
    /* Sample a family, then a scenario. Extra gunfight variants should not
     * outvote two collision scenarios. A street fight or a bag snatch can
     * also happen on an ordinary street without a matching shop marker. */
    int choices[4]={0};
    PeoVec3 points[4];
    unsigned totals[4]={0};
    for (int id = 1; id < CO_COUNT; ++id) {
        const PeoCalloutDef *def = &peo_callouts[id];
        if (id == CO_PURSUIT_JOIN || !category_on(mask,id) ||
            (!remote && !room_for(id,ctx->now_ms))) continue;
        const CalloutPlace *venue = NULL;
        unsigned n = 0;
        for (int j = 0; j < 6; ++j)
            if (places[j] && (def->place & (1 << j)) && !draw(++n)) venue = places[j];
        if (!venue && (remote || (def->place && id!=CO_BAG_SNATCH && id!=CO_DISTURBANCE))) continue;
        unsigned weight = night ? def->night : def->weight;
        for (unsigned k=0; k<8; ++k)
            if (generator.recent[k].id==id && ctx->now_ms-generator.recent[k].began<480000U)
                weight=1;
        unsigned family=def->family;
        if (!weight) continue;
        totals[family]+=weight;
        if (draw(totals[family])>=weight) continue;
        choices[family]=id;
        points[family]=venue ? (PeoVec3){venue->x,venue->y,venue->z} : ctx->player_pos;
    }
    static const unsigned share[4]={36,34,22,8};
    const WorldHistory *last=&generator.recent[(generator.cursor+7)%8];
    int chosen=0;
    unsigned total=0;
    for (unsigned family=0; family<4; ++family) {
        if (!choices[family]) continue;
        unsigned weight=share[family];
        if (last->id && peo_callouts[last->id].family==family &&
            ctx->now_ms-last->began<300000U) weight/=4;
        if (!weight) continue;
        total += weight;
        if (draw(total) >= weight) continue;
        chosen=choices[family];
        *goal=points[family];
    }
    return chosen;
}

static WorldEvent new_event(int id, PeoVec3 origin, uint32_t now) {
    if (!++generator.serial) ++generator.serial;
    return (WorldEvent){.id=(uint8_t)id,.origin=origin,.seed=draw(0xffffffU)+1,
                        .serial=generator.serial,.began=now,.duration=60000U+draw(60001U)};
}

static int materialize(const PeoFrameCtx *ctx, int slot, const WorldEvent *ev) {
    callout_scene_select((unsigned)slot);
    if (!callout_scene_available() || !callout_scene_start(ctx,ev->id,ev->origin,ev->seed)) return 0;
    PeoVec3 origin = callout_scene_point();
    if (ev->id!=CO_PURSUIT_JOIN) {
        if (!quiet_area(ev->id,origin,ctx->now_ms)) {
            callout_scene_reset(ctx);
            return 0;
        }
        WorldHistory h={origin,ctx->now_ms,ev->id};
        generator.recent[generator.cursor++%8]=h;
        if (gun_scene(ev->id)) generator.gun=h;
    }
    local_events[slot] = (LocalEvent){.started=ctx->now_ms,
        .info={.id=ev->id,.stage=1,.serial=ev->serial,.seed=ev->seed,.point=origin}};
    generator.start_ms=ctx->now_ms;
    generator.started=1;
    peo_logf("[World] started no=%u kind=%d slot=%d age=%u t=%u area=%d/%d", ev->serial,ev->id,slot,
             ctx->now_ms-ev->began,ctx->now_ms,(int)(origin.x/60.f),(int)(origin.y/60.f));
    return 1;
}

/* Outside streaming distance there is no reliable actor or witness. Expire
 * these short-lived opportunities on world time, including during a shift,
 * without manufacturing remote crimes, sightings, rewards or police units. */
static void update_district(const PeoFrameCtx *ctx, unsigned mask, unsigned seconds) {
    uint32_t now = ctx->now_ms;
    int empty = -1;
    for (int i=0; i<WORLD_DISTANT_CAP; ++i) {
        WorldEvent *e = &distant[i];
        if (e->id && (!category_on(mask,e->id) || now-e->began >= e->duration ||
                      peo_dist_sq(ctx->player_pos,e->origin) > 2000.f*2000.f)) *e = (WorldEvent){0};
        if (!e->id) empty = i;
    }
    if (empty < 0 || (generator.district && now-generator.district_ms < seconds*1000U)) return;
    generator.district=1;
    generator.district_ms=now;
    PeoVec3 goal;
    int id=choose(ctx,mask,1,&goal);
    if (id) distant[empty]=new_event(id,goal,now);
}

static void generate(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    uint32_t now=ctx->now_ms;
    unsigned low=cfg->callout_min_sec, high=cfg->callout_max_sec, mask=cfg->callout_mask;
    if (low<15 || high<low || high>3600) { low=75; high=150; }
    if (!generator.timed) {
        generator.timed=1;
        generator.last=now;
        generator.delay=(low+draw(high-low+1))*1000U;
    }
    if (generator.cells && now-generator.cells_ms < WORLD_CELL_MS) return;
    generator.cells=1;
    generator.cells_ms=now;
    update_district(ctx,mask,low);
    /* A previous start can still be completing its async spawn. Bound the
     * creation budget independently of frame rate, player or radio actions. */
    if (generator.started && now-generator.start_ms < 3500U) return;
    int slot=free_slot();
    if (slot<0) return;
    if ((mask & 1) && (!generator.joined || now-generator.join_ms>=3500U)) {
        generator.joined=1;
        generator.join_ms=now;
        uint32_t key=peo_law_has_open_cases() ? callout_scene_join_key(ctx) : 0;
        for (unsigned i=0; i<4; ++i)
            if (generator.join_keys[i]==key) key=0;
        if (key) {
            WorldEvent ev=new_event(CO_PURSUIT_JOIN,ctx->player_pos,now);
            if (materialize(ctx,slot,&ev)) {
                generator.join_keys[generator.join_cursor++%4]=key;
                return;
            }
        }
    }
    if (now-generator.last < generator.delay) return;
    generator.last=now;
    generator.delay=WORLD_RETRY_MS;
    for (unsigned i=0; i<WORLD_DISTANT_CAP; ++i) {
        WorldEvent *e=&distant[i];
        if (!e->id || peo_dist_sq(ctx->player_pos,e->origin)>100.f*100.f ||
            !room_for(e->id,now) || !quiet_area(e->id,e->origin,now)) continue;
        int started=materialize(ctx,slot,e);
        *e=(WorldEvent){0};
        if (started) generator.delay=(low+draw(high-low+1))*1000U;
        return;
    }
    PeoVec3 goal;
    int id=choose(ctx,mask,0,&goal);
    if (!id) return;
    WorldEvent ev=new_event(id,goal,now);
    if (materialize(ctx,slot,&ev)) generator.delay=(low+draw(high-low+1))*1000U;
}
