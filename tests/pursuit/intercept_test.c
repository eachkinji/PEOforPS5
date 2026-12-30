/* An intercept can issue one route and one bounded halt, never take over a
 * second car, keep following an old sighting, or acquire a busy officer. */
#include "pursuit_intercept.h"
#include "mod_pursuit.h"
#include "mod_police_ai.h"
#include "police_assignment.h"
#include "law_events.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>

enum { PLAYER=1, FUGITIVE, COP, TARGET_CAR, PATROL, PASSENGER, OTHER };
#define REF(i) ((PeoEntityRef){(i), 1})
static PeoFrameCtx f;
static PeoConfig cfg;
static int visible, tracked, driver, busy, protected, foreign, rear, front, inactive;
static int routes, chases, halts, sirens, exits, boards, foot_goes, combats, bad_node, node_calls, boarding, available_calls;
static int owned, confirmed, suspect_armed;
static float cruiser_speed, suspect_speed = 10.f, cop_foot_speed = 0.f;
static PeoVec3 witness;
static int identities[10];
static PeoVec3 destination;

void *peo_memset(void *p, int v, size_t n) { return memset(p, v, n); }
float peo_sqrtf(float x) { return sqrtf(x); }
void peo_logf(const char *fmt, ...) {}
int peo_ent_exists(PeoEntityRef ref) { return ref.hi == 1 && ref.lo > 0 && ref.lo < 10; }
void *peo_resolve_entity_ref(const PeoEntityRef *ref) { return &identities[ref->lo]; }
uint32_t peo_entity_slot(void *p) { return (uint32_t)((int *)p - identities); }
int peo_ent_is_dead(PeoEntityRef ref) { return 0; }
int peo_ped_is_fatally_injured(PeoEntityRef ref) { return 0; }
int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef ref) { return inactive == (int)ref.lo; }
int peo_is_suspect_in_arrest_session(uint32_t slot) { return busy == 2; }
int peo_is_cop_in_arrest_session(uint32_t slot) { return busy == 1; }
int mod_police_ai_responding(uint32_t slot) { return busy == 3; }
int mod_police_ai_cop_engaged(PeoEntityRef ref) { return busy == 4; }
int peo_task_can_issue(PeoEntityRef ref) { return busy != 5; }
int peo_ped_is_shooting(PeoEntityRef ref) { return busy == 6; }
PeoSharedArrestSlot g_peo_shared_arrests[PEO_MAX_ARREST_SLOTS];
int peo_ped_is_in_combat(PeoEntityRef ref) { return busy == 7; }
int peo_ped_in_combat_with(PeoEntityRef ped, PeoEntityRef target) { (void)ped; (void)target; return 0; }
int peo_ped_is_arresting_any(PeoEntityRef ref) { return busy == 8; }
int peo_ped_is_fleeing(PeoEntityRef ref) { return ref.lo == FUGITIVE ? (!f.peds[0].in_vehicle) : (busy == 9); }
int peo_ped_is_in_melee(PeoEntityRef ref) { return busy == 10; }
int peo_ped_is_armed(PeoEntityRef ref, int flags) { (void)flags; return ref.lo == FUGITIVE && suspect_armed; }
int peo_ped_is_in_any_vehicle(PeoEntityRef ref) {
    if (ref.lo == FUGITIVE) return f.peds[0].in_vehicle;
    if (ref.lo == COP) return f.peds[1].in_vehicle;
    return ref.lo != PLAYER || protected || (boarding && available_calls >= 2);
}
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef ref) {
    return ref.lo == FUGITIVE ? REF(TARGET_CAR) : REF(PATROL);
}
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef ref, int seat) {
    if (ref.lo == TARGET_CAR) return f.peds[0].in_vehicle ? REF(driver) : (PeoEntityRef){0};
    if (seat < 0) return f.peds[1].in_vehicle ? REF(COP) : (PeoEntityRef){0};
    if (seat == 0 && front) return REF(PASSENGER);
    if (seat > 0 && rear) return REF(OTHER);
    return (PeoEntityRef){0};
}
int peo_veh_seat_free(PeoEntityRef ref, int seat) {
    if (seat < 0) return !f.peds[1].in_vehicle;
    return seat ? !rear : !front;
}
int peo_veh_is_police_ptr(void *p, PeoEntityRef ref) { ++available_calls; return !foreign; }
int peo_veh_seat_count(PeoEntityRef car) { return 4; }
PeoVec3 peo_ent_coords(PeoEntityRef ref) { assert(ref.lo == PATROL); return f.peds[1].pos; }
float peo_ent_speed(PeoEntityRef car) {
    if (car.lo == TARGET_CAR) { assert(confirmed); return suspect_speed; }
    if (car.lo == FUGITIVE) return f.peds[0].in_vehicle ? suspect_speed : 3.f;
    if (car.lo == COP) return cop_foot_speed;
    return cruiser_speed;
}
uint32_t mod_pursuit_active_count(void) { return 1; }
int mod_pursuit_tracking(PeoEntityRef ref, uint32_t id) { return tracked && ref.lo == FUGITIVE; }
int peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t id) { return visible; }
int peo_law_case_owned(PeoEntityRef ref, uint32_t id) { return owned && id == 91; }
int peo_law_response(const PeoPedSnap *p, PeoLawResponse *out) {
    if (confirmed) witness=p->pos;
    *out=(PeoLawResponse){.pos=witness, .reported_ms=12U, .stars=2, .visible=confirmed};
    return owned;
}
int peo_path_closest_veh_node(PeoVec3 p, PeoVec3 *goal, float *heading) {
    ++node_calls;
    *goal = p;
    if (bad_node == 1) goal->z += 6;
    if (bad_node == 2) goal->y += 20;
    return bad_node != 3;
}
void peo_task_veh_drive_to_dest(PeoEntityRef cop, PeoEntityRef car, PeoVec3 dest, float speed, uint32_t style) {
    assert(cop.lo == COP && car.lo == PATROL && speed > 0 && !busy);
    destination = dest;
    ++routes;
}
void peo_task_veh_chase(PeoEntityRef cop, PeoEntityRef target) {
    assert(cop.lo == COP && target.lo == FUGITIVE && !busy);
    ++chases;
}
void peo_task_set_chase_behavior(PeoEntityRef ped, int flag, int enable) {
    assert(ped.lo == COP && flag != 0 && enable == 1);
}
void peo_task_set_chase_ideal_dist(PeoEntityRef ped, float dist) {
    assert(ped.lo == COP && dist > 0.f);
}
void peo_veh_set_cheat_power(PeoEntityRef veh, float mult) {
    assert(veh.lo == PATROL && mult >= 1.f);
}
void peo_veh_modify_top_speed(PeoEntityRef veh, float pct) {
    assert(veh.lo == PATROL && pct >= 0.f);
}
void peo_veh_set_siren_ai(PeoEntityRef car, int on) {
    assert(car.lo == PATROL);
    if (on) ++sirens;
}
void peo_task_leave_any_vehicle(PeoEntityRef ped, int delay_ms, int flags) {
    assert((ped.lo == COP || ped.lo == PASSENGER) && !busy);
    ++exits;
}
void peo_task_enter_vehicle(PeoEntityRef ped, PeoEntityRef veh, int timeout_ms, int seat, float speed, int flag) {
    assert(ped.lo == COP && veh.lo == PATROL && seat == -1);
    ++boards;
}
void peo_task_go_to_entity(PeoEntityRef ped, PeoEntityRef target, int duration_ms, float dist, float speed) {
    assert(ped.lo == COP && target.lo == FUGITIVE && speed >= 3.0f);
    ++foot_goes;
}
void peo_ped_register_target(PeoEntityRef ped, PeoEntityRef target) { (void)ped; (void)target; }
void peo_task_combat_ped(PeoEntityRef ped, PeoEntityRef target) {
    assert(ped.lo == COP && target.lo == FUGITIVE);
    ++combats;
}
void peo_ped_holster(PeoEntityRef ped) { (void)ped; }
void peo_veh_halt(PeoEntityRef car, float dist, int duration) {
    assert(car.lo == PATROL && duration > 0 && !busy && visible);
    ++halts;
}
static void step(uint32_t ms, float x) {
    f.now_ms += ms;
    f.peds[0].pos.x = x;
    police_assignment_begin(&f);
    pursuit_intercept_tick(&f, &cfg);
}
static void start(void) {
    pursuit_intercept_reset();
    police_assignment_reset_foot();
    peo_config_set_defaults(&cfg);
    assert(cfg.pursuit_response_mode == PEO_RESPONSE_ASSISTED);
    cfg.pursuit_response_mode = PEO_RESPONSE_LEGACY;
    visible = tracked = 1;
    owned = confirmed = 1;
    suspect_armed = 0;
    cruiser_speed = 3.f;
    suspect_speed = 10.f;
    cop_foot_speed = 0.f;
    driver = FUGITIVE;
    busy = protected = foreign = rear = front = inactive = bad_node = boarding = 0;
    routes = chases = halts = sirens = exits = boards = foot_goes = combats = node_calls = available_calls = 0;
    f = (PeoFrameCtx){.player_valid=1, .player_ref=REF(PLAYER), .ped_count=2, .cop_count=1,
                      .now_ms=UINT32_MAX-250};
    f.peds[0] = (PeoPedSnap){.ref=REF(FUGITIVE), .slot=FUGITIVE, .ptr=&identities[FUGITIVE],
                             .incident_id=91, .wanted_level=2, .in_vehicle=1};
    f.peds[1] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .ptr=&identities[COP], .is_cop=1,
                             .in_vehicle=1, .pos={58,14,0}};
    step(0, 0);
    step(499, 5);
    assert(!routes && !chases && !node_calls);
}
static void assist_start(void) {
    start();
    cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    f.peds[1].incident_id=91;
    cruiser_speed=0.f;
    step(1,0);
}
static void test_assisted(void) {
    /* 1) Stalled same-incident patrol initiates TASK_VEHICLE_CHASE, switches to
     * bypass when still stuck, and reconnects chase after bypass completes. */
    assist_start();
    for (int i=1; i<=3; ++i) step(500,-5.f*i);
    assert(!chases && !routes);
    step(500,-20.f); /* 2000ms >= RESUME_STOP_MS (1700ms) */
    assert(chases==1 && !routes && sirens==1 && !halts);
    /* Still stalled -> switches to high-speed bypass route, then reconnects chase. */
    for (int i=1; i<=7; ++i) step(500,-30.f-5.f*i);
    assert(routes>=1 && chases==1);
    for (int i=1; i<=7; ++i) step(500,-65.f-5.f*i);
    assert(chases>=2);

    /* 2) Lost sight uses only fixed last-seen position; never cheats with unseen coords. */
    assist_start();
    step(500,-12.f);
    confirmed=visible=0;
    for (int i=0;i<10;++i) step(500,900.f+i);
    assert(routes>=1 && destination.x==-12.f && !chases);
    confirmed=visible=1;
    step(500,0.f);
    step(500,5.f);
    assert(chases==1);

    /* 3) All 18 original safety guards block unauthorized takeover. */
    for (int i=0;i<18;++i) {
        assist_start();
        cfg.pursuit_idle_recruit = 0;
        if (i==0) { confirmed=visible=0; pursuit_intercept_reset(); }
        if (i==1) owned=0;
        if (i==2) f.peds[1].incident_id=99;
        if (i==3) f.duty_car=REF(PATROL);
        if (i==4) cfg.pursuit_stale_reassign=0;
        if (i==5) cruiser_speed=8.f;
        if (i==6) f.player_wanted_level=1;
        if (i==7) rear=1;
        if (i==8) foreign=1;
        if (i==9) busy=1;
        if (i==10) busy=7;
        if (i==11) protected=1;
        if (i==12) driver=OTHER;
        if (i==13) f.peds[0].is_cuffed=1;
        if (i==14) f.duty_buddy=REF(COP);
        if (i==15) cfg.ai_enabled=0;
        if (i==16) f.mission_suspended=1;
        if (i==17) f.peds[0].incident_id=99;
        for (int k=0;k<8;++k) step(500,-8.f*k);
        assert(!routes && !chases && !halts && !node_calls);
    }

    /* 4) Idle patrol recruitment joins active visible pursuit immediately. */
    assist_start();
    f.peds[1].incident_id = PEO_INCIDENT_NONE;
    cruiser_speed = 5.f;
    step(500, -10.f);
    assert(chases == 1 && sirens == 1);

    /* 5) Dismount to foot chase when suspect bails near cruiser, and reboard when driving off. */
    assist_start();
    f.peds[0].in_vehicle = 0;
    f.peds[0].wanted_level = 1;
    f.peds[1].pos = (PeoVec3){10.f, 0.f, 0.f};
    step(500, 0.f);
    assert(exits == 1 && halts == 1);
    f.peds[1].in_vehicle = 0;
    step(500, -10.f);
    assert(foot_goes == 1);
    /* Suspect climbs back into a car and pulls > 32m away -> cop reboards patrol car. */
    f.peds[0].in_vehicle = 1;
    suspect_speed = 15.f;
    step(2500, -50.f);
    assert(boards == 1);
    puts("PASS assisted chase, stall bypass, fixed last sight, 18 safety guards, idle recruit, dismount & reboard");
}
int main(void) {
    test_assisted();
    for (int mode = PEO_RESPONSE_NATIVE; mode <= PEO_RESPONSE_ASSISTED; ++mode) {
        start();
        cfg.pursuit_response_mode = (uint8_t)mode;
        step(1, 6);
        step(500, 12);
        assert(!routes && !halts && !node_calls && !police_assignment_intercepting(REF(COP)));
        start();
        step(1, 6);
        assert(routes == 1);
        cfg.pursuit_response_mode = (uint8_t)mode;
        f.peds[1].pos = destination;
        step(500, 12);
        assert(!halts && !police_assignment_intercepting(REF(COP)));
    }
    /* Reserve both seats. The intercept loses priority as soon as either officer is
     * assigned to custody. No halt may subsequently touch the old patrol. */
    start();
    front = 1;
    f.peds[f.ped_count++] = (PeoPedSnap){.slot=PASSENGER, .ref=REF(PASSENGER),
        .ptr=&identities[PASSENGER], .is_cop=1, .in_vehicle=1};
    step(1, 6);
    assert(routes == 1 && police_assignment_intercepting(REF(COP)) &&
           police_assignment_intercepting(REF(PASSENGER)));
    assert(peo_ref_equal(police_assignment_target(REF(PASSENGER)), REF(FUGITIVE)));
    PeoEntityRef none = {0};
    police_assignment_custody(0, REF(OTHER), REF(PASSENGER), none, none);
    assert(!police_assignment_intercepting(REF(COP)) &&
           peo_ref_equal(police_assignment_target(REF(PASSENGER)), REF(OTHER)));
    f.peds[1].pos = destination;
    step(500, 12);
    assert(!halts && !peo_ref_valid(police_assignment_target(REF(COP))));
    police_assignment_custody(0, none, none, none, none);

    /* A recent foot order survives mounting, but slot reuse must not inherit it. */
    for (int mode = 0; mode < 2; ++mode) {
        start();
        PatrolResponse *previous = police_assignment_last(REF(COP), f.now_ms);
        *previous = (PatrolResponse){
            .cop=REF(COP), .cop_slot=COP, .target=REF(OTHER), .target_slot=OTHER,
            .order=POLICE_COMBAT, .sent_ms=f.now_ms - 100U};
        if (mode) ++previous->cop.hi;
        step(1, 6);
        assert(routes == mode);
    }
    start();
    step(1, 6);
    assert(routes == 1 && destination.x == 54 && !halts);
    step(500, 12);
    assert(routes == 1 && !halts);
    f.peds[1].pos = destination;
    step(500, 18);
    assert(halts == 1 && !police_assignment_intercepting(REF(COP)));
    for (int i = 0; i < 34; ++i) step(500, 24+i*6);
    assert(halts == 1 && routes == 1);
    for (int i = 1; i <= 10; ++i) {
        start();
        busy = i;
        step(1, 6);
        assert(!routes && !halts);
    }
    for (int i = 0; i < 21; ++i) {
        start();
        if (i == 0) f.peds[0].wanted_level = 1;
        if (i == 1) f.peds[1].incident_id = 12;
        if (i == 2) f.peds[0].incident_id++;
        if (i == 3) f.player_wanted_level = 1;
        if (i == 4) cfg.pursuit_idle_recruit = 0;
        if (i == 5) visible = 0;
        if (i == 6) tracked = 0;
        if (i == 7) driver = OTHER;
        if (i == 8) protected = 1;
        if (i == 9) foreign = 1;
        if (i == 10) rear = 1;
        if (i == 11) boarding = 1;
        if (i == 12) f.peds[0].pos.z = 12;
        if (i >= 13 && i <= 15) bad_node = i-12;
        if (i == 16) cfg.vcpd_max_reinforce = 0;
        if (i == 17 || i == 18) {
            front = 1;
            f.peds[f.ped_count++] = (PeoPedSnap){.slot=PASSENGER, .ref=REF(PASSENGER),
                .ptr=&identities[PASSENGER], .is_cop=1, .in_vehicle=1};
            if (i == 17) inactive = PASSENGER;
            else f.duty_buddy = REF(PASSENGER);
        }
        if (i == 19) f.duty_buddy = REF(COP);
        if (i == 20) f.duty_car = REF(PATROL);
        step(1, 6);
        assert(!routes && !halts);
    }
    for (int i = 0; i < 9; ++i) {
        start();
        step(1, 6);
        assert(routes == 1);
        step(500, 12);
        f.peds[1].pos = destination;
        if (i == 0) visible = 0;
        if (i == 1) f.peds[0].incident_id++;
        if (i == 2) f.peds[1].ref.hi++;
        if (i == 3) busy = 1;
        if (i == 4) f.peds[0].pos.y = 7;
        if (i == 5) protected = 1;
        if (i == 6) driver = OTHER;
        if (i == 7) f.mission_suspended = 1;
        step(i == 8 ? 8000 : 500, 18);
        step(500, 24);
        assert(routes == 1 && !halts && !police_assignment_intercepting(REF(COP)));
    }
    puts("PASS visible pursuit intercept, one route, bounded halt, driver/seat, ownership, turns, sight and clock wrap");
}
