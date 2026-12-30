/* Script-thread host simulation. IDs alone must never create a LAW report. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
/* Two roster controls for previously inspected actors in recruitment tests. */
#define duty_evidence_matches simulated_matches
#define duty_evidence_verdict simulated_verdict
#include "callout_scene.c"
#undef duty_evidence_matches
#undef duty_evidence_verdict
#include "mod_callouts.h"
#include "duty_evidence.h"

#define R(n) ((PeoEntityRef){(n), 99})
#define EMPTY ((PeoEntityRef){0})
#define PED(n) frame.peds[(n)-1]
enum { CAR = 32, PLAYER = 60 };
static PeoFrameCtx frame;
uint64_t peo_ctrl_page_va;
static struct {
    unsigned slot[64];
    uint64_t model[64];
    uint32_t gun[64], orders[64];
    int driver[64], passenger[64], car[64];
    int control, gang, witness, report, arrest, deny, police_car, stalled, hidden, next_report, verdict, previous;
    int cancelled, grants, released, spawn, wait, failure, no_road;
    int drive, flee, goal, race, face, engage, leave, halt, resume, board, run, follow, wait_task;
    int damage, unseen, blocked, notices, flow, reverse, frozen, parked[64];
    PeoVec3 dest, guide;
    uint64_t civilian;
    int pin, moves, removed, miss_weapon, fast, combat;
    int local_group, hostile, changed_group;
} t;
static PeoVec3 site = {48.f, 0.f, 0.f};

void *peo_memset(void *p, int c, size_t n) { return memset(p, c, n); }
void peo_logf(const char *fmt, ...) {}
uint64_t peo_pick_loaded_civilian_model(const PeoFrameCtx *ctx) { return t.civilian; }
int32_t peo_blip_add_radius(uint32_t style, PeoVec3 pos, float radius) {
    assert(style == PEO_BLIP_STYLE_RADIUS && radius == 4.f && !t.pin);
    t.guide = pos;
    return t.pin = 45;
}
int peo_blip_exists(int32_t pin) { return pin && pin == t.pin; }
void peo_blip_add_modifier(int32_t pin, uint32_t mod) {
    assert(peo_blip_exists(pin) && mod == PEO_BLIP_MOD_YELLOW);
}
void peo_blip_set_coords(int32_t pin, PeoVec3 pos) {
    assert(peo_blip_exists(pin)); t.guide = pos; ++t.moves;
}
void peo_blip_remove(int32_t pin) { assert(peo_blip_exists(pin)); t.pin = 0; ++t.removed; }
int peo_snprintf(char *dest, size_t cap, const char *fmt, ...) {
    va_list args;
    va_start(args,fmt);
    int n=vsnprintf(dest,cap,fmt,args);
    va_end(args);
    return n;
}
int duty_direction(PeoVec3 from, PeoVec3 to) { return to.x > from.x ? 2 : 6; }
int peo_hud_try_notice(const char *s) { assert(s && *s); ++t.notices; return 1; }
int peo_language_chinese(void) { return 1; }
float peo_sqrtf(float v) { return sqrtf(v); }
uint32_t peo_entity_slot(void *ptr) { return *(uint32_t *)ptr; }
int peo_ent_exists(PeoEntityRef r) { return r.hi == 99 && r.lo < 64 && t.slot[r.lo]; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) {
    return peo_ent_exists(*r) ? &t.slot[r->lo] : NULL;
}
uint64_t peo_ent_model(PeoEntityRef r) { return t.model[r.lo]; }
int peo_ped_snapshot_current(const PeoPedSnap *p) {
    return p->ptr == peo_resolve_entity_ref(&p->ref) && t.slot[p->ref.lo] == p->slot;
}
int peo_law_eligible(const PeoPedSnap *p) {
    return !p->is_player && !p->is_partner && !p->is_cop && !p->is_dead &&
           !p->is_cuffed && !p->is_being_arrested;
}
int peo_law_report_pending(PeoEntityRef r) { return r.lo == (unsigned)t.report; }
int32_t peo_law_get_wanted_incident(PeoEntityRef r) { return -1; }
int peo_law_duty_case(const PeoPedSnap *p, PeoDutyCase *d) {
    *d = (PeoDutyCase){.dispatched=1, .visible=!t.hidden, .incident=91,
                       .reported_ms=100+t.next_report, .last_seen=p->pos};
    return p->wanted_level > 0;
}
int peo_is_suspect_in_arrest_session(uint32_t s) { return s == (unsigned)t.arrest; }
int peo_is_gang_member_slot(uint32_t s) { return s == (unsigned)t.gang; }
int mod_npc_crime_participant(PeoEntityRef r) { return r.lo == (unsigned)t.witness; }
int duty_field_owns(PeoEntityRef r) { return r.lo == (unsigned)t.control; }
int simulated_matches(PeoEntityRef r) { return r.lo == (unsigned)t.previous; }
int simulated_verdict(PeoEntityRef r) { return r.lo == (unsigned)t.verdict; }
int peo_task_can_issue(PeoEntityRef r) { return r.lo != (unsigned)t.deny; }
int peo_ped_is_ambient(PeoEntityRef r) { return t.model[r.lo] == 0 || t.car[r.lo] != 0; }
int peo_ped_is_human(PeoEntityRef r) { return 1; }
int peo_ent_is_dead(PeoEntityRef r) { return r.lo < CAR && PED(r.lo).is_dead; }
int32_t peo_ent_interior(PeoEntityRef r) { return 0; }
PeoVec3 peo_ent_coords(PeoEntityRef r) {
    PeoVec3 p=site;
    p.x += t.parked[r.lo];
    if (r.lo>=CAR && t.drive && !t.frozen) p.y += 5.f;
    return p;
}
int peo_ent_damaged_by(PeoEntityRef r, PeoEntityRef attacker) {
    return t.damage && r.lo==CAR && attacker.lo==CAR+2;
}
int peo_ent_on_screen(PeoEntityRef r) { return r.lo != (unsigned)t.unseen; }
int peo_ent_has_los(PeoEntityRef r, PeoEntityRef target) { return target.lo != (unsigned)t.blocked; }
float peo_ent_heading(PeoEntityRef r) { return t.reverse && r.lo==CAR ? 3.141593f : 0.f; }
float peo_ent_speed(PeoEntityRef r) {
    if (r.lo==PLAYER) return 0;
    if (t.fast && r.lo>=CAR) return 28.f;
    if (t.flow && r.lo>=CAR) return 12.f;
    return t.drive && !t.stalled && r.lo >= CAR ? 3.f : 0.f;
}
int peo_ped_is_armed(PeoEntityRef r, int flags) { return t.gun[r.lo] != 0; }
int peo_ped_is_cuffed(PeoEntityRef r) { return PED(r.lo).is_cuffed; }
int peo_ped_is_being_arrested(PeoEntityRef r) { return PED(r.lo).is_being_arrested; }
int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef r) { return 0; }
int peo_ped_is_cop_fast(void *ptr, PeoEntityRef r) { return PED(r.lo).is_cop; }
int peo_ped_is_in_any_vehicle(PeoEntityRef r) {
    return r.lo==PLAYER ? t.car[PLAYER]!=0 : PED(r.lo).in_vehicle;
}
int peo_ped_is_fatally_injured(PeoEntityRef r) { return 0; }
int peo_ped_is_fleeing(PeoEntityRef r) { return 0; }
int peo_ped_is_in_combat(PeoEntityRef r) { return r.lo==(unsigned)t.combat; }
int peo_ped_is_in_melee(PeoEntityRef r) { return 0; }
int peo_ped_is_getting_up(PeoEntityRef r) { return 0; }
int peo_ped_is_shooting(PeoEntityRef r) { return 0; }
int peo_ped_is_jacking(PeoEntityRef r) { return 0; }
int peo_ped_is_phone_active(PeoEntityRef r) { return 0; }
uint32_t peo_ped_get_default_rel_group(PeoEntityRef r) {
    return t.local_group ? 716U : PEO_REL_CIVMALE;
}
uint32_t peo_ped_get_rel_group(PeoEntityRef r) {
    if (r.lo==PLAYER) return PEO_REL_PLAYER;
    return t.local_group ? 716U+t.changed_group : PEO_REL_CIVFEMALE;
}
int peo_ped_get_rel_between_peds(PeoEntityRef a,PeoEntityRef b) { return t.hostile ? 5 : 3; }
int peo_veh_is_police_ptr(void *ptr, PeoEntityRef r) { return r.lo == (unsigned)t.police_car; }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef r) { return t.car[r.lo] ? R(t.car[r.lo]) : EMPTY; }
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef v, int seat) {
    int who = seat == -1 ? t.driver[v.lo] : seat == 0 ? t.passenger[v.lo] : 0;
    return who ? R(who) : EMPTY;
}
int peo_veh_seat_free(PeoEntityRef v, int seat) {
    return !peo_ref_valid(peo_veh_ped_in_seat(v, seat));
}
int peo_veh_seat_count(PeoEntityRef v) { return 4; }
int peo_path_closest_veh_node(PeoVec3 in, PeoVec3 *out, float *h) {
    *out = in;
    *h = 0;
    return !t.no_road;
}

static void add(int car, int police, PeoVec3 pos) {
    int n = ++frame.ped_count;
    t.slot[n] = n;
    PED(n) = (PeoPedSnap){.ptr=&t.slot[n], .ref=R(n), .slot=n, .pos=pos, .is_cop=police,
                         .in_vehicle=car != 0, .incident_id=PEO_INCIDENT_NONE};
    if (car) {
        t.slot[car] = car;
        t.car[n] = car;
        t.driver[car] = n;
    }
}
int peo_async_ped_start(PeoAsyncPedSpawn *q, const PeoFrameCtx *f, uint64_t model, PeoVec3 pos,
                        float h, uint8_t tag, uint8_t extra) {
    assert(!q->active && model && peo_dist_sq(f->player_pos, pos) >= 144.f);
    /* game_api would reject every gunman using the uniform donor tag. */
    assert(tag != PEO_UNIFORM_TAG);
    assert((tag == PEO_DUTY_BUDDY_TAG) == (!gang_model_faction(model) && family() != CO_FOOT));
    *q = (PeoAsyncPedSpawn){.active=1, .spawn_sent=1, .model_key=model, .tag=tag, .pos=pos};
    ++t.spawn;
    return 1;
}
int peo_async_ped_poll(PeoAsyncPedSpawn *q, const PeoFrameCtx *f, PeoEntityRef *r, void **ptr) {
    assert(q->active);
    if (t.wait) return 0;
    q->active = 0;
    if (t.failure) return -1;
    add(0, q->tag == PEO_DUTY_BUDDY_TAG, q->pos);
    int n = frame.ped_count;
    t.model[n] = q->model_key;
    *r = R(n);
    *ptr = PED(n).ptr;
    return 1;
}
void peo_async_ped_cancel(PeoAsyncPedSpawn *q) { ++t.cancelled; q->active=0; }
void peo_ped_set_armour(PeoEntityRef r, int armour) { assert(PED(r.lo).is_cop); }
void peo_ped_set_no_longer_needed(PeoEntityRef r) {
    assert(t.model[r.lo] && r.lo != PLAYER && peo_ent_exists(r));
    ++t.released;
}
int peo_ped_has_weapon(PeoEntityRef r, uint32_t gun) { return t.gun[r.lo] == gun; }
int peo_weapon_give_finite(PeoEntityRef r, uint32_t gun, int ammo) {
    assert(ammo > 0 && !t.gun[r.lo]);
    if (r.lo == (unsigned)t.miss_weapon) return 0;
    ++t.grants;
    t.gun[r.lo] = gun;
    return 1;
}
void peo_weapon_select(PeoEntityRef r, uint32_t gun) { assert(gun == t.gun[r.lo]); }
static void task(PeoEntityRef r) {
    assert(peo_task_can_issue(r) && !peo_law_report_pending(r) && !duty_field_owns(r) &&
           !PED(r.lo).is_cop && !PED(r.lo).wanted_level && !PED(r.lo).is_dead);
    ++t.orders[r.lo];
}
void peo_task_combat_ped(PeoEntityRef r, PeoEntityRef other) {
    assert(r.lo != other.lo && peo_ent_exists(other));
    task(r); ++t.engage;
}
void peo_task_gang_face(PeoEntityRef r, PeoEntityRef other) { task(r); ++t.face; }
void peo_task_gang_run_to(PeoEntityRef r, PeoVec3 dest) { task(r); ++t.run; }
void peo_task_stand_still(PeoEntityRef r, int ms) { task(r); ++t.wait_task; }
void peo_task_go_to_entity(PeoEntityRef r, PeoEntityRef target, int ms, float dist, float speed) {
    task(r); ++t.follow;
}
void peo_veh_halt(PeoEntityRef v, float dist, int sec) { assert(sec > 0); ++t.halt; }
void peo_veh_stop_halt(PeoEntityRef v) { ++t.resume; }
void peo_task_veh_drive_wander(PeoEntityRef r, PeoEntityRef v, float speed, int style) {
    task(r); ++t.drive;
}
void peo_task_veh_flee_coord(PeoEntityRef r, PeoEntityRef v, PeoVec3 pos, float speed) {
    task(r); ++t.flee;
}
void peo_task_veh_drive_to_dest(PeoEntityRef r, PeoEntityRef v, PeoVec3 d, float speed, uint32_t style) {
    task(r); ++t.goal; t.dest=d;
}
void peo_task_veh_chase(PeoEntityRef r, PeoEntityRef other) { task(r); ++t.race; }
void peo_task_leave_any_vehicle(PeoEntityRef r, int ms, int flags) {
    task(r); ++t.leave;
    t.driver[t.car[r.lo]] = 0;
    t.car[r.lo] = 0;
    PED(r.lo).in_vehicle = 0;
}
void peo_task_enter_vehicle(PeoEntityRef r, PeoEntityRef v, int ms, int seat, float speed, int flags) {
    task(r); ++t.board;
    assert(peo_veh_seat_free(v, seat));
    if (seat == -1) t.driver[v.lo] = r.lo;
    else t.passenger[v.lo] = r.lo;
    t.car[r.lo] = v.lo;
    PED(r.lo).in_vehicle = 1;
}
static void setup(void) {
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) assert(!scenes[i].id);
    callout_scene_select(0);
    assert(callout_scene_available() && !callout_scene_live());
    memset(&t, 0, sizeof(t));
    frame = (PeoFrameCtx){.player_valid=1, .player_ref=R(PLAYER), .player_on_duty=1};
    t.slot[PLAYER] = PLAYER;
}
static int tick(int dt) { frame.now_ms += dt; return callout_scene_tick(&frame, EMPTY); }
static void exercise(int id) {
    setup();
    int family_id = peo_callouts[id].family;
    if (family_id != CO_SHOOTOUT) {
        for (int i = 0; i < 3; ++i) {
            PeoVec3 pos = site;
            pos.x += i * 2.f;
            int foot = family_id == CO_FOOT || (id == CO_GETAWAY && i == 1);
            add(foot ? 0 : CAR + i, 0, pos);
        }
        if (id == CO_PURSUIT_JOIN) PED(1).wanted_level = 2;
    }
    assert(callout_scene_start(&frame, id, site, 123));
    assert(!callout_scene_start(&frame, CO_TRAFFIC, site, 123));
    int status = 0;
    for (int i = 0; i < 40 && !status; ++i) status = tick(250);
    assert(status == 1 && callout_scene_target().lo == 1);
    assert(callout_scene_member(R(1)) && !callout_scene_member(EMPTY));
    assert(callout_scene_suspect(R(1)) == (family_id != CO_CRASH));
    assert(callout_scene_vehicle(R(1)).lo ==
           ((family_id == CO_VEHICLE || family_id == CO_CRASH) ? CAR : 0));
    assert(callout_scene_point().x == site.x);
    frame.player_pos.x = 34.f;
    int ticks = family_id == CO_CRASH ? 200 : 72;
    for (int i = 0; i < ticks && status == 1; ++i) status = tick(250);
    assert(status >= 1);
    switch (id) {
        case CO_TRAFFIC: case CO_RECKLESS: case CO_STOLEN: case CO_SUSPENDED:
        case CO_EXPIRED: case CO_FUGITIVE: assert(t.drive == 1); break;
        case CO_DUI: assert(t.drive == 4); break;
        case CO_HITRUN: assert(!t.flee && t.goal==1 && t.drive==1); break;
        case CO_PURSUIT: case CO_DRIVEOFF: assert(t.flee == 1); break;
        case CO_PURSUIT_JOIN: assert(!t.orders[1]); break;
        case CO_ROBBERY: assert(t.flee == 1 && t.grants == 1); break;
        case CO_SHOOTER: assert(t.engage == 1 && t.leave == 1 && t.grants == 1); break;
        case CO_ROADRAGE: assert(t.race == 1 && !callout_scene_suspect(R(2))); break;
        case CO_RACING: assert(t.goal == 2 && callout_scene_suspect(R(2))); break;
        case CO_WRONGWAY: assert(t.goal == 1 && t.dest.y < site.y); break;
        case CO_GETAWAY: assert(t.board == 1 && t.flee == 1 && t.passenger[CAR] == 2); break;
        case CO_ACCIDENT: case CO_ROAD_HAZARD: {
            int n = id == CO_ACCIDENT ? 2 : 3;
            assert(status == 2 && t.halt == n && t.resume == n && t.leave == n &&
                   t.board == n && t.drive == n);
            break;
        }
        case CO_BAG_SNATCH: assert(t.run == 1 && t.follow == 2 && !callout_scene_suspect(R(2))); break;
        case CO_SHOPLIFT: assert(t.run == 1); break;
        case CO_DRUNK: assert(t.run == 3 && t.wait_task == 2); break;
        case CO_DISTURBANCE: assert(t.engage == 1 && !t.grants); break;
        case CO_SUSPICIOUS: assert(t.wait_task == 1 && t.face == 1); break;
        case CO_WEAPON: assert(t.grants == 1 && t.wait_task == 1); break;
        case CO_DEALING: assert(t.face == 2 && t.run == 2); break;
        case CO_TRESPASS: assert(t.run == 1 && t.wait_task == 1); break;
        default: {
            assert(family_id == CO_SHOOTOUT);
            int first = peo_callouts[id].team_a, others = peo_callouts[id].team_b;
            int hostile = first + others;
            assert(t.spawn == hostile + formations[id].officers);
            assert(t.grants == t.spawn && t.engage == hostile);
            if (others) assert(gang_model_faction(t.model[1]) != gang_model_faction(t.model[first+1]));
            else assert(!callout_scene_suspect(R(first+1)) && PED(first+1).is_cop);
            PED(1).is_dead = 1;
            assert(tick(250) == 1 && callout_scene_target().lo == 2);
            for (int i = 2; i <= hostile; ++i) PED(i).is_being_arrested = 1;
            assert(tick(250) == 1); /* a pending arrest may still fail */
            for (int i = 2; i <= hostile; ++i) PED(i).is_cuffed = 1;
            assert(tick(250) == 2);
        }
    }
    callout_scene_reset(&frame);
    assert(!scene.id && !peo_ref_valid(callout_scene_target()) && t.released == t.spawn);
}

static void handoff(void) {
    setup();
    add(CAR,0,site);
    assert(!callout_scene_start(&frame, CO_PURSUIT_JOIN, site, 0));
    t.police_car = CAR;
    assert(!callout_scene_start(&frame, CO_TRAFFIC, site, 0));
    t.police_car = 0;
    t.passenger[CAR] = PLAYER;
    assert(!callout_scene_start(&frame, CO_TRAFFIC, site, 0));
    t.passenger[CAR] = 0;
    t.witness = 1;
    assert(!callout_scene_start(&frame, CO_TRAFFIC, site, 0));
    t.witness = 0;
    t.verdict = 1;
    assert(!callout_scene_start(&frame, CO_TRAFFIC, site, 0));
    t.verdict = 0;
    t.previous = 1;
    assert(!callout_scene_start(&frame, CO_WRONGWAY, site, 0));
    t.previous = 0;
    assert(callout_scene_start(&frame, CO_DUI, site, 0));
    t.passenger[CAR] = PLAYER;
    assert(tick(250) == -1 && !t.drive);
    callout_scene_reset(&frame);
    t.passenger[CAR] = 0;
    for (int n = 0; n < 4; ++n) {
        assert(callout_scene_start(&frame, CO_DUI, site, 0));
        assert(tick(250) == 1);
        if (!n) t.report = 1;
        if (n == 1) t.control = 1;
        if (n == 2) PED(1).is_cuffed=1;
        if (n == 3) callout_scene_tick(&frame, R(1));
        assert(tick(5000) == 1);
        t.report = t.control = PED(1).is_cuffed = 0;
        assert(tick(5000) == 1);
        assert(t.drive == n+1); /* handoff is permanent */
        callout_scene_reset(&frame);
    }
    assert(callout_scene_start(&frame, CO_DUI, site, 0));
    ++t.slot[1];
    assert(!peo_ref_valid(callout_scene_vehicle(R(1))));
    assert(!tick(500));
    assert(tick(4200) == -1 && t.drive == 4);
    callout_scene_reset(&frame);
}

static void pursuit_join(void) {
    setup();
    add(CAR, 0, (PeoVec3){3.f, 0.f, 0.f});
    PED(1).wanted_level = 2;
    t.police_car = CAR;
    t.driver[CAR] = PLAYER;
    assert(!callout_scene_join_key(&frame));
    t.driver[CAR] = 1;
    t.hidden = 1;
    assert(!callout_scene_join_key(&frame));
    t.hidden = 0;
    uint32_t key = callout_scene_join_key(&frame);
    assert(key && key == callout_scene_join_key(&frame));
    assert(callout_scene_start(&frame, CO_PURSUIT_JOIN, frame.player_pos, 0));
    assert(tick(250) == 1 && callout_scene_target().lo == 1);
    t.hidden = 1;
    assert(tick(250) == 1);
    t.next_report = 1;
    t.hidden = 0;
    assert(!callout_scene_join_key(&frame)); /* cannot join an already reserved driver */
    assert(tick(250) == -1 && !t.orders[1]);
    callout_scene_reset(&frame);
    assert(callout_scene_join_key(&frame) && callout_scene_join_key(&frame) != key);
}

static void unsettled_shootout(void) {
    setup();
    assert(callout_scene_start(&frame, CO_GANG_CROSSFIRE, site, 0));
    int status = 0;
    for (int i=0; i<20 && !status; ++i) status = tick(250);
    assert(status == 1 && t.engage == 4 && t.grants == 4);
    t.gun[1] = 0;
    PED(2).is_cuffed = 1;
    PED(3).is_dead = PED(4).is_dead = 1;
    assert(tick(250) == 1 && t.engage == 4 && t.grants == 4);
    assert(scene.actors[0].handed);
    ++t.slot[1];
    assert(tick(250) == 1 && tick(4300) == -1); /* lost identity, no clear credit */
    callout_scene_reset(&frame);
    assert(t.released == 3); /* no operation on the replacement */
}

static void interrupted_spawn(void) {
    setup();
    assert(callout_scene_start(&frame, CO_GANG_RECKONING, site, 0));
    assert(!tick(250));
    uint64_t first_model = scene.queue.model_key;
    scene.queue.spawn_sent = 0;
    t.failure = 1;
    assert(!tick(250) && !scene.count && !scene.queue.active);
    t.failure = 0;
    assert(!tick(250) && scene.queue.model_key != first_model &&
           gang_model_faction(first_model) == gang_model_faction(scene.queue.model_key));
    int state = 0;
    t.miss_weapon = 2;
    for (int i=0; i<30 && !state; ++i) state = tick(250);
    assert(state == 1 && scene.count == 5 && t.engage == 4 && t.grants == 4);
    ++t.slot[3]; /* one identity loss does not stop the remaining shootout */
    assert(tick(250) == 1 && tick(4500) == 1);
    assert(t.engage == 4 && t.grants == 4);
    callout_scene_reset(&frame);
    assert(t.released == 4);
}

static void guided_walkups(void) {
    setup();
    assert(!callout_scene_start(&frame, CO_DRUNK, site, 0));
    t.civilian = 0xabcd;
    frame.player_on_duty = 0;
    assert(callout_scene_start(&frame, CO_DRUNK, site, 0));
    assert(!tick(250) && !tick(250) && tick(250)==1 && t.run==1 && !t.pin);
    callout_scene_reset(&frame);
    assert(t.released==1);
    setup();
    t.civilian = 0xabcd;
    assert(callout_scene_start(&frame, CO_DRUNK, site, 0));
    callout_scene_attending(1);
    assert(tick(250)==0 && tick(250)==0 && tick(250)==1);
    assert(t.pin && t.notices && t.spawn==1 && !peo_dist_sq(t.guide,PED(1).pos));
    PED(1).pos.y += 5.f;
    assert(tick(250)==1 && !t.moves);
    assert(tick(500)==1 && t.moves==1 && !peo_dist_sq(t.guide,PED(1).pos));
    t.report=1;
    assert(tick(250)==1 && !t.pin && t.removed==1);
    callout_scene_reset(&frame);
    assert(t.released==1);

    setup();
    t.civilian=0xabcd;
    assert(callout_scene_start(&frame, CO_BAG_SNATCH, site, 0));
    callout_scene_attending(1);
    for (int i=0; i<4; ++i) assert(!tick(250));
    assert(t.spawn==2 && callout_scene_suspect(R(1)) && !callout_scene_suspect(R(2)));
    assert(tick(250)==1 && t.pin && scene.inspect.prompted==GUIDE_SUBJECT);
    PED(1).pos=PED(2).pos;
    assert(tick(250)==1 && tick(500)==1);
    PED(1).pos.x-=9.f;
    assert(tick(750)==1 && t.pin && !peo_dist_sq(t.guide,PED(1).pos));
    assert(scene.inspect.prompted==GUIDE_SUBJECT && t.follow==2);
    callout_scene_attending(0);
    assert(!t.pin && !callout_scene_finding(R(1)));
    callout_scene_reset(&frame);
    assert(t.released==2 && t.removed==1);

    setup();
    add(CAR,0,site);
    t.model[1]=0xcafe;
    assert(callout_scene_start(&frame, CO_SUSPICIOUS, site, 0));
    callout_scene_attending(1);
    assert(!tick(250) && !tick(250) && tick(250)==1);
    assert(!t.orders[1] && t.driver[CAR]==1 && !callout_scene_member(R(1)));
    assert(callout_scene_target().lo==2 && t.model[2]==t.model[1] && t.pin);
    callout_scene_reset(&frame);
    assert(t.released==1 && !t.pin);
}

static void exchange_findings(void) {
    for (int delivery=0; delivery<2; ++delivery) {
        int id=delivery ? CO_DEALING : CO_BAG_SNATCH;
        for (int direct=0; direct<2; ++direct) {
            setup();
            add(0,0,site);
            add(0,0,(PeoVec3){50.f,0.f,0.f});
            assert(callout_scene_start(&frame,id,site,5));
            callout_scene_attending(1);
            frame.player_pos.x=49.f;
            t.unseen=direct ? 0 : 1;
            for (int i=0; i<14; ++i) assert(tick(250)==1);
            assert(t.run==1+delivery && !callout_scene_finding(R(1))); /* no movement yet */
            PED(1).pos.x-=6.f;
            assert(tick(250)==1);
            /* Neither walking up to the second party nor waiting makes a
             * missed exchange a verified one. Only the original subject is marked. */
            t.unseen=0;
            for (int i=0; i<15; ++i) assert(tick(250)==1);
            assert(t.pin && t.guide.x==PED(1).pos.x);
            assert(callout_scene_finding(R(1))==(direct?id:0) && !callout_scene_finding(R(2)));
            assert(!callout_scene_observation(&frame,R(1)));
            t.report=1;
            assert(tick(250)==1 && callout_scene_finding(R(1))==(direct?id:0));
            ++t.slot[1];
            assert(!callout_scene_finding(R(1)));
            callout_scene_reset(&frame);
            assert(!callout_scene_finding(R(1)));
        }
    }
    setup();
    add(0,0,site); add(0,0,(PeoVec3){49.f,0.f,0.f});
    assert(callout_scene_start(&frame,CO_BAG_SNATCH,site,6));
    callout_scene_attending(1);
    assert(tick(250)==1 && tick(250)==1);
    PED(2).pos.x+=10.f;
    assert(tick(500)==-1 && !callout_scene_finding(R(1)));
    callout_scene_reset(&frame);
}

static void wrong_way_findings(void) {
    for (int variant=0; variant<7; ++variant) {
        setup();
        add(CAR,0,site);
        add(CAR+1,0,(PeoVec3){48.f,15.f,0.f});
        t.flow=variant!=1;
        t.reverse=variant==6;
        t.unseen=variant==2 ? CAR : 0;
        assert(callout_scene_start(&frame,CO_WRONGWAY,site,7));
        callout_scene_attending(variant!=3);
        assert(tick(250)==1 && !callout_scene_finding(R(1)));
        assert(t.goal==(variant!=6)); /* already in contraflow never retasked */
        t.reverse=variant!=4;
        if (variant==5) PED(1).pos.x+=3.6f; /* U-turn into the proper lane */
        for (int k=0; k<3; ++k) {
            PED(1).pos.y-=3.f;
            assert(tick(250)==1);
            if (k<2) assert(!callout_scene_finding(R(1)));
        }
        assert(callout_scene_finding(R(1))==((variant==0 || variant==3 || variant==6) ? CO_WRONGWAY : 0));
        assert(callout_scene_observation(&frame,R(1))==
               ((variant==0 || variant==2 || variant==3 || variant==6) ? CO_WRONGWAY : 0));
        callout_scene_reset(&frame);
    }
}

static void crash_findings(void) {
    setup();
    add(CAR,0,site);
    add(CAR+1,0,(PeoVec3){49.f,0.f,0.f});
    add(CAR+2,0,(PeoVec3){57.f,0.f,0.f});
    t.damage=1;
    t.parked[CAR+2]=9;
    assert(callout_scene_start(&frame,CO_ACCIDENT,site,8));
    assert(callout_scene_member(R(3)) && !callout_scene_member(R(2)));
    callout_scene_attending(1);
    frame.player_pos=site;
    t.car[PLAYER]=CAR+10;
    for (int i=0; i<16; ++i) assert(tick(250)==1);
    assert(!t.board && !scene.inspect.checked && t.pin && t.guide.x==site.x);
    t.car[PLAYER]=0;
    for (int i=0; i<10; ++i) assert(tick(250)==1);
    assert(scene.inspect.checked==1 && !t.board && t.pin && t.guide.x==site.x+9.f);
    frame.player_pos.x+=9.f;
    t.blocked=CAR+2;
    for (int i=0; i<10; ++i) assert(tick(250)==1);
    assert(scene.inspect.checked==1 && !t.board);
    t.blocked=0;
    t.frozen=1;
    for (int i=0; i<160; ++i) assert(tick(250)==1);
    assert(crash_done() && t.resume==2 && t.drive==2 && !t.pin);
    t.frozen=0;
    assert(tick(250)==2);
    callout_scene_reset(&frame);
    setup();
    add(CAR,0,site); add(CAR+1,0,(PeoVec3){49.f,0.f,0.f});
    assert(callout_scene_start(&frame,CO_ACCIDENT,site,8));
    callout_scene_attending(1);
    for (int i=0; i<10; ++i) assert(tick(250)==1);
    int rc=tick(75000);
    for (int i=0; i<20 && rc==1; ++i) rc=tick(250);
    assert(rc==2 && !crash_done() && t.resume==2); /* traffic clears without inspection */
    callout_scene_reset(&frame);
}

static void cleanup(void) {
    setup();
    add(CAR, 0, site);
    add(CAR+1, 0, site);
    t.stalled = 1;
    assert(callout_scene_start(&frame, CO_ACCIDENT, site, 0));
    frame.player_pos.x = 35.f;
    for (int i = 0; i < 192; ++i) assert(tick(250) == 1);
    assert(t.drive == 2 && tick(25000) == -1); /* never credit a blocked road */
    callout_scene_reset(&frame);
    setup();
    t.no_road=1;
    assert(!callout_scene_start(&frame, CO_SWAT_ASSIST, site, 0));
    t.no_road=0;
    assert(callout_scene_start(&frame, CO_SWAT_ASSIST, site, 0));
    assert(!tick(250) && t.spawn == 1);
    t.wait = 1;
    callout_scene_reset(NULL);
    callout_scene_drain(&frame);
    assert(scene.draining && !t.released && !t.cancelled);
    t.wait = 0;
    callout_scene_drain(&frame);
    assert(!scene.id && t.released == 1 && !t.grants && !t.orders[1]);
    setup();
    assert(callout_scene_start(&frame, CO_SWAT_ASSIST, site, 0));
    assert(!tick(250) && !tick(250) && !tick(250));
    t.failure = 1;
    assert(tick(250) == -1);
    callout_scene_reset(&frame);
    assert(!scene.id && t.released == 1);
}

static void pool_and_observations(void) {
    setup();
    frame.player_on_duty=0;
    t.fast=1;
    add(CAR,0,site);
    add(CAR+1,0,(PeoVec3){50.f,0.f,0.f});
    add(CAR+2,0,(PeoVec3){52.f,0.f,0.f});
    add(0,0,(PeoVec3){54.f,0.f,0.f});
    add(CAR+3,0,(PeoVec3){56.f,0.f,0.f});
    const int ids[] = {CO_RECKLESS,CO_RACING,CO_DRUNK,CO_TRAFFIC};
    const int lead[] = {1,2,4,5};
    for (unsigned slot=0; slot<PEO_SCENE_CAP; ++slot) {
        callout_scene_select(slot);
        assert(callout_scene_available() && callout_scene_start(&frame,ids[slot],site,77));
        assert(!callout_scene_available() && !callout_scene_live());
        assert(callout_scene_target().lo==(unsigned)lead[slot]);
        assert(callout_scene_has_actor(R(1)) && callout_scene_member(R(lead[slot])));
        assert(!slot || !callout_scene_member(R(1)));
    }
    callout_scene_select(PEO_SCENE_CAP);
    assert(!callout_scene_available() && !callout_scene_live() && !callout_scene_target().lo);
    assert(!callout_scene_start(&frame,CO_TRAFFIC,site,1));
    for (int k=0; k<=4; ++k) {
        frame.now_ms+=250;
        if (k>=2) for (int j=1; j<=5; ++j) PED(j).pos.y+=7.f;
        for (unsigned slot=0; slot<PEO_SCENE_CAP; ++slot) {
            callout_scene_select(slot);
            assert(callout_scene_tick(&frame,EMPTY)==1 && callout_scene_live());
        }
        for (int j=1; j<=5; ++j) {
            int id = k<4 || j==4 ? 0 : (j==1 || j==5) ? CO_RECKLESS : CO_RACING;
            assert(callout_scene_observation(&frame,R(j))==id);
            assert(callout_scene_target().lo==5); /* global read never changes selection */
        }
    }
    callout_scene_select(1);
    t.report=2;
    PED(2).pos.y+=7.f;
    PED(3).pos.y+=7.f;
    assert(tick(250)==1 && !callout_scene_observation(&frame,R(2)));
    assert(callout_scene_observation(&frame,R(3))==CO_RACING);
    t.driver[CAR+2]=5;
    assert(!callout_scene_observation(&frame,R(2)) && !callout_scene_observation(&frame,R(3)));
    ++t.slot[1];
    assert(!callout_scene_observation(&frame,R(1)));
    --t.slot[1];
    frame.now_ms+=751;
    assert(!callout_scene_observation(&frame,R(1)));
    for (unsigned slot=0; slot<PEO_SCENE_CAP; ++slot) {
        callout_scene_select(slot);
        callout_scene_reset(&frame);
        assert(callout_scene_available() && !callout_scene_has_actor(R(lead[slot])));
    }
    /* After the original driver leaves, his vehicle remains reserved until
     * the owning slot releases it. Never task a new occupant from another slot. */
    setup();
    add(CAR,0,site);
    assert(callout_scene_start(&frame,CO_TRAFFIC,site,1));
    add(CAR,0,site);
    callout_scene_select(1);
    assert(!callout_scene_start(&frame,CO_TRAFFIC,site,1));
    callout_scene_select(0);
    callout_scene_reset(&frame);
    callout_scene_select(1);
    assert(callout_scene_start(&frame,CO_TRAFFIC,site,1) && callout_scene_target().lo==2);
    callout_scene_reset(&frame);
}

static void parallel_cast(void) {
    setup();
    frame.player_on_duty=0;
    assert(callout_scene_start(&frame,CO_GANG_CROSSFIRE,site,0));
    assert(tick(250)==0 && t.spawn==1);
    t.civilian=0xcafe;
    callout_scene_select(1);
    assert(callout_scene_start(&frame,CO_DRUNK,(PeoVec3){-42.f,0.f,0.f},1));
    assert(tick(250)==0 && t.spawn==1);
    callout_scene_select(0);
    t.wait=1;
    callout_scene_reset(&frame);
    assert(!callout_scene_available() && !callout_scene_live());
    callout_scene_select(1);
    assert(tick(250)==0 && t.spawn==1);
    t.wait=0;
    callout_scene_select(0);
    callout_scene_drain(&frame);
    assert(callout_scene_available() && t.released==1);
    callout_scene_select(1);
    assert(!tick(250) && !tick(250) && tick(250)==1 && t.spawn==2);
    assert(callout_scene_has_actor(R(2)) && !callout_scene_has_actor(R(1)));
    t.control=2;
    callout_scene_reset(&frame);
    assert(!callout_scene_available() && !callout_scene_live() && callout_scene_has_actor(R(2)));
    t.control=0;
    callout_scene_drain(&frame);
    assert(callout_scene_available() && !callout_scene_has_actor(R(2)) && t.released==2);
}

static void autonomous_outcomes(void) {
    uint32_t elapsed=0;
    for (int mode=0; mode<3; ++mode) {
        setup();
        frame.player_on_duty=mode!=0;
        add(CAR,0,site); add(CAR+1,0,(PeoVec3){50.f,0.f,0.f});
        assert(callout_scene_start(&frame,CO_ACCIDENT,site,8));
        callout_scene_attending(mode==2);
        int state=1;
        for (int i=0; i<200 && state==1; ++i) {
            state=tick(250);
            if (frame.now_ms<45000U) assert(!t.resume && !t.board && !t.drive);
        }
        assert(state==2 && !callout_scene_live() && t.resume==2 && !crash_done());
        if (!mode) elapsed=frame.now_ms;
        else assert(elapsed==frame.now_ms);
        callout_scene_reset(&frame);
    }
    setup();
    frame.player_on_duty=0;
    assert(callout_scene_start(&frame,CO_GANG_CROSSFIRE,site,0));
    for (int i=0; i<30 && !callout_scene_live(); ++i) assert(tick(250)>=0);
    assert(callout_scene_live() && t.engage==4 && !callout_scene_observation(&frame,R(1)));
    uint8_t left, right, attending;
    assert(callout_scene_radio(&PED(1),&left,&attending)==1 && left && !attending);
    assert(callout_scene_radio(&PED(3),&right,&attending)==1 && right && right!=left);
    callout_scene_attending(1);
    callout_scene_select(1);
    assert(callout_scene_radio(&PED(2),&right,&attending)==1 && right==left && attending);
    assert(callout_scene_available()); /* A lookup never changes the scheduler's cursor. */
    PeoPedSnap recycled=PED(2);
    ++recycled.ref.hi;
    assert(!callout_scene_radio(&recycled,&right,&attending) && !right && !attending);
    recycled=PED(2);
    ++recycled.slot;
    assert(!callout_scene_radio(&recycled,&right,&attending));
    callout_scene_select(0);
    callout_scene_attending(0);
    PED(3).is_dead=PED(4).is_dead=1;
    t.combat=1;
    assert(tick(250)==1 && tick(8500)==1);
    t.combat=0;
    assert(tick(250)==1 && tick(1500)==1 && tick(600)==2 && !callout_scene_live());
    assert(!PED(1).is_cuffed && !PED(2).is_dead && tick(250)==2);
    callout_scene_reset(&frame);
    assert(t.released==4);
}

static void traffic_events(void) {
    int moving[]={CO_TRAFFIC,CO_RECKLESS,CO_RACING,CO_ROADRAGE};
    for (int k=0; k<4; ++k) {
        int id=moving[k];
        setup(); add(CAR,0,site); add(CAR+1,0,(PeoVec3){50.f,0.f,0.f});
        assert(callout_scene_start(&frame,id,site,1));
        t.fast=1;
        assert(tick(250)==1 && tick(250)==1);
        assert(!callout_scene_observation(&frame,R(1)) && !callout_scene_finding(R(1)));
        for (int i=0; i<3; ++i) {
            PED(1).pos.y+=7.f; PED(2).pos.y+=7.f;
            assert(tick(250)==1);
        }
        assert(callout_scene_observation(&frame,R(1))==(id==CO_RACING ? CO_RACING : CO_RECKLESS));
        assert(callout_scene_finding(R(1))==id);
        if (id==CO_ROADRAGE) assert(!t.orders[2] && !callout_scene_observation(&frame,R(2)));
        callout_scene_reset(&frame);
    }
    for (int k=0; k<2; ++k) {
        setup(); add(CAR,0,site); add(CAR+1,0,(PeoVec3){51.f,0.f,0.f});
        assert(callout_scene_start(&frame,k ? CO_ROADRAGE : CO_HITRUN,site,1));
        assert(tick(250)==1 && !t.flee);
        callout_scene_impact(&frame,R(1),R(CAR+1));
        callout_scene_impact(&frame,R(2),R(CAR));
        assert(tick(250)==1 && !t.flee);
        callout_scene_select(2);
        callout_scene_impact(&frame,R(1),R(CAR));
        assert(callout_scene_available());
        callout_scene_select(0);
        assert(tick(250)==1 && t.flee==1 && !t.orders[2]);
        callout_scene_impact(&frame,R(1),R(CAR));
        assert(tick(250)==1 && t.flee==1);
        callout_scene_reset(&frame);
    }
    setup(); add(CAR,0,site);
    frame.player_on_duty=0;
    assert(callout_scene_start(&frame,CO_PURSUIT,site,1));
    assert(tick(250)==1 && t.drive==1 && !t.flee);
    add(0,1,(PeoVec3){54.f,0.f,0.f});
    t.blocked=2;
    assert(tick(250)==1 && !t.flee);
    t.blocked=0;
    assert(tick(250)==1 && t.flee==1 && !t.orders[2]);
    callout_scene_reset(&frame);

    setup(); add(CAR,0,site);
    t.fast=1;
    assert(!callout_scene_start(&frame,CO_DRIVEOFF,site,1));
    t.fast=0;
    assert(callout_scene_start(&frame,CO_DRIVEOFF,site,1));
    for (int i=0; i<11; ++i) assert(tick(250)==1 && !t.flee);
    assert(tick(250)==1 && t.flee==1 && t.resume==1 && !callout_scene_finding(R(1)));
    callout_scene_reset(&frame);

    setup(); add(CAR,0,site); add(0,0,(PeoVec3){54.f,0.f,0.f});
    assert(callout_scene_start(&frame,CO_GETAWAY,site,1));
    assert(tick(250)==1 && tick(250)==1 && t.board==1 && !callout_scene_suspect(R(2)));
    t.passenger[CAR]=3;
    assert(tick(250)==-1 && !t.flee && t.resume==1);
    callout_scene_reset(&frame);
    setup(); add(CAR,0,site); t.passenger[CAR]=3;
    assert(callout_scene_start(&frame,CO_ROBBERY,site,1) && !t.grants);
    callout_scene_reset(&frame);
    setup(); add(CAR,0,site);
    t.passenger[CAR]=0;
    assert(callout_scene_start(&frame,CO_ROBBERY,site,1));
    assert(!tick(250) && t.grants==1 && !t.flee);
    assert(tick(250)==1 && scene.actors[0].armed && t.flee==1);
    callout_scene_reset(&frame);
}

/* Exercise the actual scheduler and scene code together. The fake game
 * supplies actors, the road graph and eventual native case acknowledgement.
 * There is no duty board or phone input in this test. */
static PeoControlPage world_page;
int peo_mission_active(void) { return 0; }
int peo_world_clock(PeoWorldClock *out) { out->hour=14; return 1; }
int peo_law_has_open_cases(void) { return frame.active_incidents>0; }
int peo_law_cop_nearby(const PeoFrameCtx *ctx,const PeoPedSnap *p,float radius) { return 0; }
PeoEntityRef mod_duty_subject(void) { return EMPTY; }
static void world_step(unsigned elapsed) {
    frame.now_ms+=elapsed;
    mod_callouts_tick(&frame);
}

static void off_duty_world(void) {
    setup();
    peo_ctrl_page_va=(uintptr_t)&world_page;
    peo_config_set_defaults(&world_page.cfg);
    world_page.cfg.callout_min_sec=world_page.cfg.callout_max_sec=15;
    frame.player_on_duty=0;
    world_page.cfg.callout_mask=1U<<CO_SHOOTOUT;
    world_step(0);
    world_step(15000);
    for (int i=0;i<55 && !t.engage;++i) world_step(250);
    assert(t.spawn>=2 && t.engage && !t.pin && !frame.player_on_duty);
    assert(!mod_callouts_candidate(&frame,0)->serial);
    PED(1).wanted_level=2;
    frame.active_incidents=1;
    world_step(500);
    const PeoCalloutInfo *fight=mod_callouts_candidate(&frame,0);
    assert(fight->noticed && fight->site && !fight->accepted);
    uint32_t serial=fight->serial;
    frame.player_on_duty=1;
    assert(mod_callouts_reply(&frame,serial,0));
    frame.player_on_duty=0;
    world_page.cfg.callout_mask|=1U<<CO_CRASH;
    add(CAR,0,(PeoVec3){91.f,0.f,0.f});
    add(CAR+1,0,(PeoVec3){93.f,0.f,0.f});
    for(int i=0;i<130 && !t.halt;++i) world_step(250);
    assert(t.halt && mod_callouts_find(serial)->declined && !t.pin && t.engage);
    assert(!mod_callouts_candidate(&frame,0)->serial);
    mod_callouts_reset(&frame);
    assert(t.released==t.spawn && !mod_callouts_find(serial)->serial);
    peo_ctrl_page_va=0;
    puts("PASS real scheduler launches armed actors off duty, waits for LAW and starts a second scene after decline");
}

static void alternate_anchors(void) {
    setup();
    add(CAR,0,site);
    add(CAR+1,0,(PeoVec3){77.f,0,0});
    add(CAR+2,0,(PeoVec3){81.f,0,0});
    assert(callout_scene_start(&frame,CO_ACCIDENT,site,5));
    assert(!callout_scene_member(R(1)) && callout_scene_member(R(2)) && callout_scene_member(R(3)));
    assert(tick(250)==1 && t.halt==2 && !t.orders[1]);
    callout_scene_reset(&frame);

    setup();
    add(0,0,site);
    add(0,0,(PeoVec3){75.f,0,0});
    add(0,0,(PeoVec3){77.f,0,0});
    assert(callout_scene_start(&frame,CO_DISTURBANCE,site,3));
    assert(tick(250)==1 && tick(250)==1 && t.engage==1 && !t.orders[1] && !t.spawn);
    callout_scene_reset(&frame);

    setup();
    add(CAR,0,site);
    t.model[1]=0xcafe;
    t.local_group=1;
    t.hostile=1;
    assert(!callout_scene_start(&frame,CO_TRAFFIC,site,0));
    t.hostile=0;
    t.changed_group=1;
    assert(!callout_scene_start(&frame,CO_TRAFFIC,site,0));
    t.changed_group=0;
    assert(callout_scene_start(&frame,CO_TRAFFIC,site,0));
    callout_scene_reset(&frame);
    assert(callout_scene_start(&frame,CO_BAG_SNATCH,site,0));
    for (int i=0;i<4;++i) assert(!tick(250));
    assert(tick(250)==1 && t.spawn==2 && t.driver[CAR]==1 && !t.orders[1]);
    callout_scene_reset(&frame);
    puts("PASS pair search skips isolated actors, neutral ambient profiles, no hostile or reassigned actors");
}

int main(void) {
    int counts[4] = {0};
    for (int id = 1; id < CO_COUNT; ++id) {
        ++counts[peo_callouts[id].family];
        exercise(id);
    }
    assert(counts[0]==17 && counts[1]==8 && counts[2]==2 && counts[3]==12);
    handoff();
    pursuit_join();
    unsettled_shootout();
    interrupted_spawn();
    guided_walkups();
    alternate_anchors();
    exchange_findings();
    wrong_way_findings();
    crash_findings();
    cleanup();
    pool_and_observations();
    parallel_cast();
    autonomous_outcomes();
    traffic_events();
    off_duty_world();
    puts("PASS four concurrent scenes, independent outcomes, driving observations and queued cleanup");
    puts("39 scenes: driving, foot contact, crash clearance, armed teams and handoffs passed");
}
