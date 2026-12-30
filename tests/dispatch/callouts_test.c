/* Run the real world scheduler, duty board and evidence store against
 * separately clocked physical scenes. The actor harness tests the natives. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "mod_callouts.c"
#include "duty_dispatch.h"
float peo_sqrtf(float x) { return __builtin_sqrtf(x); }

#define R(i) ((PeoEntityRef){(i)+1,17})
#define EMPTY ((PeoEntityRef){0})
static PeoControlPage page;
uint64_t peo_ctrl_page_va;
static PeoFrameCtx frame;
typedef struct {
    int owned, state, steps, started, released, watching, sight, known;
    uint32_t key;
    PeoVec3 point;
} Sim;
static Sim sim[PEO_SCENE_CAP];
static unsigned cursor;
static int mission, hour, joins, occupied, failed, held, route_pin, driver;
static int attempts, started;
#define CURRENT (sim[cursor])

void *peo_memset(void *p, int c, size_t n) { return memset(p,c,n); }
void *peo_memcpy(void *p, const void *src, size_t n) { return memcpy(p,src,n); }
void peo_logf(const char *fmt, ...) {}
int peo_snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap; va_start(ap,fmt); int n=vsnprintf(buf,cap,fmt,ap); va_end(ap); return n;
}
int peo_hud_try_notice(const char *s) { assert(s && *s); return 1; }
int peo_language_chinese(void) { return 1; }
int peo_world_clock(PeoWorldClock *c) { c->hour=hour; return 1; }
int peo_mission_active(void) { return mission; }
int peo_ent_exists(PeoEntityRef r) { return peo_ref_valid(r); }
uint32_t peo_entity_slot(void *p) { return *(unsigned *)p; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) {
    for (int i=0;i<PEO_SCENE_CAP;++i) if (peo_ref_equal(*r,R(i))) return &sim[i].key;
    return NULL;
}
int peo_ent_on_screen(PeoEntityRef r) { return 0; }
int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) { return 0; }
int peo_ped_is_in_any_vehicle(PeoEntityRef r) { return 0; }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef r) { return R(20); }
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef r,int seat) { return R(driver); }
int peo_path_closest_veh_node(PeoVec3 p,PeoVec3 *out,float *h) { return 0; }
float peo_ent_speed(PeoEntityRef r) { return 0; }
int32_t peo_blip_add_radius(uint32_t style,PeoVec3 pos,float radius) { return route_pin=1; }
int peo_blip_exists(int32_t h) { return route_pin && h==route_pin; }
void peo_blip_set_coords(int32_t h, PeoVec3 p) { assert(h==route_pin); }
void peo_blip_add_modifier(int32_t h, uint32_t hash) { assert(h==route_pin); }
void peo_blip_remove(int32_t h) { assert(h==route_pin); route_pin=0; }
PeoEntityRef mod_duty_subject(void) { return held ? R(0) : EMPTY; }
int duty_field_owns(PeoEntityRef r) { return held && peo_ref_equal(r,R(0)); }
int peo_law_has_open_cases(void) { return occupied; }
int peo_law_report_pending(PeoEntityRef r) { return 0; }
int peo_law_duty_case(const PeoPedSnap *p,PeoDutyCase *c) {
    if (!sim[p->ref.lo-1].known) return 0;
    *c=(PeoDutyCase){.visible=1,.dispatched=1,.incident=90+p->slot,
                     .last_seen=p->pos,.last_sight_ms=frame.now_ms};
    return 1;
}
int peo_law_cop_nearby(const PeoFrameCtx *ctx,const PeoPedSnap *p,float radius) {
    return sim[p->ref.lo-1].sight;
}
void callout_scene_select(unsigned i) { assert(i<PEO_SCENE_CAP); cursor=i; }
int callout_scene_available(void) { return !CURRENT.owned; }
int callout_scene_live(void) { return CURRENT.owned && CURRENT.state==1; }
int callout_scene_has_actor(PeoEntityRef r) {
    for (int i=0;i<PEO_SCENE_CAP;++i) if (sim[i].owned && peo_ref_equal(r,R(i))) return 1;
    return 0;
}
int callout_scene_member(PeoEntityRef r) { return CURRENT.owned && peo_ref_equal(r,R(cursor)); }
void callout_scene_impact(const PeoFrameCtx *ctx, PeoEntityRef driver, PeoEntityRef vehicle) {}
int callout_scene_observation(const PeoFrameCtx *ctx,PeoEntityRef r) { return 0; }
uint32_t callout_scene_join_key(const PeoFrameCtx *ctx) { return joins; }
void callout_scene_drain(const PeoFrameCtx *ctx) {}
void callout_scene_reset(const PeoFrameCtx *ctx) {
    if (CURRENT.owned) { CURRENT.owned=0; CURRENT.released++; }
}
int callout_scene_start(const PeoFrameCtx *ctx,int id,PeoVec3 pos,uint32_t seed) {
    assert(!CURRENT.owned && seed && !mission && id>0 && id<CO_COUNT);
    assert(peo_dist_sq(ctx->player_pos,pos)<=10000.f);
    ++attempts;
    if (failed) return 0;
    CURRENT.started++;
    started++;
    CURRENT.owned=1;
    CURRENT.point=pos;
    return 1;
}
void callout_scene_attending(int on) { CURRENT.watching=on; }
int callout_scene_finding(PeoEntityRef r) { return 0; }
int callout_scene_tick(const PeoFrameCtx *ctx,PeoEntityRef controlled) {
    assert(CURRENT.owned);
    if (peo_ref_valid(controlled)) assert(held && cursor==0);
    CURRENT.steps++;
    return CURRENT.state;
}
PeoVec3 callout_scene_point(void) { return CURRENT.point; }
PeoEntityRef callout_scene_target(void) { return R(cursor); }
PeoEntityRef callout_scene_vehicle(PeoEntityRef r) { return R(20); }
int callout_scene_suspect(PeoEntityRef r) { return callout_scene_member(r); }

static void setup(void) {
    mod_callouts_reset(NULL);
    duty_board_reset(NULL);
    duty_evidence_reset();
    memset(sim,0,sizeof(sim));
    memset(&page,0,sizeof(page));
    peo_ctrl_page_va=(uintptr_t)&page;
    peo_config_set_defaults(&page.cfg);
    page.cfg.callout_mask=15;
    page.cfg.callout_min_sec=page.cfg.callout_max_sec=15;
    frame=(PeoFrameCtx){.player_valid=1,.player_ref=R(31),.ped_count=PEO_SCENE_CAP,
                        .now_ms=UINT32_MAX-1100U};
    for (unsigned i=0;i<PEO_SCENE_CAP;++i) {
        sim[i]=(Sim){.key=i+501,.state=1};
        frame.peds[i]=(PeoPedSnap){.ptr=&sim[i].key,.slot=sim[i].key,.ref=R(i),
                                    .pos={15.f+3*i,0,0},.in_vehicle=1};
    }
    attempts=started=mission=occupied=joins=held=route_pin=driver=failed=0;
    hour=14;
}
static void tick(uint32_t delta) {
    frame.now_ms+=delta;
    mod_callouts_tick(&frame);
}
static uint32_t inject(unsigned i,int kind) {
    PeoVec3 point=frame.player_pos;
    point.x+=70.f*i;
    WorldEvent ev=new_event(kind,point,frame.now_ms);
    assert(materialize(&frame,i,&ev));
    return ev.serial;
}
static int32_t *publish(void) {
    PeoPhoneState *phone=&page.tel.phone;
    *phone=(PeoPhoneState){0};
    phone->value[PH_DUTY_ACTIVE]=frame.player_on_duty;
    mod_callouts_publish(&frame,phone);
    if (frame.player_on_duty) duty_board_publish(&frame,phone->value);
    return phone->value;
}
static void catalogue(void) {
    setup();
    int seen[CO_COUNT]={0};
    PeoVec3 point;
    for (unsigned j=0;j<sizeof(dispatch_places)/sizeof(*dispatch_places);++j) {
        const CalloutPlace *p=&dispatch_places[j];
        frame.player_pos=(PeoVec3){p->x,p->y,p->z};
        for (unsigned k=0;k<64;++k) {
            hour=k%2?13:22;
            int id=choose(&frame,1U<<(k%4),0,&point);
            if (id) {
                assert(peo_callouts[id].family==k%4 && id!=CO_PURSUIT_JOIN);
                assert(peo_dist_sq(frame.player_pos,point)<=10000.f);
                seen[id]++;
            }
        }
    }
    for(int id=1;id<CO_COUNT;++id) if(id!=CO_PURSUIT_JOIN) assert(seen[id]);
    occupied=1; joins=300;
    tick(0);
    assert(!frame.player_on_duty && started==1 && local_events[0].info.id==CO_PURSUIT_JOIN);
    tick(4000);
    assert(started==1);
    frame.player_pos.x+=90.f;
    tick(12000);
    assert(started==2 && local_events[1].info.id!=CO_PURSUIT_JOIN);
    puts("PASS 39 autonomous world types, categories, eligible venues, existing pursuit never blocks unrelated events");
}
static void concurrent(void) {
    setup();
    occupied=1;
    frame.player_wanted_level=1;
    frame.active_incidents=3;
    page.cfg.callout_mask=1;
    tick(0);
    tick(14999);
    assert(!started);
    tick(1000);
    assert(started==1 && !publish()[PH_DUTY_OFFER]);
    for(int i=1;i<PEO_SCENE_CAP;++i) {
        frame.player_pos.x+=90.f;
        tick(15000);
    }
    tick(400);
    assert(started==PEO_SCENE_CAP);
    for(unsigned i=0;i<PEO_SCENE_CAP;++i) {
        const PeoCalloutInfo *c=mod_callouts_actor(R(i),sim[i].key);
        assert(c->serial && !c->noticed && !c->accepted && c->stage==2);
        assert(duty_evidence_subject(&frame.peds[i]));
        for(unsigned j=0;j<i;++j) assert(local_events[j].info.serial!=c->serial);
    }
    uint32_t serial=local_events[0].info.serial;
    sim[0].sight=1;
    sim[1].known=1;
    tick(400);
    assert(local_events[0].info.noticed && local_events[1].info.stage==3);
    frame.player_on_duty=1;
    frame.player_wanted_level=0;
    assert(mod_callouts_reply(&frame,serial,1));
    held=1;
    tick(400);
    assert(sim[0].watching && !sim[1].watching);
    sim[1].state=-1;
    tick(400);
    assert(sim[0].owned && !sim[1].owned && sim[2].owned && sim[3].owned);
    frame.player_pos.x+=90.f;
    tick(15000);
    assert(sim[1].started==2 && sim[0].watching && started==5);
    duty_board_reset(&frame);
    frame.player_on_duty=0;
    held=0;
    tick(400);
    assert(sim[0].owned && !sim[0].watching && local_events[0].info.serial==serial);
    frame.mission_suspended=1;
    tick(1);
    for(int i=0;i<PEO_SCENE_CAP;++i) assert(!sim[i].owned);
    assert(!mod_callouts_find(serial)->id);
    puts("PASS concurrent world slots across clock wrap, open LAW cases, player wanted, shifts, failure isolation and slot reuse");
}

static void participation(void) {
    setup();
    tick(0);
    frame.player_on_duty=1;
    duty_board_start(frame.now_ms);
    assert(!publish()[PH_DUTY_OFFER]);
    assert(!duty_board_request(&frame) && !started);
    uint32_t first=inject(0,CO_GANG_CROSSFIRE);
    uint32_t second=inject(1,CO_ACCIDENT);
    sim[0].state=0;
    tick(100);
    assert(!publish()[PH_DUTY_OFFER] && !mod_callouts_reply(&frame,first,1));
    sim[0].state=1;
    tick(400);
    assert(!publish()[PH_DUTY_OFFER]); /* physical, not seen */
    sim[0].known=1;
    sim[1].sight=1;
    tick(400);
    int32_t *v=publish();
    /* 免接单直派模式：发现高优现场大案后直接自动激活并落标，不再停留 20 秒接警倒计时 */
    int token=v[PH_DUTY_EVENT_ACTIVE];
    assert(token && !v[PH_DUTY_OFFER] && v[PH_CALLOUT_ID]==CO_GANG_CROSSFIRE && route_pin && started==2);
    tick(400);
    assert(sim[0].watching && !sim[1].watching);
    assert(duty_board_leave(&frame,token) && !route_pin);
    assert(mod_callouts_find(first)->declined && sim[0].owned && !sim[0].released);
    v=publish();
    int other=v[PH_DUTY_EVENT_ACTIVE];
    assert(other && other!=token && v[PH_CALLOUT_ID]==CO_ACCIDENT && route_pin && started==2);
    tick(400);
    assert(sim[1].watching && !sim[0].watching);
    assert(duty_board_leave(&frame,other) && !route_pin);
    sim[0].state=sim[1].state=2;
    tick(100);
    assert(mod_callouts_find(first)->resolved && mod_callouts_find(second)->resolved);
    assert(sim[0].released==1 && sim[1].released==1 && !publish()[PH_DUTY_EVENT_ACTIVE]);
    tick(5100);
    assert(!mod_callouts_find(first)->id && !mod_callouts_find(second)->id);
    puts("PASS readiness, actual detection before auto-dispatch, leaving and clearance never create or erase actors");
}
static void loss_during_custody(void) {
    setup();
    tick(0);
    frame.player_on_duty=1;
    inject(0,CO_GANG_CROSSFIRE);
    sim[0].known=1;
    tick(400);
    int32_t *v=publish();
    assert(v[PH_DUTY_EVENT_ACTIVE] && route_pin);
    sim[0].state=-1;
    tick(400);
    v[PH_DUTY_SELECTED]=91;
    v[PH_DUTY_FIELD]=DUTY_F_TRANSFER;
    duty_board_publish(&frame,v);
    assert(!route_pin && !duty_board_active() && v[PH_DUTY_SELECTED]==91);
    puts("PASS lost group cannot leave a stale marker or cancel an individual transfer");
}
static void independent_clock(void) {
    setup();
    tick(0);
    frame.player_on_duty=1;
    uint32_t serial=inject(0,CO_ACCIDENT);
    sim[0].sight=1;
    tick(400);
    int active_tok=publish()[PH_DUTY_EVENT_ACTIVE];
    assert(active_tok && route_pin && mod_callouts_find(serial)->accepted);
    assert(duty_board_leave(&frame,active_tok) && !route_pin && sim[0].owned && mod_callouts_find(serial)->declined);
    frame.player_on_duty=0;
    sim[0].state=2;
    tick(100);
    assert(!sim[0].owned);
    setup();
    tick(0);
    failed=1;
    tick(15000);
    assert(!started && attempts==1 && !publish()[PH_DUTY_OFFER]);
    tick(1000);
    assert(attempts==1);
    failed=0;
    tick(3100);
    assert(started==1);
    sim[0].state=0;
    tick(96000);
    assert(sim[0].released==1);
    mission=1; tick(100);
    assert(!generator.timed && !sim[0].owned);
    puts("PASS offer expiry only detaches, setup retries and expiry never fabricate a scene, story protection");
}

static void variety_and_cooldown(void) {
    setup();
    peo_config_set_defaults(&page.cfg);
    tick(0);
    assert(generator.delay>=75000U && generator.delay<=150000U);
    tick(74999);
    assert(!started);
    setup();
    page.cfg.callout_min_sec=20;
    page.cfg.callout_max_sec=50;
    tick(0);
    assert(generator.delay>=20000U && generator.delay<=50000U);

    setup();
    int by_family[4]={0}, count[CO_COUNT]={0};
    PeoVec3 point;
    /* This street has no listed venue nearby. Both ordinary foot scenarios
     * must be reachable along with vehicle incidents and a two-car crash. */
    frame.player_pos=(PeoVec3){12000.f,12000.f,1.f};
    generator.rng=89;
    for (unsigned i=0; i<2000; ++i) {
        int id=choose(&frame,15,0,&point);
        assert(id && id!=CO_PURSUIT_JOIN);
        ++by_family[peo_callouts[id].family];
        ++count[id];
    }
    assert(count[CO_DISTURBANCE] && count[CO_BAG_SNATCH] && count[CO_ROBBERY] && count[CO_ACCIDENT]);
    assert(by_family[CO_SHOOTOUT]<250 && by_family[CO_CRASH]>300 &&
           by_family[CO_FOOT]>500 && by_family[CO_VEHICLE]>500);
    /* Lots of gunfight variants at the same landmark do not buy more draws. */
    frame.player_pos=(PeoVec3){-3092.f,-6616.f,2.f};
    unsigned guns=0;
    for (unsigned i=0; i<2000; ++i) guns+=gun_scene(choose(&frame,15,0,&point));
    assert(guns<280);

    setup();
    tick(0);
    inject(0,CO_GANG_CROSSFIRE);
    tick(300);
    assert(!room_for(CO_PATROL_AMBUSH,frame.now_ms+WORLD_GUN_MS));
    retire(&frame,0,"test");
    assert(!room_for(CO_STREET_CLASH,frame.now_ms+WORLD_GUN_MS-301U));
    assert(room_for(CO_STREET_CLASH,frame.now_ms+WORLD_GUN_MS));
    assert(!quiet_area(CO_DRUNK,frame.player_pos,frame.now_ms+20000U));
    assert(quiet_area(CO_ACCIDENT,frame.player_pos,frame.now_ms+WORLD_AREA_MS));
    assert(!quiet_area(CO_PATROL_AMBUSH,frame.player_pos,frame.now_ms+WORLD_GUN_MS));
    assert(quiet_area(CO_PATROL_AMBUSH,frame.player_pos,frame.now_ms+WORLD_GUN_AREA_MS));

    setup();
    occupied=1; joins=82;
    tick(0);
    assert(started==1);
    sim[0].state=-1;
    joins=0; tick(4000);
    joins=82; tick(4000);
    assert(started==1);
    puts("PASS quiet intervals, venue-independent robbery and fights, family balance, gunfight and area cooldowns, pursuit re-entry");
}

static void identity_and_plate(void) {
    setup(); tick(0);
    uint32_t serial=inject(0,CO_STOLEN);
    tick(400);
    int stars=9;
    driver=1;
    assert(!mod_callouts_plate_crime(&frame,&frame.peds[0],&stars) && stars==0);
    driver=0;
    uint32_t crime=mod_callouts_plate_crime(&frame,&frame.peds[0],&stars);
    assert((!crime && !stars) || (crime==PEO_CRIME_THEFT_VEHICLE && stars==1));
    assert(crime==mod_callouts_plate_crime(&frame,&frame.peds[0],&stars));
    ++sim[0].key;
    assert(!mod_callouts_plate_crime(&frame,&frame.peds[0],&stars));
    assert(!mod_callouts_actor(R(0),sim[0].key)->id);
    frame.player_ref=R(50);
    tick(20);
    assert(!mod_callouts_find(serial)->id);
    puts("PASS autonomous vehicle record, driver, entity generation, actor switch");
}

int main(void) {
    catalogue();
    concurrent();
    participation();
    loss_during_custody();
    independent_clock();
    variety_and_cooldown();
    identity_and_plate();
    return 0;
}
