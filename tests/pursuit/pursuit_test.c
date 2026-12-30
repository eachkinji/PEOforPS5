/* Exercise the real pursuit state machine with independently observed driver and seat replies. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "law_events.h"

static PeoFrameCtx frame;
static PeoControlPage page;
static const PeoEntityRef car = {11, 22}, npc = {33, 44}, patrol = {42, 43};
static const PeoVec3 parked = {86, 49, 5};
static struct {
    _Alignas(16) uint64_t padding;
    uintptr_t owner;
    int no_car, wrecked, replaced_slot_on_raise, exit_on_start;
    int drives, flees, temp_actions, veh_exits, foot_runs;
    int owned, closed, clears, starts, active_ticks, reinforces, raises, stars, replaced_on_raise;
    int ignored_raises, searching;
    int fleeing, spotted, ragdoll, incapacitated, dead, arrested, combat, shooting, is_gang;
    int task_busy, taken_on_dispatch, seat_unreadable, dispatch_deferred;
    int patrols, patrol_checks, allow, unverified;
    PeoDownRecovery recovery;
    uint32_t incident, slot;
    float speed, car_speed, drive_speed;
    PeoVec3 current, flee_origin;
    PeoEntityRef seat, riding;
} sim;

void peo_task_veh_drive_wander(PeoEntityRef ref, PeoEntityRef vehicle, float speed, int style) {
    assert(peo_ref_equal(sim.seat, ref) && peo_ref_equal(sim.riding, vehicle));
    sim.drive_speed = speed;
    ++sim.drives;
}
void peo_task_veh_flee_coord(PeoEntityRef ref, PeoEntityRef vehicle, PeoVec3 pos, float speed) {
    assert(peo_ref_equal(sim.seat, ref) && peo_ref_equal(sim.riding, vehicle));
    sim.drive_speed = speed;
    sim.flee_origin = pos;
    ++sim.drives;
    ++sim.flees;
}
void peo_task_veh_temp_action(PeoEntityRef ref, PeoEntityRef vehicle, int action, int time_ms) {
    assert(peo_ref_equal(sim.seat, ref) && peo_ref_equal(sim.riding, vehicle) && time_ms > 0);
    ++sim.temp_actions;
}
void peo_task_leave_any_vehicle(PeoEntityRef ref, int delay_ms, int flags) {
    assert(peo_ref_equal(npc, ref));
    ++sim.veh_exits;
}
void peo_task_gang_run_to(PeoEntityRef ref, PeoVec3 dest) {
    assert(peo_ref_equal(npc, ref));
    (void)dest;
    ++sim.foot_runs;
}
void peo_task_flee_ped(PeoEntityRef ref, PeoEntityRef threat, int flee_type, int time_ms) {
    assert(peo_ref_equal(npc, ref) && peo_ref_valid(threat) && time_ms > 0);
    (void)flee_type;
    ++sim.foot_runs;
}
void peo_task_set_drive_cruise_speed(PeoEntityRef ped, float speed) {
    assert(peo_ref_equal(npc, ped) && speed > 0.f);
}
void peo_task_set_drive_style(PeoEntityRef ped, uint32_t style) {
    assert(peo_ref_equal(npc, ped) && style != 0U);
}
void peo_ped_set_driver_ability(PeoEntityRef ped, float v) { (void)ped; (void)v; }
void peo_ped_set_driver_aggr(PeoEntityRef ped, float v) { (void)ped; (void)v; }
void peo_veh_set_cheat_power(PeoEntityRef veh, float mult) {
    assert(peo_ref_equal(car, veh) && mult >= 1.f);
}
void peo_veh_modify_top_speed(PeoEntityRef veh, float pct) {
    assert(peo_ref_equal(car, veh) && pct >= 0.f);
}
static float sim_engine_hp = 1000.f;
float peo_veh_get_engine_health(PeoEntityRef veh) {
    assert(peo_ref_equal(car, veh));
    return sim_engine_hp;
}
float peo_sqrtf(float x) { return sqrtf(x); }
static PeoEntityRef occupied_seat(void) {
    assert(!sim.wrecked && !sim.no_car);
    if (sim.seat_unreadable) return (PeoEntityRef){0};
    return sim.seat;
}
int peo_law_pursuit_dispatch(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                             uint32_t id, int initial) {
    assert(ctx == &frame && peo_ref_equal(ref, npc) && id == sim.incident && sim.spotted);
    if (!initial) {
        ++sim.reinforces;
        return !sim.dispatch_deferred;
    }
    ++sim.starts;
    if (sim.exit_on_start) sim.seat = (PeoEntityRef){0};
    if (sim.taken_on_dispatch) sim.arrested = 1;
    return !sim.dispatch_deferred;
}

int peo_law_case_owned(PeoEntityRef ref, uint32_t id) {
    return sim.owned && peo_ref_equal(ref, npc) && id == 15;
}
int peo_law_patrol_count(const PeoFrameCtx *ctx, const PeoPedSnap *suspect, PeoVec3 pos, float radius) {
    assert(ctx == &frame && suspect->slot == sim.slot && peo_ref_equal(suspect->ref, npc));
    assert(suspect->incident_id == sim.incident && radius == 85.f && sim.spotted && !sim.arrested);
    ++sim.patrol_checks;
    return sim.patrols;
}
int peo_law_support_due(const PeoFrameCtx *ctx, const PeoPedSnap *p, uint32_t first_ms,
                         uint32_t repeat_ms, int *standby) {
    return 0; /* exercised against the actual dispatch ledger in tests/law/pursuit_cases.h */
}
int peo_law_case_closed(PeoEntityRef ref, uint32_t id) {
    return sim.closed && peo_ref_equal(ref, npc) && id == 15;
}
int peo_law_searching(PeoEntityRef ref, uint32_t id) {
    return page.cfg.law_last_seen_search && sim.searching && peo_law_case_owned(ref, id);
}
int peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t id) {
    assert(ctx == &frame && peo_ref_equal(ref, npc) && id == sim.incident);
    return sim.spotted && !peo_law_searching(ref, id);
}
int peo_law_response(const PeoPedSnap *p, PeoLawResponse *out) {
    *out=(PeoLawResponse){.visible=!sim.unverified && sim.spotted, .pos=sim.current};
    return sim.owned;
}
void peo_law_pursuit_active(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t id) {
    assert(ctx == &frame && peo_ref_equal(ref, npc) && id == sim.incident && !sim.closed);
    ++sim.active_ticks;
}
int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    assert(ctx == &frame && peo_ref_equal(ref, npc));
    return sim.incapacitated;
}
void peo_law_clear(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    assert(ctx == &frame && !sim.closed && peo_law_case_owned(ref, sim.incident));
    ++sim.clears;
    sim.closed = 1; /* Delayed engine response leaves the original stars visible. */
}
void peo_raise_wanted(void *ptr, int level) {
    assert(ptr == &sim && !sim.closed && level > sim.stars && !sim.incapacitated);
    ++sim.raises;
    if (sim.raises > sim.ignored_raises) sim.stars = level;
    if (sim.replaced_on_raise) ++sim.incident;
    if (sim.replaced_slot_on_raise) ++sim.slot;
}

#define peo_ctrl() (&page)
#define peo_memset memset
#define peo_logf(...) ((void)0)
#define peo_rand_range(a,b) (((a)+(b))/2)
#define peo_ent_coords(ref) (peo_ref_equal(ref, car) ? parked : sim.current)
#define peo_ent_exists(ref) (peo_ref_equal((ref), npc) || peo_ref_equal((ref), patrol) || \
                             (peo_ref_equal((ref), car) && !sim.no_car))
#define peo_veh_ped_in_seat(ref,index) occupied_seat()
#define peo_ped_is_in_any_vehicle(ref) peo_ref_valid(sim.riding)
#define peo_ped_get_vehicle(ref) sim.riding
#define peo_resolve_entity_ref(ref) ((void *)&sim)
#define peo_entity_slot(ptr) sim.slot
#define peo_is_virtual_anchor_slot(slot) 0
#define peo_is_gang_member_slot(s) (sim.is_gang && (s) == sim.slot)
#define peo_is_suspect_in_arrest_session(slot) sim.arrested
#define peo_get_c4a(slot) (&sim)
#define peo_c4a_get_incident_id(ptr) ((void)(ptr), sim.incident)
#define peo_c4a_get_wanted_level(ptr) ((void)(ptr), sim.stars)
#define peo_law_eligible(p) (!sim.arrested && !(p)->is_dead)
#define peo_ent_is_dead(ref) (peo_ref_equal(ref, car) ? sim.wrecked : sim.dead)
#define peo_ent_speed(ref) (peo_ref_equal(ref, car) ? sim.car_speed : sim.speed)
#define peo_ped_is_in_combat(ref) sim.combat
#define peo_ped_is_shooting(ref) sim.shooting
#define peo_task_can_issue(actor) (!sim.task_busy)
#define peo_ped_is_cop_fast(ptr,ref) 0
#define peo_ped_is_stunned(ref) 0
#define peo_ped_down_recovery(ctx,ref) sim.recovery
#define peo_ped_is_armed(ref,mask) 0
#define peo_ped_was_knocked_out(ref) 0
#define peo_ped_is_ragdoll(ref) sim.ragdoll
#define peo_ped_is_fleeing(ref) sim.fleeing
#define peo_ped_is_fatally_injured(ref) 0
#define peo_ped_is_cuffed(ref) 0
#define peo_ped_is_being_arrested(ref) 0
#include "mod_pursuit.c"
/* Progress attribution is exercised against real modules in the law integration suite. */
void patrol_progress_reset(void) {}
void patrol_progress_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {}
int patrol_progress_allow(const PeoFrameCtx *ctx, const PeoPedSnap *p) { return sim.allow; }

static void reset(void) {
    mod_pursuit_init();
    memset(&sim, 0, sizeof(sim));
    sim.owner = (uintptr_t)&sim | 5U;
    memset(&frame, 0, sizeof(frame));
    peo_config_set_defaults(&page.cfg);
    page.cfg.pursuit_response_mode = PEO_RESPONSE_LEGACY;
    frame.player_valid = 1;
    frame.player_ref = (PeoEntityRef){1, 5};
    frame.player_pos = (PeoVec3){100, 50, 5};
    frame.now_ms = UINT32_MAX - 200U;
    sim.stars = 2;
    sim.slot = 9U;
    sim.incident = 15;
    sim.current = parked;
    sim.speed = 10.0f;
    sim.fleeing = 1;
    sim.spotted = 1;
}
static void tick(uint32_t delta) {
    frame.now_ms += delta;
    mod_pursuit_tick(&frame);
}
static void setup_one_star(int owned) {
    reset();
    page.cfg.pursuit_legacy_timing = 1;
    sim.stars = 1;
    sim.owned = owned;
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref = npc, .ptr = &sim, .slot = 9U, .pos = sim.current,
                                 .incident_id = sim.incident, .wanted_level = 1};
}
static void track_one_star(int owned) {
    setup_one_star(owned);
    tick(0);
    assert(sim.starts == 1 && mod_pursuit_active_count() == 1);
}

static void setup_driver(int stars) {
    setup_one_star(1);
    sim.stars = frame.peds[0].wanted_level = stars;
    sim.riding = car;
    sim.seat = npc;
    sim.car_speed = 10.f;
    frame.peds[0].in_vehicle = 1;
}

static void test_driver_lifetime(void) {
    for (int i = 0; i < 8; ++i) {
        setup_driver(2);
        sim.exit_on_start = i == 0;
        tick(250);
        if (i == 0) assert(!sim.drives && !mod_pursuit_active_count());
        else assert(sim.drives == 1 && mod_pursuit_active_count());
        if (i == 1) frame.mission_suspended = 1;
        if (i == 2) page.cfg.pursuit_enabled = 0;
        if (i == 3) frame.player_valid = 0;
        if (i == 4) sim.wrecked = 1;
        if (i == 5) sim.replaced_slot_on_raise = 1;
        if (i == 6) frame.partner_ref = npc;
        if (i == 7) frame.player_ref = (PeoEntityRef){55, 66};
        frame.ped_count = 0;
        tick(60000);
        if (i == 1) assert(find_track(npc)->paused == SUSPENDED);
        else assert(!mod_pursuit_active_count());
        assert(!sim.reinforces && sim.drives <= 1);
        mod_pursuit_shutdown(&frame);
        assert(!mod_pursuit_active_count());
    }
    puts("PASS pursuit driver, stale slot, wreck, world change and cancellation");
}

static void test_dispatch(void) {
    setup_driver(3);
    page.cfg.pursuit_legacy_timing = 0;
    tick(250);
    assert(sim.drives == 1 && mod_pursuit_active_count() == 1);
    frame.ped_count = 0; /* live driver, temporarily absent from the patrol sample */
    for (int i = 0; i < 156; ++i) tick(250);
    assert(sim.reinforces == 2 && !sim.raises && sim.drives == 1);
    sim.closed = 1;
    tick(250);
    assert(!mod_pursuit_active_count());
}
static void test_changed_component_owner(void) {
    setup_one_star(1);
    sim.owner = (uintptr_t)&page;
    tick(0);
    assert(!sim.starts && !mod_pursuit_active_count());
    sim.owner = (uintptr_t)&sim | 2U;
    tick(250);
    assert(sim.starts == 1 && mod_pursuit_active_count() == 1);
    sim.owner = 0;
    tick(250);
    assert(!mod_pursuit_active_count() && !sim.clears && !sim.raises && !sim.reinforces);
    puts("PASS no pursuit, write or cleanup on a mismatched component owner");
}

static void test_search_visibility(void) {
    /* A moving suspect near the player must first be seen by police. */
    setup_one_star(1);
    sim.searching = 1;
    tick(0); tick(60000);
    assert(!sim.starts && !mod_pursuit_active_count() && !sim.reinforces && !sim.raises);
    sim.searching = 0;
    tick(250); tick(59000);
    assert(sim.starts == 1 && sim.reinforces == 1 && sim.active_ticks == 1);
    /* A different vehicle during search must not cause another escape task. */
    sim.searching = 1;
    sim.seat = npc;
    sim.riding = car;
    tick(1000); tick(14000);
    assert(!sim.drives && !sim.raises && sim.reinforces == 1 && sim.active_ticks == 1);
    assert(find_track(npc)->elapsed_ms == 59000);
    sim.searching = 0;
    tick(250); tick(750);
    assert(sim.drives == 1 && !sim.raises && find_track(npc)->elapsed_ms == 59750);
    sim.ignored_raises = 1;
    tick(250);
    assert(sim.raises == 1 && sim.reinforces == 2 && sim.stars == 1);
    /* No promotion retry during a second search or on its first visible tick. */
    sim.searching = 1;
    tick(250); tick(5000);
    sim.searching = 0;
    tick(250); tick(750);
    assert(sim.raises == 1 && sim.reinforces == 2 && sim.drives == 1 && !sim.clears);
    tick(250);
    assert(sim.raises == 2 && sim.stars == 3 && sim.reinforces == 2);

    /* A search for the old incident does not hide a newly spotted suspect. */
    setup_one_star(1);
    sim.searching = 1;
    sim.incident = frame.peds[0].incident_id = 16;
    tick(0);
    assert(sim.starts == 1 && mod_pursuit_active_count() == 1);
    puts("PASS search blocks new pursuit, escape tasks, promotion and retries until sighting");
}

static void test_police_sight_required(void) {
    for (int owned = 0; owned <= 1; ++owned) {
        for (int search = 0; search <= 1; ++search) {
            setup_one_star(owned);
            page.cfg.law_last_seen_search = search;
            /* Following a fleeing suspect cannot start a chase, even at point-blank range. */
            frame.player_pos = sim.current;
            sim.spotted = 0;
            tick(0); tick(60000);
            assert(!mod_pursuit_active_count() && !sim.starts && !sim.active_ticks);
            assert(!sim.raises && !sim.reinforces && !sim.clears);

            /* An officer can start and sustain pursuit far from the player. */
            frame.player_pos.x += 500.f;
            sim.spotted = 1;
            tick(250); tick(59000);
            assert(sim.starts == 1 && sim.reinforces == 1 && sim.active_ticks == 1);
            assert(find_track(npc)->elapsed_ms == 59000);
            frame.player_pos = sim.current;
            sim.spotted = 0;
            tick(250); tick(10000);
            assert(!sim.raises && sim.reinforces == 1 && sim.active_ticks == 1);
            assert(find_track(npc)->elapsed_ms == 59000);
            sim.spotted = 1;
            tick(250); tick(750);
            assert(!sim.raises && find_track(npc)->elapsed_ms == 59750);
            tick(250);
            assert(sim.raises == 1 && sim.stars == 3 && sim.reinforces == 2);

            /* No blind restart after timeout. Only the owner may clear the incident. */
            sim.spotted = 0;
            tick(250); tick(15000); tick(250); tick(120000);
            assert(!mod_pursuit_active_count() && sim.starts == 1 && sim.clears == owned);
            assert(sim.raises == 1 && sim.reinforces == 2);
        }
    }
    puts("PASS police sight required for owned and external pursuit, promotion, backup and expiry");
}

static void test_search_expiry(void) {
    for (int combat = 0; combat <= 1; ++combat) {
        track_one_star(1);
        sim.combat = combat;
        sim.searching = 1;
        tick(250); tick(10000);
        frame.mission_suspended = 1;
        tick(60000);
        frame.mission_suspended = 0;
        tick(60000); tick(4750);
        assert(mod_pursuit_active_count() == 1 && !sim.clears && !sim.active_ticks);
        tick(250); tick(250); tick(60000);
        /* Combat keeps the original incident open, but cannot restart a blind chase. */
        assert(!mod_pursuit_active_count() && sim.starts == 1 && sim.clears == !combat);
        assert(!sim.reinforces && !sim.raises);
    }
    setup_driver(2);
    sim.searching = 1;
    tick(250); tick(15000);
    assert(!sim.drives && !sim.starts && !sim.active_ticks && !sim.reinforces && !sim.raises);
    puts("PASS search timeout, mission suspension, open combat and no blind driver orders");
}

static void test_stop_pursuit(void) {
    /* Stale fleeing cannot advance a stationary pursuit. Release the track
     * while leaving a visible suspect's case open for the arrest module. */
    for (int owned = 0; owned <= 1; ++owned) {
        track_one_star(owned);
        sim.speed = 0.f;
        tick(250); tick(14750);
        assert(!sim.clears && mod_pursuit_active_count() == 1);
        tick(250); tick(45000); tick(120000); tick(120000);
        assert(!mod_pursuit_active_count() && !sim.reinforces && !sim.raises);
        assert(sim.starts == 1 && !sim.clears && !sim.closed);
        sim.speed = 3.f;
        tick(250);
        assert(sim.starts == 2 && mod_pursuit_active_count() == 1);
        track_one_star(owned);
        sim.incapacitated = 1;
        tick(60000); tick(120000);
        assert(sim.clears == owned && !sim.raises && !sim.reinforces && !mod_pursuit_active_count());
        track_one_star(owned);
        sim.dead = 1; tick(250); tick(250);
        assert(sim.clears == owned && !mod_pursuit_active_count());
    }
    track_one_star(1);
    page.cfg.law_last_seen_search = 0;
    sim.spotted = 0;
    sim.current.x = frame.peds[0].pos.x = frame.player_pos.x + 300.f;
    tick(250); tick(15000); tick(250);
    assert(sim.clears == 1 && sim.starts == 1 && !mod_pursuit_active_count());
    track_one_star(1);
    sim.current.x = frame.peds[0].pos.x = frame.player_pos.x + 300.f;
    sim.spotted = 1; tick(250); tick(15000);
    assert(!sim.clears && mod_pursuit_active_count() == 1);
    track_one_star(1);
    sim.speed = 0.f;
    sim.combat = 1;
    tick(250); tick(15000);
    assert(!sim.clears && !mod_pursuit_active_count());

    /* Seeing a stopped suspect breaks the search streak even without movement.
     * Losing sight again starts a full independent search window. */
    track_one_star(1);
    sim.spotted = 0;
    tick(250); tick(14750);
    sim.spotted = 1;
    sim.speed = 0.f;
    tick(250); tick(14750);
    assert(!sim.clears && mod_pursuit_active_count() == 1 && !find_track(npc)->lost_ms);
    sim.spotted = 0;
    tick(250); tick(14750);
    assert(!sim.clears && mod_pursuit_active_count() == 1 && !find_track(npc)->stopped_ms);
    tick(250);
    assert(sim.clears == 1 && !mod_pursuit_active_count() && !sim.raises && !sim.reinforces);
    puts("PASS visible stop, fresh search after sighting, incapacitation and owned case isolation");
}

static void test_case_assignment(void) {
    track_one_star(1);
    sim.incident = frame.peds[0].incident_id = PEO_INCIDENT_NONE;
    tick(250); tick(60000);
    assert(sim.starts == 1 && !sim.raises && !sim.reinforces && !mod_pursuit_active_count());
    for (int assign = 0; assign < 2; ++assign) {
        setup_driver(2);
        sim.incident = frame.peds[0].incident_id = 0;
        tick(250); tick(3750);
        assert(!sim.drives && !mod_pursuit_active_count() && !sim.starts);
        if (assign) sim.incident = frame.peds[0].incident_id = 15;
        tick(250);
        assert(mod_pursuit_active_count() == (unsigned)assign && !sim.reinforces && !sim.raises);
        if (assign) assert(find_track(npc)->elapsed_ms == 0 && find_track(npc)->incident == 15);
    }
    puts("PASS delayed incident assignment and stale wanted stars after incident removal");
}

static void test_handoff(void) {
    track_one_star(1);
    sim.closed = 1;
    tick(60000); tick(120000);
    assert(sim.starts == 1 && !sim.raises && !sim.reinforces && !sim.clears && !mod_pursuit_active_count());
    track_one_star(1);
    ++sim.incident;
    sim.incapacitated = 1;
    tick(250);
    assert(!sim.clears && !mod_pursuit_active_count());
    track_one_star(1);
    sim.arrested = 1;
    tick(60000); tick(120000);
    assert(sim.starts == 1 && !sim.raises && !sim.clears && !mod_pursuit_active_count());
    track_one_star(1);
    sim.riding = car; sim.seat = frame.player_ref;
    tick(60000);
    assert(!sim.raises && !sim.drives && !sim.clears && !mod_pursuit_active_count());
    track_one_star(1);
    sim.replaced_on_raise = 1;
    tick(60000);
    assert(sim.raises == 1 && !sim.reinforces && !mod_pursuit_active_count());
    puts("PASS closed case, replacement, officer takeover and passenger exclusion");
}

static void test_promotion_retry(void) {
    track_one_star(1);
    sim.ignored_raises = 1;
    tick(60000);
    assert(sim.raises == 1 && sim.stars == 1 && sim.reinforces == 1);
    frame.mission_suspended = 1;
    tick(60000);
    frame.mission_suspended = 0;
    tick(250);
    tick(750);
    assert(sim.raises == 1 && sim.reinforces == 1);
    tick(250);
    assert(sim.raises == 2 && sim.stars == 3 && sim.reinforces == 1);
    sim.stars = 2; /* A confirmed promotion is not reapplied after natural decay. */
    tick(1000);
    assert(sim.raises == 2 && sim.stars == 2 && sim.reinforces == 1);

    track_one_star(1);
    sim.ignored_raises = 1;
    tick(60000);
    sim.stars = 3; /* Asynchronous confirmation before the retry deadline. */
    tick(1000);
    assert(sim.raises == 1 && sim.reinforces == 1);

    track_one_star(1);
    sim.ignored_raises = 10;
    tick(60000);
    for (int i = 0; i < 16; ++i) tick(250);
    assert(sim.raises == 3 && sim.reinforces == 1 && sim.stars == 1);
    sim.ignored_raises = 0;
    tick(116000);
    assert(sim.raises == 4 && sim.reinforces == 2 && sim.stars == 4);

    track_one_star(1);
    sim.ignored_raises = 1;
    tick(60000);
    sim.replaced_on_raise = 1;
    tick(1000);
    assert(sim.raises == 2 && sim.reinforces == 1 && !mod_pursuit_active_count());
    puts("PASS bounded promotion retries, delayed confirmation and no duplicate dispatch");
}

static void test_pause_resume(void) {
    track_one_star(1);
    sim.seat = npc;
    sim.riding = car;
    sim.speed = 0.f;
    sim.car_speed = 9.f;
    sim.fleeing = 0;
    tick(1000);
    assert(sim.drives == 1 && find_track(npc)->elapsed_ms == 1000 && sim.active_ticks == 1);
    sim.car_speed = 0.f;
    tick(250); tick(5000);
    assert(sim.active_ticks == 1);
    sim.car_speed = 4.f;
    tick(250); tick(1000);
    assert(sim.drives == 1 && find_track(npc)->elapsed_ms == 2000 && !sim.clears);
    track_one_star(1);
    sim.speed = 0.7f;
    tick(59000);
    assert(!sim.raises && sim.reinforces == 1);
    sim.ragdoll = 1; tick(2000);
    sim.ragdoll = 0; tick(250);
    assert(!sim.raises && find_track(npc)->elapsed_ms == 59000);
    sim.speed = 0; tick(250); tick(10000);
    frame.mission_suspended = 1; tick(60000);
    frame.mission_suspended = 0; tick(60000);
    sim.speed = 3; tick(250); tick(1000);
    assert(sim.raises == 1 && sim.stars == 3 && sim.reinforces == 2 && !sim.clears);
    tick(120000); tick(120000);
    assert(sim.raises == 3 && sim.stars == 5 && !sim.clears);
    puts("PASS slow escape, short fall, traffic stop, mission suspension and active pursuit time");
}

static void test_per_star_steps(void) {
    reset();
    assert(!page.cfg.pursuit_legacy_timing);
    setup_one_star(1);
    page.cfg.pursuit_legacy_timing = 0;
    page.cfg.pursuit_max_requests = 2;
    tick(0);
    const int steps[] = {35, 55, 75, 95};
    for (int level = 1; level < 5; ++level) {
        for (int i = 1; i < steps[level - 1] - (level == 1 ? 1 : 0); ++i) tick(1000);
        assert(sim.stars == level && sim.raises == level - 1);
        if (level == 1) {
            sim.spotted = 0;
            tick(1000); tick(10000);
            sim.spotted = 1;
            tick(1000);
            /* 失联期间按 0.35x 缓慢累计（上限 1000ms），不归零不卡死 */
            assert(!sim.raises && find_track(npc)->step_ms == 34000U);
        }
        tick(1000);
        assert(sim.stars == level + 1 && sim.raises == level && !find_track(npc)->step_ms);
    }
    assert(sim.starts == 1 && sim.reinforces == 1 && find_track(npc)->requests == 2);

    setup_one_star(1);
    page.cfg.pursuit_legacy_timing = 0;
    page.cfg.pursuit_step12_sec = 3;
    page.cfg.pursuit_step23_sec = 0;
    page.cfg.pursuit_step34_sec = 2;
    page.cfg.pursuit_dispatch_initial = 0;
    page.cfg.pursuit_disp_min_sec = page.cfg.pursuit_disp_max_sec = 180;
    sim.ignored_raises = 1;
    tick(0); tick(30000);
    assert(!sim.starts && !sim.raises && find_track(npc)->step_ms == 2000U);
    tick(1000);
    assert(sim.raises == 1 && sim.stars == 1 && sim.reinforces == 1);
    tick(4750);
    assert(sim.raises == 1);
    tick(250);
    assert(sim.raises == 2 && sim.stars == 2 && sim.reinforces == 1);
    for (int i = 0; i < 12; ++i) tick(1000);
    assert(sim.stars == 2 && !find_track(npc)->step_ms);
    sim.stars = 3;
    page.cfg.pursuit_dispatch_tier = 0;
    tick(1000); tick(1000);
    assert(sim.stars == 3 && sim.raises == 2);
    tick(1000);
    assert(sim.stars == 4 && sim.raises == 3 && sim.reinforces == 1);

    setup_one_star(1);
    page.cfg.pursuit_legacy_timing = 0;
    page.cfg.pursuit_quota1 = 0;
    page.cfg.pursuit_disp_min_sec = page.cfg.pursuit_disp_max_sec = 2;
    tick(0); tick(2000);
    assert(sim.starts == 1 && !sim.reinforces);
    page.cfg.pursuit_manual_dispatch = 1;
    tick(250);
    assert(sim.reinforces == 1);
    page.cfg.pursuit_manual_dispatch = 0;
    page.cfg.pursuit_quota1 = 2;
    page.cfg.pursuit_quota_boost = 0;
    tick(2000);
    assert(sim.reinforces == 1);
    page.cfg.pursuit_quota_boost = 1;
    tick(250);
    assert(sim.reinforces == 2);
    puts("PASS per-tier pursuit timing, sight pause, delayed promotion, request cap and disabled steps");
}

static void test_recovering_and_coverage(void) {
    track_one_star(1);
    sim.recovery = PEO_RECOVERY_STUN;
    tick(250); tick(6000);
    assert(!sim.active_ticks && !sim.reinforces && !sim.clears);
    sim.spotted = 0;
    tick(250); tick(PURSUIT_LOST_MS);
    assert(!mod_pursuit_active_count() && !sim.clears);
    sim.spotted = 1;
    tick(250);
    assert(!mod_pursuit_active_count());
    sim.recovery = PEO_RECOVERY_NONE;
    tick(250);
    assert(mod_pursuit_active_count() == 1 && !sim.clears);

    setup_one_star(1);
    page.cfg.pursuit_legacy_timing = 0;
    sim.dispatch_deferred = 1; /* first dispatch already requested by the original case */
    tick(0);
    sim.dispatch_deferred = 0;
    tick(4750);
    assert(!sim.patrol_checks && !sim.reinforces);
    tick(250);
    assert(sim.patrol_checks == 1 && sim.reinforces == 1);
    assert(find_track(npc)->next_dispatch_ms == 15000U);
    tick(9750);
    assert(sim.patrol_checks == 1 && sim.reinforces == 1);
    sim.patrols = 1;
    tick(250);
    assert(sim.patrol_checks == 2 && sim.reinforces == 2);
    assert(find_track(npc)->next_dispatch_ms == 32000U); /* restored random 5..30 seconds */
    page.cfg.pursuit_disp_min_sec = 13;
    assert(uncovered_delay_ms(&page.cfg) == 13000U);
    page.cfg.pursuit_disp_min_sec = 5;
    page.cfg.pursuit_disp_max_sec = 7;
    assert(uncovered_delay_ms(&page.cfg) == 7000U);
    frame.player_wanted_level = 1;
    tick(17000);
    assert(sim.patrol_checks == 2 && sim.reinforces == 2);
    puts("PASS recovery does not clear a lost suspect, no-car retry, confirmed patrol and configured spacing");
}

static void test_escape_reissue(void) {
    setup_driver(4);
    tick(250);
    assert(sim.stars == 4 && sim.drives == 1 && !sim.flees && sim.drive_speed == 55.f);
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref = patrol, .slot = 42U, .is_cop = 1, .pos = parked};
    frame.peds[0].pos.y += 5.f;
    page.cfg.pursuit_escape_speed = 35.f;
    page.cfg.pursuit_escape_reissue_ms = 6000;
    tick(2750);
    assert(sim.drives == 1);
    tick(250);
    assert(sim.flees == 1 && sim.drive_speed == 35.f &&
           peo_dist_sq(sim.flee_origin, frame.peds[0].pos) == 0.f);
    frame.peds[0].pos.y += 41.f;
    tick(5750);
    assert(sim.flees == 1);
    tick(250);
    assert(sim.flees == 2 && peo_dist_sq(sim.flee_origin, frame.peds[0].pos) == 0.f);
    sim.speed = sim.car_speed = 0.f;
    tick(250); tick(5750);
    assert(sim.flees == 2);
    tick(250);
    assert(sim.flees == 3);
    sim.spotted = 0;
    tick(250); tick(6250);
    assert(sim.flees == 3 && !sim.reinforces && !sim.raises);
    sim.spotted = 1;
    sim.seat = patrol;
    tick(250);
    assert(sim.flees == 3 && !mod_pursuit_active_count());
    mod_pursuit_shutdown(&frame);
    puts("PASS pursuit escape speed and reissue with seat and sight checks");
}

static void setup_crew_driver(void) {
    setup_one_star(1);
    frame.now_ms = UINT32_MAX - 600U;
    sim.riding = car;
    sim.seat = npc;
    sim.car_speed = 10.f;
    sim.is_gang = 1;
    tick(0);
    assert(!mod_pursuit_active_count() && !sim.starts && !sim.drives);
    sim.is_gang = 0;
}

static void test_driver_handoff(void) {
    /* The gang relinquishes a wanted driver with a valid incident.
     * Suppressing a command never marks that command as sent. */
    for (int mode = 0; mode < 3; ++mode) {
        setup_crew_driver();
        sim.task_busy = mode == 0;
        sim.combat = mode == 1;
        sim.shooting = mode == 2;
        tick(250);
        assert(sim.starts == 1 && !sim.drives && !peo_ref_valid(find_track(npc)->escape_vehicle));
        sim.task_busy = sim.combat = sim.shooting = 0;
        tick(250);
        assert(sim.starts == 1 && sim.drives == 1 && peo_ref_equal(find_track(npc)->escape_vehicle, car));
    }
    setup_crew_driver();
    sim.taken_on_dispatch = 1;
    tick(250);
    assert(sim.starts == 1 && !mod_pursuit_active_count() && !sim.drives);

    /* An incomplete seat sample cannot retire the record and bypass the drive
     * cooldown. No time, promotions or dispatches accrue during uncertainty. */
    setup_crew_driver();
    tick(250);
    assert(sim.drives == 1 && sim.starts == 1);
    sim.seat_unreadable = 1;
    tick(250);
    assert(mod_pursuit_active_count() == 1 && !sim.active_ticks && !sim.raises && !sim.reinforces);
    sim.seat_unreadable = 0;
    tick(250);
    assert(sim.starts == 1 && sim.drives == 1 && !find_track(npc)->elapsed_ms);
    sim.riding = (PeoEntityRef){0};
    tick(250);
    sim.riding = car;
    tick(250);
    assert(sim.starts == 1 && sim.drives == 1);
    sim.seat_unreadable = 1;
    tick(250);
    tick(PURSUIT_SEAT_GRACE_MS - 250U);
    assert(mod_pursuit_active_count() == 1);
    tick(250);
    assert(mod_pursuit_active_count() == 1); /* 2750 ms since the last command. */
    tick(250);
    assert(!mod_pursuit_active_count() && !sim.clears && sim.drives == 1);

    /* A positive replacement is authoritative, even during the grace period. */
    setup_crew_driver();
    tick(250);
    sim.seat_unreadable = 1;
    tick(250);
    sim.seat_unreadable = 0;
    sim.seat = patrol;
    tick(250);
    assert(!mod_pursuit_active_count() && sim.drives == 1 && !sim.clears);
    puts("PASS released driver, task arbitration, transient seat loss, deadline and replacement");
}

static void test_visible_driver_dispatch(void) {
    setup_one_star(1);
    page.cfg.pursuit_legacy_timing = 0;
    page.cfg.pursuit_escape_task = 0; /* eligibility does not require taking over the driver */
    sim.riding = car;
    sim.seat = npc;
    sim.fleeing = 0;
    sim.speed = 0.6f;
    sim.car_speed = 12.f;
    sim.dispatch_deferred = 1;
    tick(0);
    assert(sim.starts == 1 && !sim.drives && mod_pursuit_tracking(npc, sim.incident));
    assert(!mod_pursuit_tracking(npc, 0) && !mod_pursuit_tracking(npc, sim.incident + 1));
    assert(!mod_pursuit_tracking(patrol, sim.incident));
    tick(4750);
    assert(!sim.reinforces);
    tick(250);
    assert(sim.reinforces == 1 && !find_track(npc)->requests);
    sim.dispatch_deferred = 0;
    tick(4750);
    sim.seat_unreadable = 1;
    tick(250);
    assert(!mod_pursuit_tracking(npc, sim.incident));
    sim.seat_unreadable = 0;
    tick(250);
    assert(mod_pursuit_tracking(npc, sim.incident) && sim.reinforces == 1);
    frame.mission_suspended = 1;
    tick(60000);
    assert(!mod_pursuit_tracking(npc, sim.incident));
    frame.mission_suspended = 0;
    tick(60000);
    assert(sim.reinforces == 1 && mod_pursuit_tracking(npc, sim.incident));
    tick(250);
    assert(sim.reinforces == 2 && find_track(npc)->requests == 1);
    assert(find_track(npc)->next_dispatch_ms > 15000U);
    sim.car_speed = 0.f;
    tick(250);
    assert(!mod_pursuit_tracking(npc, sim.incident));
    sim.riding = (PeoEntityRef){0};
    sim.speed = 3.f;
    tick(250);
    assert(!mod_pursuit_tracking(npc, sim.incident) && mod_pursuit_active_count() == 1);
    puts("PASS paced retry, moving car, suspended or unconfirmed driver and foot transition");
}

static void test_skip_gang_member(void) {
    reset();
    sim.is_gang = 1;
    sim.slot = 9U;
    sim.incident = 777U;
    sim.stars = 2;
    sim.spotted = 1;
    sim.fleeing = 1;
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref = npc, .slot = 9U, .pos = parked};
    tick(250);
    tick(5000);
    assert(!mod_pursuit_active_count() && !sim.reinforces && !sim.raises && !sim.flees);
    sim.is_gang = 0;
    puts("PASS pursuit skips active gang members");
}

static void test_assisted_escape_and_unstuck(void) {
    /* Mode 4 (ASSISTED) actively drives away from an on-duty player, recovers from
     * vehicle stalls via alternating reverse-turn temp actions, bails to foot on
     * repeated pinning without immediately cancelling the exit task, and sprints away. */
    setup_driver(3);
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    frame.player_valid = 1;
    frame.player_ref = (PeoEntityRef){99, 100};
    frame.player_on_duty = 1;
    frame.player_pos = (PeoVec3){parked.x + 15.f, parked.y, parked.z};
    tick(250);
    assert(sim.drives == 1 && sim.flees == 1 && sim.drive_speed == 48.f &&
           peo_dist_sq(sim.flee_origin, frame.player_pos) == 0.f);

    /* Pin vehicle (speed = 0, same pos) -> 1st unstuck after 1800ms */
    sim.car_speed = 0.f;
    tick(250); /* starts stall timer */
    tick(1800);
    assert(sim.temp_actions == 1 && !sim.veh_exits);
    tick(1100); /* unstuck finishes -> force_reissue */
    assert(sim.flees == 2 && sim.temp_actions == 1);

    /* Pin again -> 2nd unstuck */
    tick(250);
    tick(1800);
    assert(sim.temp_actions == 2 && !sim.veh_exits);
    tick(1100);
    assert(sim.flees == 3);

    /* Pin a 3rd time -> bail to foot; stay in car briefly to confirm bail grace prevents overwrite */
    tick(250);
    tick(1800);
    assert(sim.veh_exits == 1 && sim.temp_actions == 2);
    tick(500);
    assert(sim.flees == 3 && sim.drives == 3 && sim.veh_exits == 1);

    /* Suspect steps out of vehicle -> immediate sustained foot sprint escape */
    sim.riding = (PeoEntityRef){0};
    sim.seat = (PeoEntityRef){0};
    frame.peds[0].in_vehicle = 0;
    sim.speed = 3.0f;
    tick(250);
    assert(sim.foot_runs == 1);
    mod_pursuit_shutdown(&frame);

    /* 验证引擎重损低速时果断弃车逃跑 */
    setup_driver(2);
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    sim_engine_hp = 1000.f;
    tick(250);
    assert(sim.drives == 1 && !sim.veh_exits);
    sim.car_speed = 2.0f;
    sim_engine_hp = 120.f;
    tick(250);
    assert(sim.veh_exits == 1);
    sim_engine_hp = 1000.f;
    mod_pursuit_shutdown(&frame);

    /* 验证默认模式 4 随案件持续时间自动逐步升星（含失联缓慢累计不断档） */
    setup_driver(1);
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    page.cfg.pursuit_step12_sec = 10;
    page.cfg.pursuit_step23_sec = 12;
    tick(250);
    assert(sim.stars == 1 && sim.raises == 0);
    for (int i = 0; i < 40; ++i) {
        tick(250);
        frame.peds[0].wanted_level = (uint8_t)sim.stars;
    }
    assert(sim.stars == 2 && sim.raises == 1);
    /* 失联期间按 0.35x 缓慢累计，不中断不归零 */
    sim.spotted = 0;
    for (int i = 0; i < 20; ++i) tick(250);
    sim.spotted = 1;
    for (int i = 0; i < 44; ++i) {
        tick(250);
        frame.peds[0].wanted_level = (uint8_t)sim.stars;
    }
    assert(sim.stars == 3 && sim.raises == 2);
    mod_pursuit_shutdown(&frame);
    puts("PASS assisted escape, engine bail, time-based auto star escalation and foot sprint");
}

int main(void) {
    setup_driver(2);
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    sim.allow = sim.dispatch_deferred = sim.unverified = 1;
    tick(250);
    assert(!sim.reinforces);
    sim.unverified = 0;
    tick(250);
    assert(sim.reinforces == 1 && !g_assist_tried);
    sim.dispatch_deferred = 0;
    tick(250);
    assert(sim.reinforces == 2 && g_assist_tried);
    tick(750);
    assert(sim.reinforces == 2);
    tick(250);
    assert(sim.reinforces == 3);
    for (int mode = 1; mode <= 3; ++mode) {
        setup_driver(2);
        page.cfg.pursuit_response_mode = (uint8_t)mode;
        tick(250);
        tick(15000);
        assert(!sim.drives && !sim.flees);
    }
    test_assisted_escape_and_unstuck();
    test_recovering_and_coverage();
    test_skip_gang_member();
    test_per_star_steps();
    test_escape_reissue();
    test_driver_handoff();
    test_dispatch();
    test_driver_lifetime();
    test_changed_component_owner();
    test_search_visibility();
    test_police_sight_required();
    test_search_expiry();
    test_stop_pursuit();
    test_case_assignment();
    test_handoff();
    test_pause_resume();
    test_visible_driver_dispatch();
    test_promotion_retry();
    puts("PASS pursuit coverage, driver/seat confirmation and cleanup");
    return 0;
}
