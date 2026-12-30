/* Host-only queue, ownership and task arbitration checks. */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "duty_fleet.c"
#include "duty_panel_shift.h"

enum { PLAYER = 1, CAR, BUDDY, OTHER_COP, SUSPECT, PASSENGER, SUSPECT_CAR };
#define REF(n) ((PeoEntityRef){(n), 42})
#define NONE ((PeoEntityRef){0})
static PeoFrameCtx frame;
uint64_t peo_ctrl_page_va;
static struct {
    unsigned slots[8];
    int role, car_result, ped_result, throttle, no_road, civilian, not_cop, player_in, buddy_in, field;
    int moving, occupied, assigned, arrest, denied, combat, dead, stale, interior, foreign_driver;
    int starts, recruit_starts, released_cars, released_peds, deleted, loaded, cancelled;
    int car_releases, notices, armour, ammo, seat, follows, boards, exits, covers, visible;
    int issue_failed, issue_deferred, issues;
    int station, probes, side_road, blocked, bad_z, stale_on_check, logs;
    char notice[128];
    int backup_driver, suspect_in, emergency, routes, chases, foot_chases, siren, halts, arrivals, injured;
    PeoVec3 position, destination;
    uint32_t weapon;
    uint64_t model, officer;
} t;

void *peo_memset(void *p, int c, size_t n) { return memset(p, c, n); }
float peo_sqrtf(float x) { return __builtin_sqrtf(x); }
int duty_station_near(PeoVec3 p) { return t.station; }
int duty_direction(PeoVec3 a, PeoVec3 b) { return b.x > a.x ? 2 : 0; }
void peo_logf(const char *fmt, ...) { if (strstr(fmt, "[Garage]")) ++t.logs; }
int peo_snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, n, fmt, args);
    va_end(args);
    return len;
}
int peo_language_chinese(void) { return 1; }
int duty_field_stage(void) { return t.field; }
int peo_hud_try_notice(const char *text) {
    assert(text && *text);
    snprintf(t.notice, sizeof(t.notice), "%s", text);
    return ++t.notices;
}
int peo_ent_exists(PeoEntityRef r) { return r.hi == 42 && r.lo >= PLAYER && r.lo <= SUSPECT_CAR; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) {
    return peo_ent_exists(*r) ? &t.slots[r->lo] : NULL;
}
uint32_t peo_entity_slot(void *p) { assert(p); return *(unsigned *)p; }
uint64_t peo_ent_model(PeoEntityRef r) { return r.lo == CAR ? t.model : t.officer; }
int peo_ent_is_dead(PeoEntityRef r) { return r.lo == (unsigned)t.dead; }
int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) { return t.visible; }
float peo_ent_heading(PeoEntityRef r) { return 0.f; }
PeoVec3 peo_ent_coords(PeoEntityRef r) {
    if (r.lo == CAR) return t.position;
    if (r.lo == SUSPECT_CAR || r.lo == SUSPECT) return frame.peds[2].pos;
    return frame.player_pos;
}
float peo_ent_speed(PeoEntityRef r) { return t.moving ? 8.f : 0.f; }
int32_t peo_ent_interior(PeoEntityRef r) { return t.interior; }
void peo_ent_set_mission(PeoEntityRef r, int value) {
    assert((r.lo == CAR || r.lo == BUDDY) && value);
    ++t.loaded;
}
int peo_path_closest_veh_node(PeoVec3 p, PeoVec3 *pos, float *angle) {
    ++t.probes;
    if (t.side_road && p.x - frame.player_pos.x < t.side_road) return 0;
    *pos = p;
    if (t.bad_z) pos->z += 8.f;
    *angle = 0.f;
    return !t.no_road;
}
int peo_find_police_vehicles(PeoVec3 center, float radius, PeoEntityRef *out, int capacity) {
    if (t.blocked) *out = REF(CAR);
    return t.blocked;
}
void peo_async_veh_start(PeoAsyncVehLoad *q, uint64_t key, PeoVec3 p, float h, uint32_t now) {
    assert(!q->model_key && peo_dist_sq(frame.player_pos, p) >= 64.f);
    ++t.starts;
    t.position = p;
    q->pos = p;
    q->model_key = t.model = key;
}
int peo_async_veh_poll(PeoAsyncVehLoad *q, uint32_t now, PeoEntityRef *out) {
    assert(q->model_key);
    q->submitted = 1;
    if (t.car_result == 1) *out = REF(CAR);
    return t.car_result;
}
void peo_async_veh_release(PeoAsyncVehLoad *q) {
    if (q->model_key) ++t.car_releases;
    *q = (PeoAsyncVehLoad){0};
}
int peo_veh_seat_count(PeoEntityRef r) { return 4; }
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef r, int seat) {
    if (r.lo == SUSPECT_CAR && seat == -1 && t.suspect_in) return REF(SUSPECT);
    assert(r.lo == CAR);
    if (seat == -1 && t.backup_driver) return REF(BUDDY);
    if (seat == -1 && t.foreign_driver) return REF(OTHER_COP);
    if (seat == -1 && t.player_in) return REF(PLAYER);
    if (seat == 0 && t.occupied) return REF(PASSENGER);
    return NONE;
}
int peo_veh_seat_free(PeoEntityRef r, int seat) { return !peo_ref_valid(peo_veh_ped_in_seat(r, seat)); }
int peo_veh_is_police_ptr(void *ptr, PeoEntityRef r) {
    assert(r.lo == CAR);
    if (t.stale_on_check) ++t.slots[CAR];
    return !t.civilian;
}
void peo_veh_set_no_longer_needed(PeoEntityRef r) { assert(r.lo == CAR); ++t.released_cars; }
void peo_veh_delete(PeoEntityRef r) {
    assert(r.lo == CAR && t.civilian && !t.occupied && !t.player_in && !t.foreign_driver);
    ++t.deleted;
}
int peo_veh_set_on_ground(PeoEntityRef r) { assert(r.lo == CAR && !t.civilian); return 1; }
void peo_veh_set_doors_locked(PeoEntityRef r, int state) { assert(r.lo == CAR && state == 1); }
int peo_model_is_ped(uint64_t key) {
    return key == BACKUP_EMT || key == BACKUP_OPERATOR ||
           key == VC_PATROL || key == VC_TACTICAL || key == 0xb626fc185e068812ULL ||
           key == 0x291d791ac94a7815ULL || key == 0x228c23c0ed1ed974ULL || key == 0x47f2958a688e9b31ULL;
}
int peo_async_ped_start(PeoAsyncPedSpawn *q, const PeoFrameCtx *ctx, uint64_t key, PeoVec3 pos,
                        float heading, uint8_t tag, uint8_t extra) {
    assert(!q->active && tag == (t.emergency ? 9U : PEO_DUTY_BUDDY_TAG));
    if (t.throttle) return 0;
    q->active = 1;
    t.officer = key;
    ++t.recruit_starts;
    return 1;
}
int peo_async_ped_poll(PeoAsyncPedSpawn *q, const PeoFrameCtx *ctx, PeoEntityRef *r, void **ptr) {
    assert(q->active);
    q->spawn_sent = 1;
    if (t.ped_result) q->active = 0;
    if (t.ped_result == 1) {
        *r = REF(BUDDY);
        *ptr = &t.slots[BUDDY];
    }
    return t.ped_result;
}
void peo_async_ped_cancel(PeoAsyncPedSpawn *q) {
    if (q->active) ++t.cancelled;
    *q = (PeoAsyncPedSpawn){0};
}
int peo_ped_is_cop_fast(void *ptr, PeoEntityRef r) { return r.lo == BUDDY && !t.not_cop; }
void peo_ped_set_no_longer_needed(PeoEntityRef r) { assert(r.lo == BUDDY); ++t.released_peds; }
void peo_ped_set_armour(PeoEntityRef r, int armour) { assert(r.lo == BUDDY); t.armour = armour; }
int peo_ped_has_weapon(PeoEntityRef r, uint32_t hash) { assert(r.lo == BUDDY || r.lo == PLAYER); return r.lo == PLAYER && t.weapon == hash; }
int peo_weapon_give_finite(PeoEntityRef r, uint32_t hash, int ammo) {
    assert((r.lo == BUDDY || r.lo == PLAYER) && ammo > 0);
    ++t.issues;
    if (t.issue_failed) return 0;
    if (t.issue_deferred) return 1;
    t.weapon = hash;
    t.ammo = ammo;
    return 1;
}
int peo_ped_is_in_any_vehicle(PeoEntityRef r) {
    return r.lo == PLAYER ? t.player_in : r.lo == SUSPECT ? t.suspect_in : t.buddy_in;
}
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef r) {
    if (r.lo == SUSPECT) return t.suspect_in ? REF(SUSPECT_CAR) : NONE;
    return peo_ped_is_in_any_vehicle(r) ? REF(CAR) : NONE;
}
int peo_ped_snapshot_current(const PeoPedSnap *p) { return p->slot != (unsigned)t.stale; }
int crime_evidence_officer(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return p->is_cop && t.arrest != BUDDY;
}
int peo_is_suspect_in_arrest_session(uint32_t slot) { return t.arrest == SUSPECT; }
int peo_is_cop_in_arrest_session(uint32_t slot) { return t.arrest == BUDDY; }
int peo_law_response(const PeoPedSnap *p, PeoLawResponse *out) {
    *out=(PeoLawResponse){.visible=t.visible, .pos=t.visible ? p->pos : (PeoVec3){0}};
    return p->ref.lo==SUSPECT;
}
int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef r) { return t.injured == (int)r.lo; }
int peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef r, uint32_t incident) {
    return r.lo == SUSPECT && t.visible && incident == frame.peds[2].incident_id;
}
int peo_ped_is_in_combat(PeoEntityRef r) { return t.combat; }
int peo_ped_is_shooting(PeoEntityRef r) { return 0; }
int peo_ped_is_in_melee(PeoEntityRef r) { return 0; }
PeoEntityRef police_assignment_target(PeoEntityRef r) { return t.assigned ? REF(SUSPECT) : NONE; }
int peo_task_can_issue(PeoEntityRef r) {
    assert(r.lo == BUDDY && !t.assigned && !t.combat && t.arrest != BUDDY);
    return !t.denied;
}
void peo_task_leave_any_vehicle(PeoEntityRef r, int delay, int flags) {
    assert(r.lo == BUDDY && !t.moving && !t.player_in);
    ++t.exits;
}
void peo_task_enter_vehicle(PeoEntityRef r, PeoEntityRef v, int timeout, int seat, float speed, int flags) {
    assert(r.lo == BUDDY && v.lo == CAR && seat >= 0 && !t.moving && !t.foreign_driver);
    t.seat = seat;
    ++t.boards;
}
void peo_task_go_to_entity(PeoEntityRef r, PeoEntityRef target, int timeout, float dist, float speed) {
    if (target.lo == SUSPECT && t.injured == SUSPECT) { ++t.arrivals; return; }
    if (target.lo == SUSPECT && !t.injured) { assert(r.lo == BUDDY && speed >= 3.f); ++t.foot_chases; return; }
    assert(r.lo == BUDDY && target.lo == PLAYER && timeout > 0);
    ++t.follows;
}
void peo_ped_set_driver_ability(PeoEntityRef r, float skill) {
    assert(r.lo == BUDDY && skill >= .8f);
}
void peo_ped_set_into_vehicle(PeoEntityRef driver, PeoEntityRef car, int seat) {
    assert(driver.lo == BUDDY && car.lo == CAR && seat == -1 && !t.player_in && !t.foreign_driver);
    t.backup_driver = t.buddy_in = 1;
}
void peo_task_veh_drive_to_dest(PeoEntityRef r, PeoEntityRef v, PeoVec3 point, float speed, uint32_t style) {
    assert(r.lo == BUDDY && v.lo == CAR && t.backup_driver);
    ++t.routes;
    t.destination = point;
}
void peo_task_veh_chase(PeoEntityRef r, PeoEntityRef target) {
    assert(r.lo == BUDDY && t.backup_driver && target.lo == SUSPECT && t.visible);
    ++t.chases;
}
void peo_veh_set_siren_ai(PeoEntityRef car, int active) { assert(car.lo == CAR); t.siren = active; }
void peo_veh_halt(PeoEntityRef car, float dist, int seconds) { assert(car.lo == CAR); ++t.halts; }
void peo_veh_stop_halt(PeoEntityRef car) { assert(car.lo == CAR && t.halts); --t.halts; }
void peo_task_follow_entity_aiming(PeoEntityRef r, PeoEntityRef player, PeoEntityRef suspect,
                                   int ms, float radius, float speed) {
    assert(r.lo == BUDDY && player.lo == PLAYER && suspect.lo == SUSPECT && ms > 0);
    ++t.covers;
}

static void begin(int role) {
    duty_fleet_reset(&frame);
    memset(&t, 0, sizeof(t));
    for (unsigned i = 0; i < 8; ++i) t.slots[i] = i;
    t.role = role;
    t.visible = 1;
    frame = (PeoFrameCtx){.player_valid = 1, .player_ref = REF(PLAYER), .now_ms = 500,
                         .player_ptr = &t.slots[PLAYER], .ped_count = 3, .player_on_duty = 1};
    frame.peds[0] = (PeoPedSnap){.ref=REF(OTHER_COP), .slot=OTHER_COP, .ptr=&t.slots[OTHER_COP], .is_cop=1};
    frame.peds[1] = (PeoPedSnap){.ref=REF(BUDDY), .slot=BUDDY, .ptr=&t.slots[BUDDY],
                                 .is_cop=1, .pos={8.f,0,0}};
    frame.peds[2] = (PeoPedSnap){.ref=REF(SUSPECT), .slot=SUSPECT, .ptr=&t.slots[SUSPECT],
                                 .wanted_level=3, .pos={18.f,0,0}};
}
static int request(int field) { return duty_fleet_command(&frame, field, t.role); }
static void tick(PeoEntityRef suspect) {
    frame.now_ms += 600;
    frame.peds[1].in_vehicle = (uint8_t)t.buddy_in;
    duty_fleet_update(&frame, t.role, suspect);
    duty_fleet_refs(&frame);
}

static void parking(void) {
    begin(DUTY_ROLE_PATROL);
    frame.player_pos = (PeoVec3){-2751.8f,-6235.3f,3.5f};
    t.interior = 42;
    assert(!request(PH_DUTY_GARAGE) && !t.starts);
    t.station = 1;
    t.side_road = 28;
    assert(request(PH_DUTY_GARAGE) && !t.starts && t.probes == 4);
    duty_fleet_update(&frame, t.role, NONE);
    assert(t.probes == 4 && duty_fleet_car() == DUTY_UNIT_PENDING);
    tick(NONE);
    tick(NONE);
    assert(t.starts == 1 && t.probes == 12 && t.position.x - frame.player_pos.x == 32.f);
    assert(!peo_ref_valid(frame.duty_car));
    t.car_result = 1;
    tick(NONE);
    assert(peo_ref_equal(frame.duty_car, REF(CAR)) && strstr(t.notice,"32") && t.logs >= 3);
    begin(DUTY_ROLE_PATROL);
    assert(request(PH_DUTY_GARAGE));
    frame.peds[0].pos = t.position;
    t.car_result = 1;
    tick(NONE);
    assert(t.starts == 2 && t.car_releases == 1 && !t.loaded && !t.deleted);
    assert(peo_dist_sq(t.position, frame.peds[0].pos) >= 16.f);
    tick(NONE);
    assert(t.loaded == 1 && duty_fleet_car() == DUTY_UNIT_READY);
    begin(DUTY_ROLE_SWAT);
    t.interior = -1;
    t.blocked = 1;
    assert(request(PH_DUTY_GARAGE) && !t.starts);
    tick(NONE);
    t.blocked = 0;
    tick(NONE);
    assert(t.starts == 1 && t.model == RIOT);
    t.car_result = 1;
    t.stale_on_check = 1;
    tick(NONE);
    assert(!duty_fleet_car() && !t.released_cars && !t.deleted && !t.loaded);
    begin(DUTY_ROLE_PATROL);
    t.bad_z = 1;
    assert(request(PH_DUTY_GARAGE) && !t.starts);
    assert(request(PH_DUTY_GARAGE) && !duty_fleet_car());
    t.bad_z = 0;
    tick(NONE);
    assert(!t.starts);
    t.moving = 1;
    assert(!request(PH_DUTY_GARAGE));
    t.moving = 0;
    t.no_road = 1;
    assert(request(PH_DUTY_GARAGE) && !t.starts);
    for (int i=0; i<5; ++i) tick(NONE);
    assert(!duty_fleet_car() && !t.starts);
    t.no_road = 0;
    assert(request(PH_DUTY_GARAGE));
    t.car_result = t.occupied = 1;
    tick(NONE);
    assert(!duty_fleet_car() && !t.loaded && !t.deleted && t.starts == 1);
    puts("PASS bounded road search, station interior, occupied and stale vehicle protection");
}

static void shift_plan(void) {
    int32_t v[PH_COUNT] = {0};
    for (int role=DUTY_ROLE_PATROL; role<=DUTY_ROLE_SWAT; ++role) {
        for (int plan=DUTY_CAR_AUTO;plan<DUTY_CAR_PLANS;++plan) {
            begin(role);
            int riot=plan==DUTY_CAR_RIOT || (!plan && role==DUTY_ROLE_SWAT);
            for (int i=0;i<9;++i) {
                v[PH_DUTY_AGENCY]=i/3;
                v[PH_DUTY_UNIFORM]=i%3;
                DutyShiftView view;
                dp_shift_view(&view,v,role,plan,i%2);
                assert(view.active && view.agency==i/3 && view.uniform==i%3);
                assert(view.riot==riot && view.automatic==!plan);
            }
            duty_fleet_plan(&frame,plan);
            assert(!t.starts && !t.recruit_starts && !t.probes && !t.weapon);
            assert(request(PH_DUTY_GARAGE) && t.model==(riot ? RIOT : STANIER_G2));
            t.car_result=1;
            tick(NONE);
            assert(duty_fleet_car()==DUTY_UNIT_READY);
        }
    }
    /* Old plan must not leak into phone sign-in or persist across a change of player. */
    begin(DUTY_ROLE_PATROL);
    frame.player_on_duty=0;
    duty_fleet_plan(&frame,DUTY_CAR_RIOT);
    frame.player_on_duty=1;
    assert(request(PH_DUTY_GARAGE) && t.model==STANIER_G2);
    t.car_result=1;
    tick(NONE);
    begin(DUTY_ROLE_SWAT);
    duty_fleet_plan(&frame,DUTY_CAR_STANIER);
    frame.player_ref=REF(OTHER_COP);
    assert(request(PH_DUTY_GARAGE) && t.model==RIOT);
    t.car_result=1;
    tick(NONE);
    puts("PASS live shift preview, role defaults, both explicit models and no spawning before issue");
}

static void garage(void) {
    begin(DUTY_ROLE_PATROL);
    assert(request(PH_DUTY_GARAGE) && t.model == STANIER_G2);
    tick(NONE);
    assert(duty_fleet_car() == DUTY_UNIT_PENDING && t.starts == 1);
    t.car_result = t.civilian = 1;
    tick(NONE);
    assert(t.deleted == 1 && !t.loaded && t.starts == 2 && t.model == RIOT);
    t.civilian = 0;
    tick(NONE);
    assert(duty_fleet_car() == DUTY_UNIT_READY && t.loaded == 1);
    t.player_in = 1;
    assert(request(PH_DUTY_GARAGE));
    tick(NONE);
    assert(duty_fleet_car() == DUTY_UNIT_RETURNING && !t.released_cars);
    t.player_in = 0;
    t.occupied = 1;
    t.field = DUTY_F_IN_CAR;
    tick(NONE);
    assert(duty_fleet_car() == DUTY_UNIT_RETURNING && !t.released_cars);
    t.field = DUTY_F_IDLE;
    tick(NONE);
    assert(!duty_fleet_car() && t.released_cars == 1 && t.deleted == 1);
    assert(request(PH_DUTY_GARAGE));
    t.car_result = -1;
    tick(NONE);
    assert(!duty_fleet_car() && t.starts == 3 && t.notices == 2);
}

static void cancel(void) {
    begin(DUTY_ROLE_SWAT);
    assert(request(PH_DUTY_GARAGE) && t.model == RIOT && request(PH_DUTY_PARTNER));
    assert(request(PH_DUTY_GARAGE) && request(PH_DUTY_PARTNER));
    assert(!duty_fleet_car() && !duty_fleet_buddy() && t.cancelled == 1 && t.car_releases == 1);
    assert(request(PH_DUTY_GARAGE) && request(PH_DUTY_PARTNER));
    tick(NONE);
    assert(request(PH_DUTY_GARAGE) && request(PH_DUTY_PARTNER));
    assert(!request(PH_DUTY_PARTNER) && !request(PH_DUTY_GARAGE));
    t.car_result = t.ped_result = 1;
    tick(NONE);
    assert(!duty_fleet_car() && !duty_fleet_buddy() && !t.loaded && !t.weapon && !t.notices);
    assert(t.released_peds == 1 && t.released_cars == 1 && !t.deleted);
}

static void partner(void) {
    begin(DUTY_ROLE_SWAT);
    t.throttle = 1;
    assert(request(PH_DUTY_PARTNER));
    tick(NONE);
    assert(duty_fleet_buddy() == DUTY_UNIT_PENDING && !t.recruit_starts);
    t.throttle = 0;
    tick(NONE);
    assert(t.officer == VC_TACTICAL && t.recruit_starts == 1);
    t.ped_result = 1;
    tick(NONE);
    tick(NONE);
    assert(t.follows == 1 && t.armour == 100 && t.ammo == 120 && t.weapon == 0x298D4E30U);
    t.player_in = t.foreign_driver = 1;
    tick(NONE);
    assert(!t.boards);
    t.foreign_driver = 0;
    t.occupied = 1;
    t.field = DUTY_F_FOLLOW;
    tick(NONE);
    assert(!t.boards);
    t.field = DUTY_F_IDLE;
    tick(NONE);
    tick(NONE);
    assert(t.boards == 1 && t.seat == 1);
    t.buddy_in = 1;
    tick(NONE);
    t.player_in = 0;
    t.moving = 1;
    tick(NONE);
    assert(!t.exits);
    t.moving = 0;
    tick(NONE);
    tick(NONE);
    assert(t.exits == 1);
    t.buddy_in = 0;
    t.assigned = 1;
    tick(REF(SUSPECT));
    t.assigned = 0;
    t.combat = 1;
    tick(REF(SUSPECT));
    t.combat = 0;
    t.denied = 1;
    tick(REF(SUSPECT));
    t.denied = 0;
    t.arrest = SUSPECT;
    tick(REF(SUSPECT));
    t.arrest = BUDDY;
    tick(REF(SUSPECT));
    t.arrest = 0;
    t.visible = 0;
    tick(REF(SUSPECT));
    t.visible = 1;
    t.stale = SUSPECT;
    tick(REF(SUSPECT));
    t.stale = 0;
    frame.peds[1].incident_id = 18;
    tick(REF(SUSPECT));
    frame.peds[1].incident_id = PEO_INCIDENT_NONE;
    assert(!t.covers);
    tick(REF(SUSPECT));
    tick(REF(SUSPECT));
    assert(t.covers == 1);
    t.dead = BUDDY;
    tick(NONE);
    assert(!duty_fleet_buddy() && t.released_peds == 1);
}

static void reset_and_identity(void) {
    begin(DUTY_ROLE_PATROL);
    frame.mission_suspended = 1;
    assert(!request(PH_DUTY_PARTNER));
    frame.mission_suspended = 0;
    t.car_result = t.ped_result = 1;
    assert(request(PH_DUTY_PARTNER) && request(PH_DUTY_GARAGE));
    tick(NONE);
    assert(t.officer == VC_PATROL && t.armour == 50 && t.ammo == 48 && t.weapon == 0x5875B5DCU);
    assert(peo_ref_equal(frame.duty_buddy, REF(BUDDY)) && peo_ref_equal(frame.duty_car, REF(CAR)));
    duty_fleet_reset(NULL);
    frame.player_valid = 0;
    tick(NONE);
    assert(!peo_ref_valid(frame.duty_buddy) && !peo_ref_valid(frame.duty_car));
    assert(!t.released_cars && !t.released_peds);
    frame.player_valid = 1;
    t.slots[CAR] += 100;
    tick(NONE);
    assert(!duty_fleet_car() && !duty_fleet_buddy() && t.released_peds == 1 && !t.released_cars);
    assert(request(PH_DUTY_PARTNER));
    tick(NONE);
    t.slots[BUDDY] += 100;
    tick(NONE);
    assert(!duty_fleet_buddy() && t.released_peds == 1);
    assert(request(PH_DUTY_PARTNER));
    tick(NONE);
    frame.player_ref = REF(OTHER_COP);
    tick(NONE);
    assert(!duty_fleet_buddy() && t.released_peds == 1);
}

static void late_return(void) {
    begin(DUTY_ROLE_PATROL);
    assert(request(PH_DUTY_GARAGE) && request(PH_DUTY_PARTNER));
    tick(NONE);
    t.role = DUTY_ROLE_OFF;
    tick(NONE);
    assert(duty_fleet_car() == DUTY_UNIT_RETURNING && duty_fleet_buddy() == DUTY_UNIT_RETURNING);
    assert(!t.car_releases && !t.cancelled && !t.loaded);
    t.role = DUTY_ROLE_SWAT;
    assert(!request(PH_DUTY_GARAGE) && !request(PH_DUTY_PARTNER));
    t.car_result = t.ped_result = 1;
    tick(NONE);
    assert(!duty_fleet_car() && !duty_fleet_buddy() && t.released_cars == 1 && t.released_peds == 1);
    assert(!t.loaded && !t.weapon && !t.notices && t.starts == 1);
    assert(request(PH_DUTY_GARAGE) && request(PH_DUTY_PARTNER));
    t.car_result = t.ped_result = 0;
    tick(NONE);
    PeoControlPage ctrl = {.shutdown_req = 1};
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    duty_fleet_reset(&frame);
    peo_ctrl_page_va = 0;
    assert(!duty_fleet_car() && !duty_fleet_buddy() && t.car_releases == 2 && t.cancelled == 1);
}

static void station_purchases(void) {
    static PeoControlPage ctrl;
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    begin(DUTY_ROLE_PATROL);
    ctrl.career.pay = 299;
    assert(!duty_fleet_buy(&frame, t.role) && !t.issues);
    ctrl.career.pay = PEO_DUTY_START_BALANCE;
    t.player_in = 1;
    assert(!duty_fleet_buy(&frame, t.role) && !t.issues);
    t.player_in = 0;
    t.issue_failed = 1;
    assert(!duty_fleet_buy(&frame, t.role) && !purchase.item && ctrl.career.pay == 750);
    t.issue_failed = 0;
    t.issue_deferred = 1;
    assert(duty_fleet_buy(&frame, t.role) && t.issues == 2);
    assert(!duty_fleet_buy(&frame, t.role) && t.issues == 2);
    tick(NONE);
    assert(ctrl.career.pay == 750 && !t.weapon);
    t.weapon = 0x62315124U;
    tick(NONE);
    tick(NONE);
    assert(!purchase.item && ctrl.career.pay == 450);
    assert(!duty_fleet_buy(&frame, t.role) && t.issues == 2);
    t.weapon = 0;
    assert(duty_fleet_buy(&frame, t.role));
    frame.now_ms += 5100;
    tick(NONE);
    t.weapon = 0x62315124U;
    tick(NONE);
    assert(!purchase.item && ctrl.career.pay == 450);
    begin(DUTY_ROLE_SWAT);
    assert(!duty_fleet_buy(&frame, t.role));
    ctrl.career.pay = 500;
    assert(duty_fleet_buy(&frame, t.role) && t.weapon == 0x78F78BADU && t.ammo == 60);
    frame.player_ref = REF(OTHER_COP);
    tick(NONE);
    assert(!purchase.item && ctrl.career.pay == 500);
    begin(DUTY_ROLE_SWAT);
    assert(duty_fleet_buy(&frame, t.role));
    ++t.slots[PLAYER];
    tick(NONE);
    assert(!purchase.item && ctrl.career.pay == 500);
    begin(DUTY_ROLE_SWAT);
    assert(duty_fleet_buy(&frame, t.role));
    duty_fleet_reset(&frame);
    frame.player_on_duty = 0;
    frame.now_ms += 300;
    duty_fleet_update(&frame, DUTY_ROLE_OFF, NONE);
    assert(!purchase.item && !ctrl.career.pay);
    peo_ctrl_page_va = 0;
    puts("PASS verified supply purchases, duplicates, timeout, shift end, role and recipient identity");
}

static void backup_ticks(int n, PeoEntityRef target) {
    while (n--) {
        frame.now_ms += 500;
        duty_backup_update(&frame, target);
    }
}

static void begin_backup(int kind) {
    duty_backup_reset(&frame);
    begin(DUTY_ROLE_PATROL);
    t.car_result = t.ped_result = 1;
    t.emergency = t.not_cop = kind == DUTY_BACKUP_EMS || kind == DUTY_BACKUP_TOW;
    frame.peds[2].incident_id = 42;
}

static void backup_services(void) {
    for (int kind = DUTY_BACKUP_POLICE; kind <= DUTY_BACKUP_TOW; ++kind) {
        if (kind == DUTY_BACKUP_CHASE || kind == DUTY_BACKUP_LANE) continue;
        begin_backup(kind);
        assert(duty_backup_status(&frame, kind, NONE) == DUTY_BACKUP_READY);
        assert(duty_backup_request(&frame, kind, NONE));
        assert(!duty_backup_request(&frame, kind, NONE) && t.starts == 1);
        assert(duty_backup_status(&frame, kind, NONE) == DUTY_BACKUP_EN_ROUTE);
        assert(!duty_fleet_car() && !duty_fleet_buddy());
        backup_ticks(9, NONE);
        assert(t.routes == 1 && !t.chases && t.siren == (kind != DUTY_BACKUP_TOW));
        if (kind == DUTY_BACKUP_SWAT) assert(t.model == RIOT && t.officer == VC_TACTICAL && t.armour == 100);
        if (kind == DUTY_BACKUP_POLICE) assert(t.model == STANIER_G2 && t.officer == VC_PATROL);
        if (kind == DUTY_BACKUP_EMS) assert(t.model == BACKUP_AMBULANCE && t.officer == BACKUP_EMT);
        if (kind == DUTY_BACKUP_TOW) assert(t.model == BACKUP_TRUCK && t.officer == BACKUP_OPERATOR);
        if (t.emergency) assert(!t.issues && !t.armour);
        t.position = t.destination;
        backup_ticks(3, NONE);
        assert(duty_backup_status(&frame, kind, NONE) == DUTY_BACKUP_ON_SCENE);
        assert(t.exits == 1 && !t.siren);
        t.backup_driver = t.buddy_in = 0;
        t.injured = SUSPECT;
        backup_ticks(3, NONE);
        assert(t.arrivals == (kind == DUTY_BACKUP_EMS) && t.follows == (kind != DUTY_BACKUP_EMS));
        assert(duty_backup_request(&frame, DUTY_BACKUP_CANCEL, NONE));
        assert(!duty_backup_request(&frame, DUTY_BACKUP_CANCEL, NONE));
        assert(t.released_cars == 1 && t.released_peds == 1);
        assert(duty_backup_status(&frame, kind, NONE) == DUTY_BACKUP_COOLDOWN);
        frame.now_ms += 20000;
        assert(duty_backup_status(&frame, kind, NONE) == DUTY_BACKUP_READY);
    }
    puts("PASS local police, SWAT, EMS and tow calls, arrival, Code 4, no duplicate tasks");
}

static void backup_case_guard(void) {
    begin_backup(DUTY_BACKUP_CHASE);
    PeoEntityRef target = REF(SUSPECT);
    assert(!duty_backup_request(&frame, DUTY_BACKUP_CHASE, target));
    assert(!duty_backup_request(&frame, DUTY_BACKUP_LANE, target));
    frame.peds[2].in_vehicle = t.suspect_in = 1;
    t.visible = 0;
    assert(!duty_backup_request(&frame, DUTY_BACKUP_CHASE, target));
    t.visible = 1;
    assert(duty_backup_request(&frame, DUTY_BACKUP_CHASE, target) && t.starts == 2);
    /* No duplicate receipts for the pair. The fixture only owns one slot. */
    backup_return(&backup.units[1], &frame);
    backup_ticks(8, target);
    assert(t.chases == 1 && !t.routes);
    t.moving = 1;
    for (int i=0; i<120; ++i) {
        t.position.y += 3.f;
        frame.peds[2].pos.y += 3.f;
        backup_ticks(1,target);
    }
    assert(t.chases == 1 && !t.routes && !t.released_peds);
    t.moving = 0;
    t.combat = 1;
    frame.peds[2].pos.x = 116.f;
    backup_ticks(7,target);
    assert(t.chases == 1);
    t.combat = 0;
    backup_ticks(1,target);
    assert(t.chases == 2);
    t.visible = 0;
    frame.peds[2].pos.x = 2000.f;
    backup_ticks(6,target);
    assert(t.chases == 2 && t.routes == 1 && t.destination.x == 116.f && !t.released_peds);
    t.visible = 1;
    frame.peds[2].pos.x = 145.f;
    backup_ticks(1,target);
    assert(t.chases == 3 && t.routes == 1);
    /* Suspect bails on foot nearby -> backup officer halts, exits cruiser and sprints after suspect. */
    frame.peds[2].in_vehicle = t.suspect_in = 0;
    t.position = (PeoVec3){135.f, frame.peds[2].pos.y, 0.f};
    backup_ticks(2, target);
    assert(t.exits == 1 && !t.siren && !t.released_peds);
    t.backup_driver = t.buddy_in = 0;
    backup_ticks(5, target);
    assert(t.foot_chases >= 1 && !t.released_peds);
    ++frame.peds[2].incident_id;
    backup_ticks(2, target);
    assert(t.released_peds == 1 && t.released_cars == 1);
    begin_backup(DUTY_BACKUP_LANE);
    frame.peds[2].in_vehicle = t.suspect_in = 1;
    t.moving = 1;
    assert(!duty_backup_request(&frame, DUTY_BACKUP_LANE, target));
    t.moving = 0;
    assert(duty_backup_request(&frame, DUTY_BACKUP_LANE, target));
    backup_ticks(6, target);
    assert(t.routes == 1 && peo_dist_sq(t.destination, frame.peds[2].pos) == 14.f * 14.f);
    t.position = t.destination;
    backup_ticks(4, target);
    assert(t.halts == 1 && !t.exits && t.siren);
    t.moving = 1;
    backup_ticks(1, target);
    assert(t.released_peds == 1 && t.released_cars == 1 && !t.siren && !t.halts);
    puts("PASS visible-driver pursuit pair, incident turnover and stopped-lane guard");
}

static void backup_lifecycle(void) {
    begin_backup(DUTY_BACKUP_SWAT);
    t.car_result = 0;
    assert(duty_backup_request(&frame, DUTY_BACKUP_SWAT, NONE));
    backup_ticks(1, NONE);
    assert(duty_backup_request(&frame, DUTY_BACKUP_CANCEL, NONE));
    assert(!t.released_cars && backup.units[0].step == BK_RETURN);
    frame.player_on_duty = 0;
    t.car_result = 1;
    backup_ticks(2, NONE);
    assert(t.released_cars == 1 && !t.recruit_starts && !t.loaded);
    begin_backup(DUTY_BACKUP_TOW);
    t.ped_result = 0;
    assert(duty_backup_request(&frame, DUTY_BACKUP_TOW, NONE));
    backup_ticks(3, NONE);
    duty_backup_reset(NULL);
    assert(!t.released_cars && !t.released_peds && !t.cancelled);
    frame.player_on_duty = 0;
    t.ped_result = 1;
    backup_ticks(1, NONE);
    assert(t.released_cars == 1 && t.released_peds == 1 && !t.routes && !t.backup_driver);
    begin_backup(DUTY_BACKUP_POLICE);
    assert(duty_backup_request(&frame, DUTY_BACKUP_POLICE, NONE));
    backup_ticks(2, NONE);
    t.foreign_driver = 1;
    backup_ticks(1, NONE);
    assert(!t.backup_driver && !t.routes && t.released_peds == 1 && t.released_cars == 1);
    begin_backup(DUTY_BACKUP_POLICE);
    assert(duty_backup_request(&frame, DUTY_BACKUP_POLICE, NONE));
    backup_ticks(3, NONE);
    ++t.slots[BUDDY];
    backup_ticks(1, NONE);
    assert(!t.routes && !t.released_peds && t.released_cars == 1);
    puts("PASS late vehicle and operator drain, stale occupant and generation rejection");
}

int main(void) {
    for (int agency=1;agency<=2;++agency) {
        begin(DUTY_ROLE_PATROL);
        frame.duty_agency=agency;
        assert(request(PH_DUTY_PARTNER));
        assert(t.officer == (agency==1 ? 0xb626fc185e068812ULL : 0x291d791ac94a7815ULL));
        begin(DUTY_ROLE_SWAT);
        frame.duty_agency=agency;
        assert(request(PH_DUTY_PARTNER));
        assert(t.officer == (agency==1 ? 0x228c23c0ed1ed974ULL : 0x47f2958a688e9b31ULL));
    }
    puts("PASS agency-specific patrol and tactical partner models");
    begin(DUTY_ROLE_PATROL);
    t.player_in = 1;
    assert(!duty_fleet_equip(&frame, t.role) && !t.weapon);
    t.player_in = 0;
    assert(duty_fleet_equip(&frame, t.role) && t.weapon == 0x5875B5DCU && t.ammo == 48);
    assert(!duty_fleet_equip(&frame, t.role));
    begin(DUTY_ROLE_SWAT);
    assert(duty_fleet_equip(&frame, t.role) && t.weapon == 0x298D4E30U && t.ammo == 120);
    puts("PASS opt-in duty sidearm, tactical rifle and duplicate refusal");
    station_purchases();
    shift_plan();
    parking();
    garage();
    cancel();
    partner();
    reset_and_identity();
    late_return();
    backup_services();
    backup_case_guard();
    backup_lifecycle();
    puts("fleet OK");
    return 0;
}
