/* Host simulation of the actual wave state machine. No console or game code. */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "mod_gang_hit.h"
#include "peo_gang_factions.h"

/* Six ground waves plus one optional helicopter, pilot and cabin gunner. */
enum { TARGET = 1, PLAYER, COP, CAR1, CAR2, FIRST = CAR1 + 13, SECOND, OTHER_COP = FIRST + 26,
       PHOTO_B, PHOTO_C, PHOTO_D, BYSTANDER, N };
enum { TARGET_CAR = FIRST - 2, TARGET_CAR_B = FIRST - 1 };
#define REF(n) ((PeoEntityRef){(n), 12})
#define TEST_MAVERICK 0x7261F9EAA39B720EULL
#define TEST_BUZZARD  0x964E35F77D2E6F77ULL
static PeoControlPage ctrl;
static PeoFrameCtx frame;
uint64_t peo_ctrl_page_va;
static struct {
    int busy, refuse_seat, dead[N], seats, spawned, first_ok, issued, cleared, cancelled;
    int frozen[N];
    int passenger_orders[N], passenger_target[N], target_car, resumed_halts;
    float target_speed;
    int fail_member, far_car, fatal, chase_orders, moving_target, chase_target, air_target, recycled;
    int registered[N], released[N], deleted[N], mission[N], attempts, drivers, rel;
    int handed_off[N], occupied;
    unsigned give_count[N];
    uint32_t roll, weapon[N], first_attempt[N];
    uint32_t group[N];
    int ragdoll, stunned, knocked, ground_shooter, melee_actor, fleeing;
    int target_is_cop, lose_after_los, unresolved;
    int ground_aim[N], ground_fire[N], ground_clear[N], combat_orders[N], action_observed;
    float stop_at[N], approach_speed[N];
    int attacking[N], redirected[N], holstered[N], selected[N], basic[N], no_gear;
    uint64_t models[N], invalid_model, missing_model;
    int reject_models, provide_backup;
    float road_dest, drive_dest;
    uint32_t drive_style;
    float drive_speed;
    PeoVec3 crew_spawn, foot_destination[N];
    int choose_lane;
    uint64_t requested_model, air_model;
    int armour[N], vehicle_loads;
    int air_loads, air_ready, flights, fail_air_load, delay_air_load, delay_pilot, heli, pilot;
    int reserve_left, cabin_seats, gunner, gunner_seat, gunner_requests, fail_gunner, delay_gunner;
    int fire_orders, alternate_orders, active_fire, shooting_checks, can_see_target, shooting, fire_stops;
    int hud_calls, shooting_logs;
    char hud[16][192];
    float air_distance;
    PeoVec3 flight_goal;
    int ammo[N], failed_gives, failed_ped;
    int stalled, delay_exit, interrupted, speeding, halts, other_road;
    float target_x, target_road_offset;
    int single_road_only, approaches[N];
    int visible, patrol_observer, refuse_enter, damage_by[N], melee_target, fail_load, has_road, pending_car, timeout_car;
    int missed_ride, unconfirmed_vehicle, leave_orders[N], return_orders[N];
    int boarded[N], escaped[N], ran[N], return_fire[N], fire_target[N], covering[N], attacks, observed;
    float distance;
    PeoEntityRef occupant[N][8]; /* The hold convoy includes seven-seat SUVs. */
    int custody, cuffed, arrest_session, down, target_neutral, crew_hostile;
    int hold_blip_handle, hold_blip_removed;
    float hold_blip_radius;
    uint32_t hold_blip_mod;
    int hold_rel_state[16], toward_crew[16];
    uint32_t flee_clear_calls, last_flee_mask;
    int last_flee_enable;
    int combat_attr_46[N];
    int can_law_arrest[N];
    int rel_affects_wanted[16];
    int rel_affects_wanted_calls;
    int doors_locked[N];
    int engine_on[N];
} sim;

static int photographed(PeoEntityRef ref) {
    return ref.hi == 12 && (ref.lo == TARGET || (ref.lo >= PHOTO_B && ref.lo <= PHOTO_D));
}

void *peo_memset(void *p, int v, size_t n) { return memset(p, v, n); }
float peo_sqrtf(float x) { return sqrtf(x); }
float peo_fabsf(float x) { return fabsf(x); }
void peo_ped_set_rel_group_affects_wanted(uint32_t group_hash, int affects) {
    ++sim.rel_affects_wanted_calls;
    if (group_hash < 16U) sim.rel_affects_wanted[group_hash] = affects;
}
void peo_ped_set_can_law_arrest(PeoEntityRef ref, int allow) {
    if (ref.lo < N) sim.can_law_arrest[ref.lo] = allow;
}
uint32_t peo_rand_u32(void) {
    /* Fixed seeds keep each real dispatch reproducible, including a stuck-zero RNG. */
    sim.roll ^= sim.roll << 13;
    sim.roll ^= sim.roll >> 17;
    sim.roll ^= sim.roll << 5;
    return sim.roll;
}
int peo_weapon_give_to_ped(PeoEntityRef ped, uint32_t spec, int ammo) {
    assert(ped.lo >= FIRST && ped.lo < N && sim.registered[ped.lo] && spec);
    sim.give_count[ped.lo]++;
    assert(sim.give_count[ped.lo] <= 4);
    if (sim.give_count[ped.lo] == 1) sim.first_attempt[ped.lo] = spec;
    if (sim.no_gear == (int)ped.lo) return 1; /* request accepted but silently discarded */
    sim.weapon[ped.lo] = spec;
    sim.ammo[ped.lo] = ammo;
    if (!sim.failed_gives || sim.failed_ped != (int)ped.lo) return 1;
    --sim.failed_gives;
    if (ped.lo == (unsigned)sim.gunner) sim.weapon[ped.lo] = 0;
    return 0;
}
int peo_ped_has_weapon(PeoEntityRef ped, uint32_t weapon_hash) {
    return sim.weapon[ped.lo] == weapon_hash;
}
int peo_ped_is_armed(PeoEntityRef ped, int flags) {
    assert(flags == 7 || flags == 4);
    return sim.weapon[ped.lo] && !sim.holstered[ped.lo];
}
void peo_weapon_select(PeoEntityRef ped, uint32_t hash) {
    assert(hash && hash == sim.weapon[ped.lo]);
    sim.selected[ped.lo]++;
    sim.holstered[ped.lo] = 0;
}
void peo_weapon_give_basic_loadout(PeoEntityRef ped) {
    ++sim.basic[ped.lo];
    if (sim.provide_backup) sim.weapon[ped.lo] = 0x5875B5DCU;
}
void peo_ped_holster(PeoEntityRef ped) { sim.holstered[ped.lo] = 1; }
int  peo_ped_set_handcuffs(PeoEntityRef ref, int enable) { (void)ref; (void)enable; return 1; }
int mod_arrest_has_officer(uint32_t slot) { return sim.custody == -(int)slot; }
int  peo_ped_is_cuffed(PeoEntityRef ref) { return sim.cuffed && sim.cuffed == (int)ref.lo; }
int  peo_ped_is_getting_up(PeoEntityRef ped) { (void)ped; return 0; }
int  peo_task_standing_arrest(PeoEntityRef cop, PeoEntityRef suspect) { (void)cop; (void)suspect; return 1; }
PeoEntityRef peo_ped_grappler(PeoEntityRef ped) { (void)ped; return (PeoEntityRef){0}; }
uint32_t peo_ped_grapple_action(PeoEntityRef ped) { (void)ped; return 0U; }
void peo_task_go_to_entity_aiming(PeoEntityRef ped, PeoEntityRef w, PeoEntityRef a, float s, float r) { (void)ped; (void)w; (void)a; (void)s; (void)r; }
void peo_task_follow_entity_aiming(PeoEntityRef ped, PeoEntityRef f, PeoEntityRef a, int d, float r, float s) {
    assert(sim.registered[ped.lo] && peo_ref_equal(f, a) && !sim.dead[f.lo] && !sim.deleted[f.lo]);
    if (photographed(f)) assert(sim.can_see_target);
    else if (!mod_gang_hit_is_hold_mode())
        assert((f.lo == COP || f.lo == OTHER_COP) && sim.visible && sim.fire_target[ped.lo] == (int)f.lo);
    assert(d > 0 && r > 0.f && s > 0.f && peo_ped_is_armed(ped, 4));
    ++sim.ground_aim[ped.lo];
}
void peo_task_hands_up(PeoEntityRef ped, int d, PeoEntityRef f) { (void)ped; (void)d; (void)f; }
void peo_task_cuff_ped(PeoEntityRef ped) { (void)ped; }
void peo_task_uncuff_ped(PeoEntityRef ped) { (void)ped; }
void peo_task_force_shoot_at_entity(PeoEntityRef ped, PeoEntityRef t, int d) {
    assert(sim.registered[ped.lo] && !sim.dead[t.lo] && !sim.deleted[t.lo]);
    if (photographed(t)) assert(sim.can_see_target);
    else if (!mod_gang_hit_is_hold_mode())
        assert((t.lo == COP || t.lo == OTHER_COP) && sim.visible && sim.fire_target[ped.lo] == (int)t.lo);
    assert(d > 0 && peo_ped_is_armed(ped, 4));
    assert(sim.ground_aim[ped.lo] > sim.ground_fire[ped.lo]);
    ++sim.ground_fire[ped.lo];
}
void peo_ped_set_vulnerable_to_execution(PeoEntityRef ped, int en) { (void)ped; (void)en; }
int  peo_speech_play_ped_any(PeoEntityRef ped, const uint32_t *ctxs, unsigned n) { (void)ped; (void)ctxs; (void)n; return 1; }
int32_t peo_blip_add_radius(uint32_t style, PeoVec3 pos, float radius) {
    (void)pos;
    if (style == PEO_BLIP_STYLE_RADIUS && radius >= 5.0f && radius <= 30.0f) {
        sim.hold_blip_handle = 77;
        sim.hold_blip_radius = radius;
        return sim.hold_blip_handle;
    }
    assert(!"gang orders must not create map markers");
    return 0;
}
int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    (void)ctx;
    return sim.down == (int)ref.lo || sim.fatal == (int)ref.lo;
}
int peo_ped_is_ragdoll(PeoEntityRef ped) { return sim.ragdoll == (int)ped.lo; }
int peo_ped_is_stunned(PeoEntityRef ped) { return sim.stunned == (int)ped.lo; }
int peo_ped_was_knocked_out(PeoEntityRef ped) { return sim.knocked == (int)ped.lo; }
int peo_ped_is_in_melee(PeoEntityRef ped) { return sim.melee_actor == (int)ped.lo; }
int peo_ped_in_combat_with(PeoEntityRef ped, PeoEntityRef target) {
    return sim.attacking[ped.lo] == (int)target.lo;
}
int peo_model_is_ped(uint64_t key) {
    assert(key > UINT32_MAX && key != 0x939E9A80FE0701D5ULL);
    return !sim.reject_models && key != sim.invalid_model;
}
int peo_snprintf(char *s, size_t n, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int written = vsnprintf(s, n, fmt, args);
    va_end(args);
    return written;
}
void peo_logf(const char *fmt, ...) {
    if (strstr(fmt, "游戏报告机舱枪手开火")) ++sim.shooting_logs;
    if (strstr(fmt, "观察到队员动作")) ++sim.action_observed;
}
void peo_hud_show_text(const char *s) {
    assert(s && *s && strlen(s) < sizeof(sim.hud[0]));
    assert((unsigned)sim.hud_calls < sizeof(sim.hud) / sizeof(sim.hud[0]));
    memcpy(sim.hud[sim.hud_calls++], s, strlen(s) + 1);
    assert(!strstr(s, "机舱枪手开火"));
}
void peo_set_status(const char *s, ...) {}
int peo_ent_exists(PeoEntityRef r) { return r.lo > 0 && r.lo < N && !sim.deleted[r.lo]; }
int peo_ent_is_dead(PeoEntityRef r) { return sim.dead[r.lo]; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) {
    if (sim.unresolved && r->lo == TARGET) return NULL;
    return &sim.dead[sim.recycled == (int)r->lo ? BYSTANDER : r->lo];
}
uint32_t peo_entity_slot(void *p) { return (uint32_t)((int *)p - sim.dead); }
void peo_ent_set_mission(PeoEntityRef r, int on) { sim.mission[r.lo] = on; }
void peo_ent_delete(PeoEntityRef r) {
    assert(r.lo >= FIRST);
    if (r.lo == (unsigned)sim.gunner) sim.active_fire = 0;
    sim.deleted[r.lo]++;
    for (int v = CAR1; v < FIRST; ++v)
        for (int seat = 0; seat < peo_veh_seat_count(REF(v)); ++seat)
            if (peo_ref_equal(sim.occupant[v][seat], r)) sim.occupant[v][seat] = (PeoEntityRef){0};
}
int peo_task_can_issue(PeoEntityRef r) { return (int)r.lo != sim.occupied; }
void peo_task_release_crew(PeoEntityRef r) {
    assert(!sim.registered[r.lo] && !sim.dead[r.lo] && !sim.mission[r.lo]);
    ++sim.handed_off[r.lo];
}
void peo_ped_set_no_longer_needed(PeoEntityRef r) {
    /* A dead actor has no live task to clear. A living passenger still does. */
    if (r.lo == (unsigned)sim.gunner && sim.dead[r.lo]) sim.active_fire = 0;
    sim.released[r.lo]++;
}
void peo_veh_set_no_longer_needed(PeoEntityRef r) { sim.released[r.lo]++; }
void peo_veh_delete(PeoEntityRef r) { assert(!sim.occupant[r.lo][0].lo); sim.deleted[r.lo]++; }
void peo_clear_all_gang_member_slots(void) { memset(sim.registered, 0, sizeof(sim.registered)); }
void peo_register_gang_member_slot(uint32_t slot) { sim.registered[slot] = 1; }
void peo_unregister_gang_member_slot(uint32_t slot) { sim.registered[slot] = 0; }
int peo_is_gang_member_slot(uint32_t slot) { return sim.registered[slot]; }
uint32_t peo_ped_add_rel_group(const char *s) { return strstr(s,"CREW") ? 2 : 3; }
uint32_t peo_ped_get_rel_group(PeoEntityRef r) {
    if (r.lo == TARGET) return sim.rel;
    return sim.group[r.lo] ? sim.group[r.lo] : 1;
}
void peo_ped_set_rel_group(PeoEntityRef r, uint32_t group) {
    if (r.lo == TARGET) sim.rel = group;
    else sim.group[r.lo] = group;
}
PeoVec3 peo_ent_coords(PeoEntityRef r) {
    if (r.lo == PLAYER) return frame.player_pos;
    if (sim.target_car && r.lo == (unsigned)sim.target_car) return (PeoVec3){sim.target_x,0,0};
    if (sim.far_car && r.lo == (unsigned)sim.far_car) return (PeoVec3){65, 0, 0};
    if (r.lo == COP) return frame.peds[0].pos;
    if (r.lo == OTHER_COP) return frame.peds[1].pos;
    if (r.lo == (unsigned)sim.gunner || r.lo == (unsigned)sim.heli)
        return (PeoVec3){sim.air_distance, 0, 0};
    return (PeoVec3){photographed(r) ? sim.target_x : sim.distance, 0, 0};
}
int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) {
    if (a.lo == FIRST && b.lo == TARGET && sim.lose_after_los) {
        if (sim.lose_after_los == 1) sim.unresolved = 1;
        else sim.recycled = TARGET;
    }
    if (photographed(a) || photographed(b)) return sim.can_see_target;
    if (b.lo == COP && sim.patrol_observer) return (int)a.lo == sim.patrol_observer;
    return sim.visible;
}
int peo_ent_damaged_by(PeoEntityRef victim, PeoEntityRef attacker) {
    return attacker.lo && sim.damage_by[victim.lo] == (int)attacker.lo;
}
PeoEntityRef peo_ped_get_melee_target(PeoEntityRef ped) {
    assert(peo_ped_is_in_melee(ped));
    return ped.lo == COP && sim.melee_target ? REF(sim.melee_target) : (PeoEntityRef){0};
}
int peo_veh_seat_count(PeoEntityRef r) {
    return r.lo == (unsigned)sim.heli ? sim.cabin_seats : sim.seats;
}
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef r, int seat) {
    assert(seat >= -1 && seat + 1 < peo_veh_seat_count(r));
    return sim.occupant[r.lo][seat+1];
}
int peo_veh_seat_free(PeoEntityRef r, int seat) {
    if (r.lo == (unsigned)sim.heli && seat == 1 && sim.reserve_left) return 0;
    return !peo_veh_ped_in_seat(r, seat).lo;
}
void peo_ped_set_into_vehicle(PeoEntityRef r, PeoEntityRef v, int seat) {
    assert(peo_veh_seat_free(v, seat));
    if (sim.refuse_seat) return;
    if (v.lo == (unsigned)sim.heli && seat >= 0) {
        assert(!sim.gunner && sim.flights && r.lo != (unsigned)sim.pilot);
        sim.gunner = (int)r.lo;
        sim.gunner_seat = seat;
    }
    sim.occupant[v.lo][seat+1] = r;
}
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef ped) {
    if (photographed(ped) && sim.moving_target && sim.target_car)
        return REF(sim.target_car);
    if (ped.lo == (unsigned)sim.unconfirmed_vehicle) return (PeoEntityRef){0};
    for (int v = CAR1; v < FIRST; ++v)
        for (int seat = 0; seat < peo_veh_seat_count(REF(v)); ++seat)
            if (peo_ref_equal(sim.occupant[v][seat], ped)) return REF(v);
    return (PeoEntityRef){0};
}
int peo_ped_is_in_any_vehicle(PeoEntityRef ped) {
    if (photographed(ped)) return sim.moving_target;
    return peo_ref_valid(peo_ped_get_vehicle(ped));
}
static void check_crew(PeoEntityRef ped) {
    assert(ped.lo >= FIRST && ped.lo < N && sim.registered[ped.lo] && !sim.dead[ped.lo]);
}
void peo_ped_set_armour(PeoEntityRef ped, int armour) {
    check_crew(ped);
    assert(armour > 0 && !sim.armour[ped.lo]);
    sim.armour[ped.lo] = armour;
}
void peo_task_leave_any_vehicle(PeoEntityRef ped, int delay_ms, int flags) {
    check_crew(ped);
    ++sim.leave_orders[ped.lo];
    if (sim.delay_exit) return;
    for (int v = CAR1; v < FIRST; ++v)
        for (int seat = 0; seat < peo_veh_seat_count(REF(v)); ++seat)
            if (peo_ref_equal(sim.occupant[v][seat], ped)) sim.occupant[v][seat] = (PeoEntityRef){0};
}
void peo_task_enter_vehicle(PeoEntityRef ped, PeoEntityRef veh, int timeout_ms, int seat, float speed, int flag) {
    check_crew(ped);
    assert(timeout_ms > 0 && speed > 0 && !sim.dead[veh.lo] && peo_veh_seat_free(veh, seat));
    ++sim.boarded[ped.lo];
    if (!sim.refuse_enter && (int)ped.lo != sim.missed_ride) peo_ped_set_into_vehicle(ped, veh, seat);
}
void peo_task_veh_flee_coord(PeoEntityRef ped, PeoEntityRef veh, PeoVec3 from, float speed) {
    check_crew(ped);
    assert(peo_ref_equal(sim.occupant[veh.lo][0], ped) && !sim.dead[veh.lo] && speed > 0);
    ++sim.escaped[ped.lo];
}
void peo_task_gang_run_to(PeoEntityRef ped, PeoVec3 dest) {
    check_crew(ped);
    assert(isfinite(dest.x) && isfinite(dest.y) && !peo_ped_is_in_any_vehicle(ped));
    sim.foot_destination[ped.lo] = dest;
    ++sim.ran[ped.lo];
}
void peo_task_go_to_entity(PeoEntityRef ped, PeoEntityRef target, int duration_ms, float dist, float speed) {
    check_crew(ped);
    assert(duration_ms > 0 && dist > 0.f && speed > 0.f && !peo_ped_is_in_any_vehicle(ped));
    if (target.lo >= FIRST && target.lo < N && sim.registered[target.lo]) {
        assert(target.lo != ped.lo && !sim.dead[target.lo]);
        ++sim.approaches[ped.lo];
        sim.stop_at[ped.lo] = dist;
        return;
    }
    if (!photographed(target)) {
        assert(target.lo >= CAR1 && target.lo < FIRST && !sim.dead[target.lo] && !sim.deleted[target.lo]);
        ++sim.return_orders[ped.lo];
        return;
    }
    ++sim.approaches[ped.lo];
    sim.stop_at[ped.lo] = dist;
    sim.approach_speed[ped.lo] = speed;
}
void peo_task_gang_face(PeoEntityRef ped, PeoEntityRef target) { check_crew(ped); ++sim.observed; }
void peo_task_stand_still(PeoEntityRef ped, int ms) { check_crew(ped); ++sim.observed; }
void peo_task_combat_ped(PeoEntityRef ped, PeoEntityRef target) {
    check_crew(ped);
    assert(!sim.registered[target.lo] && sim.group[ped.lo] == 2);
    sim.attacking[ped.lo] = (int)target.lo;
    assert(ped.lo != (unsigned)sim.pilot && ped.lo != (unsigned)sim.gunner);
    assert(!sim.dead[target.lo] && !sim.deleted[target.lo]);
    if (photographed(target)) {
        assert(sim.recycled != (int)target.lo);
        ++sim.attacks;
        ++sim.combat_orders[ped.lo];
    } else {
        assert((target.lo == COP && frame.ped_count > 0 && frame.peds[0].is_cop) ||
               (frame.witness_cops && frame.witness_cop_count == 1 &&
                frame.witness_cops[0].is_cop && peo_ref_equal(target, frame.witness_cops[0].ref)) ||
               (target.lo == OTHER_COP && frame.ped_count > 1 && frame.peds[1].is_cop));
        sim.fire_target[ped.lo] = target.lo;
        ++sim.return_fire[ped.lo];
        sim.covering[ped.lo] = 1;
    }
}
void peo_task_veh_drive_to_dest(PeoEntityRef r, PeoEntityRef v, PeoVec3 pos, float speed, uint32_t style) {
    assert(r.lo >= FIRST && peo_ref_equal(sim.occupant[v.lo][0], r));
    sim.drivers++;
    sim.drive_dest = pos.x;
    sim.drive_style = style;
    sim.drive_speed = speed;
}
void peo_veh_heli_ready(PeoEntityRef heli) {
    assert(heli.lo == (unsigned)sim.heli && peo_ent_exists(heli));
    ++sim.air_ready;
}
void peo_task_gang_flight(PeoEntityRef pilot, PeoEntityRef heli, PeoVec3 dest) {
    assert(heli.lo == (unsigned)sim.heli && peo_ent_exists(heli) && !sim.dead[heli.lo]);
    assert(peo_ref_equal(sim.occupant[heli.lo][0], pilot));
    assert(isfinite(dest.x) && isfinite(dest.y) && isfinite(dest.z));
    if (sim.pilot) assert(pilot.lo == (unsigned)sim.pilot);
    sim.pilot = (int)pilot.lo;
    sim.flight_goal = dest;
    ++sim.flights;
}
void peo_task_gang_air_fire(PeoEntityRef gunner, PeoEntityRef target, int alternate) {
    check_crew(gunner);
    if (gunner.lo != (unsigned)sim.gunner) {
        assert(!alternate && photographed(target) && !sim.dead[target.lo] && sim.can_see_target);
        ++sim.passenger_orders[gunner.lo];
        sim.passenger_target[gunner.lo] = (int)target.lo;
        return;
    }
    assert(sim.gunner && gunner.lo == (unsigned)sim.gunner && sim.gunner != sim.pilot);
    assert(photographed(target) && peo_ent_exists(target) && !peo_ent_is_dead(target));
    assert(sim.recycled != (int)target.lo);
    sim.air_target = (int)target.lo;
    assert(peo_ref_equal(sim.occupant[sim.heli][sim.gunner_seat + 1], gunner));
    assert(peo_ref_equal(sim.occupant[sim.heli][0], REF(sim.pilot)));
    assert(sim.can_see_target && sim.air_distance <= 115.0f && !sim.dead[sim.pilot] && !sim.dead[sim.heli]);
    for (int seat = 1; seat < sim.cabin_seats; ++seat)
        assert(!sim.occupant[sim.heli][seat].lo || peo_ref_equal(sim.occupant[sim.heli][seat], gunner));
    assert(sim.give_count[sim.gunner] && !sim.give_count[sim.pilot]);
    assert(alternate == 0 || alternate == 1);
    if (!sim.fire_orders) assert(!alternate);
    if (alternate) ++sim.alternate_orders;
    ++sim.fire_orders;
    sim.active_fire = 1;
}
int peo_ped_is_shooting(PeoEntityRef ped) {
    if (ped.lo != (unsigned)sim.gunner) return ped.lo == (unsigned)sim.ground_shooter;
    assert(sim.gunner && ped.lo == (unsigned)sim.gunner);
    ++sim.shooting_checks;
    return sim.active_fire && sim.shooting;
}
void peo_task_clear(PeoEntityRef ped) {
    assert(ped.lo != (unsigned)sim.pilot);
    ++sim.ground_clear[ped.lo];
    if (sim.attacking[ped.lo] && sim.registered[sim.attacking[ped.lo]]) ++sim.redirected[ped.lo];
    sim.attacking[ped.lo] = 0;
    sim.covering[ped.lo] = 0;
    if (ped.lo == (unsigned)sim.gunner) {
        ++sim.fire_stops;
        sim.active_fire = 0;
    }
}
void peo_task_clear_immediately(PeoEntityRef ped) { peo_task_clear(ped); }
static int air_model(uint64_t key) { return key == TEST_MAVERICK || key == TEST_BUZZARD; }
void peo_async_veh_start(PeoAsyncVehLoad *s, uint64_t key, PeoVec3 pos, float heading, uint32_t ms) {
    assert(key != 0);
    if (air_model(key)) {
        ++sim.air_loads;
        sim.air_model = key;
    } else {
        ++sim.vehicle_loads;
        sim.requested_model = key;
    }
    assert(!s->stage && heading >= -6.284f && heading <= 6.284f);
    *s = (PeoAsyncVehLoad){.model_key=key, .pos=pos, .heading_rad=heading, .stage=VEH_LOAD_WAIT_MODEL};
}
void peo_async_veh_release(PeoAsyncVehLoad *s) {
    if (s->stage) sim.cleared++;
    memset(s, 0, sizeof(*s));
}
int peo_async_veh_poll(PeoAsyncVehLoad *s, uint32_t now, PeoEntityRef *out) {
    *out = (PeoEntityRef){0};
    assert(s->stage);
    if (sim.fail_load) return -1;
    if (air_model(s->model_key)) {
        if (sim.fail_air_load) return -1;
        if (sim.delay_air_load) return 0;
        assert(s->pos.z >= 80.f);
    } else if (sim.pending_car == sim.vehicle_loads) {
        s->submitted = 1;
        s->timed_out = !!sim.timeout_car;
        return sim.timeout_car ? -1 : 0;
    }
    int car = CAR1 + sim.spawned++;
    assert(car < FIRST);
    if (air_model(s->model_key)) {
        assert(!sim.heli);
        sim.heli = car;
    }
    /* The first confirmed bike may have despawned before boarding. */
    *out = REF(car);
    if (car == CAR1 && !sim.first_ok) sim.deleted[car] = 1;
    return 1;
}
int peo_async_ped_start(PeoAsyncPedSpawn *r, const PeoFrameCtx *ctx, uint64_t model,
                        PeoVec3 pos, float h, uint8_t tag, uint8_t extra) {
    sim.attempts++;
    if (sim.busy) return 0;
    assert(!r->active);
    r->model_key = model;
    sim.crew_spawn = pos;
    r->start_ms = ctx->now_ms;
    r->spawn_sent = model != sim.missing_model;
    sim.models[FIRST + sim.issued] = model;
    r->tag = tag;
    if (tag == 6) ++sim.gunner_requests;
    r->active = 1;
    return 1;
}
void peo_async_ped_cancel(PeoAsyncPedSpawn *r) { if (r->active) sim.cancelled++; r->active = 0; }
int peo_async_ped_poll(PeoAsyncPedSpawn *r, const PeoFrameCtx *ctx, PeoEntityRef *ref, void **ptr) {
    assert(r->active);
    if (sim.delay_pilot || (r->tag == 6 && sim.delay_gunner)) return 0;
    r->active = 0;
    if (!r->spawn_sent) return -1;
    if (r->tag == 6 && sim.fail_gunner) return -1;
    if (r->tag == 4 && sim.fail_member == FIRST + sim.issued) return -1;
    assert(FIRST + sim.issued < N);
    *ref = REF(FIRST + sim.issued++);
    *ptr = peo_resolve_entity_ref(ref);
    return 1;
}

/* Cosmetic calls and unrelated AI actions have no effect in this test. */
float peo_ent_speed(PeoEntityRef r) {
    if (sim.moving_target && (photographed(r) || (sim.target_car && r.lo == (unsigned)sim.target_car)))
        return sim.target_speed;
    return sim.stalled ? 0.f : sim.speeding ? 17.f : 2.f;
}
void peo_veh_stop_halt(PeoEntityRef car) { assert(car.lo >= CAR1 && car.lo < FIRST); ++sim.resumed_halts; }
void peo_ent_freeze(PeoEntityRef car, int freeze) {
    assert(car.lo >= CAR1 && car.lo < FIRST && sim.frozen[car.lo] != freeze);
    sim.frozen[car.lo] = freeze;
}
void peo_veh_halt(PeoEntityRef car, float distance, int duration) {
    assert(sim.speeding && car.lo == CAR1 && distance == 6.f && duration == 3);
    sim.halts++;
}
#define peo_is_suspect_in_arrest_session(slot) (sim.arrest_session && (uint32_t)sim.arrest_session == (slot))
#define peo_is_cop_in_arrest_session(slot) (sim.arrest_session && (int)(slot) == -sim.arrest_session)
#define peo_ped_is_fleeing(ped) (sim.fleeing == (int)(ped).lo)
#define peo_ped_is_being_arrested(r) (sim.custody && sim.custody == (int)(r).lo)
#define peo_is_virtual_anchor_slot(...) 0
static int planning_fleet(void);
int peo_path_closest_veh_node(PeoVec3 in, PeoVec3 *out, float *heading) {
    if (!sim.has_road) return 0;
    *heading = 1.5707963f;
    if (sim.choose_lane && (fabsf(in.x) > 25.f || fabsf(in.y) > 25.f)) {
        *out = (PeoVec3){in.x > 0.f ? -110.f : 125.f, 0, 0};
        return 1;
    }
    if (sim.road_dest) {
        *out = (PeoVec3){sim.road_dest, 0.f, 0.f};
        return 1;
    }
    if (sim.target_road_offset > 0.f) {
        float rx = sim.target_x + sim.target_road_offset;
        if (sim.single_road_only) {
            *out = (PeoVec3){rx, 0.f, 0.f};
            return 1;
        }
        float dx = in.x - sim.target_x;
        float dy = in.y;
        if (dx * dx + dy * dy <= 25.f * 25.f) {
            *out = (PeoVec3){rx, 0.f, 0.f};
        } else {
            *out = (PeoVec3){rx, in.y < 0.f ? -110.f : 110.f, 0.f};
        }
        return 1;
    }
    if (fabsf(in.x - sim.target_x) < 25.f && fabsf(in.y) < 1.f) {
        *out = in;
        return 1;
    }
    float road = planning_fleet() ? 125.f : 45.f;
    *out = (PeoVec3){sim.other_road ? -road : road, 0.f, 0.f};
    return 1;
}
#define peo_ped_get_default_rel_group(...) 1
#define peo_ped_is_cop_fast(ptr, ref) ((ref).lo == COP || (ref).lo == OTHER_COP || \
                                       ((ref).lo == TARGET && sim.target_is_cop))
int peo_ped_is_fatally_injured(PeoEntityRef r) { return sim.fatal && r.lo == (unsigned)sim.fatal; }
#define peo_ped_is_human(...) 1
int peo_ped_is_in_combat(PeoEntityRef ped) {
    if (mod_gang_hit_is_hold_mode()) return sim.attacking[ped.lo] != 0;
    return ped.lo != (unsigned)sim.interrupted;
}
#define peo_ped_register_target(...) ((void)0)
#define peo_ped_set_accuracy(...) ((void)0)
#define peo_ped_set_block_events(...) ((void)0)
#define peo_ped_set_combat_ability(...) ((void)0)
void peo_ped_set_combat_attr(PeoEntityRef ped, int attr, int enable) {
    if (attr == 46 && ped.lo < N) sim.combat_attr_46[ped.lo] = enable;
}
#define peo_ped_set_combat_movement(...) ((void)0)
#define peo_ped_set_combat_range(...) ((void)0)
#define peo_ped_set_driver_ability(...) ((void)0)
#define peo_ped_set_driver_aggr(...) ((void)0)
void peo_ped_set_flee_attr(PeoEntityRef ped, int attr, int enable) {
    (void)ped;
    if ((uint32_t)attr == 0x7FFU && !enable) ++sim.flee_clear_calls;
    sim.last_flee_mask = (uint32_t)attr;
    sim.last_flee_enable = enable;
}
#define peo_ped_set_keep_task(...) ((void)0)
int  peo_blip_exists(int32_t h) { return h > 0 && h == sim.hold_blip_handle; }
void peo_blip_remove(int32_t h) { if (h == sim.hold_blip_handle) { sim.hold_blip_handle = 0; ++sim.hold_blip_removed; } }
void peo_blip_add_modifier(int32_t h, uint32_t key) { if (h == sim.hold_blip_handle) sim.hold_blip_mod = key; }
void peo_ped_set_rel_between(int rel, uint32_t a, uint32_t b) {
    if (a == 3 && b == 2) { assert(rel == 3); ++sim.target_neutral; }
    if (a == 2 && b == 3 && rel == 5) ++sim.crew_hostile;
    if (a == 2 && b < 16) sim.hold_rel_state[b] = rel;
    if (b == 2 && a < 16) sim.toward_crew[a] = rel;
}
void peo_task_veh_chase(PeoEntityRef driver, PeoEntityRef target) {
    assert(sim.moving_target && photographed(target) && sim.recycled != (int)target.lo);
    sim.chase_target = (int)target.lo;
    PeoEntityRef car = peo_ped_get_vehicle(driver);
    assert(peo_ref_valid(car) && peo_ref_equal(sim.occupant[car.lo][0], driver));
    ++sim.chase_orders;
}
void peo_veh_set_doors_locked(PeoEntityRef veh, int state) {
    if (veh.lo < N) sim.doors_locked[veh.lo] = state;
}
void peo_veh_set_engine_on(PeoEntityRef veh, int on) {
    if (veh.lo < N) sim.engine_on[veh.lo] = on;
}
#define peo_veh_set_on_ground(...) ((void)0)
#include "mod_gang_hit.c"
static int planning_fleet(void) { return g_order.stage == GANG_REQ_VEH; }

static void tick(uint32_t dt) { frame.now_ms += dt; mod_gang_hit_tick(&frame); }

static void check_acceptance(int index) {
    char expected[128];
    int faction = mod_gang_hit_faction();
    assert(faction >= 1 && faction <= PEO_GANG_FACTION_MAX);
    int n = snprintf(expected, sizeof(expected), "%s已接单", peo_gang_faction_name(faction));
    assert(n > 0 && (size_t)n < sizeof(expected));
    assert(sim.hud_calls == index + 1 && !strcmp(sim.hud[index], expected));
}

static void check_completion(void) {
    assert(!mod_gang_hit_is_active() && !mod_gang_hit_order_id());
    assert(sim.hud_calls == 2 && !strcmp(sim.hud[1], "订单完成"));
}

static void prepare_order(uint8_t team, uint8_t reinforcements, uint8_t size,
                          uint32_t seed, uint8_t faction, uint8_t style, uint8_t air) {
    memset(&sim, 0, sizeof(sim));
    memset(&frame, 0, sizeof(frame));
    sim.has_road = 1;
    sim.seats = 2;
    sim.cabin_seats = 4;
    sim.air_distance = 65.0f;
    sim.can_see_target = sim.shooting = 1;
    sim.distance = 50;
    sim.rel = 1;
    sim.roll = seed;
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    peo_config_set_defaults(&ctrl.cfg);
    assert(ctrl.cfg.gang_weapon_tier == PEO_GANG_WEAPON_DEFAULT);
    assert(ctrl.cfg.gang_faction == 0 && ctrl.cfg.gang_vehicle_style == 0);
    ctrl.cfg.gang_weapon_tier = team;
    ctrl.cfg.gang_enabled = 1;
    ctrl.cfg.gang_wave_size = size;
    ctrl.cfg.gang_faction = faction;
    ctrl.cfg.gang_air_support = air;
    ctrl.cfg.gang_vehicle_style = style;
    ctrl.cfg.gang_max_reinforce = reinforcements;
    frame.player_valid = 1;
    frame.player_ref = REF(PLAYER);
    frame.now_ms = 10000;
    mod_gang_hit_init();
    assert(mod_gang_hit_faction() == 0);
    assert(!mod_gang_hit_order_id());
}

static void start_faction_order(uint8_t team, uint8_t reinforcements, uint8_t size,
                                uint32_t seed, uint8_t faction, uint8_t style, uint8_t air) {
    prepare_order(team, reinforcements, size, seed, faction, style, air);
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    assert(mod_gang_hit_order_id() > 0);
    int chosen = mod_gang_hit_faction();
    assert(chosen > 0 && chosen <= PEO_GANG_FACTION_MAX);
    if (faction && faction <= PEO_GANG_FACTION_MAX) assert(chosen == faction);
    check_acceptance(0);
}

static void start_order(uint8_t team, uint8_t reinforcements, uint8_t size, uint32_t seed) {
    start_faction_order(team, reinforcements, size, seed, 0, 2, 0);
}

static void reset_order(uint8_t team, uint8_t reinforcements) {
    start_order(team, reinforcements, 4, 0);
    assert(g_order.want_vehicles == 2);
}
static void reset(void) { reset_order(PEO_GANG_WEAPON_DEFAULT, 0); }

/* Classify actual requests from the weapon API independently of game-side pools. */
enum WeaponKind {
    TEST_MELEE, TEST_PISTOL, TEST_SMG, TEST_SHOTGUN, TEST_RIFLE,
    TEST_MG, TEST_SNIPER, TEST_GRENADE, TEST_ROCKET
};

static enum WeaponKind weapon_kind(uint32_t hash) {
    switch (hash) {
        case 0x29E48687U: case 0xED6E6008U: case 0xD39BACD9U: return TEST_MELEE;
        case 0x5875B5DCU: case 0xB46F4EFEU: case 0x63900E61U: return TEST_PISTOL;
        case 0x78F78BADU: case 0x3B209582U: return TEST_SMG;
        case 0x62315124U: return TEST_SHOTGUN;
        case 0x5DD5E66DU: case 0x298D4E30U: case 0xB371B958U: return TEST_RIFLE;
        case 0xD1882243U: case 0xF2FB85F4U: return TEST_MG;
        case 0x2F824957U: case 0xF6F083A9U: return TEST_SNIPER;
        case 0x9A605B86U: case 0x7115D13AU: return TEST_GRENADE;
        case 0x1FEF3CBDU: return TEST_ROCKET;
        default: assert(0 && "unexpected gang weapon"); return TEST_MELEE;
    }
}

static unsigned check_crew_loadout(unsigned team, int first, int size) {
    static const enum WeaponKind expected[][4] = {
        {TEST_MELEE, TEST_MELEE, TEST_MELEE, TEST_MELEE},
        {TEST_PISTOL, TEST_SMG, TEST_PISTOL, TEST_SMG},
        {TEST_SHOTGUN, TEST_SMG, TEST_SHOTGUN, TEST_PISTOL},
        {TEST_RIFLE, TEST_SMG, TEST_RIFLE, TEST_SHOTGUN},
        {TEST_MG, TEST_RIFLE, TEST_MG, TEST_RIFLE},
        {TEST_SNIPER, TEST_RIFLE, TEST_SMG, TEST_RIFLE},
        {TEST_MG, TEST_GRENADE, TEST_RIFLE, TEST_SNIPER},
        {TEST_ROCKET, TEST_RIFLE, TEST_SMG, TEST_SHOTGUN}
    };
    static const enum WeaponKind faction_roles[][4] = {
        {TEST_SHOTGUN, TEST_SMG, TEST_SHOTGUN, TEST_SMG},
        {TEST_SHOTGUN, TEST_RIFLE, TEST_RIFLE, TEST_SHOTGUN},
        {TEST_PISTOL, TEST_SMG, TEST_PISTOL, TEST_SMG},
        {TEST_SMG, TEST_RIFLE, TEST_SMG, TEST_RIFLE},
        {TEST_RIFLE, TEST_SHOTGUN, TEST_RIFLE, TEST_SHOTGUN},
        {TEST_RIFLE, TEST_MG, TEST_SNIPER, TEST_RIFLE},
        {TEST_RIFLE, TEST_MG, TEST_RIFLE, TEST_MG},
        {TEST_MG, TEST_GRENADE, TEST_MG, TEST_RIFLE}
    };
    _Static_assert(sizeof(faction_roles) / sizeof(faction_roles[0]) == PEO_GANG_FACTION_MAX,
                   "each playable faction needs a dispatch expectation");
    static const int ammo[] = {0, 120, 180, 180, 240, 240, 24, 6, 3};
    static const char *const labels[] = {
        "近战武器", "手枪", "冲锋枪", "霰弹枪", "步枪", "机枪", "狙击枪", "榴弹发射器", "火箭发射器"
    };
    unsigned seen = 0, explosive = 0;
    assert(team <= PEO_GANG_TEAM_FACTION && size >= 1 && size <= 4);
    int faction = mod_gang_hit_faction();
    assert(faction >= 1 && faction <= PEO_GANG_FACTION_MAX);
    for (int i = 0; i < size; ++i) {
        int id = first + i;
        enum WeaponKind kind = weapon_kind(sim.weapon[id]);
        assert(sim.give_count[id] == 1 && sim.ammo[id] == ammo[kind]);
        const char *name = team == PEO_GANG_TEAM_RANDOM ? "随机" : labels[kind];
        assert(!strcmp(peo_gang_team_member_name(team, faction, i), name));
        if (team == PEO_GANG_TEAM_RANDOM) {
            assert(kind >= TEST_PISTOL && kind <= TEST_SNIPER);
            assert(!(seen & (1U << kind)));
        } else if (team == PEO_GANG_TEAM_FACTION) {
            assert(kind == faction_roles[faction - 1][i]);
        } else {
            assert(kind == expected[team][i]);
            if (team == PEO_GANG_TEAM_STREET && i < 3)
                for (int j = first; j < id; ++j) assert(sim.weapon[j] != sim.weapon[id]);
        }
        seen |= 1U << kind;
        if (kind == TEST_GRENADE || kind == TEST_ROCKET) ++explosive;
    }
    assert(explosive <= 1);
    assert(peo_gang_team_has_launcher(team, faction, size) == (explosive != 0));
    return seen;
}

static void spawn_crew(int size) {
    int before = sim.issued;
    tick(20);
    for (int i = 0; i < size; ++i) { tick(500); tick(50); }
    assert(sim.issued == before + size && mod_gang_hit_phase() == PEO_GANG_PHASE_DRIVING);
}

/* Identify the model actually requested from the loader, independently of
 * the dispatcher table or the order in which its models are stored. */
enum VehicleId {
    V_BURRITO, V_RUMPO, V_SPEEDO, V_YOUGA,
    V_SANCHEZ, V_ZOMBIE, V_DOUBLE, V_CLIFFHANGER,
    V_GRANGER, V_CAVALCADE, V_BALLER, V_DUBSTA,
    V_EMPEROR, V_PRIMO, V_SULTAN, V_BUCCANEER,
    V_AVARUS, V_RANCHER, V_MANCHEZ, V_TOROS, V_TULIP,
    V_GRANGER_LX, V_KAMACHO, V_STOCKADE, V_CONTENDER, V_NIGHTBLADE
};

static unsigned requested_vehicle(void) {
    static const uint64_t keys[] = {
        0x6D2E53BDC0867BE1ULL, 0xF1F7FF01F23FE089ULL, 0xFBE64412FD712CE6ULL, 0x9694FFEC76339500ULL,
        0x10D323D555AC74DBULL, 0xABC6A0AF403D7B74ULL, 0xBBE573F0B7DA49A8ULL, 0x0664E3ECEF2012C2ULL,
        0x1226EFAFEE3CCE80ULL, 0xE10EC77986103679ULL, 0xAC66DA55BED1EB5FULL, 0x2E0B7176D1978A5CULL,
        0x8DB3B5E206EACA67ULL, 0x334A71C4C0F2E29EULL, 0x17E47FD641C94862ULL, 0x5E9E7A5F19DC7A1AULL,
        0x94A0AD092C470C9DULL, 0xFDC2384703533C75ULL, 0x502184DCCEADEC47ULL, 0xA01897A6CC17886AULL,
        0x3D45E1E69EC09232ULL, 0xEAA63C6E490A96D5ULL, 0x42DC813EB4C33611ULL, 0xBD6121AD56729DC4ULL,
        0xDEAC79748CD8CB2CULL, 0xA31EFFE428B7274CULL
    };
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i)
        if (sim.requested_model == keys[i]) return i;
    assert(0 && "unknown gang vehicle request");
    return 0;
}

static void check_faction_crew(int faction, int first, int size) {
    static const int armour[] = {0, 55, 45, 30, 50, 65, 80, 90, 100};
    assert(faction > 0 && faction <= PEO_GANG_FACTION_MAX);
    assert(mod_gang_hit_faction() == faction);
    for (int i = first; i < first + size; ++i) assert(sim.armour[i] == armour[faction]);
}

#define VEH(id) (1U << V_##id)
static const unsigned faction_pool[] = {
    0,
    VEH(AVARUS) | VEH(NIGHTBLADE) | VEH(ZOMBIE) | VEH(CLIFFHANGER),
    VEH(RANCHER) | VEH(CONTENDER) | VEH(SANCHEZ),
    VEH(MANCHEZ) | VEH(SULTAN) | VEH(EMPEROR),
    VEH(TOROS) | VEH(TULIP) | VEH(SPEEDO),
    VEH(BUCCANEER) | VEH(EMPEROR) | VEH(BURRITO) | VEH(RUMPO),
    VEH(CONTENDER) | VEH(GRANGER) | VEH(DUBSTA),
    VEH(GRANGER_LX) | VEH(TOROS) | VEH(CAVALCADE) | VEH(BALLER),
    VEH(STOCKADE) | VEH(KAMACHO) | VEH(GRANGER_LX)
};
#undef VEH

static unsigned spawn_faction_wave(int faction, int style, int size) {
    int before = sim.spawned;
    int first = FIRST + sim.issued;
    unsigned vehicle = requested_vehicle();
    int bike = (vehicle >= V_SANCHEZ && vehicle <= V_CLIFFHANGER) ||
               vehicle == V_AVARUS || vehicle == V_MANCHEZ || vehicle == V_NIGHTBLADE;
    if (style == 0) {
        assert(faction_pool[faction] & (1U << vehicle));
        int initial = mod_gang_hit_current_wave() == 1;
        if (faction == 7) assert(vehicle == (initial ? V_GRANGER_LX : V_TOROS));
        if (faction == 8) assert(vehicle == (initial ? V_STOCKADE : V_KAMACHO));
    } else {
        assert(vehicle <= V_BUCCANEER);
    }
    if (style == 1) assert(vehicle <= V_YOUGA);
    if (style == 2) assert(bike);
    if (style == 3) assert(vehicle >= V_GRANGER);
    sim.seats = (bike || vehicle == V_BUCCANEER) ? 2 : 4;
    spawn_crew(size);
    assert(sim.spawned == before + ((size + sim.seats - 1) / sim.seats));
    check_faction_crew(faction, first, size);
    check_crew_loadout(PEO_GANG_TEAM_ASSAULT, first, size);
    return 1U << vehicle;
}

static void check_factions(void) {
    assert(PEO_GANG_FACTION_MAX == 8);
    unsigned selected = 0;
    for (int option = 0; option <= PEO_GANG_FACTION_MAX; ++option) {
        assert(*peo_gang_faction_name(option) && *peo_gang_faction_description(option));
        for (int i = 0; i < option; ++i)
            assert(strcmp(peo_gang_faction_name(i), peo_gang_faction_name(option)));
        unsigned models = 0;
        for (int style = 0; style <= 3; ++style) {
            for (int size = 1; size <= 4; ++size) {
                for (unsigned seed = 0; seed < 16; ++seed) {
                    start_faction_order(PEO_GANG_TEAM_ASSAULT, 1, size, seed, option, style, 0);
                    sim.first_ok = 1;
                    int chosen = mod_gang_hit_faction();
                    if (!option) selected |= 1U << chosen;
                    /* The in-flight request and replacement wave keep the original
                     * option even if the next order gets a new faction or style. */
                    ctrl.cfg.gang_faction = chosen == 1 ? 2 : 1;
                    ctrl.cfg.gang_vehicle_style = style == 2 ? 1 : 2;
                    unsigned first = spawn_faction_wave(chosen, style, size);
                    for (int i = FIRST; i < FIRST + size; ++i) sim.dead[i] = 1;
                    tick(100); tick(3100);
                    assert(mod_gang_hit_current_wave() == 2 && sim.vehicle_loads == sim.spawned + 1);
                    unsigned second = spawn_faction_wave(chosen, style, size);
                    if (!style) models |= first | second;
                    mod_gang_hit_shutdown(&frame);
                    assert(mod_gang_hit_faction() == 0);
                }
            }
        }
        if (option > 0 && option < 7) assert(models == faction_pool[option]);
    }
    assert(selected == (1U << (PEO_GANG_FACTION_MAX + 1)) - 2U);
    start_faction_order(PEO_GANG_TEAM_ASSAULT, 0, 4, 17, 255, 0, 0);
    sim.first_ok = 1;
    spawn_faction_wave(mod_gang_hit_faction(), 0, 4);
    mod_gang_hit_cancel_all(&frame);
    assert(mod_gang_hit_faction() == 0);

    /* A failed vehicle load retries distinct models within the locked
     * preference. Four eligible models exist for each case below. */
    for (int style = 0; style <= 3; ++style) {
        start_faction_order(PEO_GANG_TEAM_ASSAULT, 0, 4, 0, 1, style, 0);
        ctrl.cfg.gang_vehicle_style = style == 2 ? 1 : 2;
        sim.first_ok = sim.fail_load = 1;
        unsigned seen = 0;
        for (int i = 0; i < 4; ++i) {
            unsigned model = requested_vehicle();
            assert(!(seen & (1U << model)));
            seen |= 1U << model;
            if (!style) assert(faction_pool[1] & (1U << model));
            if (style == 1) assert(model <= V_YOUGA);
            if (style == 2) assert(model >= V_SANCHEZ && model <= V_CLIFFHANGER);
            if (style == 3) assert(model >= V_GRANGER && model < V_BUCCANEER);
            if (i != 3) tick(100);
        }
        sim.fail_load = 0;
        spawn_faction_wave(1, style, 4);
        assert(sim.vehicle_loads == 3 + sim.spawned);
        mod_gang_hit_cancel_all(&frame);
    }
    puts("PASS gang eight factions, random assignments, crew armour, fleet pools, seat capacity and order locks");
}

static void check_loadouts(void) {
    assert(PEO_GANG_TEAM_FACTION == 9 && PEO_GANG_WEAPON_DEFAULT == 9 && PEO_GANG_WEAPON_MAX == 9);
    unsigned random_kinds = 0;
    int varied = 0, saw_dsg = 0, saw_pd90 = 0;
    for (unsigned team = 0; team <= PEO_GANG_WEAPON_MAX; ++team) {
        for (int size = 1; size <= 4; ++size) {
            unsigned trials = team == PEO_GANG_TEAM_RANDOM ? 48 : 8;
            for (unsigned seed = 0; seed < trials; ++seed) {
                start_order((uint8_t)team, 1, (uint8_t)size, seed);
                sim.first_ok = 1;
                /* Changing settings after the call cannot alter this order. */
                ctrl.cfg.gang_weapon_tier = (team + 1U) % (PEO_GANG_WEAPON_MAX + 1U);
                ctrl.cfg.gang_wave_size = size == 1 ? 4 : 1;
                spawn_crew(size);
                unsigned first = check_crew_loadout(team, FIRST, size);
                for (int i = FIRST; i < FIRST + size; ++i) {
                    saw_dsg |= sim.weapon[i] == 0x3B209582U;
                    saw_pd90 |= sim.weapon[i] == 0x78F78BADU;
                    sim.dead[i] = 1;
                }
                tick(100); tick(3100);
                assert(mod_gang_hit_current_wave() == 2);
                spawn_crew(size);
                unsigned second = check_crew_loadout(team, FIRST + size, size);
                if (team == PEO_GANG_TEAM_RANDOM) {
                    random_kinds |= first | second;
                    varied |= first != second;
                }
                mod_gang_hit_shutdown(&frame);
            }
        }
    }
    assert(varied && saw_dsg && saw_pd90);
    assert(random_kinds == ((1U << (TEST_SNIPER + 1)) - (1U << TEST_PISTOL)));
    /* One bike failed to spawn. The remaining one or two seats still get
     * the first roles, so a solo heavy crew cannot receive a grenade launcher. */
    for (int seats = 1; seats <= 2; ++seats) {
        start_order(PEO_GANG_TEAM_HEAVY, 0, 4, 0);
        sim.seats = seats;
        spawn_crew(seats);
        check_crew_loadout(PEO_GANG_TEAM_HEAVY, FIRST, seats);
        mod_gang_hit_shutdown(&frame);
    }
    /* Increasing size alone cannot add a launcher to a confirmed solo crew. */
    start_order(PEO_GANG_TEAM_HEAVY, 1, 1, 0);
    sim.first_ok = 1;
    spawn_crew(1);
    check_crew_loadout(PEO_GANG_TEAM_HEAVY, FIRST, 1);
    ctrl.cfg.gang_wave_size = 4;
    sim.dead[FIRST] = 1;
    tick(100); tick(3100);
    spawn_crew(1);
    check_crew_loadout(PEO_GANG_TEAM_HEAVY, SECOND, 1);
    assert(!sim.give_count[SECOND + 1] && sim.issued == 2);
    mod_gang_hit_shutdown(&frame);
    static const uint8_t invalid[] = {10, 255};
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        start_order(invalid[i], 0, 4, 0);
        sim.first_ok = 1;
        spawn_crew(4);
        check_crew_loadout(PEO_GANG_TEAM_FACTION, FIRST, 4);
        mod_gang_hit_shutdown(&frame);
    }

    /* An explicit failure can only retry the affected member once, even when
     * both attempts fail. Check the original request and the rifle fallback. */
    static const struct { uint8_t team; int ped; enum WeaponKind kind; } cases[] = {
        {PEO_GANG_TEAM_SUPPORT, FIRST, TEST_MG},
        {PEO_GANG_TEAM_MARKSMAN, FIRST, TEST_SNIPER},
        {PEO_GANG_TEAM_HEAVY, SECOND, TEST_GRENADE},
        {PEO_GANG_TEAM_DEMOLITION, FIRST, TEST_ROCKET}
    };
    for (unsigned k = 0; k < sizeof(cases) / sizeof(cases[0]); ++k) {
        for (int failures = 1; failures <= 2; ++failures) {
            start_order(cases[k].team, 0, 2, 0);
            sim.first_ok = 1;
            int id = cases[k].ped;
            sim.failed_ped = id;
            sim.failed_gives = failures;
            spawn_crew(2);
            assert(weapon_kind(sim.first_attempt[id]) == cases[k].kind);
            assert(sim.give_count[id] == 2 && !sim.failed_gives);
            assert(weapon_kind(sim.weapon[id]) == TEST_RIFLE && sim.ammo[id] == 240);
            assert(sim.give_count[id == FIRST ? SECOND : FIRST] == 1);
            mod_gang_hit_shutdown(&frame);
        }
    }
    puts("PASS gang ten loadout options, 1-4 members, random diversity, one launcher cap, locked waves and bounded fallback");
}

static void assemble(void) {
    reset();
    tick(20);
    assert(sim.spawned == 2 && sim.cleared == 2 && g_order.want_vehicles == 1);
    assert(g_order.vehs[0].ref.lo == CAR2 && g_order.want_members == 2);
    tick(500); tick(50); tick(500); tick(50);
    assert(g_order.stage == GANG_DRIVING && sim.drivers == 1);
    assert(sim.occupant[CAR2][0].lo == FIRST && sim.occupant[CAR2][1].lo == SECOND);
    assert(mod_gang_hit_active_members() == 2);
}

static void start_faction_combat(uint8_t cap, uint8_t faction, uint32_t seed) {
    start_faction_order(PEO_GANG_TEAM_HEAVY, cap, 4, seed, faction, 2, 0);
    sim.first_ok = 1;
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_ASSEMBLING);
    spawn_crew(4);
    check_crew_loadout(PEO_GANG_TEAM_HEAVY, FIRST, 4);
    sim.distance = 8;
    tick(100); tick(100);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT && sim.attacks == 4);
    assert(!sim.occupant[CAR1][0].lo && !sim.occupant[CAR2][0].lo);
    frame.cop_count = frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .ptr=peo_resolve_entity_ref(&REF(COP)),
                                .slot=COP, .is_cop=1, .pos={5,0,0}};
}

static void start_combat(uint8_t cap) {
    /* A 4.2 s solo response, longer when covering for backup. */
    start_faction_combat(cap, PEO_FACTION_KINGFISHERS, 0);
}

static void resolve_target(void) {
    sim.dead[TARGET] = 1;
    tick(50);
    assert(mod_gang_hit_is_active() && mod_gang_hit_phase() == PEO_GANG_PHASE_RESOLVED);
    assert(sim.rel == 1 && !sim.deleted[TARGET]);
    /* The original target can stream out without cancelling the retreat. */
    sim.deleted[TARGET] = 1;
}

static void check_clear(void) {
    for (int i = CAR1; i < FIRST; ++i) assert(!sim.frozen[i]);
    assert(!mod_gang_hit_order_id());
    assert(!mod_gang_hit_is_active() && !mod_gang_hit_active_members() && !mod_gang_hit_current_wave());
    assert(!sim.active_fire);
    assert(mod_gang_hit_faction() == 0);
    for (int i = CAR1; i < CAR1 + sim.spawned; ++i) assert(sim.released[i] + sim.deleted[i] == 1);
    for (int i = FIRST; i < FIRST + sim.issued; ++i) {
        assert(!sim.registered[i]);
        assert(sim.released[i] + sim.deleted[i] == 1);
    }
    assert(!sim.deleted[COP] && !sim.deleted[PLAYER] && !sim.released[COP] && !sim.released[PLAYER]);
}

static void check_faction_loadouts(void) {
    /* Before the draw no faction is known. Preview the possibility of a
     * launcher only when the eligible crew could include a second member. */
    for (int index = 0; index < 4; ++index) {
        assert(!strcmp(peo_gang_team_member_name(PEO_GANG_TEAM_FACTION, 0, index), "随机"));
        assert(peo_gang_team_has_launcher(PEO_GANG_TEAM_FACTION, 0, index + 1) == (index >= 1));
    }
    assert(!*peo_gang_team_member_name(PEO_GANG_TEAM_FACTION, 8, -1));
    assert(!strcmp(peo_gang_team_member_name(PEO_GANG_TEAM_FACTION, 8, 4),
                   peo_gang_team_member_name(PEO_GANG_TEAM_FACTION, 8, 0)));
    assert(peo_gang_weapon_tier(-1) == PEO_GANG_TEAM_FACTION);
    /* Observe actual issue requests over the initial wave, the ordinary
     * replacement and an evacuation support wave from the same dispatch. */
    for (int size = 1; size <= 4; ++size) {
        unsigned random_factions = 0;
        for (int option = 0; option <= PEO_GANG_FACTION_MAX; ++option) {
            unsigned trials = option ? 1 : 16;
            for (unsigned seed = 0; seed < trials; ++seed) {
                start_faction_order(PEO_GANG_TEAM_FACTION, 2, size, seed, option, 2, 0);
                int faction = mod_gang_hit_faction();
                if (!option) random_factions |= 1U << faction;
                sim.first_ok = 1;
                ctrl.cfg.gang_weapon_tier = PEO_GANG_TEAM_STREET;
                ctrl.cfg.gang_faction = faction == 8 ? 1 : 8;
                ctrl.cfg.gang_wave_size = size == 1 ? 4 : 1;
                spawn_crew(size);
                check_faction_crew(faction, FIRST, size);
                check_crew_loadout(PEO_GANG_TEAM_FACTION, FIRST, size);
                for (int i = FIRST; i < FIRST + size; ++i) sim.dead[i] = 1;
                tick(100); tick(3100);
                assert(mod_gang_hit_current_wave() == 2);
                spawn_crew(size);
                check_faction_crew(faction, FIRST + size, size);
                check_crew_loadout(PEO_GANG_TEAM_FACTION, FIRST + size, size);

                sim.distance = 8;
                tick(100); tick(100);
                assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
                resolve_target();
                frame.cop_count = frame.ped_count = 1;
                frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .ptr=peo_resolve_entity_ref(&REF(COP)),
                                            .slot=COP, .is_cop=1, .pos={5,0,0}};
                for (int i = FIRST + size; i < FIRST + 2 * size; ++i) {
                    sim.dead[i] = 1;
                    sim.damage_by[i] = COP;
                }
                tick(500);
                assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT);
                tick(3100);
                assert(mod_gang_hit_current_wave() == 3);
                tick(20);
                for (int i = 0; i < size; ++i) { tick(500); tick(50); }
                assert(sim.issued == 3 * size && mod_gang_hit_active_members() == (unsigned)size);
                check_faction_crew(faction, FIRST + 2 * size, size);
                check_crew_loadout(PEO_GANG_TEAM_FACTION, FIRST + 2 * size, size);
                mod_gang_hit_cancel_all(&frame);
                check_clear();
            }
        }
        assert(random_factions == (1U << (PEO_GANG_FACTION_MAX + 1)) - 2U);
    }

    /* Change only the weapon selection between two real orders. Black Moth
     * always keeps its armour but the selected roster overrides its launcher. */
    for (int manual = 0; manual <= PEO_GANG_TEAM_RANDOM; ++manual) {
        start_faction_order(PEO_GANG_TEAM_FACTION, 0, 4, 0, PEO_FACTION_BLACK_MOTH, 2, 0);
        sim.first_ok = 1;
        ctrl.cfg.gang_weapon_tier = manual;
        spawn_crew(4);
        check_crew_loadout(PEO_GANG_TEAM_FACTION, FIRST, 4);
        mod_gang_hit_cancel_all(&frame);
        assert(sim.hud_calls == 2 && !strcmp(sim.hud[1], "已撤回队伍"));
        int32_t pending = mod_gang_hit_reserve_id();
        assert(pending > 0 && !mod_gang_hit_order_id());
        assert(mod_gang_hit_start(&frame, REF(TARGET), pending));
        assert(mod_gang_hit_order_id() == pending);
        check_acceptance(2);
        ctrl.cfg.gang_weapon_tier = PEO_GANG_TEAM_FACTION;
        spawn_crew(4);
        check_faction_crew(PEO_FACTION_BLACK_MOTH, FIRST + 4, 4);
        check_crew_loadout(manual, FIRST + 4, 4);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    /* Faction weapons use the same bounded rifle retry as explicit presets. */
    for (int failed = FIRST; failed <= SECOND; ++failed) {
        start_faction_order(PEO_GANG_TEAM_FACTION, 0, 2, 0, PEO_FACTION_BLACK_MOTH, 2, 0);
        sim.first_ok = 1;
        sim.failed_ped = failed;
        sim.failed_gives = 1;
        spawn_crew(2);
        assert(weapon_kind(sim.first_attempt[failed]) == (failed == FIRST ? TEST_MG : TEST_GRENADE));
        assert(sim.give_count[failed] == 2 && !sim.failed_gives);
        assert(weapon_kind(sim.weapon[failed]) == TEST_RIFLE && sim.ammo[failed] == 240);
        assert(sim.give_count[failed == FIRST ? SECOND : FIRST] == 1);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS faction loadouts for all sizes, fixed/random factions, both support phases, manual overrides and fallback");
}

static void start_air_case(int faction, int style, int enabled) {
    start_faction_order(PEO_GANG_TEAM_ASSAULT, 1, 4, 5, faction, style, enabled);
    sim.first_ok = 1;
    spawn_faction_wave(faction, style, 4);
    assert(!sim.heli && !sim.flights && mod_gang_hit_active_members() == 4);
}

static void await_air_fire(void) {
    for (int i = 0; i < 40 && !sim.active_fire; ++i) tick(250);
    assert(sim.active_fire && sim.fire_orders && sim.gunner_requests == 1 && sim.issued == 6);
    assert(sim.registered[sim.gunner] && sim.registered[sim.pilot]);
    assert(sim.group[sim.gunner] == 2 && sim.group[sim.pilot] == 2);
    assert(!strcmp(mod_gang_hit_member_name(REF(sim.gunner)), mod_gang_hit_member_name(REF(FIRST))));
    assert(!strcmp(mod_gang_hit_member_name(REF(sim.pilot)), mod_gang_hit_member_name(REF(FIRST))));
    assert(sim.give_count[sim.gunner] == 1 && !sim.give_count[sim.pilot]);
    assert(weapon_kind(sim.weapon[sim.gunner]) == TEST_SMG && sim.ammo[sim.gunner] == 180);
    assert(sim.weapon[sim.gunner] == (mod_gang_hit_faction() == 7 ? 0x3B209582U : 0x78F78BADU));
    check_faction_crew(mod_gang_hit_faction(), sim.gunner, 1);
    assert(sim.gunner_seat == (sim.cabin_seats == 2 ? 0 : 1));
    assert(mod_gang_hit_active_members() == 4);
}

static void check_air_support(void) {
    for (int faction = 1; faction <= PEO_GANG_FACTION_MAX; ++faction) {
        /* Neither an ineligible faction nor a manual vehicle choice gets air
         * support. The same restriction applies with the feature switched off. */
        for (int style = 0; style <= 3; ++style) {
            start_air_case(faction, style, faction < 7 || style != 0);
            for (int i = 0; i < 32; ++i) tick(250);
            assert(!sim.air_loads && !sim.air_ready && !sim.flights && sim.issued == 4);
            assert(!sim.gunner_requests && !sim.fire_orders);
            mod_gang_hit_cancel_all(&frame);
            check_clear();
        }
    }
    for (int faction = 7; faction <= 8; ++faction) {
        start_air_case(faction, 0, 1);
        for (int i = 0; i < 40 && !sim.flights; ++i) tick(250);
        assert(sim.air_loads == 1 && sim.air_model == (faction == 7 ? TEST_MAVERICK : TEST_BUZZARD));
        assert(sim.spawned == 2 && sim.issued == 5 && sim.air_ready && sim.flights);
        assert(sim.pilot == FIRST + 4 && sim.registered[sim.pilot] && !sim.give_count[sim.pilot]);
        assert(mod_gang_hit_active_members() == 4);
        await_air_fire();
        sim.distance = 8;
        tick(250); tick(250);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT && sim.attacks == 4);
        int shots = sim.fire_orders;
        if (faction == 7) {
            /* Recall during active fire clears all six owned people. */
            mod_gang_hit_cancel_all(&frame);
            tick(2500);
            assert(sim.hud_calls == 2 && !strcmp(sim.hud[1], "已撤回队伍"));
        } else {
            int inbound = sim.flights;
            PeoVec3 goal = sim.flight_goal;
            resolve_target();
            assert(!sim.active_fire && sim.fire_stops > 0);
            for (int i = 0; i < 24 && sim.flights == inbound; ++i) tick(250);
            assert(sim.flights > inbound && peo_dist(goal, sim.flight_goal) > 200.0f);
            assert(sim.air_loads == 1);
            sim.distance = 200;
            for (int i = 0; i < 80 && mod_gang_hit_is_active(); ++i) tick(500);
            check_completion();
        }
        assert(sim.fire_orders == shots);
        check_clear();
    }

    /* Failed air streaming cannot interrupt the ground crew or create an
     * orphan pilot. A delayed request must also be cancellable. */
    for (int pending = 0; pending <= 1; ++pending) {
        start_air_case(7, 0, 1);
        sim.fail_air_load = !pending;
        sim.delay_air_load = pending;
        for (int i = 0; i < 16; ++i) tick(250);
        assert(sim.air_loads && !sim.heli && !sim.air_ready && !sim.flights && sim.issued == 5);
        sim.distance = 8;
        tick(250); tick(250);
        assert(sim.attacks == 4 && mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
        mod_gang_hit_cancel_all(&frame);
        sim.fail_air_load = sim.delay_air_load = 0;
        tick(2500);
        assert(sim.issued == 5 && sim.spawned == 1 && !sim.flights);
        assert(sim.deleted[FIRST+4] && !sim.registered[FIRST+4]);
        check_clear();
    }
    puts("PASS gang aircraft models, unarmed pilots, cabin fire, departure, recall, failed and pending aircraft loads");
}

static void check_air_edges(void) {
    /* Air model and pilot share one deadline. Neither request can resume after
     * the deadline or leave an aircraft waiting without a pilot. */
    for (int pilot = 0; pilot <= 1; ++pilot) {
        start_air_case(7, 0, 1);
        sim.delay_air_load = !pilot;
        sim.delay_pilot = pilot;
        tick(250); tick(250); tick(250);
        assert(sim.air_loads == 1 - pilot && sim.issued == 5 - pilot && sim.attempts == 5);
        tick(12100);
        sim.delay_air_load = sim.delay_pilot = 0;
        tick(500); tick(500);
        assert(sim.cancelled == pilot && sim.cleared == 2 - pilot);
        assert(sim.issued == 5 - pilot && sim.spawned == 1 && !sim.flights && !sim.air_ready);
        assert(mod_gang_hit_active_members() == 4);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* The game may reject the pilot's seat after the aircraft has spawned. */
    start_air_case(8, 0, 1);
    sim.refuse_seat = 1;
    for (int i = 0; i < 10; ++i) tick(250);
    assert(sim.issued == 5 && sim.heli && !sim.flights && !sim.air_ready);
    assert(!sim.registered[FIRST + 4] && sim.deleted[FIRST + 4] && sim.deleted[sim.heli]);
    assert(mod_gang_hit_active_members() == 4 && mod_gang_hit_current_wave() == 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A passenger boarding before recall protects the aircraft and its pilot. */
    start_air_case(7, 0, 1);
    await_air_fire();
    assert(sim.pilot && sim.heli);
    sim.occupant[sim.heli][1] = REF(PLAYER);
    int shots = sim.fire_orders;
    tick(500); tick(1500);
    assert(!sim.active_fire && sim.fire_orders == shots);
    mod_gang_hit_cancel_all(&frame);
    assert(sim.released[sim.heli] && sim.released[sim.pilot]);
    assert(peo_ref_equal(sim.occupant[sim.heli][1], REF(PLAYER)));
    check_clear();

    /* A pilot who loses the seat cannot direct the new driver. */
    start_air_case(8, 0, 1);
    await_air_fire();
    assert(sim.pilot && sim.heli);
    int previous = sim.flights;
    sim.occupant[sim.heli][0] = REF(PLAYER);
    tick(500); tick(7000);
    assert(sim.flights == previous && sim.released[sim.heli] && sim.released[sim.pilot]);
    assert(!sim.registered[sim.pilot] && !sim.active_fire && mod_gang_hit_active_members() == 4);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Losing all ground members dispatches a fresh ground wave, never a second
     * aircraft. Neither air crew member counts towards the ground wave. */
    start_air_case(8, 0, 1);
    await_air_fire();
    assert(sim.pilot && sim.heli);
    for (int i = FIRST; i < FIRST + 4; ++i) sim.dead[i] = 1;
    tick(500);
    assert(!mod_gang_hit_active_members() && sim.registered[sim.pilot]);
    tick(3100);
    assert(mod_gang_hit_current_wave() == 2);
    spawn_faction_wave(8, 0, 4);
    for (int i = 0; i < 8; ++i) tick(250);
    assert(sim.air_loads == 1 && sim.issued == 10 && sim.spawned == 3 && sim.flights >= 2);
    assert(sim.gunner_requests == 1 && sim.registered[sim.gunner] && sim.registered[sim.pilot]);
    assert(mod_gang_hit_active_members() == 4);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS gang aircraft timeout, denied boarding, occupied cabin, pilot handover and one escort per order");
}

static void check_air_fire(void) {
    /* A reserved but empty rear seat cannot strand the gunner on the ground.
     * Suppress firing until a conflicting reservation is resolved. */
    start_air_case(8, 0, 1);
    for (int i = 0; i < 24 && !sim.flights; ++i) tick(250);
    assert(sim.flights && !sim.gunner_requests);
    sim.reserve_left = 1;
    for (int i = 0; i < 8; ++i) tick(250);
    assert(sim.gunner && sim.gunner_seat == 2 && !sim.fire_orders);
    sim.reserve_left = 0;
    tick(250);
    assert(sim.active_fire && sim.gunner_requests == 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();


    /* A two-seat airframe must fall back to the front passenger position. */
    start_air_case(7, 0, 1);
    sim.cabin_seats = 2;
    sim.can_see_target = 0;
    for (int i = 0; i < 16; ++i) tick(250);
    assert(sim.pilot && sim.gunner && !sim.fire_orders);
    sim.can_see_target = 1;
    sim.air_distance = 115.0f;
    await_air_fire();
    int hud_before_sample = sim.hud_calls;
    assert(!sim.shooting_logs);
    for (int i = 0; i < 16; ++i) tick(250);
    assert(sim.shooting_checks && sim.active_fire && sim.fire_orders == 1);
    assert(sim.shooting_logs == 1 && sim.hud_calls == hud_before_sample);
    /* Neither blocked LOS nor excess range can keep an existing fire task
     * alive. Do not clear the same task on every subsequent tick. */
    for (int blocked = 0; blocked < 2; ++blocked) {
        int shots = sim.fire_orders, stops = sim.fire_stops;
        if (blocked) sim.can_see_target = 0;
        else sim.air_distance = 115.5f;
        for (int i = 0; i < 12; ++i) tick(250);
        assert(!sim.active_fire && sim.fire_orders == shots && sim.fire_stops == stops + 1);
        sim.air_distance = 65.0f;
        sim.can_see_target = 1;
        await_air_fire();
        assert(sim.fire_orders > shots && sim.flights && sim.gunner_requests == 1);
    }
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* The initial task is accepted but does not result in observed shooting.
     * Allow it time, switch once, and do not interrupt a working fallback. */
    start_air_case(8, 0, 1);
    sim.shooting = 0;
    await_air_fire();
    hud_before_sample = sim.hud_calls;
    for (int i = 0; i < 8; ++i) tick(250);
    assert(sim.shooting_checks && sim.fire_orders == 1 && !sim.alternate_orders);
    assert(!sim.shooting_logs && sim.hud_calls == hud_before_sample);
    for (int i = 0; i < 6 && !sim.alternate_orders; ++i) tick(250);
    assert(sim.alternate_orders == 1 && sim.fire_orders == 2);
    sim.shooting = 1;
    for (int i = 0; i < 24; ++i) tick(250);
    sim.shooting = 0;
    tick(250); tick(250);
    sim.shooting = 1;
    tick(500);
    assert(sim.active_fire && sim.fire_orders == 2 && sim.alternate_orders == 1);
    assert(sim.shooting_logs == 1 && sim.hud_calls == hud_before_sample);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Replacement by an unrelated passenger must never transfer the task to
     * the new occupant or remove them together with the crew on recall. */
    start_air_case(8, 0, 1);
    await_air_fire();
    int shots = sim.fire_orders, seat = sim.gunner_seat + 1;
    sim.occupant[sim.heli][seat] = REF(PLAYER);
    tick(500); tick(2500);
    assert(!sim.active_fire && sim.fire_orders == shots && sim.gunner_requests == 1);
    mod_gang_hit_cancel_all(&frame);
    assert(peo_ref_equal(sim.occupant[sim.heli][seat], REF(PLAYER)));
    assert(!sim.deleted[sim.heli] && !sim.deleted[sim.pilot]);
    check_clear();

    /* Missing and dead targets take different order paths. Both stop fire. */
    start_air_case(7, 0, 1);
    await_air_fire();
    shots = sim.fire_orders;
    sim.deleted[TARGET] = 1;
    tick(250); tick(3000);
    assert(!sim.active_fire && sim.fire_orders == shots);
    check_clear();
    puts("PASS cabin seat fallback, visibility, range, alternate task, sampled fire logged without HUD, passenger takeover and missing target");
}

static void check_gunner_failures(void) {
    /* An unrelated passenger arrives after takeoff but before recruitment. */
    start_air_case(8, 0, 1);
    for (int i = 0; i < 24 && !sim.flights; ++i) tick(250);
    assert(sim.pilot && sim.heli && !sim.gunner_requests);
    sim.occupant[sim.heli][2] = REF(PLAYER);
    for (int i = 0; i < 32; ++i) tick(250);
    assert(!sim.gunner_requests && !sim.fire_orders && sim.issued == 5);
    mod_gang_hit_cancel_all(&frame);
    assert(peo_ref_equal(sim.occupant[sim.heli][2], REF(PLAYER)));
    check_clear();

    /* A helicopter with only a pilot position must still be able to escort.
     * A missing passenger seat is not an invitation to replace the pilot. */
    start_air_case(7, 0, 1);
    sim.cabin_seats = 1;
    for (int i = 0; i < 32; ++i) tick(250);
    assert(sim.flights >= 2 && sim.registered[sim.pilot] && !sim.gunner && !sim.fire_orders);
    assert(mod_gang_hit_active_members() == 4);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Reject or time out recruitment without cancelling the pilot or crew. */
    for (int timeout = 0; timeout <= 1; ++timeout) {
        start_air_case(8, 0, 1);
        sim.fail_gunner = !timeout;
        sim.delay_gunner = timeout;
        for (int i = 0; i < 64; ++i) tick(250);
        sim.fail_gunner = sim.delay_gunner = 0;
        sim.distance = 8;
        tick(500); tick(500);
        assert(sim.gunner_requests == 1 && sim.issued == 5 && !sim.gunner && !sim.fire_orders);
        assert(sim.flights >= 2 && sim.registered[sim.pilot] && !sim.give_count[sim.pilot]);
        assert(sim.attacks == 4 && mod_gang_hit_active_members() == 4);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* A failed seat transfer must not leave a firing NPC on the ground. */
    start_air_case(7, 0, 1);
    for (int i = 0; i < 24 && !sim.flights; ++i) tick(250);
    assert(sim.pilot && !sim.gunner);
    sim.refuse_seat = 1;
    for (int i = 0; i < 32; ++i) tick(250);
    assert(sim.issued == 6 && sim.gunner_requests == 1 && !sim.gunner && !sim.fire_orders);
    assert(!sim.registered[FIRST + 5] && sim.flights >= 2 && sim.registered[sim.pilot]);
    assert(mod_gang_hit_active_members() == 4);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A failed readback keeps the passenger in the aircraft. Only start
     * cabin fire when the delayed inventory or backup weapon is confirmed. */
    for (int backup = 0; backup <= 2; ++backup) {
        start_air_case(8, 0, 1);
        sim.failed_ped = FIRST + 5;
        sim.failed_gives = 1;
        sim.provide_backup = backup == 1;
        for (int i = 0; i < 32 && !sim.gunner; ++i) tick(250);
        assert(sim.gunner == sim.failed_ped && sim.give_count[sim.gunner] == 1 && !sim.failed_gives);
        assert(!sim.fire_orders && sim.registered[sim.gunner] && !sim.deleted[sim.gunner]);
        if (backup == 2) sim.weapon[sim.gunner] = sim.first_attempt[sim.gunner];
        for (int i = 0; i < 32; ++i) tick(250);
        assert(sim.basic[sim.gunner] == (backup != 2));
        assert(!!sim.fire_orders == !!backup && sim.registered[sim.gunner] && !sim.deleted[sim.gunner]);
        assert(sim.flights >= 2 && sim.registered[sim.pilot] && !sim.give_count[sim.pilot]);
        assert(mod_gang_hit_active_members() == 4 && sim.gunner_requests == 1);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* A lost pilot ends the escort, while a lost gunner only ends firing.
     * Neither event should initiate a replacement or affect ground dispatch. */
    for (int pilot = 0; pilot <= 1; ++pilot) {
        start_air_case(7, 0, 1);
        await_air_fire();
        int shots = sim.fire_orders, flights = sim.flights;
        sim.dead[pilot ? sim.pilot : sim.gunner] = 1;
        tick(250);
        assert(!sim.active_fire && !sim.registered[sim.gunner] && sim.released[sim.gunner] == 1);
        for (int i = 0; i < 30; ++i) tick(250);
        assert(sim.fire_orders == shots && sim.gunner_requests == 1 && sim.issued == 6);
        assert(mod_gang_hit_current_wave() == 1 && mod_gang_hit_active_members() == 4);
        if (pilot) {
            assert(!sim.registered[sim.pilot] && sim.flights == flights);
            assert(sim.released[sim.heli] && sim.released[sim.pilot]);
        } else {
            assert(sim.registered[sim.pilot] && sim.flights > flights && !sim.released[sim.heli]);
        }
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* An outstanding gunner request may race either recall or completion. */
    for (int complete = 0; complete <= 1; ++complete) {
        start_air_case(7, 0, 1);
        sim.delay_gunner = 1;
        for (int i = 0; i < 24 && !sim.gunner_requests; ++i) tick(250);
        assert(sim.gunner_requests == 1 && sim.issued == 5);
        if (complete) resolve_target();
        else mod_gang_hit_cancel_all(&frame);
        sim.delay_gunner = 0;
        tick(1000); tick(1000);
        assert(sim.cancelled == 1 && !sim.gunner && sim.issued == 5 && !sim.fire_orders);
        if (complete) mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS gunner request failure, timeout, seat and weapon rejection, aircrew deaths and pending cancellation");
}

static void check_order_prompts(void) {
    /* One continuous order covers takeoff, confirmed fire, a ground wipe,
     * normal reinforcements, target death and another wave during withdrawal. */
    start_faction_order(PEO_GANG_TEAM_ASSAULT, 2, 4, 5, 8, 0, 1);
    sim.first_ok = 1;
    spawn_faction_wave(8, 0, 4);
    await_air_fire();
    tick(250);
    assert(sim.shooting_logs == 1 && sim.flights && sim.hud_calls == 1);
    for (int i = FIRST; i < FIRST + 4; ++i) sim.dead[i] = 1;
    tick(500); tick(3100);
    assert(mod_gang_hit_current_wave() == 2);
    int replacement = FIRST + sim.issued;
    spawn_faction_wave(8, 0, 4);
    sim.distance = 8;
    tick(250); tick(250);
    assert(sim.attacks == 4 && mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
    resolve_target();
    assert(!sim.active_fire && sim.hud_calls == 2);

    frame.cop_count = frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .ptr=peo_resolve_entity_ref(&REF(COP)),
                                .slot=COP, .is_cop=1, .pos={5,0,0}};
    for (int i = replacement; i < replacement + 3; ++i) {
        sim.damage_by[i] = COP;
        sim.dead[i] = 1;
    }
    tick(500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT && sim.covering[replacement + 3]);
    tick(2900);
    assert(mod_gang_hit_current_wave() == 2 && sim.hud_calls == 2);
    tick(100);
    assert(mod_gang_hit_current_wave() == 3);
    int support = FIRST + sim.issued;
    tick(20);
    for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
    assert(sim.issued == 14 && mod_gang_hit_active_members() == 5);
    assert(sim.air_loads == 1 && sim.gunner_requests == 1 && sim.hud_calls == 2);

    /* Black Moth has 24 s from arrival, including dismounting.
     * An officer remaining in sight must not extend that window. */
    tick(100); tick(100);
    tick(23800);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
    for (int i = support; i < support + 4; ++i) assert(sim.covering[i] && sim.return_fire[i] == 1);
    tick(100);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING);
    for (int i = support; i < support + 4; ++i) assert(!sim.covering[i] && sim.return_fire[i] == 1);
    tick(500);
    assert(sim.escaped[support] && sim.hud_calls == 2);
    sim.distance = 125;
    tick(500);
    check_clear();
    check_completion();
    tick(5100);
    assert(sim.hud_calls == 2 && mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE);
    puts("PASS gang two HUD messages across air support, both reinforcement types and 24 s Black Moth cover");
}

static void load_support_team(void) {
    assert(g_order.stage == GANG_REQ_VEH);
    tick(20);
    for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
    assert(g_order.stage == GANG_DRIVING);
}

static void check_support_boundaries(void) {
    /* A nearby officer firing at an unrelated actor, or through a wall,
     * cannot start a fight. A confirmed incoming shot needs no casualty. */
    start_combat(2);
    resolve_target();
    sim.ground_shooter = COP;
    sim.visible = 1;
    sim.attacking[COP] = PLAYER;
    tick(250);
    assert(!g_order.evac[0].attacked && !sim.return_fire[FIRST]);
    sim.attacking[COP] = FIRST;
    sim.visible = 0;
    tick(250);
    assert(!g_order.evac[0].attacked && !sim.return_fire[FIRST]);
    sim.visible = 1;
    tick(250);
    assert(g_order.stage == GANG_WAIT_REINFORCE && g_order.evac[0].requested);
    for (int i = FIRST; i < FIRST + 4; ++i)
        assert(sim.covering[i] && sim.fire_target[i] == COP && !sim.ran[i] && !sim.boarded[i]);
    sim.ground_shooter = FIRST; /* Do not interrupt a working cover task. */
    tick(2900);
    assert(mod_gang_hit_current_wave() == 1);
    tick(100);
    load_support_team();
    tick(250); tick(250);
    assert(mod_gang_hit_current_wave() == 2 && mod_gang_hit_active_members() == 8);
    for (int i = FIRST; i < FIRST + 8; ++i) {
        /* Only idle, non-launcher shooters from the original wave recover. */
        int recovered = i > FIRST && i < FIRST + 4 && weapon_kind(sim.weapon[i]) != TEST_GRENADE;
        assert(sim.covering[i] && sim.fire_target[i] == COP);
        assert(sim.return_fire[i] == 1 + recovered && sim.ground_fire[i] == recovered);
    }
    /* This new team's fresh hit can call for help after the original 6 s window.
     * Merely inheriting the officer or taking losses would not qualify. */
    tick(5000);
    assert(!g_order.evac[1].attacked && !g_order.evac[1].requested);
    sim.damage_by[FIRST + 4] = COP;
    tick(250);
    assert(g_order.stage == GANG_WAIT_REINFORCE && g_order.evac[1].requested);
    tick(3000);
    load_support_team();
    tick(250); tick(250);
    assert(mod_gang_hit_active_members() == 12 && mod_gang_hit_current_wave() == 3);
    sim.damage_by[FIRST + 8] = COP;
    tick(3000);
    assert(g_order.stage == GANG_EVAC && !g_order.evac[2].requested);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS gang verified incoming fire, team cover, delayed support, no inherited dispatch and shared cap");
}

static void check_last_wave_cover(void) {
    for (int cap = 0; cap <= 1; ++cap) {
        start_combat((uint8_t)cap);
        if (cap) {
            for (int i = FIRST; i < FIRST + 4; ++i) sim.dead[i] = 1;
            tick(250); tick(3000);
            load_support_team();
            tick(100); tick(100);
        }
        int lead = FIRST + 4 * cap;
        sim.damage_by[lead + 1] = COP;
        tick(250);
        assert(g_order.stage == GANG_COMBAT && !g_order.evac[cap].requested);
        assert(sim.attacking[lead] == TARGET && !sim.return_fire[lead]);
        sim.distance = 50.f;
        for (int k = 0; k < 12; ++k) tick(250);
        assert(sim.approaches[lead] && mod_gang_hit_current_wave() == (unsigned)cap + 1U);
        for (int i = lead + 1; i < lead + 4; ++i) {
            assert(sim.covering[i] && sim.attacking[i] == COP && sim.return_fire[i] == 1);
            assert(!sim.approaches[i] && !sim.ground_aim[i] && !sim.ground_fire[i]);
        }
        /* A replacement pursuer is selected once, then everyone returns to
         * the live order as soon as the aggressor can no longer fight. */
        sim.dead[lead] = 1;
        tick(250);
        assert(sim.approaches[lead + 1] == 1 && !sim.covering[lead + 1]);
        assert(sim.covering[lead + 2] && sim.covering[lead + 3]);
        sim.dead[COP] = frame.peds[0].is_dead = 1;
        sim.distance = 8.f;
        tick(250);
        for (int i = lead + 1; i < lead + 4; ++i)
            assert(!sim.covering[i] && sim.attacking[i] == TARGET);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS gang zero reinforcement and final wave cover, single pursuit, reassignment and stand-down");
}

static void check_combat_support(void) {
    /* Completion may land while support is pending, spawning, driving or on foot.
     * It must neither overwrite the original squad nor cancel a responding car. */
    for (int phase = 0; phase < 4; ++phase) {
        start_combat(1);
        sim.damage_by[SECOND] = COP;
        tick(250);
        assert(g_order.stage == GANG_WAIT_REINFORCE && !g_order.exiting && g_order.evac[0].active);
        assert(sim.attacking[FIRST] == TARGET && !sim.return_fire[FIRST]);
        for (int i = SECOND; i < FIRST + 4; ++i) assert(sim.covering[i] && sim.fire_target[i] == COP);
        if (phase >= 1) tick(3000);
        if (phase >= 2) load_support_team();
        if (phase == 3) {
            tick(100); tick(100); tick(6500);
            assert(g_order.stage == GANG_COMBAT && sim.covering[SECOND]);
            sim.down = TARGET;
        } else sim.dead[TARGET] = 1;
        tick(100);
        assert(g_order.exiting && g_order.evac[0].active && sim.registered[FIRST]);
        sim.deleted[TARGET] = 1;
        if (!phase) tick(3000);
        if (phase <= 1) {
            /* The completion tick may already have polled the vehicle loader. */
            if (g_order.stage == GANG_REQ_VEH) tick(20);
            for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
        }
        tick(250); tick(250);
        assert(mod_gang_hit_active_members() == 8 && mod_gang_hit_current_wave() == 2);
        for (int i = FIRST; i < FIRST + 8; ++i)
            assert(sim.registered[i] && sim.covering[i] && sim.fire_target[i] == COP);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* If a fresh car fails to load, keep pursuing with the original team. */
    start_combat(1);
    sim.damage_by[SECOND] = COP;
    tick(250); tick(3000);
    sim.fail_load = 1;
    for (int i = 0; i < 14; ++i) tick(500);
    assert(g_order.stage == GANG_COMBAT && mod_gang_hit_active_members() == 4 && sim.issued == 4);
    for (int i = FIRST; i < FIRST + 4; ++i)
        assert(sim.registered[i] && !sim.released[i] && sim.attacking[i] == (i == FIRST ? TARGET : COP));
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Expand slot budget to PEO_MAX_GANG_SLOTS (144): a 4th wave can launch
     * while the previous 12 members are still alive. */
    start_combat(5);
    for (int wave = 0; wave < 2; ++wave) {
        sim.damage_by[FIRST + 4 * wave] = COP;
        tick(250); tick(3000);
        load_support_team();
        tick(100); tick(100);
        assert(g_order.stage == GANG_COMBAT);
    }
    sim.damage_by[FIRST + 8] = COP;
    tick(250); tick(3000);
    load_support_team();
    tick(100); tick(100);
    assert(mod_gang_hit_active_members() == 16 && g_order.stage == GANG_COMBAT);
    /* The third wave's lead driver was shot. Its second driver pursues
     * while that victim and the passengers respond to the attacking cop. */
    assert(sim.attacking[FIRST + 12] == TARGET && sim.attacking[FIRST + 9] == TARGET);
    assert(sim.covering[FIRST + 8] && sim.covering[FIRST + 10] && sim.covering[FIRST + 11]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS gang active assault support, in-flight completion, failed backup recovery and slot budget");
}

static void check_released_faction(void) {
    start_faction_combat(0, PEO_FACTION_PTT, 0);
    PeoPedSnap member = {.ref=REF(FIRST), .ptr=peo_resolve_entity_ref(&REF(FIRST)), .slot=FIRST};
    PeoPedSnap replacement = member;
    ++replacement.ref.hi;
    assert(mod_gang_hit_known_faction(&member) == PEO_FACTION_PTT);
    assert(mod_gang_hit_known_faction(&replacement) == -1);
    PeoPedSnap mixed = member;
    mixed.slot = SECOND;
    assert(mod_gang_hit_known_faction(&mixed) == -1);
    resolve_target();
    assert(!mod_gang_hit_order_id() && mod_gang_hit_known_faction(&member) == PEO_FACTION_PTT);
    ctrl.cfg.gang_faction = PEO_FACTION_KOLT;
    assert(mod_gang_hit_start(&frame, REF(PHOTO_B), 0));
    assert(mod_gang_hit_faction() == PEO_FACTION_KOLT && sim.released[FIRST] && !sim.registered[FIRST]);
    assert(mod_gang_hit_known_faction(&member) == PEO_FACTION_PTT);
    assert(!mod_gang_hit_known_faction(&replacement));
    replacement = member;
    replacement.ptr = peo_resolve_entity_ref(&REF(BYSTANDER));
    assert(!mod_gang_hit_known_faction(&replacement));
    replacement = member;
    replacement.slot = BYSTANDER;
    assert(!mod_gang_hit_known_faction(&replacement));
    mod_gang_hit_cancel_all(&frame);
    assert(mod_gang_hit_known_faction(&member) == PEO_FACTION_PTT);
    frame.mission_suspended = 1;
    tick(100);
    assert(!mod_gang_hit_known_faction(&member));
    puts("PASS confirmed PTT faction through retreat, new order, released identity and mission reset");
}

static void check_faction_cover(void) {
    static const uint32_t cover_ms[] = {0, 2400, 4200, 1800, 6000, 9000, 12000, 18000, 24000};
    unsigned draws = 0;
    /* Keep the same vehicle and weapons for every draw. The real faction,
     * not a later menu selection, must determine how long the wave fights. */
    for (unsigned seed = 0; seed < 16; ++seed) {
        start_faction_combat(0, PEO_FACTION_RANDOM, seed);
        int id = mod_gang_hit_faction();
        draws |= 1U << id;
        ctrl.cfg.gang_faction = id == 1 ? 8 : 1;
        frame.now_ms = UINT32_MAX - 900;
        resolve_target();
        sim.damage_by[FIRST] = COP;
        tick(250);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
        tick(cover_ms[id] - 100);
        for (int i = FIRST; i < FIRST + 4; ++i) assert(sim.covering[i] && sim.return_fire[i] == 1);
        tick(100);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING);
        tick(500);
        for (int i = FIRST; i < FIRST + 4; ++i) assert(!sim.covering[i] && sim.return_fire[i] == 1);
        assert(sim.escaped[FIRST] && sim.escaped[SECOND] && sim.hud_calls == 2);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    assert(draws == (1U << (PEO_GANG_FACTION_MAX + 1)) - 2U);

    /* Even a quick-response faction holds beyond 30 s under directed fire.
     * The final regroup waits for a genuine lull. */
    start_faction_combat(0, PEO_FACTION_PTT, 0);
    resolve_target();
    sim.visible = 1;
    sim.ground_shooter = COP;
    sim.attacking[COP] = SECOND;
    for (int i = 0; i < 132; ++i) tick(250);
    for (int i = FIRST; i < FIRST + 4; ++i)
        assert(sim.covering[i] && !sim.ran[i] && !sim.boarded[i] && sim.return_fire[i] >= 1);
    sim.ground_shooter = 0;
    tick(4000);
    assert(sim.covering[FIRST] && !sim.boarded[FIRST]); /* Still explicitly targeted. */
    sim.attacking[COP] = PLAYER;
    tick(THREAT_GRACE_MS - 100);
    assert(sim.covering[FIRST]);
    tick(100); tick(250);
    assert(!sim.covering[FIRST] && sim.escaped[FIRST] && sim.escaped[SECOND]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A fresh attack after boarding but before the first confirmation. Every
     * faction now commits to leaving instead of ordering another dismount. */
    for (int id = 1; id <= PEO_GANG_FACTION_MAX; ++id) {
        start_faction_combat(0, id, 0);
        resolve_target();
        int leaves = sim.leave_orders[FIRST];
        tick(1700);
        assert(sim.boarded[FIRST] && !sim.escaped[FIRST]);
        sim.damage_by[FIRST] = COP;
        tick(250); tick(250);
        for (int i = FIRST; i < FIRST + 4; ++i) {
            assert(peo_ped_is_in_any_vehicle(REF(i)) && !sim.covering[i]);
        }
        assert(sim.escaped[FIRST] && sim.escaped[SECOND]);
        tick(cover_ms[id] - 250);
        tick(250);
        for (int i = FIRST; i < FIRST + 4; ++i) {
            assert(!sim.covering[i] && !sim.ran[i] && !sim.return_fire[i]);
            assert(sim.boarded[i] == 1 && sim.leave_orders[i] == leaves);
        }
        assert(sim.escaped[FIRST] && sim.escaped[SECOND]);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS gang eight faction cover limits, random order locks, clock wrap and committed boarding");
}

static void check_sustained_cover(void) {
    /* The engine can substitute a panic task for the attack and leave the
     * combat flag set. Reassert the order once, never on every scan. */
    start_combat(0);
    sim.fleeing = FIRST;
    int before = sim.attacks;
    int clears = sim.ground_clear[FIRST];
    tick(1000);
    assert(sim.attacks == before + 1 && sim.attacking[FIRST] == TARGET);
    tick(250);
    assert(sim.attacks == before + 1);
    /* A persistent fleeing flag must trigger recovery only once
     * per member, even when both members are still flagged on the next scan. */
    tick(543);
    tick(547);
    assert(sim.combat_orders[FIRST] == 2 && sim.ground_clear[FIRST] == clears);
    sim.ground_shooter = FIRST;
    for (int i = 0; i < 4; ++i) tick(543);
    assert(sim.ground_clear[FIRST] == clears && !sim.ground_aim[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    start_combat(0);
    sim.ground_shooter = sim.fleeing = FIRST;
    before = sim.attacks;
    tick(547);
    assert(sim.attacks == before && !sim.ground_clear[FIRST]);
    assert(!(g_order.members[0].ground_logged & GROUND_FLEE_STOPPED));
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Police attack after regrouping starts, before anyone reaches a seat.
     * Allow one interruption without issuing a dismount. */
    start_combat(1);
    resolve_target();
    int leaves = sim.leave_orders[FIRST];
    sim.refuse_enter = 1;
    tick(1700);
    assert(g_order.evac[0].boarding && sim.boarded[FIRST] == 1 && !sim.escaped[FIRST]);
    sim.visible = 1;
    sim.attacking[COP] = SECOND;
    sim.ground_shooter = COP;
    tick(250);
    assert(g_order.evac[0].regroup_interrupted && !g_order.evac[0].boarding && g_order.evac[0].requested);
    for (int i = FIRST; i < FIRST + 4; ++i) assert(sim.covering[i] && sim.fire_target[i] == COP);
    frame.cop_count = frame.ped_count = 0;
    tick(500);
    assert(sim.covering[FIRST] && !g_order.evac[0].boarding);
    frame.cop_count = frame.ped_count = 1;
    sim.fleeing = FIRST;
    tick(350);
    assert(sim.return_fire[FIRST] == 2 && sim.return_fire[SECOND] == 1 && sim.leave_orders[FIRST] == leaves);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A visible hostile task permits defence, not another support call.
     * Recheck sight before every burst, even with stale in-combat flags. */
    start_combat(1);
    resolve_target();
    sim.visible = 1;
    sim.attacking[COP] = SECOND;
    tick(250); tick(1850);
    assert(sim.covering[FIRST] && sim.ground_aim[FIRST] == 1 && !g_order.evac[0].requested);
    sim.visible = 0;
    tick(500);
    assert(!sim.ground_fire[FIRST]);
    sim.visible = 1;
    tick(250);
    assert(sim.ground_fire[FIRST] == 1 && !g_order.evac[0].requested);
    sim.ground_shooter = COP;
    tick(250);
    assert(g_order.evac[0].requested && g_order.stage == GANG_WAIT_REINFORCE);
    /* Keep arriving support engaged while the original team is under fire,
     * even after the normal withdrawal delay. */
    tick(3000);
    load_support_team();
    tick(250); tick(250);
    for (int i = 0; i < 64; ++i) tick(250);
    assert(g_order.evac[0].covering && g_order.evac[1].covering && !g_order.evac[1].attacked);
    for (int i = FIRST; i < FIRST + 8; ++i)
        assert(sim.covering[i] && !sim.boarded[i] && !sim.ran[i] && sim.fire_target[i] == COP);
    sim.ground_shooter = 0;
    sim.attacking[COP] = PLAYER;
    tick(THREAT_GRACE_MS); tick(250);
    assert(sim.escaped[FIRST] && sim.escaped[FIRST + 4]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS panic recovery, late fire before seating, brief scan gaps and sight-checked cover");
}

static void check_interrupted_cover(void) {
    for (int id = PEO_FACTION_KOLT; id <= PEO_FACTION_BLACK_MOTH; ++id) {
        /* A newly arrived support wave can still dismount for cover. */
        start_faction_combat(1, id, 0);
        resolve_target();
        sim.damage_by[FIRST] = COP;
        for (int i = FIRST; i < FIRST + 4; ++i) sim.dead[i] = 1;
        tick(500); tick(3000); tick(20);
        for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
        int support = FIRST + 4;
        assert(g_order.stage == GANG_DRIVING && sim.issued == 8);
        sim.delay_exit = 1;
        tick(250);
        sim.delay_exit = 0;
        tick(2900);
        assert(peo_ped_is_in_any_vehicle(REF(support)));
        tick(100); tick(100);
        assert(!peo_ped_is_in_any_vehicle(REF(support)) && sim.covering[support]);
        sim.interrupted = support;
        sim.covering[support] = 0;
        tick(2400);
        assert(!sim.covering[support] && sim.return_fire[support] == 1);
        tick(100);
        assert(sim.covering[support] && sim.return_fire[support] == 2);
        sim.interrupted = 0;
        tick(2500);
        assert(sim.return_fire[support] == 2 && sim.return_fire[support + 1] == 1);
        tick((id == PEO_FACTION_BLACK_MOTH ? 24000 : id == PEO_FACTION_GUARDIA ? 18000 : 15000)
             - 8100);
        assert(!sim.covering[support] && mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING);
        tick(250);
        assert(sim.escaped[support] && sim.hud_calls == 2);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS gang persistent crews retry interrupted dismount and combat within original deadline");
}

static void check_cover_targets(void) {
    for (int stop = 0; stop < 3; ++stop) {
        start_faction_combat(0, PEO_FACTION_BLACK_MOTH, 0);
        resolve_target();
        frame.cop_count = frame.ped_count = 2;
        frame.peds[1] = (PeoPedSnap){.ref=REF(OTHER_COP), .ptr=peo_resolve_entity_ref(&REF(OTHER_COP)),
                                    .slot=OTHER_COP, .is_cop=1, .pos={8,0,0}};
        sim.damage_by[FIRST] = COP;
        tick(250);
        tick(11000);
        assert(sim.return_fire[SECOND] == 1 && sim.fire_target[SECOND] == COP);
        /* A second officer is ignored until a fresh attack is recorded. */
        sim.damage_by[SECOND] = OTHER_COP;
        tick(500);
        tick(250);
        for (int i = FIRST; i < FIRST + 4; ++i)
            assert(sim.covering[i] && sim.return_fire[i] == 2 && sim.fire_target[i] == OTHER_COP);
        if (!stop) {
            tick(12150); /* 23.9 seconds since the first response, not the second. */
            assert(sim.covering[FIRST]);
        } else if (stop == 1) {
            frame.peds[1].is_cuffed = 1;
        } else {
            sim.distance = 57; /* 49 m from the last contact position. */
        }
        tick(100);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING);
        frame.peds[1].is_cuffed = 0;
        sim.distance = 8;
        tick(300);
        for (int i = FIRST; i < FIRST + 4; ++i)
            assert(!sim.covering[i] && sim.return_fire[i] == 2);
        assert(sim.escaped[FIRST] && !sim.deleted[OTHER_COP] && !sim.released[OTHER_COP]);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS gang new aggressor without renewed cover, invalid officer and distance cutoff");
}

static void check_half_loss_cap(void) {
    /* Retain two survivors per wave and still reach all five reinforcements. */
    start_faction_combat(5, PEO_FACTION_BLACK_MOTH, 0);
    int32_t order_id = g_order.order_id;
    resolve_target();
    for (unsigned n = 0; n < 6; ++n) {
        assert(order_id > 0 && g_order.order_id == order_id && !mod_gang_hit_order_id());
        assert(mod_gang_hit_current_wave() == n + 1 && mod_gang_hit_active_members() == 4 + 2 * n);
        unsigned registered = 0;
        for (int i = FIRST; i < FIRST + sim.issued; ++i) registered += sim.registered[i];
        assert(registered == 4 + 2 * n);
        for (unsigned j = FIRST + 4 * n; j < FIRST + 4 * n + 2; ++j) {
            sim.damage_by[j] = COP;
            sim.dead[j] = 1;
        }
        tick(500);
        assert((mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT) == (n < 5));
        tick(3000);
        if (n < 5) {
            tick(20);
            for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
            tick(250); tick(250);
        }
    }
    assert(sim.issued == 24 && mod_gang_hit_active_members() == 12 && sim.hud_calls == 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS gang five half-loss reinforcements, peak 14 active ground slots and cleanup");
}

static void start_split_support(int player_in_first) {
    start_faction_combat(1, PEO_FACTION_BLACK_MOTH, 0);
    resolve_target();
    for (int i = FIRST; i < FIRST + 2; ++i) {
        sim.damage_by[i] = COP;
        sim.dead[i] = 1;
    }
    tick(500); tick(3000); tick(20);
    if (player_in_first) sim.occupant[CAR1 + 2][0] = REF(PLAYER);
    tick(500); tick(50);
    assert(sim.issued == 5 && sim.spawned == 4);
    assert(sim.occupant[CAR1 + 2 + player_in_first][0].lo == FIRST + 4);
    sim.far_car = CAR1 + 3 - player_in_first;
}

static void check_support_vehicles(void) {
    /* Failure to assemble must not send a lone driver or leave the reserved car frozen. */
    for (int timeout = 0; timeout <= 1; ++timeout) {
        start_split_support(timeout);
        if (timeout) {
            sim.busy = 1;
            tick(18001);
        } else {
            sim.fail_member = FIRST + 5;
            tick(500); tick(50);
        }
        assert(g_order.stage == GANG_EVAC && !sim.frozen[sim.far_car]);
        tick(250); tick(250);
        assert(!sim.return_fire[FIRST + 4] && !sim.deleted[sim.far_car]);
        if (timeout) assert(peo_ref_equal(sim.occupant[sim.far_car][0], REF(PLAYER)));
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* A distant crew must still arrive or exhaust the original 18 s deadline.
     * Losing just its driver leaves a passenger who still needs the car. */
    enum { ARRIVE, TIMEOUT, DEAD, FATAL, MISSING, LEFT_CAR };
    for (int outcome = ARRIVE; outcome <= LEFT_CAR; ++outcome) {
        start_split_support(0);
        for (int i = 0; i < 3; ++i) { tick(500); tick(50); }
        assert(sim.occupant[sim.far_car][0].lo == FIRST + 5 && sim.occupant[sim.far_car][1].lo == FIRST + 7);
        tick(250);
        assert(g_order.stage == GANG_DRIVING && !sim.return_fire[FIRST + 4]);
        if (outcome == ARRIVE) {
            sim.far_car = 0;
        } else if (outcome == TIMEOUT) {
            tick(17650);
            assert(g_order.stage == GANG_DRIVING && !sim.return_fire[FIRST + 4]);
        } else {
            sim.dead[FIRST + 5] = 1;
            tick(250);
            assert(g_order.stage == GANG_DRIVING && !sim.released[sim.far_car]);
            if (outcome == DEAD) sim.dead[FIRST + 7] = 1;
            if (outcome == FATAL) sim.fatal = FIRST + 7;
            if (outcome == MISSING) sim.deleted[FIRST + 7] = 1;
            if (outcome == LEFT_CAR) {
                sim.occupant[sim.far_car][1] = (PeoEntityRef){0};
                sim.occupant[sim.far_car][0] = REF(PLAYER);
            }
        }
        tick(100);
        assert(g_order.stage == GANG_EVAC);
        tick(250);
        assert(sim.return_fire[FIRST + 4] == (outcome != TIMEOUT));
        if (outcome >= DEAD) assert(g_order.evac[1].casualties == (outcome <= FATAL ? 2 : 1));
        if (outcome == LEFT_CAR) assert(sim.return_fire[FIRST + 7] == 1);
        mod_gang_hit_cancel_all(&frame);
        if (outcome == LEFT_CAR) assert(peo_ref_equal(sim.occupant[sim.far_car][0], REF(PLAYER)));
        check_clear();
    }
    puts("PASS gang partial support, occupied vehicles, lost crews and 18 s travel deadline");
}

static void check_faction_support(void) {
    static const uint32_t window_ms[] = {0, 20000, 22000, 20000, 22000, 23000, 24000, 24000, 28000};
    for (int id = 1; id <= PEO_GANG_FACTION_MAX; ++id) {
        /* Every faction must be able to help. Verify the last valid millisecond
         * and the exact cutoff without granting a new dispatch on arrival. */
        for (int inherit = 0; inherit <= 1; ++inherit) {
            start_faction_combat(2, id, 0);
            resolve_target();
            ctrl.cfg.gang_faction = id == 1 ? 8 : 1;
            sim.damage_by[FIRST] = COP;
            tick(250);
            assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT);
            uint32_t contact = frame.now_ms;
            tick(2900);
            assert(mod_gang_hit_current_wave() == 1);
            tick(100);
            assert(mod_gang_hit_current_wave() == 2);
            tick(20);
            for (int i = 0; i < 4; ++i) { tick(2000); tick(50); }
            check_faction_crew(id, FIRST + 4, 4);
            uint32_t travel = window_ms[id] - inherit - (frame.now_ms - contact);
            assert(travel >= 100 && travel < 18000);
            tick(travel); tick(250);
            for (int i = FIRST + 4; i < FIRST + 8; ++i) {
                assert(sim.covering[i] == inherit && sim.return_fire[i] == inherit);
                assert(peo_ped_is_in_any_vehicle(REF(i)) == !inherit);
            }
            for (int i = FIRST + 4; i < FIRST + 7; ++i) sim.dead[i] = 1;
            tick(250);
            assert(!g_order.evac[1].requested && mod_gang_hit_phase() != PEO_GANG_PHASE_SUPPORT);
            mod_gang_hit_cancel_all(&frame);
            check_clear();
        }
    }
    puts("PASS gang all-faction assistance deadlines, real attacker only and no inherited dispatch");
}

static void check_departure(void) {
    start_combat(2);
    resolve_target();
    assert(!sim.boarded[FIRST] && sim.observed);
    /* A nearby officer alone does not provoke the crew. */
    tick(1700); tick(500); tick(500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING);
    for (int i = FIRST; i < FIRST + 4; ++i)
        assert(sim.boarded[i] && !sim.return_fire[i] && sim.registered[i]);
    assert(sim.escaped[FIRST] && sim.escaped[SECOND] && sim.issued == 4);
    sim.distance = 125;
    sim.visible = 1;
    tick(1000);
    assert(mod_gang_hit_is_active());
    sim.visible = 0;
    tick(1000);
    check_clear();
    check_completion();
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_DONE);
    tick(5100);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE);

    /* Driver of the first bike dies, second bike is lost. */
    start_combat(0);
    sim.dead[FIRST] = sim.dead[CAR2] = 1;
    sim.distance = 0.f;
    sim.has_road = 0;
    resolve_target();
    tick(1700); tick(500); tick(500);
    assert(sim.escaped[FIRST + 2] && sim.ran[SECOND] && sim.ran[FIRST + 3]);
    assert(peo_dist(sim.foot_destination[SECOND], sim.foot_destination[FIRST + 3]) < 0.01f);
    assert(!sim.escaped[FIRST] && !sim.escaped[SECOND]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_DONE);

    /* Never replace a non-crew driver. A failed boarding must not hold the order forever. */
    start_combat(0);
    sim.occupant[CAR1][0] = REF(PLAYER);
    sim.refuse_enter = 1;
    frame.now_ms = UINT32_MAX - 500;
    resolve_target();
    tick(1700);
    for (int i = 0; i < 16; ++i) tick(1000);
    assert(peo_ref_equal(sim.occupant[CAR1][0], REF(PLAYER)));
    assert(!sim.escaped[FIRST] && !sim.escaped[SECOND] && sim.ran[SECOND]);
    tick(91000);
    check_clear();
    assert(!sim.deleted[CAR1]);
    assert(sim.hud_calls == 2 && !strcmp(sim.hud[1], "订单完成"));
    puts("PASS gang regroup, driver replacement, blocked seats, foot fallback, visibility, cancellation and timeout");
}

static void check_committed_departure(void) {
    /* An in-car survivor at the instant of death stays seated even when a
     * foot member is still eligible to cover the scene. */
    start_combat(0);
    sim.occupant[CAR1][0] = REF(FIRST);
    int leaves = sim.leave_orders[FIRST];
    resolve_target();
    sim.damage_by[SECOND] = COP;
    tick(250); tick(250);
    assert(sim.covering[SECOND] && !sim.covering[FIRST] && sim.leave_orders[FIRST] == leaves);
    tick(4000); tick(250);
    assert(sim.escaped[FIRST] && !sim.boarded[FIRST] && sim.leave_orders[FIRST] == leaves);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* 停滞时间不能代替司机失联时间。读空一次仍然保留撤离，确实失联才弃车。 */
    start_combat(0);
    resolve_target();
    tick(1700); tick(500); tick(500);
    assert(sim.escaped[FIRST] && peo_ref_equal(sim.occupant[CAR1][0], REF(FIRST)));
    int passenger_leaves = sim.leave_orders[FIRST + 2];
    int driver_clears = sim.ground_clear[FIRST];
    sim.stalled = 1;
    tick(2300);
    sim.occupant[CAR1][0] = (PeoEntityRef){0};
    tick(300);
    assert(!g_order.evac[0].vehs[0].abandoned && sim.leave_orders[FIRST + 2] == passenger_leaves);
    sim.occupant[CAR1][0] = REF(FIRST);
    tick(300);
    assert(!g_order.evac[0].vehs[0].missing_driver_ms && sim.ground_clear[FIRST] == driver_clears);
    sim.occupant[CAR1][0] = (PeoEntityRef){0};
    tick(300); tick(1800);
    assert(!g_order.evac[0].vehs[0].abandoned);
    tick(300);
    assert(g_order.evac[0].vehs[0].abandoned && sim.leave_orders[FIRST + 2] == passenger_leaves + 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* 正常撤离与 90 秒超时均不可清除在座司机的任务。 */
    for (int timeout = 0; timeout < 2; ++timeout) {
        start_combat(0);
        resolve_target();
        tick(1700); tick(500); tick(500);
        assert(sim.escaped[FIRST] && peo_ref_equal(sim.occupant[CAR1][0], REF(FIRST)));
        int clears = sim.ground_clear[FIRST];
        sim.distance = 125.f;
        sim.visible = timeout;
        tick(timeout ? 91000 : 1000);
        assert(sim.ground_clear[FIRST] == clears && sim.handed_off[FIRST] == 1);
        check_clear();
    }
    puts("PASS withdrawal driver confirmation, normal handoff and timeout without task clear");

    /* A 57 m walk back to the vehicle must not restart a short enter task.
     * The other vehicle is free to depart immediately. */
    start_combat(0);
    resolve_target();
    sim.far_car = CAR1;
    tick(1700); tick(5100);
    assert(sim.return_orders[FIRST] == 1 && !sim.boarded[FIRST] && sim.escaped[SECOND]);
    sim.far_car = 0;
    tick(250); tick(250);
    assert(sim.boarded[FIRST] == 1 && sim.escaped[FIRST] == 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* The engine swapped seats. Trust the actual driver, even when the
     * original driver's seat is still occupied by another crew member. */
    start_combat(0);
    resolve_target();
    leaves = sim.leave_orders[FIRST];
    tick(1700);
    sim.occupant[CAR1][0] = REF(FIRST + 2);
    sim.occupant[CAR1][1] = REF(FIRST);
    sim.unconfirmed_vehicle = FIRST + 2;
    tick(250);
    assert(!sim.escaped[FIRST + 2] && !sim.escaped[FIRST] && sim.boarded[FIRST + 2] == 1);
    sim.unconfirmed_vehicle = 0;
    tick(250);
    assert(sim.escaped[FIRST + 2] == 1 && !sim.escaped[FIRST]);
    sim.occupant[CAR1][0] = (PeoEntityRef){0};
    tick(300);
    sim.occupant[CAR1][0] = REF(FIRST + 2);
    tick(5000);
    assert(sim.escaped[FIRST + 2] == 1 && !sim.ran[FIRST + 2] && !sim.ran[FIRST]);
    assert(sim.boarded[FIRST + 2] == 1 && sim.boarded[FIRST] == 1);
    assert(sim.leave_orders[FIRST] == leaves && sim.leave_orders[FIRST + 2] == leaves);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Attacked with a passenger still trying to board. Never send the driver
     * back out, never cancel a live entry, and only the straggler goes on foot. */
    start_faction_combat(0, PEO_FACTION_BLACK_MOTH, 0);
    resolve_target();
    leaves = sim.leave_orders[FIRST];
    sim.missed_ride = FIRST + 2;
    tick(1700);
    sim.damage_by[FIRST] = COP;
    tick(5500);
    assert(!sim.escaped[FIRST] && !sim.return_fire[FIRST] && sim.boarded[FIRST + 2] == 1);
    tick(500);
    assert(sim.boarded[FIRST + 2] == 2);
    tick(BOARD_MS - 6000);
    assert(sim.escaped[FIRST] == 1 && !sim.ran[FIRST] && sim.ran[FIRST + 2] == 1);
    assert(sim.leave_orders[FIRST] == leaves && sim.boarded[FIRST] == 1);
    sim.missed_ride = 0;
    tick(500);
    assert(sim.boarded[FIRST + 2] == 2 && !sim.return_fire[FIRST + 2]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS gang committed exit, distant car, swapped seats, missing driver sample and late passenger");
}

static void check_support(void) {
    start_combat(2);
    int faction = mod_gang_hit_faction();
    check_faction_crew(faction, FIRST, 4);
    resolve_target();
    ctrl.cfg.gang_faction = faction == 1 ? 2 : 1;
    ctrl.cfg.gang_vehicle_style = 1;
    sim.damage_by[FIRST] = COP;
    sim.dead[FIRST] = sim.dead[SECOND] = 1;
    tick(500);
    assert(sim.return_fire[FIRST + 2] || sim.return_fire[FIRST + 3]);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT && mod_gang_hit_current_wave() == 1);
    sim.damage_by[FIRST + 2] = COP;
    sim.dead[FIRST + 2] = 1;
    ctrl.cfg.gang_weapon_tier = PEO_GANG_TEAM_LIGHT;
    tick(500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT);
    tick(2400);
    assert(mod_gang_hit_current_wave() == 1);
    tick(200);
    assert(mod_gang_hit_current_wave() == 2 && sim.registered[FIRST + 3]);
    assert(requested_vehicle() >= V_SANCHEZ && requested_vehicle() <= V_CLIFFHANGER);
    tick(20);
    for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
    assert(sim.issued == 8 && mod_gang_hit_active_members() == 5);
    check_faction_crew(faction, FIRST + 4, 4);
    check_crew_loadout(PEO_GANG_TEAM_HEAVY, FIRST + 4, 4);
    tick(500); tick(500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
    for (int i = FIRST + 4; i < FIRST + 8; ++i) assert(sim.return_fire[i] == 1);
    for (int i = 0; i < 32; ++i) tick(500);
    assert(sim.issued == 8 && mod_gang_hit_current_wave() == 2);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING);
    assert(sim.escaped[FIRST + 4] && sim.escaped[FIRST + 5]);
    for (int i = FIRST + 4; i < FIRST + 8; ++i) assert(sim.return_fire[i] == 1);
    frame.mission_suspended = 1;
    tick(50);
    check_clear();

    /* With no survivors left the delayed support request still needs to run. */
    start_combat(1);
    resolve_target();
    for (int i = FIRST; i < FIRST + 4; ++i) {
        sim.dead[i] = 1;
        sim.damage_by[i] = COP;
    }
    tick(500);
    assert(mod_gang_hit_is_active() && !mod_gang_hit_active_members());
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT);
    tick(3100);
    assert(mod_gang_hit_current_wave() == 2);
    /* Support arriving after the aggressor leaves cannot attack a bystander. */
    frame.ped_count = frame.cop_count = 0;
    tick(20);
    for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
    for (int i = 0; i < 6; ++i) tick(500);
    assert(sim.issued == 8 && sim.escaped[FIRST + 4] && sim.escaped[FIRST + 5]);
    for (int i = FIRST + 4; i < FIRST + 8; ++i) assert(!sim.return_fire[i]);
    sim.distance = 125;
    tick(500);
    check_clear();

    /* A police bystander does not turn unrelated deaths into a reinforcement call. */
    start_combat(2);
    resolve_target();
    for (int i = FIRST; i < FIRST + 4; ++i) sim.dead[i] = 1;
    tick(500); tick(3200);
    assert(sim.issued == 4);
    check_clear();

    /* Spending the last wave before target death also consumes the retreat budget. */
    start_combat(1);
    ctrl.cfg.gang_weapon_tier = PEO_GANG_TEAM_DEMOLITION;
    for (int i = FIRST; i < FIRST + 4; ++i) sim.dead[i] = 1;
    tick(500); tick(3100); tick(20);
    for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
    tick(100); tick(100);
    assert(mod_gang_hit_current_wave() == 2 && sim.issued == 8);
    check_crew_loadout(PEO_GANG_TEAM_HEAVY, FIRST + 4, 4);
    resolve_target();
    for (int i = FIRST + 4; i < FIRST + 8; ++i) {
        sim.dead[i] = 1;
        sim.damage_by[i] = COP;
    }
    tick(500); tick(3200);
    check_clear();
    assert(sim.issued == 8);
    puts("PASS gang withdrawal support, verified attacker, surviving crew, full loss and shared reinforcement budget");
}

static void check_withdrawal_interrupts(void) {
    /* An invalid replacement order cannot discard a team still withdrawing. */
    start_combat(1);
    resolve_target();
    assert(!mod_gang_hit_start(&frame, REF(PLAYER), 0));
    assert(mod_gang_hit_active_members() == 4 && mod_gang_hit_current_wave() == 1);
    /* The cancellation must also remove the pending support request. */
    for (int i = FIRST; i < FIRST + 3; ++i) {
        sim.dead[i] = 1;
        sim.damage_by[i] = COP;
    }
    tick(500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT);
    mod_gang_hit_cancel_all(&frame);
    tick(3500);
    check_clear();
    assert(sim.issued == 4 && sim.spawned == 2 && mod_gang_hit_order_phase() == PEO_GANG_PHASE_DONE);
    tick(1100);
    assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_IDLE);

    /* A failed vehicle load consumes only the dispatched support wave. */
    start_combat(2);
    resolve_target();
    for (int i = FIRST; i < FIRST + 3; ++i) {
        sim.dead[i] = 1;
        sim.damage_by[i] = COP;
    }
    tick(500); tick(3100);
    assert(mod_gang_hit_current_wave() == 2);
    sim.fail_load = 1;
    for (int i = 0; i < 28; ++i) tick(500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING && mod_gang_hit_current_wave() == 2);
    assert(mod_gang_hit_active_members() == 1 && sim.issued == 4 && sim.spawned == 2);
    assert(sim.registered[FIRST + 3] && sim.escaped[FIRST + 3] && !sim.deleted[FIRST + 3]);
    assert(sim.hud_calls == 2 && !strcmp(sim.hud[1], "订单完成"));
    sim.distance = 125;
    tick(500);
    check_clear();
    assert(sim.hud_calls == 2 && !strcmp(sim.hud[1], "订单完成"));

    /* A stale target alone cannot prove a melee attack. An active swing
     * qualifies before the first damage sample. */
    start_combat(0);
    resolve_target();
    sim.melee_target = FIRST;
    tick(250);
    assert(!sim.return_fire[FIRST] && !sim.return_fire[SECOND]);
    sim.melee_actor = COP;
    tick(500);
    assert(sim.return_fire[FIRST] || sim.return_fire[SECOND]);
    sim.melee_actor = sim.melee_target = 0;
    sim.dead[COP] = frame.peds[0].is_dead = 1;
    tick(500);
    ctrl.cfg.gang_enabled = 0;
    tick(500);
    check_clear();
    puts("PASS gang pending support cancellation, busy guard, melee response and disable during retreat");
}


static void check_withdrawal_edges(void) {
    /* Keep stale hit records set throughout the simulation. A much later
     * death is not a fresh police attack and cannot consume a support wave. */
    start_combat(2);
    resolve_target();
    sim.damage_by[FIRST] = COP;
    tick(500);
    tick(7000);
    load_support_team();
    tick(250); tick(250);
    for (int i = FIRST; i < FIRST + 3; ++i) sim.dead[i] = 1;
    tick(300);
    tick(3500);
    assert(mod_gang_hit_current_wave() == 2 && sim.issued == 8 && !g_order.evac[1].requested);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A dead driver occupies the seat for two frames. Wait for it to free. */
    start_combat(0);
    resolve_target();
    sim.occupant[CAR1][0] = REF(FIRST);
    sim.dead[FIRST] = 1;
    tick(1700); tick(300);
    assert(!sim.ran[FIRST + 2] && !sim.escaped[FIRST + 2]);
    sim.occupant[CAR1][0] = (PeoEntityRef){0};
    tick(500); tick(500);
    assert(sim.escaped[FIRST + 2] && !sim.ran[FIRST + 2]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Stalling leads to an irreversible exit even if the game has not
     * completed the leave-vehicle task by the next tick. */
    start_combat(0);
    resolve_target();
    tick(1700); tick(500);
    sim.stalled = sim.delay_exit = 1;
    tick(9000);
    int initial = sim.escaped[FIRST];
    assert(initial > 0 && sim.occupant[CAR1][0].lo == FIRST);
    tick(500); tick(500);
    assert(initial == sim.escaped[FIRST]);
    sim.delay_exit = 0;
    tick(3200); tick(500);
    assert(sim.ran[FIRST] && initial == sim.escaped[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A moving team can call for help without leaving the car to fight. */
    start_combat(1);
    resolve_target();
    tick(1700); tick(500);
    int prior_leaves = sim.leave_orders[FIRST];
    sim.damage_by[FIRST] = COP;
    tick(500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT && !sim.return_fire[FIRST]);
    assert(sim.leave_orders[FIRST] == prior_leaves && sim.escaped[FIRST] && !sim.ran[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Exhaust all five support waves. A missing target must never be
     * registered again, and six wipes cannot cause a seventh dispatch. */
    start_combat(5);
    resolve_target();
    for (unsigned wave = 1; wave <= 6; ++wave) {
        assert(mod_gang_hit_current_wave() == wave);
        check_crew_loadout(PEO_GANG_TEAM_HEAVY, FIRST + 4 * (wave - 1), 4);
        for (unsigned j = 0; j < 4; ++j) {
            int ped = FIRST + 4 * (wave - 1) + j;
            sim.damage_by[ped] = COP;
            sim.dead[ped] = 1;
        }
        tick(500);
        if (wave < 6) {
            assert(mod_gang_hit_phase() == PEO_GANG_PHASE_SUPPORT);
            tick(3100); tick(20);
            for (int j = 0; j < 4; ++j) { tick(500); tick(50); }
            tick(500);
        }
    }
    tick(3500);
    assert(sim.issued == 24 && sim.spawned == 12);
    check_clear();
    check_completion();
    puts("PASS stale damage, occupied driver seat, delayed exit, no pursuit and five-wave cap");
}

static void check_order_identity(void) {
    start_order(PEO_GANG_TEAM_HEAVY, 0, 2, 0);
    int32_t first = mod_gang_hit_order_id();
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    /* Same target and same game timestamp, without any intervening tick. */
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    int32_t second = mod_gang_hit_order_id();
    assert(second > 0 && second != first);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    start_order(PEO_GANG_TEAM_HEAVY, 0, 2, 0);
    assert(mod_gang_hit_order_id() != first && mod_gang_hit_order_id() != second);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS gang distinct order IDs on same-frame replacement and reinitialization");
}

static void check_failed_fleet(void) {
    /* Each vehicle model must independently reach the driving state. */
    const unsigned logged[] = {V_TULIP, V_TOROS, V_SPEEDO, V_PRIMO};
    for (unsigned i = 0; i < 4; ++i) {
        start_faction_order(PEO_GANG_TEAM_FACTION, 2, 3, 0, PEO_FACTION_SAN4SAN, 0, 0);
        sim.seats = 4;
        sim.first_ok = 1;
        g_order.veh_spec_idx = (uint8_t)logged[i];
        peo_async_veh_release(&g_order.veh_load);
        request_fleet(&frame, peo_ent_coords(REF(TARGET)));
        assert(requested_vehicle() == logged[i]);
        spawn_crew(3);
        assert(sim.issued == 3 && sim.spawned == 1 && sim.drivers == 1);
        assert(sim.occupant[CAR1][0].lo == FIRST);
        sim.distance = 8;
        tick(100); tick(100);
        assert(sim.attacks == 3);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    start_order(PEO_GANG_TEAM_FACTION, 0, 4, 0);
    sim.moving_target = sim.first_ok = 1;
    spawn_crew(4);
    assert(sim.chase_orders == 2 && !sim.drivers);
    sim.moving_target = 0;
    tick(2250);
    assert(sim.drivers == 2 && sim.chase_orders == 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* 1.5.36: after seats -1/0/1 the last real sample was 59.4 m from a pedestrian. */
    start_faction_order(PEO_GANG_TEAM_FACTION, 2, 3, 0, PEO_FACTION_SAN4SAN, 0, 0);
    sim.seats = 4;
    sim.first_ok = 1;
    spawn_crew(3);
    sim.distance = 59.4f;
    tick(100);
    sim.speeding = 1;
    for (int i = 0; i < 3; ++i) tick(2250);
    assert(sim.drivers == 1 && !sim.attacks);
    sim.target_x = 12.f;
    tick(50);
    assert(sim.drivers == 2);
    sim.distance = 24.f;
    sim.delay_exit = 1;
    tick(50); tick(250);
    assert(sim.halts == 1 && !sim.attacks && !g_order.vehs[0].dismount_ordered);
    sim.speeding = 0;
    tick(100); tick(100);
    assert(!sim.attacks && g_order.stage == GANG_DRIVING && g_order.vehs[0].dismount_ordered);
    sim.delay_exit = 0;
    tick(2500);
    assert(!sim.attacks);
    tick(100);
    assert(sim.attacks == 3 && g_order.stage == GANG_COMBAT);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS 59m approach, single route, moving destination, braking and delayed dismount");
    /* The driver was confirmed earlier, but the seat changed before departure. */
    start_order(PEO_GANG_TEAM_FACTION, 0, 2, 0);
    sim.first_ok = 1;
    tick(20); tick(500); tick(50); tick(500);
    assert(sim.occupant[CAR1][0].lo == FIRST);
    sim.dead[FIRST] = 1;
    tick(50);
    assert(!sim.drivers && !sim.chase_orders && !mod_gang_hit_is_active());
    check_clear();
    puts("PASS pursuit of a moving target, route update and driver loss before departure");
    puts("PASS console fleet regression: Tulip, Toros, Speedo, Primo with three confirmed occupants");

    start_faction_order(PEO_GANG_TEAM_FACTION, 2, 3, 0, PEO_FACTION_SAN4SAN, 0, 0);
    sim.fail_load = 1;
    unsigned tried = 0;
    for (int i = 0; i < 4; ++i) {
        unsigned model = requested_vehicle();
        assert(!(tried & (1U << model)));
        tried |= 1U << model;
        tick(500);
    }
    assert(sim.vehicle_loads == 4 && sim.cleared == 4 && !sim.spawned);
    assert(!sim.issued && !sim.attempts && !sim.drivers && sim.rel == 1);
    assert(sim.hud_calls == 2 && strstr(sim.hud[1], "派车失败"));
    check_clear();

    reset();
    sim.pending_car = sim.timeout_car = 1;
    tick(500);
    assert(sim.vehicle_loads == 1 && sim.cleared == 1 && !sim.attempts);
    check_clear();

    /* Only one replacement after a submitted timeout, on another road with another model. */
    start_faction_order(PEO_GANG_TEAM_FACTION, 2, 3, 0, PEO_FACTION_SAN4SAN, 0, 0);
    sim.first_ok = sim.other_road = sim.pending_car = sim.timeout_car = 1;
    unsigned initial_vehicle = requested_vehicle();
    tick(500);
    assert(sim.vehicle_loads == 2 && requested_vehicle() != initial_vehicle);
    assert(g_order.veh_load.pos.x == -125.f);
    sim.seats = 4;
    spawn_crew(3);
    assert(sim.drivers == 1 && sim.issued == 3);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    reset();
    sim.other_road = sim.pending_car = sim.timeout_car = 1;
    tick(500);
    sim.pending_car = 2;
    tick(500);
    assert(sim.vehicle_loads == 2 && !sim.drivers && !mod_gang_hit_is_active());
    check_clear();

    reset();
    sim.has_road = 0;
    sim.fail_load = 1;
    tick(500); tick(500);
    assert(sim.vehicle_loads == 1 && !sim.issued && !sim.spawned);
    check_clear();

    for (int cancel = 0; cancel <= 1; ++cancel) {
        reset();
        sim.pending_car = sim.first_ok = 1;
        tick(100); tick(500);
        assert(sim.vehicle_loads == 1 && !sim.spawned && !sim.attempts);
        sim.pending_car = 2;
        tick(500); tick(500);
        assert(sim.vehicle_loads == 2 && sim.spawned == 1 && !sim.attempts);
        assert(sim.mission[CAR1] && g_order.veh_load.pos.x > 129.4f && g_order.veh_load.pos.x < 129.6f);
        if (cancel) {
            mod_gang_hit_cancel_all(&frame);
            sim.pending_car = 0;
            tick(500);
            assert(sim.deleted[CAR1] && sim.cleared == 2 && sim.spawned == 1 && !sim.issued);
        } else {
            sim.pending_car = 0;
            spawn_crew(4);
            assert(sim.drivers == 2 && sim.spawned == 2 && sim.cleared == 2);
            assert(sim.occupant[CAR1][0].lo == FIRST && sim.occupant[CAR2][0].lo == SECOND);
            sim.distance = 8;
            tick(100); tick(100);
            assert(sim.attacks == 4 && mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
            mod_gang_hit_cancel_all(&frame);
        }
        check_clear();
    }
    puts("PASS vehicle-only dispatch, four rejections, isolated replacement on timeout, delayed bikes and cancellation");
}

static void check_member_identity(void) {
    static const uint64_t drivers[] = {
        0, 0xF409F72CEE49EDE6ULL, 0xC6781EFA67D2DAE7ULL, 0x7762B0CFE2AE1A4AULL,
        0xBC50B64D025B33B9ULL, 0x738D7DEA1347CCC9ULL, 0xBC9FF63ECE77DB3CULL,
        0x3A978560BD62CDE3ULL, 0xB71CA950F8EADFE5ULL
    };
    static const char *const names[] = {
        NULL, "终章帮", "翠鸟帮", "PTT帮", "S4S帮", "M7帮", "寇特帮", "加迪亚帮", "黑蛾帮"
    };
    for (int faction = 1; faction <= PEO_GANG_FACTION_MAX; ++faction) {
        start_faction_order(PEO_GANG_TEAM_FACTION, 0, 2, 0, faction, 2, 0);
        sim.first_ok = 1;
        spawn_crew(2);
        assert(sim.models[FIRST] == drivers[faction] && sim.models[SECOND] != drivers[faction]);
        assert(!strcmp(mod_gang_hit_member_name(REF(FIRST)), names[faction]));
        assert(!strcmp(mod_gang_hit_member_name(REF(SECOND)), names[faction]));
        assert(!mod_gang_hit_member_name(REF(TARGET)));
        assert(!mod_gang_hit_member_name((PeoEntityRef){FIRST, 13})); /* recycled slot */
        resolve_target();
        assert(!strcmp(mod_gang_hit_member_name(REF(FIRST)), names[faction]));
        mod_gang_hit_cancel_all(&frame);
        assert(!mod_gang_hit_member_name(REF(FIRST)));
        check_clear();
    }
    start_faction_order(PEO_GANG_TEAM_FACTION, 0, 2, 0, PEO_FACTION_SAN4SAN, 2, 0);
    sim.first_ok = 1;
    sim.invalid_model = 0xBC50B64D025B33B9ULL;
    sim.missing_model = 0xB878414F80DF5B42ULL;
    tick(20); tick(500); tick(50);
    assert(sim.issued == 0 && sim.attempts == 1);
    tick(500); tick(50); tick(500); tick(50);
    assert(sim.issued == 2 && sim.drivers == 1);
    assert(sim.models[FIRST] == 0x339426C6C267F239ULL && sim.models[SECOND] == sim.models[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    start_faction_order(PEO_GANG_TEAM_FACTION, 0, 2, 0, PEO_FACTION_M7, 2, 0);
    sim.first_ok = sim.reject_models = 1;
    tick(20); tick(500);
    assert(!sim.attempts && !sim.issued && !sim.drivers);
    check_clear();
    puts("PASS full faction keys, fallback restricted to same gang, no civilian substitution and faction names");
}

static void check_dismount_gear(void) {
    assemble();
    sim.weapon[FIRST] = 0; /* inventory dropped on exit */
    sim.holstered[SECOND] = 1;
    sim.distance = 10.f;
    tick(100); tick(100);
    assert(sim.attacks == 2 && sim.give_count[FIRST] == 2 && sim.weapon[FIRST] == sim.first_attempt[FIRST]);
    assert(sim.give_count[SECOND] == 1 && sim.selected[SECOND] == 1 && !sim.holstered[SECOND]);
    sim.group[FIRST] = 8;
    sim.attacking[FIRST] = SECOND;
    tick(250);
    assert(sim.group[FIRST] == 2 && sim.redirected[FIRST] == 1 && sim.attacking[FIRST] == TARGET);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    for (int melee = 0; melee <= 1; ++melee) {
        start_order(melee ? PEO_GANG_TEAM_STREET : PEO_GANG_TEAM_ASSAULT, 0, 2, 0);
        sim.first_ok = 1;
        sim.no_gear = FIRST;
        spawn_crew(2);
        sim.distance = 8.f;
        tick(100); tick(100);
        for (int i = 0; i < 6; ++i) tick(1000);
        assert(sim.give_count[FIRST] == 3 && sim.basic[FIRST] == !melee);
        assert(sim.give_count[SECOND] == 1 && !sim.basic[SECOND]);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS lost/holstered gear, bounded fallback and friendly task correction");
}

static void check_downed_target(void) {
    /* The phone and direct calls must be able to select a living, prone NPC
     * already on the ground before assembly begins. */
    reset();
    mod_gang_hit_cancel_all(&frame);
    sim.ragdoll = TARGET;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    sim.first_ok = 1;
    sim.seats = 4;
    spawn_crew(g_order.want_members);
    sim.distance = 10.f;
    tick(100); tick(100);
    assert(sim.attacks == g_order.spawned_members && !g_order.exiting);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A stale "in combat" flag is possible after the target falls. Refresh
     * only at the command interval, leaving active shots and melee alone. */
    start_combat(0);
    int order = mod_gang_hit_order_id();
    sim.ground_shooter = FIRST;
    sim.melee_actor = SECOND;
    int *states[] = {&sim.ragdoll, &sim.knocked, &sim.stunned};
    for (unsigned i = 0; i < sizeof(states) / sizeof(*states); ++i) {
        *states[i] = TARGET;
        int before = sim.attacks;
        tick(2499);
        assert(sim.attacks == before);
        tick(1);
        assert(sim.attacks == before + 2);
        tick(2500);
        assert(sim.attacks == before + 4 && !sim.dead[TARGET]);
        assert(sim.rel == 3 && mod_gang_hit_order_id() == order && sim.hud_calls == 1);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT && !g_order.exiting);
        *states[i] = 0;
    }
    int before = sim.attacks;
    tick(2500);
    assert(sim.attacks == before && sim.ground_aim[FIRST + 2] == 1); /* target recovered */
    sim.attacking[FIRST + 2] = 0; /* lost the order target despite combat flag */
    sim.ground_shooter = FIRST + 3;
    int sniper_aim = sim.ground_aim[FIRST + 3];
    tick(2500);
    assert(sim.ground_aim[FIRST + 3] == sniper_aim); /* never interrupt live fire */
    assert(sim.attacks == before + 1 && sim.attacking[FIRST + 2] == TARGET);
    sim.knocked = TARGET;
    resolve_target();
    sim.distance = 125.f;
    tick(1700); tick(500);
    assert(sim.attacks == before + 1);
    check_completion();
    check_clear();

    start_air_case(PEO_FACTION_GUARDIA, 0, 1);
    await_air_fire();
    tick(3000);
    assert(sim.active_fire && !sim.dead[TARGET]);
    sim.fatal = TARGET;
    tick(50);
    assert(!mod_gang_hit_order_id() && mod_gang_hit_order_phase() == PEO_GANG_PHASE_DONE);
    assert(!sim.active_fire && sim.fire_stops > 0);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    start_combat(0);
    sim.stunned = TARGET;
    sim.deleted[TARGET] = 1;
    tick(2500);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE && sim.attacks == 4);
    check_clear();
    start_combat(0);
    sim.knocked = sim.down = TARGET;
    tick(50);
    assert(!sim.dead[TARGET] && g_order.exiting && !mod_gang_hit_order_id());
    assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_DONE && sim.hud_calls == 2);
    assert(!strcmp(sim.hud[1], "订单完成"));
    int old_id = g_order.order_id;
    assert(mod_gang_hit_start(&frame, REF(PHOTO_B), 0));
    assert(mod_gang_hit_order_id() && mod_gang_hit_order_id() != old_id && !g_order.exiting);
    assert(!sim.deleted[FIRST] && sim.released[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    puts("PASS neutral targets, temporary falls, confirmed incapacitation, immediate completion and new order");
}

static int32_t photo_order(int count, int members, int air) {
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, members, 5, PEO_FACTION_GUARDIA, air ? 0 : 2, air);
    PeoEntityRef photo[] = {REF(TARGET), REF(PHOTO_B), REF(PHOTO_C), REF(PHOTO_D)};
    int32_t id = mod_gang_hit_reserve_id();
    sim.first_ok = 1;
    sim.group[PHOTO_B] = 11;
    sim.group[PHOTO_C] = 12;
    sim.group[PHOTO_D] = 13;
    assert(mod_gang_hit_start_group(&frame, photo, count, id));
    assert(mod_gang_hit_order_id() == id && mod_gang_hit_current_wave() == 1);
    for (int i = 0; i < count; ++i) assert(peo_ped_get_rel_group(photo[i]) == (i ? 10U + (uint32_t)i : 1U));
    check_acceptance(0);
    /* The order owns a copy. A closer pedestrian wasn't in the photo. */
    memset(photo, 0, sizeof(photo));
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(BYSTANDER), .slot=BYSTANDER, .pos={1,0,0}};
    return id;
}

static void check_on_duty_orders(void) {
    PeoEntityRef photo[] = {REF(TARGET), REF(PHOTO_B)};
    for (int mode = 0; mode < 3; ++mode) {
        prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 4, 5, PEO_FACTION_GUARDIA, 2, 0);
        int32_t id = mod_gang_hit_reserve_id();
        for (int duty = 1; duty >= 0; --duty) {
            frame.player_on_duty = (uint8_t)duty;
            int accepted = mode == 0 ? mod_gang_hit_start_group(&frame, photo, 2, id) :
                           mode == 1 ? mod_gang_hit_start_kidnap(&frame, REF(TARGET), id) :
                                       mod_gang_hit_start_hold(&frame, (PeoVec3){12.f, 10.f, 0.f}, id);
            assert(accepted == !duty && mod_gang_hit_order_id() == (duty ? 0 : id));
            if (duty) assert(!mod_gang_hit_is_active() && !sim.hud_calls && !mod_gang_hit_faction());
        }
        mod_gang_hit_cancel_all(&frame);
    }
    puts("PASS duty blocks all three gang order types, same targets available off duty");
}

static void check_photo_orders(void) {
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 4, 5, PEO_FACTION_GUARDIA, 2, 0);
    PeoEntityRef refs[] = {REF(TARGET), REF(PHOTO_B)};
    assert(!mod_gang_hit_start_group(&frame, NULL, 1, 0));
    assert(!mod_gang_hit_start_group(&frame, refs, 0, 0));
    assert(!mod_gang_hit_start_group(&frame, refs, PEO_PHOTO_MAX + 1, 0));
    frame.partner_ref = REF(PHOTO_C);
    sim.dead[PHOTO_D] = 1;
    sim.deleted[PHOTO_B] = 1;
    /* 无限制目标放宽后，玩家自身、已删除、已死亡、重复目标仍拒绝；警察与搭档允许下单。 */
    const int rejected[] = {PLAYER, PHOTO_B, PHOTO_D, TARGET};
    for (unsigned i = 0; i < sizeof(rejected) / sizeof(*rejected); ++i) {
        refs[1] = REF(rejected[i]);
        assert(!mod_gang_hit_start_group(&frame, refs, 2, 0));
        assert(!mod_gang_hit_is_active() && sim.rel == 1 && !sim.vehicle_loads);
    }

    /* Four subjects and two bikes share one wave. Dismount order is 0, 2, 1, 3. */
    int32_t id = photo_order(4, 4, 0);
    spawn_crew(4);
    assert(sim.spawned == 2 && sim.drivers == 2 && !sim.attacks);
    assert(sim.rel == 1 && sim.target_neutral && sim.crew_hostile);
    sim.distance = 8;
    tick(100); tick(100);
    assert(sim.attacks == 4 && mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
    int assigned[N] = {0};
    for (int i = FIRST; i < FIRST + 4; ++i) ++assigned[sim.attacking[i]];
    assert(assigned[TARGET] == 1 && assigned[PHOTO_B] == 1 && assigned[PHOTO_C] == 1 && assigned[PHOTO_D] == 1);
    sim.knocked = PHOTO_C;
    sim.dead[PHOTO_B] = 1;
    tick(50);
    assert(sim.group[PHOTO_B] == 11 && sim.attacks == 5 && mod_gang_hit_order_id() == id);
    sim.deleted[PHOTO_B] = 1;
    sim.dead[PHOTO_D] = sim.dead[TARGET] = 1;
    tick(50);
    for (int i = FIRST; i < FIRST + 4; ++i) assert(sim.attacking[i] == PHOTO_C);
    assert(!g_order.exiting && sim.group[PHOTO_D] == 13 && sim.group[PHOTO_C] == 3);
    assert(sim.rel == 1 && sim.hud_calls == 1 && sim.spawned == 2);
    sim.down = PHOTO_C;
    tick(100);
    assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_DONE && !mod_gang_hit_order_id());
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_RESOLVED && sim.group[PHOTO_C] == 12);
    sim.distance = 125.f;
    tick(1700); tick(500);
    check_completion();
    check_clear();

    /* A small team must still reach every subject. A replacement wave keeps
     * the remaining selection and the original order ID. */
    id = photo_order(3, 1, 0);
    spawn_crew(1);
    sim.distance = 8;
    tick(100); tick(100);
    assert(sim.attacking[FIRST] == TARGET);
    sim.dead[TARGET] = 1;
    tick(50);
    assert(sim.attacking[FIRST] == PHOTO_B);
    sim.dead[FIRST] = 1;
    tick(50);
    sim.dead[PHOTO_B] = 1;
    tick(3000);
    spawn_crew(1);
    tick(100); tick(100);
    assert(sim.attacking[SECOND] == PHOTO_C && mod_gang_hit_order_id() == id);
    assert(sim.hud_calls == 1 && mod_gang_hit_current_wave() == 2);
    sim.group[PHOTO_C] = 99; /* another owner changed this pedestrian */
    mod_gang_hit_cancel_all(&frame);
    assert(sim.rel == 1 && sim.group[PHOTO_B] == 11 && sim.group[PHOTO_C] == 99);
    check_clear();

    /* Both a missing reference and a recycled entity slot are terminal but
     * cannot be counted as death. Do not touch a later occupant's group. */
    for (int recycled = 0; recycled <= 1; ++recycled) {
        photo_order(2, 2, 0);
        spawn_crew(2);
        sim.distance = 8;
        tick(100); tick(100);
        assert(sim.attacking[FIRST] == TARGET && sim.attacking[SECOND] == PHOTO_B);
        if (recycled) sim.recycled = PHOTO_B;
        else sim.deleted[PHOTO_B] = 1;
        tick(100);
        assert(sim.attacking[SECOND] == TARGET && sim.group[PHOTO_B] == 3);
        sim.recycled = sim.deleted[PHOTO_B] = 0;
        sim.group[PHOTO_B] = 97;
        tick(500);
        sim.dead[TARGET] = 1;
        tick(50);
        assert(sim.group[PHOTO_B] == 97 && sim.rel == 1 && sim.attacks == 3);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE && strstr(sim.hud[1], "未完成"));
        check_clear();
    }

    /* The primary subject dies while the driver is braking. The survivor has
     * moved away. Do not unload at the previous destination. */
    photo_order(2, 2, 0);
    spawn_crew(2);
    sim.speeding = 1;
    sim.distance = 8.f;
    tick(100);
    assert(sim.halts == 1 && sim.drivers == 1);
    sim.dead[TARGET] = 1;
    sim.target_x = 55.f;
    tick(100);
    assert(sim.drivers == 1 && sim.occupant[CAR1][0].lo == FIRST);
    sim.speeding = 0;
    tick(100);
    assert(sim.drivers == 2 && sim.drive_dest == 55.f && sim.occupant[CAR1][0].lo == FIRST);
    sim.distance = 50.f;
    tick(100); tick(100);
    assert(sim.attacking[FIRST] == PHOTO_B && sim.attacking[SECOND] == PHOTO_B);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* The same order may change its driving and air targets, even if both
     * subjects are in vehicles. An old fire task must stop before firing again. */
    photo_order(3, 4, 1);
    sim.moving_target = 1;
    sim.target_car = TARGET_CAR;
    sim.target_speed = 11.f;
    sim.occupant[TARGET_CAR][0] = REF(TARGET);
    sim.occupant[TARGET_CAR][1] = REF(PHOTO_B);
    spawn_faction_wave(PEO_FACTION_GUARDIA, 0, 4);
    assert(sim.chase_orders == 1 && sim.chase_target == TARGET);
    await_air_fire();
    assert(sim.air_target == TARGET);
    sim.dead[TARGET] = 1;
    tick(50);
    assert(!sim.active_fire && sim.fire_stops == 1 && sim.chase_target == PHOTO_B);
    tick(250);
    assert(sim.active_fire && sim.air_target == PHOTO_B && sim.gunner_requests == 1);
    mod_gang_hit_cancel_all(&frame);
    assert(sim.rel == 1 && sim.group[PHOTO_B] == 11 && sim.group[PHOTO_C] == 12);
    check_clear();
    puts("PASS group photo selection, assignment, retargeting, shared waves, stale identity, air and chase handoff");
}

#include "drive_cases.h"

static void check_departing_route(void) {
    /* A stationary pedestrian and a car moving away from the destination. */
    assemble();
    sim.distance = 44.8f;
    tick(100);
    sim.distance = 52.3f;
    tick(1900);
    assert(sim.drivers == 1);
    sim.distance = 76.3f;
    sim.road_dest = 6.f;
    tick(3000);
    assert(sim.drivers == 2 && sim.drive_dest == 6.f);
    sim.distance = 149.9f;
    tick(5000);
    assert(sim.drivers == 3 && sim.drive_dest == 0.f);
    tick(5000); tick(11000);
    assert(sim.drivers > 3 && !sim.attacks && g_order.stage == GANG_DRIVING);
    tick(GANG_ROUTE_MAX_MS - 26000U);
    assert(!sim.attacks && !sim.dead[TARGET] && sim.rel == 1);
    check_clear();

    start_order(PEO_GANG_TEAM_FACTION, 0, 4, 0);
    sim.first_ok = 1;
    spawn_crew(4);
    sim.distance = 9.f;
    sim.far_car = CAR2;
    tick(100); tick(100);
    assert(sim.attacks == 2);
    sim.distance = 150.f;
    sim.far_car = 0;
    tick(26000);
    assert(g_order.stage == GANG_DRIVING && !sim.released[CAR2]);
    tick(GANG_ROUTE_MAX_MS - 26000U);
    assert(sim.attacks == 2 && mod_gang_hit_active_members() == 2 && g_order.stage == GANG_COMBAT);
    assert(sim.released[CAR2] && !sim.released[CAR1]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS 44.8/52.3/76.3/149.9 m divergence, node correction and single-car route rejection");
}

static void check_delayed_air_and_combat_corpse(void) {
    /* R-01: 飞行员与机舱枪手跨帧延迟入座时，宽限期内不应误删并应成功升空开火 */
    start_air_case(8, 0, 1);
    sim.refuse_seat = 1;
    for (int i = 0; i < 6 && g_air.stage != AIR_BOARDING; ++i) tick(250);
    assert(g_air.stage == AIR_BOARDING && sim.heli && !sim.deleted[sim.heli] && !sim.flights);
    tick(250);
    assert(g_air.stage == AIR_BOARDING && !sim.deleted[sim.heli]);
    sim.refuse_seat = 0;
    tick(300);
    tick(50);
    assert(g_air.stage == AIR_ESCORT && sim.flights == 1);
    /* 同样模拟枪手首帧入座延迟，跨帧复核后完成配枪与开火 */
    sim.refuse_seat = 1;
    for (int i = 0; i < 12 && g_air.gun_stage != GUN_BOARDING; ++i) tick(250);
    assert(g_air.gun_stage == GUN_BOARDING && g_air.gun_slot && !sim.fire_orders);
    tick(250);
    assert(g_air.gun_stage == GUN_BOARDING && g_air.gun_slot);
    sim.refuse_seat = 0;
    for (int i = 0; i < 6 && !sim.active_fire; ++i) tick(300);
    assert(sim.active_fire && sim.gunner && g_air.gun_stage == GUN_READY);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* R-09: 交火期阵亡且尸体仍在车内时，转入撤离后不应被误判为陌生人占座导致弃车 */
    assemble();
    sim.distance = 8;
    sim.delay_exit = 1;
    tick(100);
    sim.dead[SECOND] = 1;
    tick(100);
    assert(!g_order.members[1].active && peo_ref_equal(g_order.members[1].ref, REF(SECOND)));
    sim.delay_exit = 0;
    resolve_target();
    tick(200);
    assert(g_order.evac[0].active && !g_order.evac[0].vehs[0].abandoned);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS delayed aircrew boarding confirmation and combat corpse seat ownership");
}

static void check_ground_officer_identity(void) {
    /* A photographed officer can transiently fail the role query after
     * drawing a weapon. Never rewrite that officer's relationship group. */
    for (int mode = 0; mode < 3; ++mode) {
        prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 1, 0, PEO_FACTION_GUARDIA, 2, 0);
        sim.rel = 9;
        sim.first_ok = sim.target_is_cop = 1;
        assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
        assert(g_order.targets[0].was_cop);
        sim.target_is_cop = 0;
        sim.can_see_target = 0;
        spawn_crew(1);
        sim.distance = 10.f;
        tick(100); tick(100);
        assert(!sim.attacks && sim.rel == 9 && !sim.hold_rel_state[9]);
        sim.can_see_target = 1;
        sim.lose_after_los = mode;
        GangMember *m = &g_order.members[0];
        g_order.scanning = 1;
        frame.now_ms += 1000;
        maintain_ground_attack(m, &frame);
        if (mode) {
            assert((sim.unresolved || sim.recycled) && !m->assignment && !sim.attacks);
            assert(sim.rel == 9 && !sim.hold_rel_state[9]);
            sim.lose_after_los = sim.unresolved = sim.recycled = 0;
            frame.now_ms += 250;
            maintain_ground_attack(m, &frame);
        }
        assert(sim.attacks == 1 && sim.rel == 9);
        assert(sim.hold_rel_state[9] == 5 && !sim.toward_crew[9]);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
        assert(sim.rel == 9 && sim.hold_rel_state[9] == 3 && !sim.toward_crew[9]);
    }
    puts("PASS officer identity across dismount, LOS replacement, one-way hostility and cleanup");
}

static void check_ground_line_changes(void) {
    /* Test combat at uneven scan intervals with
     * one missing LOS/range sample, then a longer loss during a 1200 ms burst. */
    for (int sustained = 0; sustained < 2; ++sustained) {
        start_faction_order(PEO_GANG_TEAM_ASSAULT, 0, 1, 0, PEO_FACTION_GUARDIA, 2, 0);
        sim.first_ok = 1; /* The original car survived until the crew dismounted. */
        spawn_crew(1);
        sim.distance = 10.f;
        tick(100); tick(100);
        assert(sim.attacks == 1 && !sim.approaches[FIRST]);
        sim.can_see_target = 0;
        tick(335);
        sim.can_see_target = 1;
        sim.distance = 19.1f;
        tick(268);
        sim.distance = 60.f;
        tick(535);
        sim.distance = 12.1f;
        tick(269);
        assert(!sim.approaches[FIRST] && sim.attacks == 1);
        tick(393);
        tick(535);
        assert(sim.ground_aim[FIRST] == 1 && sim.ground_fire[FIRST] == 1);
        sim.can_see_target = 0;
        tick(268);
        sim.can_see_target = !sustained;
        tick(267);
        tick(350); /* Loss has lasted 617 ms, burst still active. */
        assert(!sim.approaches[FIRST] && sim.attacks == 1);
        tick(315);
        assert(sim.approaches[FIRST] == sustained && sim.attacks == 1 && !sim.ground_clear[FIRST]);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }
    puts("PASS transient LOS, range and burst interruptions without task oscillation");
}

static void check_ground_engagement(void) {
    /* A rifleman can spot the target before reaching weapon range.
     * Keep moving until the target is close enough to engage. */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 1, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = 1;
    sim.target_road_offset = 43.f;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    spawn_crew(1);
    sim.distance = 50.6f;
    sim.holstered[FIRST] = 1;
    sim.can_see_target = 0;
    tick(100); tick(100);
    assert(sim.approaches[FIRST] == 1 && sim.selected[FIRST] && !sim.attacks);
    sim.can_see_target = 1;
    sim.distance = 48.8f;
    tick(1000);
    assert(!sim.attacks && g_order.members[0].approaching);
    sim.distance = 30.f;
    tick(250);
    assert(sim.attacks == 1 && !sim.ground_clear[FIRST]);

    /* Generic combat stays set, with no actual shot. Alternate tasks in
     * separate frames, abandoning the follow-up the moment sight is lost. */
    tick(1500);
    assert(!sim.ground_aim[FIRST]);
    tick(300);
    assert(sim.ground_aim[FIRST] == 1 && !sim.ground_fire[FIRST] && !sim.action_observed);
    sim.can_see_target = 0;
    tick(500);
    assert(sim.approaches[FIRST] == 1 && !sim.ground_fire[FIRST]);
    tick(600); /* The obstruction persisted, resume pursuit. */
    assert(sim.approaches[FIRST] == 2 && sim.stop_at[FIRST] <= 1.f && !sim.ground_fire[FIRST]);
    sim.can_see_target = 1;
    tick(250);
    assert(sim.attacks == 1);
    tick(250);
    assert(sim.attacks == 2);
    tick(1800);
    assert(sim.ground_aim[FIRST] == 2 && !sim.ground_fire[FIRST]);
    tick(250);
    assert(!sim.ground_fire[FIRST]);
    tick(250);
    assert(sim.ground_fire[FIRST] == 1 && !sim.action_observed);
    sim.ground_shooter = FIRST;
    for (int i = 0; i < 14; ++i) tick(250);
    assert(sim.action_observed == 1 && sim.attacks == 2 && sim.ground_aim[FIRST] == 2);
    sim.ground_shooter = 0;
    sim.holstered[FIRST] = 1;
    tick(2000);
    assert(!sim.holstered[FIRST] && sim.selected[FIRST] == 2 && sim.give_count[FIRST] == 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Both parties keep moving. No 12 m stopping radius, no task clear at
     * the transition, and no stale melee flag pinning a member in place. */
    start_order(PEO_GANG_TEAM_STREET, 0, 1, 0);
    sim.first_ok = 1;
    spawn_crew(1);
    sim.distance = 13.f;
    tick(100); tick(100);
    assert(sim.approaches[FIRST] == 1 && sim.stop_at[FIRST] < 1.f && sim.approach_speed[FIRST] >= 3.f);
    sim.target_x = -1.f;
    sim.distance = 3.f;
    tick(100);
    assert(!sim.attacks && sim.approaches[FIRST] == 1);
    sim.target_x = -2.f;
    sim.distance = -0.6f;
    tick(100);
    assert(sim.attacks == 1 && !sim.ground_clear[FIRST]);
    sim.melee_actor = FIRST;
    tick(1500);
    assert(sim.attacks == 1 && sim.action_observed == 1);
    sim.target_x = -5.f;
    tick(100);
    assert(sim.approaches[FIRST] == 2);
    sim.target_x = -6.f;
    sim.distance = -4.7f;
    sim.melee_actor = 0;
    tick(100);
    assert(sim.attacks == 2 && !sim.ground_clear[FIRST]);
    tick(1100);
    assert(sim.attacks == 3 && !sim.ground_fire[FIRST] && !sim.ground_aim[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A replacement target must never inherit a pending burst. */
    photo_order(2, 1, 0);
    spawn_crew(1);
    sim.distance = 10.f;
    tick(100); tick(100);
    tick(1800);
    assert(sim.ground_aim[FIRST] == 1);
    sim.dead[TARGET] = 1;
    tick(500);
    assert(!sim.ground_fire[FIRST] && sim.attacking[FIRST] == PHOTO_B);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS dismount, weapon ranges, visibility, idle gun recovery and moving melee pursuit");
}

static void check_offroad_drop_and_approach(void) {
    /* 目标离路 45m(无视线) / 85m / 135m 时：围绕最近路边点刷车、车开往路边点停稳下车、
     * 队员先寻路奔跑接近再切入交火，不会因离目标超过 65m 误判 route_unreachable。 */
    static const float offsets[] = { 45.f, 85.f, 135.f };
    for (unsigned k = 0; k < sizeof(offsets) / sizeof(offsets[0]); ++k) {
        float off = offsets[k];
        prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0, PEO_FACTION_GUARDIA, 2, 0);
        sim.first_ok = 1;
        sim.target_road_offset = off;
        sim.can_see_target = (off > 55.f) ? 1 : 0; /* 45m 模拟墙后无视线，85/135m 即使有视线也超射程 */
        assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
        assert(g_order.stage == GANG_REQ_VEH && g_order.veh_load.stage != VEH_LOAD_IDLE);
        spawn_crew(2);
        assert(sim.drivers == 1 && fabsf(sim.drive_dest - off) < 0.1f);
        assert(g_order.vehs[0].using_drop == 1U);

        /* 车驶抵最近路边停车点（离目标仍有 off 米）即刻判定到场下车并徒步奔袭 */
        sim.distance = off;
        tick(100); tick(100);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_COMBAT);
        assert(sim.approaches[FIRST] == 1 && sim.approaches[SECOND] == 1 && !sim.attacks);
        assert(g_order.members[0].approaching == 1U && g_order.members[1].approaching == 1U);

        /* 复核移动中的目标。遮挡和射程分别生效，进入射程后直接切换任务。 */
        tick(2500);
        assert(sim.approaches[FIRST] == 2 && sim.approaches[SECOND] == 2 && !sim.attacks);
        sim.distance = 30.f;
        tick(250);
        assert(sim.attacks == sim.can_see_target && g_order.members[1].approaching);
        sim.can_see_target = 1;
        sim.distance = 20.f;
        tick(250);
        assert(sim.attacks == 2 && !g_order.members[0].approaching && !g_order.members[1].approaching);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* A single roadside point at 50 m leaves no safe driving approach. */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = 1;
    sim.target_road_offset = 50.f;
    sim.single_road_only = 1;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    assert(!sim.vehicle_loads);
    tick(100);
    assert(!mod_gang_hit_is_active() && !sim.issued && !sim.drivers);
    check_clear();

    /* 延迟入袋补掏枪：4 轮检查结束仍未到袋，后续异步交易落地时自动补发一次强制切枪。 */
    start_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0);
    sim.first_ok = 1;
    sim.no_gear = FIRST;
    spawn_crew(2);
    sim.distance = 10.f;
    tick(100); tick(100);
    for (int i = 0; i < 5; ++i) tick(1000);
    assert(g_order.members[0].gear_checks == 4 && !g_order.members[0].weapon_equipped);
    assert(g_order.members[0].foot_melee && sim.approaches[FIRST] && sim.stop_at[FIRST] < 1.f);
    int sel_before = sim.selected[FIRST];
    sim.no_gear = 0;
    sim.weapon[FIRST] = g_order.members[0].gear.spec;
    tick(250);
    assert(sim.selected[FIRST] == sel_before + 1 && g_order.members[0].weapon_equipped == 1U);
    assert(!g_order.members[0].foot_melee && !g_order.members[0].approaching);
    tick(250);
    assert(sim.selected[FIRST] == sel_before + 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS off-road nearest drop parking, navmesh foot approach, dead-end fallback and delayed weapon equip");
}


static void test_arrest_handoff(void) {
    for (int mode = 0; mode < 3; ++mode) {
        start_combat(0);
        if (mode == 1) resolve_target();
        int clears = sim.ground_clear[FIRST];
        sim.custody = mode == 1 ? -FIRST : FIRST;
        if (mode < 2) tick(500);
        mod_gang_hit_cancel_all(&frame);
        assert(!sim.registered[FIRST] && !sim.deleted[FIRST] && sim.released[FIRST] == 1);
        assert(sim.ground_clear[FIRST] == clears);
    }
    puts("PASS crew arrest during combat, withdrawal and cancellation");
}

static void check_target_custody(void) {
    /* Native arrests can leave only a handcuff flag with no PEO session. */
    for (int source = 0; source < 4; ++source) {
        prepare_order(PEO_GANG_TEAM_LIGHT, 1, 2, 0, 0, 2, 0);
        int *flag = source == 0 ? &sim.cuffed : source == 1 ? &sim.arrest_session : &sim.custody;
        int sign = source == 2 ? -1 : 1;
        *flag = sign * TARGET;
        assert(!mod_gang_hit_start(&frame, REF(TARGET), mod_gang_hit_reserve_id()));
        assert(sim.hud_calls == 1 && strstr(sim.hud[0], "警方控制"));
        PeoEntityRef refs[] = {REF(TARGET), REF(PHOTO_B)};
        *flag = sign * PHOTO_B;
        assert(!mod_gang_hit_start_group(&frame, refs, 2, 0));
        assert(!sim.vehicle_loads && sim.rel == 1 && !sim.group[PHOTO_B]);
        check_clear();

        start_combat(1);
        assert(!mod_gang_hit_is_kidnap_target(REF(TARGET)));
        int attacks = sim.attacks;
        *flag = sign * TARGET;
        tick(1);
        assert(sim.rel == 1 && !sim.deleted[TARGET] && !sim.released[TARGET]);
        assert(!sim.ground_clear[TARGET] && sim.attacks == attacks);
        assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_IDLE);
        assert(strstr(sim.hud[1], "警方控制") && strstr(sim.hud[1], "未完成"));
        *flag = 0;
        tick(5000);
        assert(sim.attacks == attacks && sim.hud_calls == 2);
        check_clear();
    }

    /* The other target stays live and the current order remains cancellable.
     * Uncuffing or killing the excluded person never retroactively completes it. */
    for (int cancel = 0; cancel <= 1; ++cancel) {
        int32_t id = photo_order(2, 2, 0);
        spawn_crew(2);
        sim.distance = 8;
        tick(100); tick(100);
        assert(sim.attacking[FIRST] == TARGET && sim.attacking[SECOND] == PHOTO_B);
        sim.cuffed = TARGET;
        tick(1);
        assert(g_order.targets[0].state == TARGET_CUSTODY && sim.rel == 1);
        assert(sim.attacking[FIRST] == PHOTO_B && sim.attacking[SECOND] == PHOTO_B);
        assert(mod_gang_hit_order_id() == id && sim.group[PHOTO_B] == 3);
        assert(!sim.ground_clear[TARGET] && sim.hud_calls == 2 && strstr(sim.hud[1], "跳过"));
        sim.cuffed = 0;
        sim.rel = 99;
        tick(250);
        assert(sim.rel == 99 && sim.hud_calls == 2 && sim.attacking[FIRST] == PHOTO_B);
        if (cancel) mod_gang_hit_cancel_all(&frame);
        else {
            sim.dead[TARGET] = sim.dead[PHOTO_B] = 1;
            tick(50);
            assert(sim.hud_calls == 3 && strstr(sim.hud[2], "未完成"));
        }
        assert(sim.rel == 99 && sim.group[PHOTO_B] == 11);
        assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_IDLE);
        check_clear();
    }
    puts("PASS native or PEO custody refusal, partial handoff, cancellation and no false completion");
}

#include "chase_cases.h"
#include "hold_cases.h"
#include "passenger_cases.h"
#include "rejoin_cases.h"
#include "police_fight_cases.h"

int main(void) {
    check_on_duty_orders();
    check_passenger_chase();
    check_rejoin_chase();
    check_mobile_order();
    setvbuf(stdout, NULL, _IONBF, 0);
    check_gang_police_response();
    check_sustained_cover();
    check_released_faction();
    check_faction_cover();
    check_support_boundaries();
    check_last_wave_cover();
    check_combat_support();
    check_faction_support();
    check_interrupted_cover();
    check_cover_targets();
    check_half_loss_cap();
    test_arrest_handoff();
    check_target_custody();
    check_hold_hostility();
    check_hold_first_contact();
    check_hold_relief();
    check_hold_relief_failure();
    check_ground_officer_identity();
    check_ground_line_changes();
    check_ground_engagement();
    check_offroad_drop_and_approach();
    check_photo_orders();
    check_delayed_air_and_combat_corpse();
    check_member_identity();
    check_dismount_gear();
    check_downed_target();
    check_departing_route();
    check_urgent_driving();
    check_failed_fleet();
    check_order_identity();
    check_factions();
    check_faction_loadouts();
    check_order_prompts();
    check_support_vehicles();
    check_air_support();
    check_air_edges();
    check_air_fire();
    check_gunner_failures();
    check_loadouts();
    check_departure();
    check_committed_departure();
    check_support();
    check_withdrawal_interrupts();
    check_withdrawal_edges();
    assemble();
    sim.occupant[CAR2][0] = REF(PLAYER);
    tick(2500);
    assert(sim.drivers == 1);
    mod_gang_hit_cancel_all(&frame);
    assert(!sim.deleted[CAR2] && sim.released[CAR2] && sim.rel == 1);

    reset(); tick(20); tick(500);
    sim.occupant[CAR2][0] = REF(PLAYER);
    tick(50);
    assert(!mod_gang_hit_is_active() && !sim.drivers && sim.released[FIRST] && !sim.deleted[CAR2]);

    reset(); tick(20); tick(500);
    sim.refuse_seat = 1; tick(50);
    assert(g_order.boarding.active && !sim.give_count[FIRST] && !sim.drivers);
    tick(650);
    assert(g_order.boarding.seat_retry && !sim.drivers);
    tick(1500);
    assert(!sim.give_count[FIRST] && !sim.frozen[CAR2]);
    assert(!mod_gang_hit_is_active() && sim.released[FIRST] && !sim.registered[FIRST]);
    assert(sim.hud_calls == 2 && strstr(sim.hud[1], "登车失败"));

    /* Wait for the previously seated driver to return before dispatching. */
    reset(); tick(20); tick(500); tick(50);
    assert(sim.frozen[CAR2] && sim.occupant[CAR2][0].lo == FIRST);
    sim.occupant[CAR2][0] = (PeoEntityRef){0};
    tick(500);
    assert(!sim.drivers && sim.occupant[CAR2][0].lo == FIRST && sim.frozen[CAR2]);
    tick(50); tick(50);
    assert(sim.drivers == 1 && !sim.frozen[CAR2]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Seat confirmation can trail SET_PED_INTO_VEHICLE by multiple frames. */
    reset(); tick(20); tick(500);
    sim.refuse_seat = 1; tick(50); tick(200);
    assert(g_order.boarding.active && !sim.registered[FIRST] && !sim.drivers);
    sim.occupant[CAR2][0] = REF(FIRST);
    sim.refuse_seat = 0;
    tick(50); tick(500); tick(50);
    assert(sim.drivers == 1 && sim.issued == 2 && sim.attempts == 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    reset(); tick(20); tick(500); sim.refuse_seat = 1; tick(50);
    mod_gang_hit_cancel_all(&frame);
    assert(sim.released[FIRST] == 1 && !sim.registered[FIRST] && !sim.drivers);
    check_clear();

    /* The passenger seat disappears after the second request was accepted. */
    reset(); tick(20); tick(500); tick(50); tick(500);
    assert(g_order.ped_spawn.active && sim.registered[FIRST]);
    sim.seats = 1; tick(50);
    assert(!mod_gang_hit_is_active() && sim.released[SECOND] && !sim.drivers);

    reset(); sim.rel = 9; frame.mission_suspended = 1; tick(50);
    assert(!mod_gang_hit_is_active() && sim.cleared == 1 && sim.rel == 9);
    frame.mission_suspended = 0;

    reset(); tick(20); sim.busy = 1; tick(500);
    assert(sim.attempts == 1 && !g_order.ped_spawn.active && !g_order.spawned_members);
    sim.busy = 0; tick(500);
    assert(sim.attempts == 2 && g_order.ped_spawn.active);
    ctrl.cfg.gang_enabled = 0; tick(50); tick(50);
    assert(sim.cancelled == 1 && !mod_gang_hit_is_active() && sim.rel == 1 && sim.deleted[CAR2]);

    assemble(); sim.dead[SECOND] = 1; tick(100);
    assert(!sim.registered[SECOND] && !sim.mission[SECOND] && sim.released[SECOND] == 1);
    sim.distance = 8; tick(100); tick(100);
    assert(g_order.stage == GANG_COMBAT);
    sim.dead[FIRST] = 1; tick(100);
    assert(!mod_gang_hit_is_active() && sim.released[FIRST] == 1 && sim.released[SECOND] == 1);

    reset(); sim.first_ok = 1; tick(20);
    for (int i = 0; i < 4; ++i) { tick(500); tick(50); }
    assert(sim.occupant[CAR1][0].lo == FIRST && sim.occupant[CAR2][0].lo == SECOND);
    assert(sim.drivers == 2 && mod_gang_hit_active_members() == 4);
    mod_gang_hit_shutdown(&frame);

    /* 50m 占点模式：红圈、两段式撤退与增援打光自动结束 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1; sim.seats = 4; sim.distance = 120.0f;
    PeoVec3 hold_center = {10.0f, 0.0f, 0.0f};
    assert(mod_gang_hit_start_hold(&frame, hold_center, 0));
    assert(mod_gang_hit_is_hold_mode() && sim.hold_blip_handle == 77 && sim.hold_blip_mod == PEO_BLIP_MOD_RED);
    /* 尚未刷出队员时撤退应直接清场不进入空撤离 */
    mod_gang_hit_cancel_all(&frame);
    assert(!mod_gang_hit_is_active() && sim.hold_blip_removed == 1);

    /* 重新发起占点并推进至进场 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1; sim.seats = 4; sim.distance = 120.0f;
    assert(mod_gang_hit_start_hold(&frame, hold_center, 0));
    spawn_crew(2);
    assert(g_order.stage == GANG_DRIVING && mod_gang_hit_active_members() == 2);
    sim.distance = 8.0f;
    tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD && mod_gang_hit_order_phase() == PEO_GANG_PHASE_HOLDING);
    assert(sim.doors_locked[CAR1] == 2 && sim.engine_on[CAR1] == 0);

    /* 圈外 67m 无敌人奔赴：连续 10 次 tick(100) 只下发 1 次 run_to，避免抽搐 */
    sim.distance = 67.0f;
    sim.ran[FIRST] = 0;
    g_order.members[0].patrol_ms = 0U;
    for (int t = 0; t < 10; ++t) tick(100);
    assert(sim.ran[FIRST] == 1);
    sim.distance = 8.0f;

    /* 占点遇可见警察：已进入原生交战时不干预，丢失回执后才允许跟瞄。 */
    sim.visible = 1;
    sim.ground_shooter = 0;
    sim.ground_aim[FIRST] = sim.ground_fire[FIRST] = 0;
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref = REF(COP), .slot = COP, .is_cop = 1, .pos = {15.0f, 0.0f, 0.0f}};
    tick(100);
    assert(sim.attacking[FIRST] == COP);
    tick(2900);
    assert(!sim.ground_aim[FIRST] && !sim.ground_fire[FIRST]);
    sim.attacking[FIRST] = 0;
    tick(2900);
    assert(sim.ground_aim[FIRST] >= 1);
    tick(600);
    assert(sim.ground_fire[FIRST] >= 1);

    /* 墙后不可见远距警察不死锁：优先打击圈内可见目标 */
    sim.visible = 0;
    sim.can_see_target = 1;
    frame.ped_count = 2;
    frame.peds[0] = (PeoPedSnap){.ref = REF(COP), .slot = COP, .is_cop = 1, .pos = {55.0f, 0.0f, 0.0f}};
    frame.peds[1] = (PeoPedSnap){.ref = REF(TARGET), .slot = TARGET, .pos = {12.0f, 0.0f, 0.0f}};
    tick(100);
    assert(sim.attacking[FIRST] == TARGET);
    frame.ped_count = 0;

    /* 防逃跑纠偏：模拟队员 flee=1，下一次 tick 必须清任务并继续守点 */
    sim.fleeing = FIRST;
    int clears_before = sim.ground_clear[FIRST];
    tick(1500);
    assert(sim.ground_clear[FIRST] > clears_before && g_order.stage == GANG_HOLD);
    sim.fleeing = 0;

    /* 首次撤退：移除红圈、恢复敌对关系组、解锁占点车、保留 order_id 并转入真实撤离；二次撤退立即清场 */
    int32_t hold_oid = mod_gang_hit_order_id();
    g_order.hold_enemy_groups[0] = 0x12345678U;
    g_order.hold_enemy_group_cnt = 1U;
    mod_gang_hit_cancel_all(&frame);
    assert(mod_gang_hit_is_active() && g_order.exiting && g_order.hold_retreating);
    assert(g_order.hold_enemy_group_cnt == 0U);
    assert(sim.doors_locked[CAR1] == 1 && sim.engine_on[CAR1] == 1);
    assert(mod_gang_hit_order_id() == hold_oid && sim.hold_blip_removed == 1);
    mod_gang_hit_cancel_all(&frame);
    assert(!mod_gang_hit_is_active() && !mod_gang_hit_order_id());

    /* 全部波次阵亡拉起增援并清理红圈 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1; sim.seats = 4; sim.distance = 120.0f;
    assert(mod_gang_hit_start_hold(&frame, hold_center, 0));
    spawn_crew(2);
    sim.distance = 8.0f;
    tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD);
    sim.dead[FIRST] = sim.dead[SECOND] = 1;
    tick(100);
    assert(g_order.stage == GANG_WAIT_REINFORCE);
    tick(3100);
    assert(g_order.wave_num == 2 && g_order.stage == GANG_REQ_VEH);
    mod_gang_hit_shutdown(&frame);
    assert(!mod_gang_hit_is_active() && sim.hold_blip_removed == 1);

    /* 动态占点范围 5/20/30 米、12 人多车编队、10 波增援上限、70m 遇堵下车、禁逃跑防连坐 */
    for (int r = 0; r < 3; ++r) {
        int rad = r == 0 ? 5 : (r == 1 ? 20 : 30);
        prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
        ctrl.cfg.gang_hold_radius = (uint8_t)rad;
        sim.first_ok = 1; sim.seats = 4; sim.distance = 120.0f;
        assert(mod_gang_hit_start_hold(&frame, hold_center, 0));
        assert(sim.hold_blip_radius == (float)rad);
        mod_gang_hit_cancel_all(&frame);
    }

    /* 12 人单波：4 座车 3 辆 / 双座摩托 6 辆 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 12, 12345, PEO_FACTION_M7, 1, 0);
    sim.first_ok = 1; sim.seats = 4; sim.distance = 120.0f;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0) && g_order.want_vehicles == 3U && g_order.want_members == 12U);
    mod_gang_hit_cancel_all(&frame);
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 12, 12345, PEO_FACTION_FINAL_CHAPTER, 2, 0);
    sim.first_ok = 1; sim.seats = 2; sim.distance = 120.0f;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0) && g_order.want_vehicles == 6U && g_order.want_members == 12U);
    mod_gang_hit_cancel_all(&frame);

    /* 10 波增援上限验证（可拉起到第 11 波） */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 10, 1, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    ctrl.cfg.gang_hold_radius = 20;
    sim.first_ok = 1; sim.seats = 4; sim.distance = 120.0f;
    assert(mod_gang_hit_start_hold(&frame, hold_center, 0));
    for (int wave = 1; wave <= 11; ++wave) {
        if (wave > 1) {
            tick(3100);
            assert(g_order.wave_num == wave && g_order.stage == GANG_REQ_VEH);
        }
        sim.distance = 120.0f;
        spawn_crew(1);
        sim.distance = 8.0f;
        tick(100); tick(100);
        assert(g_order.stage == GANG_HOLD);
        int cur_id = (int)g_order.members[0].ref.lo;
        sim.dead[cur_id] = 1;
        tick(100);
        if (wave < 11) assert(g_order.stage == GANG_WAIT_REINFORCE);
    }
    assert(!mod_gang_hit_is_active());

    /* 占点增援远距 70m 遇堵下车徒步冲锋不销毁 + 禁逃跑防连坐 + 释放恢复 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1; sim.seats = 4; sim.distance = 70.0f; sim.stalled = 1;
    assert(mod_gang_hit_start_hold(&frame, hold_center, 0));
    assert(sim.rel_affects_wanted_calls > 0 && sim.rel_affects_wanted[g_rel_gang_crew] == 0);
    spawn_crew(2);
    assert(sim.flee_clear_calls > 0 && sim.combat_attr_46[FIRST] == 1 && sim.can_law_arrest[FIRST] == 0);
    assert(g_order.stage == GANG_DRIVING);
    for (int t = 0; t < 12; ++t) tick(1000);
    assert(g_order.stage == GANG_HOLD && mod_gang_hit_is_active());
    sim.stalled = 0;
    release_member(&g_order.members[0], 0);
    assert(sim.combat_attr_46[FIRST] == 0 && sim.can_law_arrest[FIRST] == 1);
    mod_gang_hit_shutdown(&frame);
    assert(!mod_gang_hit_is_active());

    puts("PASS gang partial spawn, seat ownership, busy state, cleanup, disabled state, hold zone, 12-member multi-vehicle, 10-wave cap, 70m stall dismount and anti-flee");
    return 0;
}
