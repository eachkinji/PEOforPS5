/* Host-only simulation. No mappings, game code, or console APIs. */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "mod_arrest.h"

static uint32_t clock_ms;
static uint8_t mission;
static uintptr_t mock_player;
static const void *pools[32];
#undef PS5_VA
#define PS5_VA(x) ((x) == PS5_RVA_GAME_TIME_MS ? (uintptr_t)&clock_ms : \
                   (x) == PS5_RVA_MISSION_FLAG ? (uintptr_t)&mission : \
                   (x) == PS5_RVA_LOCAL_PLAYER_PED ? (uintptr_t)&mock_player : \
                   (x) == PS5_RVA_ENTITY_POOL_TBL ? (uintptr_t)pools : 0)

enum { SUS = 1, COP, PLAYER, PARTNER, CAR, OTHER, PATROL, MATE, N };
#define REF(id) ((PeoEntityRef){(id), 7})
#define FIELD(t, p, offset) (*(t *)((uint8_t *)(p) + (offset)))
#define STARS FIELD(int32_t, law, OFF_C4A_WANTED_LEVEL)
#define FLAGS FIELD(uint32_t, law, OFF_C4A_FLAGS)
#define CASE_ID FIELD(uint32_t, law, OFF_C4A_INCIDENT_HANDLE)
#define TARGET FIELD(uint32_t, inc, OFF_INCIDENT_TARGET_HANDLE)
#define ARREST_COP FIELD(uint32_t, law, OFF_C4A_ARREST_COP)
#define OWNER FIELD(uintptr_t, law, OFF_C4A_OWNER_PED)
static _Alignas(16) uint8_t actors[N][256], law[OFF_C4A_WANTED_LEVEL + 8],
                            inc[OFF_INCIDENT_FLAGS + 8], pool[64];
static _Alignas(8) uint32_t flags[2];
static PeoControlPage ctrl;
static PeoFrameCtx frame;
PeoSharedArrestSlot g_peo_shared_arrests[PEO_MAX_ARREST_SLOTS];
uint64_t peo_ctrl_page_va;

static struct {
    PeoVec3 pos[N], step_goal;
    int face_calls, step_calls, unblocked;
    float yaw, depart_speed, approach_speed;
    int routes, bad_road;
    PeoEntityRef vehicles[N], seats[4], assigned_to[N];
    float speed[N];
    int stops, hands_up, fleeing, melee_weapon, combat, slow_clear, success, walk_ms, other_first;
    int kidnapped, custody_holds, replacement;
    int incapacitated, owned, closed, stopped_arrests;
    int stunned, prone, getting_up, wakes, knocked, ko_requests, getup_refused;
    int guards[N], keeps[N], targets[N], mutual, cop_melee, stop_fights[N], crew;
    int door_held, locked, unlocked, braking, halts, resumed, assisted;
    int holsters, grapple_requests, grapple_rejected, grappler, action_reads;
    int reverse, brakes, standing_events, upright_events, release_off, release_still_on, ignored_release;
    uint32_t officer_action, suspect_action;
    int other_fight, drawn, melee, cop_firing;
    int task_owner, wait_logs, no_los_logs, case_logs;
    int seat_count, blocked, no_car, lost, armed, shooting, cuffed, stale, native, arresting;
    int clears, cuffs_on, cuffs_off, ignore_cuffs, missing_cuffs, enters, driver_orders, drives, style,
        clamps, arrests, approaches, backup, backup_denied;
} m;

void *peo_memset(void *p, int v, size_t n) { return memset(p, v, n); }
float peo_sqrtf(float x) { return sqrtf(x); }
void peo_logf(const char *fmt, ...) {
    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    assert(n > 0 && n < 254);
    if (strstr(line, "等待配对 sus=")) {
        ++m.wait_logs;
        if (strstr(line, "reason=officer_no_los")) ++m.no_los_logs;
        if (strstr(line, "reason=case_unavailable")) ++m.case_logs;
    }
    if (strstr(line, "站立擒抱动作确认")) ++m.standing_events;
    if (strstr(line, "倒地后恢复确认")) ++m.upright_events;
    if (strstr(line, "解铐回读 sus=")) {
        if (strstr(line, "cuffed=0")) ++m.release_off;
        if (strstr(line, "cuffed=1")) ++m.release_still_on;
    }
}
void peo_set_status(const char *fmt, ...) { if (strstr(fmt, "押离")) ++m.success; }
void peo_hud_show_text(const char *msg) {}
int peo_ent_exists(PeoEntityRef r) { return r.lo > 0 && r.lo < N && r.hi == 7 && r.lo != (unsigned)m.lost; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) { return peo_ent_exists(*r) ? actors[r->lo] : NULL; }
uint32_t peo_entity_slot(void *ptr) {
    for (int i = 1; i < N; ++i) if (ptr == actors[i]) return i + (i == SUS && m.stale ? 10 : 0);
    return 0;
}
void *peo_get_c4a(uint32_t slot) { return slot == SUS ? law : NULL; }
int peo_c4a_can_arrest(void *p) { return p == law && !(FLAGS & 0x20); }
int32_t peo_c4a_get_wanted_level(void *p) { return STARS; }
uint32_t peo_c4a_get_incident_id(void *p) { return CASE_ID; }
void *peo_incident_resolve(uint32_t id) { return id == 123 && !inc[OFF_INCIDENT_FLAGS] ? inc : NULL; }
int peo_clamp_incident_threat_nonlethal(uint32_t slot) { assert(slot == SUS); ++m.clamps; return 0; }
int peo_is_virtual_anchor_slot(uint32_t slot) { return 0; }
int peo_is_gang_member_slot(uint32_t slot) { return slot && slot == (uint32_t)m.crew; }
int mod_gang_hit_is_kidnap_target(PeoEntityRef ref) { return m.kidnapped && ref.lo == SUS; }
int peo_is_suspect_in_arrest_session(uint32_t slot) { return g_peo_shared_arrests[0].suspect_slot == slot; }
int peo_task_can_issue(PeoEntityRef r) { return r.lo != (unsigned)m.task_owner; }
int peo_is_cop_in_arrest_session(uint32_t slot) {
    const PeoSharedArrestSlot *s = g_peo_shared_arrests;
    return slot && s->active && (s->cop_slot == slot || s->transport_driver_slot == slot ||
                               s->transport_partner_slot == slot);
}
int mod_police_ai_busy_elsewhere(PeoEntityRef cop, PeoEntityRef suspect) {
    assert(cop.lo < N && peo_ref_equal(suspect, REF(SUS)));
    PeoEntityRef assigned = m.assigned_to[cop.lo];
    return peo_ref_valid(assigned) && !peo_ref_equal(assigned, suspect);
}
int peo_ent_is_dead(PeoEntityRef r) { return 0; }
int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef r) {
    assert(ctx == &frame && peo_ent_exists(r));
    return r.lo == (unsigned)m.incapacitated;
}
int peo_law_case_owned(PeoEntityRef r, uint32_t id) {
    return peo_ref_equal(r, REF(SUS)) && id == 123 && m.owned;
}
int peo_law_case_closed(PeoEntityRef r, uint32_t id) {
    return peo_ref_equal(r, REF(SUS)) && id == 123 && m.closed;
}
int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) { return !m.blocked; }
float peo_ent_speed(PeoEntityRef r) { return m.speed[r.lo]; }
PeoVec3 peo_ent_coords(PeoEntityRef r) { return m.pos[r.lo]; }
int peo_ped_is_cop_fast(void *p, PeoEntityRef r) {
    return r.lo == COP || r.lo == PATROL || r.lo == MATE;
}
int peo_ped_is_human(PeoEntityRef r) { return 1; }
int peo_ped_is_fatally_injured(PeoEntityRef r) { return 0; }
int peo_ped_is_in_combat(PeoEntityRef r) { return m.combat || (r.lo == COP && m.other_fight); }
int peo_ped_in_combat_with(PeoEntityRef r, PeoEntityRef target) {
    if (r.lo == SUS) { assert(target.lo == COP); return m.mutual; }
    assert(r.lo == COP && target.lo == SUS);
    return !m.other_fight && m.combat;
}
PeoEntityRef peo_ped_get_melee_target(PeoEntityRef r) {
    return m.targets[r.lo] ? REF(m.targets[r.lo]) : (PeoEntityRef){0};
}
void peo_ped_set_block_events(PeoEntityRef r, int on) {
    assert((r.lo == COP || r.lo == SUS || r.lo == PATROL || r.lo == MATE) && peo_ent_exists(r) && m.guards[r.lo] != on);
    assert(r.lo != SUS || !m.stale);
    m.guards[r.lo] = on;
}
void peo_ped_set_keep_task(PeoEntityRef r, int on) {
    assert((r.lo == COP || r.lo == SUS || r.lo == PATROL || r.lo == MATE) && m.guards[r.lo] && m.keeps[r.lo] != on);
    m.keeps[r.lo] = on;
}
int peo_ped_is_ragdoll(PeoEntityRef r) { return r.lo == SUS && m.prone; }
int peo_ped_is_stunned(PeoEntityRef r) { return r.lo == SUS && m.stunned; }
int peo_ped_is_getting_up(PeoEntityRef r) { return r.lo == SUS && m.getting_up; }
PeoDownRecovery peo_ped_down_recovery(const PeoFrameCtx *ctx, PeoEntityRef r) {
    assert(ctx == &frame);
    if (peo_ped_is_stunned(r)) return PEO_RECOVERY_STUN;
    if (r.lo == SUS && STARS == 1) {
        if (m.knocked) return PEO_RECOVERY_KO;
        if (m.prone) return PEO_RECOVERY_FALL;
    }
    return PEO_RECOVERY_NONE;
}
void peo_task_knocked_out_duration(PeoEntityRef r, int ms) {
    assert(r.lo == SUS && ms == 250 && m.knocked && m.ko_requests < 2);
    assert(!m.cuffed && !m.blocked && !m.getting_up && !m.arresting);
    ++m.ko_requests;
}
int peo_task_request_getup(PeoEntityRef r) {
    assert(r.lo == SUS && (m.stunned || m.prone || m.knocked) && m.wakes < 3);
    assert(!m.cuffed && !m.blocked && !m.getting_up && !m.arresting && !m.grappler);
    assert(!m.guards[SUS] && m.incapacitated != SUS && peo_task_can_issue(r));
    ++m.wakes;
    return !m.getup_refused;
}
int peo_ped_was_knocked_out(PeoEntityRef r) { return r.lo == SUS && m.knocked; }
int peo_ped_is_in_melee(PeoEntityRef r) { return m.melee || (r.lo == COP && m.cop_melee); }
int peo_ped_is_fleeing(PeoEntityRef r) { assert(r.lo == SUS); return m.fleeing; }
int peo_ped_is_armed(PeoEntityRef r, int mask) {
    if (r.lo == COP) { assert(mask == 7); return m.drawn; }
    assert(r.lo == SUS && mask == 5); return m.armed || m.melee_weapon;
}
int peo_ped_is_shooting(PeoEntityRef r) { return m.shooting || (r.lo == COP && m.cop_firing); }
int peo_ped_is_being_arrested(PeoEntityRef r) { return m.arresting; }
int peo_ped_is_arresting_any(PeoEntityRef r) { return m.arresting; }
int peo_ped_is_cuffed(PeoEntityRef r) { return r.lo == SUS && m.cuffed; }
int peo_ped_set_handcuffs(PeoEntityRef r, int on) {
    if (m.missing_cuffs) return 0;
    assert(r.lo == SUS);
    if (on) ++m.cuffs_on; else ++m.cuffs_off;
    if (!m.ignore_cuffs && (on || !m.ignored_release)) m.cuffed = on;
    return 1;
}
void peo_ped_set_combat_style(PeoEntityRef r, uint32_t h, int p, float d) { assert(r.lo == COP); ++m.style; }
void peo_ped_set_combat_style_mod(PeoEntityRef r, uint32_t h, float d) {}
void peo_ped_clear_combat_style(PeoEntityRef r, int p) { assert(r.lo == COP); --m.style; }
void peo_ped_clear_combat_style_mod(PeoEntityRef r, uint32_t h) {}
int peo_patches_arrest_active(void) { return m.native; }
void peo_task_stand_still(PeoEntityRef r, int ms) {
    if (r.lo == SUS && m.cuffed) {
        assert(ms > 0 && ms <= 4000 && !m.grappler && !m.getting_up && !m.vehicles[SUS].lo);
        assert(m.guards[SUS] && !m.cuffs_off);
        ++m.custody_holds;
        return;
    }
    if (r.lo == COP && ms == 450) {
        assert(!m.brakes && !m.grappler && !m.arresting && !m.other_fight && !m.cop_firing);
        ++m.brakes;
        return;
    }
    if (m.mutual || m.targets[COP] == SUS) {
        assert((r.lo == COP || r.lo == SUS) && m.guards[r.lo] && !m.blocked && !m.arresting);
        assert(!m.armed && !m.cop_firing && !m.grappler && !m.other_fight);
        assert(!m.stop_fights[r.lo]);
        ++m.stop_fights[r.lo];
        return;
    }
    assert(r.lo == SUS && ms > 0 && ms <= 1500 && !m.blocked && !m.arresting && !m.combat);
    assert(!m.stops && !m.fleeing && !m.melee && !m.armed && !m.melee_weapon && !m.hands_up);
    ++m.stops;
}
void peo_task_hands_up(PeoEntityRef r, int ms, PeoEntityRef face) {
    assert(r.lo == SUS && face.lo == COP && ms > 0 && ms <= 1500 && m.speed[SUS] <= .25f);
    assert(!m.blocked && !m.stunned && !m.prone && !m.getting_up && !m.combat && !m.melee);
    assert(!m.armed && !m.melee_weapon && !m.cuffed && !m.arresting && !m.grappler);
    assert(!m.hands_up && !m.grapple_requests);
    ++m.hands_up;
}
void peo_task_arrest_ped(PeoEntityRef r, PeoEntityRef s) { assert(0 && "native arrest mode can fire taser"); }
void peo_ped_holster(PeoEntityRef r) {
    assert(r.lo == COP && !m.other_fight && !m.cop_firing && !m.armed && !m.arresting);
    ++m.holsters;
    m.drawn = 0;
}
int peo_task_standing_arrest(PeoEntityRef r, PeoEntityRef s) {
    assert(r.lo == COP && s.lo == SUS && !m.prone && !m.stunned && !m.getting_up && !m.blocked);
    assert(!m.armed && !m.cop_firing && !m.arresting && !m.other_fight && !m.grappler);
    assert(!m.melee && !m.melee_weapon && !m.combat && m.speed[SUS] <= .25f);
    assert(!m.cuffed && !m.style && m.holsters && !m.drawn && m.speed[COP] <= .5f);
    if (!m.guards[SUS]) ++m.unblocked;
    ++m.grapple_requests;
    return !m.grapple_rejected;
}
PeoEntityRef peo_ped_grappler(PeoEntityRef r) {
    if (r.lo == COP && m.reverse) return REF(m.reverse);
    return r.lo == SUS && m.grappler ? REF(m.grappler) : (PeoEntityRef){0};
}
uint32_t peo_ped_grapple_action(PeoEntityRef r) {
    assert((r.lo == COP || r.lo == SUS) && m.grappler == COP);
    ++m.action_reads;
    return r.lo == COP ? m.officer_action : m.suspect_action;
}
void peo_task_clear(PeoEntityRef r) {
    assert(r.lo == COP && m.arresting && m.incapacitated == SUS && m.arrests == 1 && !m.combat);
    ++m.stopped_arrests;
}
float peo_ent_heading(PeoEntityRef r) { assert(r.lo == SUS); return m.yaw; }
void peo_task_gang_face(PeoEntityRef r, PeoEntityRef to) {
    assert((r.lo == COP && to.lo == SUS) || (r.lo == SUS && to.lo == COP));
    ++m.face_calls;
}
void peo_task_gang_run_to(PeoEntityRef r, PeoVec3 to) {
    assert(r.lo == COP && !m.grappler && !m.grapple_requests);
    ++m.step_calls;
    m.step_goal = to;
}
void peo_task_go_to_entity(PeoEntityRef r, PeoEntityRef s, int ms, float d, float v) { ++m.approaches; }
int peo_ped_is_in_any_vehicle(PeoEntityRef r) { return peo_ref_valid(m.vehicles[r.lo]); }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef r) { return m.vehicles[r.lo]; }
int peo_veh_seat_count(PeoEntityRef v) { return m.seat_count; }
int peo_veh_is_police_ptr(void *p, PeoEntityRef v) {
    return v.lo == CAR || (m.replacement && v.lo == OTHER);
}
int peo_find_police_vehicles(PeoVec3 pos, float radius, PeoEntityRef *out, int capacity) {
    assert(radius == 55.f && capacity >= 2);
    if (m.no_car) return 0;
    if (m.replacement) { out[0] = REF(OTHER); return 1; }
    if (m.other_first) out[0] = REF(OTHER);
    out[m.other_first] = REF(CAR);
    return 1 + m.other_first;
}
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef v, int seat) {
    assert((v.lo == CAR || (m.replacement && v.lo == OTHER)) && seat >= -1 && seat < 3);
    return m.seats[seat + 1];
}
int peo_veh_seat_free(PeoEntityRef v, int seat) { return !peo_ref_valid(peo_veh_ped_in_seat(v, seat)); }
void peo_veh_set_doors_locked(PeoEntityRef v, int state) {
    assert(peo_ref_equal(v, REF(CAR)) && peo_ent_exists(v));
    if (state == 4) {
        uint32_t driver = g_peo_shared_arrests[0].transport_driver_slot ? PATROL : COP;
        assert(!m.door_held && m.cuffed && m.seats[0].lo == driver && m.seats[2].lo == SUS);
        assert(m.seats[1].lo == g_peo_shared_arrests[0].transport_partner_slot);
        if (m.seats[1].lo) assert(m.seats[1].lo == MATE && m.vehicles[MATE].lo == CAR);
        assert(!m.seats[3].lo && m.vehicles[SUS].lo == CAR && m.vehicles[driver].lo == CAR);
        assert(m.vehicles[PLAYER].lo != CAR && m.vehicles[PARTNER].lo != CAR);
        m.door_held = 1;
        ++m.locked;
    } else {
        assert(state == 1 && m.door_held);
        m.door_held = 0;
        ++m.unlocked;
    }
}
void peo_veh_halt(PeoEntityRef v, float distance, int seconds) {
    assert(v.lo == CAR && peo_ent_exists(v) && distance > 0.f && seconds == 3 && !m.door_held);
    assert(!m.seats[2].lo || !m.seats[0].lo || m.seats[0].lo == PATROL);
    ++m.halts;
    m.braking = 1;
}
void peo_veh_stop_halt(PeoEntityRef v) {
    assert(v.lo == CAR && peo_ent_exists(v) && m.braking);
    m.braking = 0;
    ++m.resumed;
}
void peo_ped_set_into_vehicle(PeoEntityRef r, PeoEntityRef v, int seat) {
    assert(peo_ref_equal(r, REF(SUS)) && peo_ref_equal(v, REF(CAR)) && seat == 1);
    assert(m.braking && !m.door_held && m.cuffed && !m.assisted && !m.seats[2].lo);
    assert(!m.vehicles[SUS].lo && m.vehicles[COP].lo == CAR && m.seats[0].lo == COP);
    assert(m.speed[CAR] <= .4f && !m.blocked && !m.combat && !m.melee);
    ++m.assisted; /* Deliberately do not publish a seat receipt here. */
}
void peo_task_enter_vehicle(PeoEntityRef r, PeoEntityRef v, int ms, int seat, float speed, int opts) {
    assert(v.lo == (m.replacement ? OTHER : CAR) && (r.lo == SUS ? seat >= 1 : r.lo == COP && seat == -1));
    assert(m.guards[r.lo] && m.keeps[r.lo] && m.cuffed && !m.door_held);
    if (r.lo == COP) ++m.driver_orders;
    else m.walk_ms = ms;
    ++m.enters;
}
void peo_task_veh_drive_wander(PeoEntityRef r, PeoEntityRef v, float speed, int style) {
    assert((r.lo == COP || r.lo == PATROL) && v.lo == CAR && m.seats[0].lo == r.lo && m.door_held && !m.braking);
    assert(m.guards[r.lo] && m.guards[SUS] && m.keeps[r.lo] && m.keeps[SUS]);
    assert(m.cuffed && (m.seats[2].lo == SUS || m.seats[3].lo == SUS));
    m.depart_speed = speed;
    ++m.drives;
}
int peo_path_closest_veh_node(PeoVec3 probe, PeoVec3 *out, float *heading) {
    *out = probe;
    *heading = 0.f;
    return !m.bad_road;
}
void peo_task_veh_drive_to_dest(PeoEntityRef r, PeoEntityRef v, PeoVec3 dest, float speed, uint32_t style) {
    assert(r.lo == PATROL && v.lo == CAR && m.vehicles[PATROL].lo == CAR && m.seats[0].lo == PATROL);
    assert(m.guards[PATROL] && m.keeps[PATROL] && peo_is_cop_in_arrest_session(PATROL));
    assert(!m.door_held && !m.braking && !m.clears && m.cuffed && !m.seats[2].lo && !m.seats[3].lo);
    assert(dest.x > 7.f && dest.x < 9.f);
    m.approach_speed = speed;
    ++m.routes;
}
int peo_law_request_transport(const PeoFrameCtx *ctx, PeoEntityRef r, PeoVec3 pos, uint32_t id) {
    assert(ctx == &frame && id == CASE_ID && peo_ref_equal(r, REF(SUS)));
    assert(m.cuffed && !peo_ref_valid(m.vehicles[SUS]) && g_peo_shared_arrests[0].cuffed);
    ++m.backup;
    return !m.backup_denied;
}
void peo_law_clear(const PeoFrameCtx *ctx, PeoEntityRef r) {
    assert(peo_ref_equal(r, REF(SUS)) && !m.closed && CASE_ID == 123);
    ++m.clears;
    m.closed = 1;
    if (!m.slow_clear) STARS = 0;
}
#include "arrest_scene.h"
static struct {
    int allow, active, applied, starts, cancels, consumes, last_player, last_prone;
    ArrestSceneState state;
} mock_scene;

int arrest_scene_start(PeoEntityRef officer, PeoEntityRef suspect,
                       int is_player, int prone, uint32_t now_ms) {
    (void)officer; (void)suspect; (void)now_ms;
    if (!mock_scene.allow) return 0;
    ++mock_scene.starts;
    mock_scene.active = 1;
    mock_scene.applied = 0;
    mock_scene.last_player = is_player;
    mock_scene.last_prone = prone;
    mock_scene.state = ARREST_SCENE_ACTIVE;
    return 1;
}
ArrestSceneState arrest_scene_state(PeoEntityRef suspect) {
    (void)suspect;
    return mock_scene.active ? mock_scene.state : ARREST_SCENE_NONE;
}
int arrest_scene_cuffs_applied(PeoEntityRef suspect) {
    (void)suspect;
    return mock_scene.applied;
}
int arrest_scene_busy(PeoEntityRef ped) {
    (void)ped;
    return mock_scene.active && mock_scene.state == ARREST_SCENE_ACTIVE;
}
void arrest_scene_cancel(PeoEntityRef ped) {
    (void)ped;
    if (mock_scene.active) {
        ++mock_scene.cancels;
        mock_scene.active = 0;
        mock_scene.state = ARREST_SCENE_NONE;
    }
}
void arrest_scene_consume(PeoEntityRef suspect) {
    (void)suspect;
    if (mock_scene.active) {
        ++mock_scene.consumes;
        mock_scene.active = 0;
        mock_scene.state = ARREST_SCENE_NONE;
    }
}
#include "mod_arrest.c"

static void reset(void) {
    memset(&mock_scene, 0, sizeof(mock_scene));
    memset(&m, 0, sizeof(m));
    memset(&ctrl, 0, sizeof(ctrl));
    memset(&frame, 0, sizeof(frame));
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    ctrl.magic = PEO_CTRL_MAGIC;
    peo_config_set_defaults(&ctrl.cfg);
    mission = 0;
    clock_ms = frame.now_ms = 10000;
    mock_player = (uintptr_t)actors[PLAYER];
    frame.player_ptr = actors[PLAYER];
    frame.player_ref = REF(PLAYER);
    frame.partner_ref = REF(PARTNER);
    frame.player_valid = 1;
    frame.ped_count = 2;
    frame.peds[0] = (PeoPedSnap){.ptr = actors[SUS], .ref = REF(SUS), .slot = SUS,
                                 .wanted_level = 1, .incident_id = 123};
    frame.peds[1] = (PeoPedSnap){.ptr = actors[COP], .ref = REF(COP), .slot = COP, .is_cop = 1};
    m.pos[COP].x = 1.0f;
    m.officer_action = PEO_ARREST_STANDING_ACTION;
    m.seat_count = 4;
    STARS = 1;
    FLAGS = 0;
    ARREST_COP = NO_ARREST_OFFICER;
    CASE_ID = 123;
    OWNER = (uintptr_t)actors[SUS] | 3;
    TARGET = (1U << 22) | (3U << 17);
    inc[OFF_INCIDENT_FLAGS] = 0;
    pools[3] = pool;
    FIELD(void *, pool, OFF_POOL_DATA) = actors[SUS];
    FIELD(uint32_t, pool, OFF_POOL_STRIDE) = sizeof(actors[SUS]);
    FIELD(uint32_t, pool, OFF_POOL_COUNT) = 2;
    FIELD(void *, pool, OFF_POOL_FLAGS_ARR) = flags;
    FIELD(uint32_t, pool, OFF_POOL_ACTIVE_MASK) = 1;
    flags[0] = flags[1] = (1U << 17) | 1U;
    mod_arrest_init();
}

static void tick(uint32_t dt) {
    clock_ms = frame.now_ms += dt;
    mod_arrest_tick(&frame);
}

#define expect_threat(expected) do { \
    assert(peo_on_raise_threat_state(inc, 3) == (expected)); \
    assert(peo_on_c4a_raise_threat(law, 3) == (expected)); \
} while (0)

static void test_snapshots(void) {
    reset();
    expect_threat(3);
    tick(0);
    expect_threat(2);
    assert(peo_on_c4a_raise_threat(law, 1) == 1 && peo_on_raise_threat_state(NULL, 4) == 4);
    assert(peo_on_c4a_raise_threat(actors[OTHER], 3) == 3);
    SNAP_STORE(g_seq, SNAP_LOAD(g_seq) + 1);
    expect_threat(3);
    SNAP_STORE(g_seq, SNAP_LOAD(g_seq) + 1);
    mission = 1; expect_threat(3);
    mission = 0; mock_player = 0; expect_threat(3);
    mock_player = (uintptr_t)frame.player_ptr;
    ctrl.shutdown_req = 1; expect_threat(3);
    ctrl.shutdown_req = 0; expect_threat(2);
    ++TARGET; assert(peo_on_raise_threat_state(inc, 3) == 3);
    --TARGET; ++CASE_ID; assert(peo_on_c4a_raise_threat(law, 3) == 3);
    --CASE_ID; STARS = 2; assert(peo_on_c4a_raise_threat(law, 3) == 3);
    STARS = 1; FLAGS = 0x20; assert(peo_on_c4a_raise_threat(law, 3) == 3);
    FLAGS = 0; clock_ms += THREAT_TTL_MS + 1; expect_threat(3);
    frame.now_ms = UINT32_MAX - 30; tick(0); clock_ms = 10; expect_threat(2);
    mod_arrest_invalidate_snapshot(); expect_threat(3);

#define REJECT(setup) do { reset(); setup; tick(0); expect_threat(3); \
                           assert(!m.clamps && !mod_arrest_active_count()); } while (0)
    REJECT(m.armed = 1);
    REJECT(m.shooting = 1);
    REJECT(m.stale = 1);
    REJECT(STARS = 2);
    REJECT(STARS = 0);
    REJECT(FLAGS = 0x20); assert(FLAGS == 0x20);
    REJECT(frame.peds[0].is_player = 1);
    REJECT(frame.partner_ref = REF(SUS));
    REJECT(frame.ped_count = 0);
    REJECT(frame.ped_count = PEO_MAX_SCANNED_PEDS + 1);
    REJECT(ctrl.cfg.arrest_enabled = 0);
    REJECT(frame.player_wanted_level = 1);
    REJECT(OWNER = (uintptr_t)actors[COP]);
    REJECT(++TARGET);
    REJECT(++CASE_ID);
    REJECT(flags[0] = 1);
    REJECT(inc[OFF_INCIDENT_FLAGS] = 2);
#undef REJECT
    reset(); tick(0); ctrl.cfg.arrest_nonlethal_force = 0; tick(20); expect_threat(3);
    reset(); tick(0); frame.player_valid = 0; tick(20); expect_threat(3);
}

static void cuff(void) {
    tick(0);
    assert(g_sessions[0].stage == ARR_APPROACH);
    tick(50);
    assert(g_sessions[0].stage == ARR_CUFFING && !m.style && m.holsters == 1 && m.grapple_requests == 1);
    for (int i = 0; i < 25; ++i) tick(100);
    assert(m.cuffs_on == 1 && g_sessions[0].stage == ARR_CUFFING && !m.enters);
    tick(50);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && !m.style);
}

static void test_contact(void) {
    reset(); m.pos[COP].x = 12; tick(0); tick(2500); m.pos[COP].x = 50; tick(14000);
    assert(!m.cuffs_on && !mod_arrest_active_count());
    reset(); m.pos[COP].x = 3; tick(0); tick(100); assert(m.approaches == 1);
    tick(14000); assert(!m.cuffs_on && !m.style && !mod_arrest_active_count());
    reset(); tick(0); tick(50); m.speed[SUS] = 3; tick(50); assert(g_sessions[0].stage == ARR_APPROACH && !m.cuffs_on);
    reset(); tick(0); tick(50); m.blocked = 1; tick(50); assert(g_sessions[0].stage == ARR_APPROACH && !m.cuffs_on);
    reset(); tick(0); tick(50); tick(2600); assert(g_sessions[0].active && !m.cuffs_on);
    reset(); m.ignore_cuffs = 1; tick(0); tick(50);
    for (int i = 0; i < 141; ++i) tick(100);
    assert(!m.enters && m.cuffs_on == 2 && !m.clears && !mod_arrest_active_count());
    assert(!m.cuffs_off);
    reset(); m.ignore_cuffs = 1; tick(0); tick(50);
    for (int i = 0; i < 36; ++i) tick(100);
    assert(!m.enters && m.cuffs_on == 1 && !g_peo_shared_arrests[0].cuffed);
    m.ignore_cuffs = 0; tick(100);
    assert(!m.enters && m.cuffs_on == 2 && !g_peo_shared_arrests[0].cuffed);
    tick(100); assert(!m.enters && g_peo_shared_arrests[0].cuffed);
    reset(); m.ignore_cuffs = 1; tick(0); tick(50);
    for (int i = 0; i < 25; ++i) tick(100);
    m.blocked = 1; tick(100); m.blocked = 0;
    for (int i = 0; i < 14; ++i) tick(100);
    assert(!m.enters && m.cuffs_on == 1 && !g_peo_shared_arrests[0].cuffed);
    reset(); m.missing_cuffs = 1; tick(0); tick(50);
    for (int i = 0; i < 25; ++i) tick(100);
    assert(!mod_arrest_active_count() && !m.cuffs_on && !m.cuffs_off && !m.enters);
    reset(); m.native = 1; tick(0); tick(50); assert(!m.arrests && m.grapple_requests == 1);
    m.cuffed = 1; tick(100); mod_arrest_shutdown(&frame);
    assert(!m.cuffs_on && !m.cuffs_off && !m.style);
    reset(); cuff(); m.armed = 1; tick(50); expect_threat(3);
    assert(m.cuffs_off == 1 && !m.clears && !mod_arrest_active_count());
    reset(); cuff(); STARS = 0; tick(50); assert(m.cuffs_off && !m.clears);
    reset(); cuff(); ++CASE_ID; tick(50); assert(m.cuffs_off && !m.clears);
    reset(); cuff(); frame.mission_suspended = 1; tick(50); expect_threat(3);
    assert(m.cuffs_off && !m.clears && !mod_arrest_active_count());
}

static void test_transport_wait(void) {
    /* Legacy mode and unaccepted requests retain the original search deadline. */
    for (int denied = 0; denied <= 1; ++denied) {
        reset();
        ctrl.cfg.law_dynamic_backup = denied;
        m.no_car = 1;
        m.backup_denied = denied;
        cuff(); tick(50); tick(1000); tick(23949);
        assert(g_sessions[0].stage == ARR_FIND_CRUISER && m.cuffed && !m.enters);
        tick(1);
        assert(m.backup == (denied ? 3 : 1) && m.cuffs_off == 1 && !m.clears);
        assert(!mod_arrest_active_count() && !m.success);
    }

    /* Late acceptance buys exactly one wait window, even across clock wrap. */
    reset();
    assert(ctrl.cfg.law_dynamic_backup);
    frame.now_ms = UINT32_MAX - 30000U;
    m.no_car = m.owned = m.backup_denied = 1;
    cuff(); tick(50);
    m.backup_denied = 0;
    tick(23950);
    assert(m.backup == 2 && g_sessions[0].backup_called);
    for (int i = 0; i < 44; ++i) tick(1000);
    tick(999);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && m.backup == 2 && m.cuffed);
    assert(!m.enters && !m.approaches && !m.drives && !m.clears && !m.success);
    tick(1);
    assert(!mod_arrest_active_count() && m.cuffs_off == 1 && !m.clears && !m.closed);
    assert(!m.enters && !m.success && m.backup == 2);

    /* The transport must be exclusive before asking for a door lock. */
    reset(); m.no_car = 1; cuff(); tick(50); tick(26000);
    m.no_car = 0; m.seats[0] = REF(OTHER); tick(1000);
    m.seats[0] = (PeoEntityRef){0}; m.seats[2] = m.seats[3] = REF(OTHER); tick(1000);
    assert(m.backup == 1 && m.cuffed && !m.enters && !m.drives && !m.clears);
    m.seats[2] = (PeoEntityRef){0}; tick(1000);
    assert(!m.enters && !m.locked && g_sessions[0].stage == ARR_FIND_CRUISER);
    m.seats[3] = (PeoEntityRef){0}; tick(1000);
    assert(g_sessions[0].stage == ARR_ESCORT_IN_VEH && m.enters == 1 && m.backup == 1);
    assert(!m.driver_orders && !m.drives && !m.success && !m.clears);

    /* Arrival must not override a mission, case change, or custody handoff. */
    for (int reason = 0; reason < 5; ++reason) {
        reset(); m.no_car = m.owned = 1; cuff(); tick(50); tick(26000);
        assert(m.backup == 1 && m.cuffed && mod_arrest_active_count());
        m.no_car = 0;
        if (reason == 0) frame.mission_suspended = 1;
        if (reason == 1) ++CASE_ID;
        if (reason == 2) m.owned = 0;
        if (reason == 3) m.other_fight = 1;
        if (reason == 4) { FLAGS |= 8; ARREST_COP = OTHER; }
        tick(1000);
        assert(!mod_arrest_active_count() && !g_peo_shared_arrests[0].active);
        assert(m.backup == 1 && !m.enters && !m.drives && !m.clears && !m.success);
        assert(m.cuffs_off == (reason != 4) && m.cuffed == (reason == 4));
    }
    puts("PASS bounded transport wait, late cruiser, declined dispatch, timeout and handoff");
}

static void test_approach_and_handoff(void) {
    /* A live one-star foot response has already holstered and approached the same suspect.
     * Stale commands, different cases and location-only responses are not inherited. */
    for (int mode = 0; mode < 5; ++mode) {
        reset();
        m.pos[COP].x = 3.f;
        g_police_roster.responses[0] = (PatrolResponse){
            .cop = REF(COP), .cop_slot = COP, .target = REF(SUS), .target_slot = SUS,
            .incident = mode == 1 ? 124 : 123, .order = mode == 2 ? POLICE_RESPOND : POLICE_APPROACH,
            .sent_ms = frame.now_ms - (mode == 3 ? POLICE_APPROACH_MS : 50U)};
        if (mode == 4) ++g_police_roster.responses[0].cop.hi;
        tick(0);
        assert(mod_arrest_active_count() == 1 && m.approaches == !!mode && m.holsters == !!mode);
        assert(!g_police_roster.responses[0].cop_slot && peo_ref_equal(police_assignment_target(REF(COP)), REF(SUS)));
        if (!mode) {
            tick(100);
            assert(!m.holsters && !m.approaches && g_sessions[0].last_cmd_ms == frame.now_ms - 150U);
        }
    }
    puts("PASS handoff inherits only a live same-officer, same-case approach without reissuing commands");
    /* Keep the arrest pairing stable through a brief sprint or wide turn.
     * A short speed change must not restart the chase. */
    reset();
    m.speed[SUS] = .8f;
    m.pos[COP].x = 3.f;
    tick(0); m.speed[SUS] = 3.f; tick(50);
    assert(g_sessions[0].active && m.approaches == 1 && m.stops == 1 && !m.cuffs_on);
    m.pos[COP].x = 4.2f;
    tick(100); tick(100);
    assert(g_sessions[0].active && m.stops == 1 && !m.cuffs_on);
    m.pos[COP].x = 1.1f;
    m.speed[SUS] = 0;
    tick(50);
    assert(g_sessions[0].stage == ARR_CUFFING);
    for (int i = 0; i < 24; ++i) tick(100);
    m.speed[COP] = 2.f;
    tick(100);
    assert(g_sessions[0].stage == ARR_APPROACH && !m.cuffs_on);
    m.speed[COP] = 0;
    tick(100);
    for (int i = 0; i < 24; ++i) tick(100);
    assert(!m.cuffs_on);
    tick(100); tick(50);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && m.cuffs_on == 1);
    mod_arrest_shutdown(&frame);

    /* A native officer starts arresting the same suspect between snapshots. */
    reset(); m.native = 1;
    tick(0);
    m.arresting = 1;
    tick(50);
    assert(g_sessions[0].active && !m.arrests && !m.approaches);
    FLAGS |= 8; ARREST_COP = COP;
    tick(100);
    assert(g_sessions[0].native_requested && !m.arrests);
    m.speed[SUS] = 2.5f;
    m.cuffed = 1;
    tick(50);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && !m.cuffs_on);
    mod_arrest_shutdown(&frame);
    assert(!m.cuffs_off);

    reset(); m.native = m.arresting = 1; FLAGS |= 8; ARREST_COP = COP;
    tick(0); tick(50);
    assert(g_sessions[0].active && g_sessions[0].native_requested && !m.arrests);
    ARREST_COP = OTHER;
    tick(50);
    assert(!mod_arrest_active_count() && !m.cuffs_on && !m.cuffs_off);
    reset(); m.native = m.arresting = 1; FLAGS |= 8; ARREST_COP = COP;
    tick(0); tick(50);
    for (int i = 0; i < 59; ++i) tick(100);
    assert(!m.cuffs_on && !m.arrests && !m.approaches);
    tick(100); tick(50);
    assert(m.cuffs_on == 1 && g_sessions[0].stage == ARR_FIND_CRUISER);
    mod_arrest_shutdown(&frame);
    assert(m.cuffs_off == 1);
    reset(); FLAGS |= 8; ARREST_COP = COP | (1U << 17); tick(0);
    assert(!mod_arrest_active_count());
    assert(matches_officer(COP | (1U << 17), COP | (3U << 17) | (1U << 22)));
    reset(); tick(0); m.arresting = 1; tick(50); tick(500);
    assert(!mod_arrest_active_count() && !m.arrests && !m.cuffs_on);
    reset(); m.native = 1; tick(0); tick(50);
    m.arresting = 1; tick(50); tick(500);
    assert(!mod_arrest_active_count() && !m.arrests && !m.cuffs_on);
    reset(); tick(0); m.pos[COP].x = 11; tick(100);
    assert(!mod_arrest_active_count() && !m.cuffs_on && !m.stops);
    reset(); m.combat = 1; m.pos[COP].x = 3; tick(0); tick(100);
    assert(!m.stops && !m.approaches && !mod_arrest_active_count());
    puts("PASS moving one-star suspect, interrupted contact, same-officer handoff and foreign task isolation");
}

static void test_surrender_and_refusal(void) {
    /* One call to stop a walker, one gesture only after stopping, no auto-cuffs. */
    reset(); m.pos[COP].x = 3.f; m.speed[SUS] = .8f;
    tick(0);
    for (int i = 0; i < 42; ++i) tick(100);
    assert(m.stops == 1 && !m.hands_up && !m.grapple_requests && !m.cuffs_on);
    m.speed[SUS] = 0; m.blocked = 1; tick(100); assert(!m.hands_up);
    m.blocked = 0; tick(100); assert(m.hands_up == 1 && m.stops == 1);
    for (int i = 0; i < 20; ++i) tick(100);
    assert(m.hands_up == 1 && !m.grapple_requests && !m.cuffs_on);
    m.pos[COP].x = 1.f; tick(50);
    assert(m.grapple_requests == 1 && !m.cuffs_on && m.stops == 1);
    for (int i = 0; i < 25; ++i) tick(100);
    assert(m.cuffs_on == 1);

    /* A moving suspect never becomes eligible through proximity alone. */
    reset(); m.owned = 1; m.speed[SUS] = .8f;
    tick(0); tick(3500); tick(3500); tick(7000);
    assert(!mod_arrest_active_count() && !m.cuffs_on && !m.grapple_requests);
    assert(m.stops == 1 && !m.hands_up && !m.clears);
    reset(); m.speed[SUS] = 3.f; m.owned = 1; tick(0);
    assert(!mod_arrest_active_count() && !m.holsters && !m.stops && !m.clears);

    /* A flight flag at rest can be stale. Once moving, sustained escape frees
     * the suspect for pursuit and the next arrest scan cannot steal him back. */
    reset(); m.pos[COP].x = 3; m.owned = m.fleeing = 1;
    frame.now_ms = UINT32_MAX - 300U;
    tick(0); assert(m.hands_up == 1);
    m.speed[SUS] = .8f; m.pos[COP].x = 1.f;
    tick(50);
    for (int i = 0; i < 11; ++i) tick(100);
    assert(mod_arrest_active_count() && !m.grapple_requests && !m.cuffs_on);
    tick(100);
    assert(!mod_arrest_active_count() && !g_peo_shared_arrests[0].active);
    tick(4000);
    assert(!mod_arrest_active_count() && !m.clears && !m.cuffs_on && !m.stops);
    assert(STARS == 1 && CASE_ID == 123);
    m.speed[SUS] = 0; tick(100); tick(50);
    assert(m.grapple_requests == 1 && mod_arrest_active_count());

    /* No forced cuffs while resisting, including after an unconfirmed grapple. */
    for (int reason = 0; reason < 4; ++reason) {
        reset(); m.owned = 1; tick(0); tick(50);
        assert(m.grapple_requests == 1);
        if (reason == 0) m.combat = 1;
        if (reason == 1) m.melee = 1;
        if (reason == 2) m.melee_weapon = 1;
        if (reason == 3) { m.speed[SUS] = .8f; m.fleeing = 1; }
        for (int i = 0; i < 70; ++i) tick(100);
        assert(!mod_arrest_active_count() && !m.cuffs_on && !m.clears && !m.enters);
        assert(m.grapple_requests == 1 && !m.stops && !m.hands_up);
    }
    reset(); m.pos[COP].x = 3; m.melee_weapon = 1; tick(0); expect_threat(3);
    assert(!m.clamps && !m.hands_up && !m.stops && !m.holsters && !mod_arrest_active_count());
    reset(); m.pos[COP].x = 3; tick(0); m.melee_weapon = 1; tick(100); expect_threat(3);
    assert(m.hands_up == 1 && !m.cuffs_on && !m.grapple_requests && !mod_arrest_active_count());
    reset(); m.pos[COP].x = 3; tick(0); FLAGS |= 8; ARREST_COP = OTHER; tick(100);
    assert(m.hands_up == 1 && !m.cuffs_on && !m.clears && !mod_arrest_active_count());
    puts("PASS surrender once, refusal, pursuit release, melee weapons and resisting suspects");
}

static void settle_seats(void) {
    int before = m.drives;
    tick(200); tick(199);
    assert(m.drives == before && !m.door_held);
    tick(1);
    assert(m.drives == before + 1 && m.door_held);
}

static void board(void) {
    reset(); cuff(); tick(50);
    assert(m.enters == 1 && !m.driver_orders && !m.clears);
    m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS); tick(50);
    assert(m.driver_orders == 1 && !m.drives && !m.clears);
    m.vehicles[COP] = REF(CAR); m.seats[0] = REF(COP); tick(50);
    assert(!m.drives && !m.door_held && !g_peo_shared_arrests[0].in_cruiser);
    settle_seats();
    assert(m.drives == 1 && g_peo_shared_arrests[0].in_cruiser && !m.clears);
}

static void test_deescalation(void) {
    /* Own unpaired attempt became a melee. Stop the matching participants only.
     * Their combat flag can outlast the animation, all physical checks restart. */
    reset(); tick(0); tick(50);
    m.targets[COP] = SUS; m.combat = m.mutual = m.melee = 1;
    for (int i = 0; i < 5; ++i) tick(100);
    assert(m.stop_fights[COP] == 1 && m.stop_fights[SUS] == 1 && !m.cuffs_on);
    m.targets[COP] = m.melee = 0;
    for (int i = 0; i < 39; ++i) tick(100);
    assert(!m.cuffs_on && m.grapple_requests == 1 && m.guards[SUS]);
    tick(100); tick(50);
    assert(m.cuffs_on == 1 && g_peo_shared_arrests[0].cuffed && m.grapple_requests == 1);
    mod_arrest_shutdown(&frame);
    assert(!m.guards[SUS] && !m.guards[COP] && m.cuffs_off == 1);

    reset(); m.cop_melee = 1; m.targets[COP] = SUS; tick(0);
    assert(m.stop_fights[COP] && m.stop_fights[SUS] && !m.grapple_requests);
    m.cop_melee = m.targets[COP] = 0;
    for (int i = 0; i < 45; ++i) tick(100);
    assert(m.cuffs_on == 1 && m.grapple_requests == 1 && m.enters);

    reset(); m.cop_melee = 1; m.targets[COP] = OTHER; tick(0);
    assert(!m.guards[COP] && !m.stop_fights[COP] && !mod_arrest_active_count());
    reset(); m.melee = 1; m.targets[COP] = SUS; m.targets[SUS] = OTHER; tick(0);
    assert(!m.guards[COP] && !m.stop_fights[COP] && !mod_arrest_active_count());
    reset(); m.cop_melee = 1; m.targets[COP] = SUS; tick(0); tick(1600);
    assert(!mod_arrest_active_count() && !m.cuffs_on && !m.guards[COP] && !m.guards[SUS]);
    puts("PASS one-star paired de-escalation, passive combat flags and unrelated fights");
}

static void test_unarmed_interception(void) {
    /* Outside stop range only the matched officer is directed to approach. */
    reset(); m.pos[COP].x = frame.peds[1].pos.x = 13.f;
    m.combat = m.mutual = m.drawn = 1;
    tick(0);
    assert(m.guards[COP] && !m.guards[SUS] && !m.drawn && !m.style && m.holsters == 1);
    for (unsigned i = 0; i < 14; ++i) tick(100);
    assert(m.approaches == 1 && !m.stops && !m.hands_up && !m.stop_fights[SUS]);
    tick(100); assert(m.approaches == 2 && !m.stop_fights[COP]);
    m.pos[COP].x = 3.f;
    tick(100); assert(m.stop_fights[COP] == 1 && m.stop_fights[SUS] == 1);
    m.combat = m.mutual = 0; m.pos[COP].x = 1.f;
    for (unsigned i = 0; i < 15; ++i) tick(100);
    assert(!m.grapple_requests && !m.cuffs_on);
    tick(100); assert(m.grapple_requests == 1 && !m.standing_events);
    m.grappler = COP; tick(100);
    assert(m.standing_events == 1 && !m.cuffs_on);
    m.grappler = 0;
    for (unsigned i = 0; i < 6; ++i) tick(100);
    assert(m.cuffs_on == 1 && g_peo_shared_arrests[0].cuffed && !m.style);

    reset(); m.combat = m.mutual = 1; m.pos[COP].x = 9.f; m.targets[SUS] = OTHER;
    tick(0); assert(!mod_arrest_active_count() && !m.holsters && !m.style);
    m.targets[SUS] = COP; m.cop_firing = 1;
    tick(100); assert(!mod_arrest_active_count() && !m.holsters);
    m.cop_firing = 0; m.task_owner = COP;
    tick(100); assert(!mod_arrest_active_count() && !m.holsters);
    m.task_owner = SUS;
    tick(100); assert(!mod_arrest_active_count() && !m.holsters);
    m.task_owner = 0;
    tick(100); assert(mod_arrest_active_count() && m.approaches == 1);
    m.targets[SUS] = OTHER;
    tick(100); assert(!mod_arrest_active_count() && !m.stop_fights[SUS] && !m.cuffs_on);

    reset(); m.pos[COP].x = 9.f; tick(0); m.assigned_to[COP] = REF(OTHER); m.drawn = 1;
    tick(500); assert(!mod_arrest_active_count() && m.drawn && m.holsters == 1 && !m.guards[COP]);
    reset(); m.pos[COP].x = 9.f; tick(0); m.grappler = OTHER;
    tick(500); assert(!mod_arrest_active_count() && !m.guards[COP] && !m.grapple_requests);

    reset(); m.blocked = 1; ctrl.cfg.debug_log = 1;
    for (unsigned i = 0; i < 100; ++i) tick(100);
    assert(m.no_los_logs == 1 && m.wait_logs == 1);
    inc[OFF_INCIDENT_FLAGS] = 1;
    for (unsigned i = 0; i < 100; ++i) tick(100);
    assert(m.case_logs == 1 && m.wait_logs == 2 && !m.holsters);
    inc[OFF_INCIDENT_FLAGS] = 0; m.blocked = 0;
    tick(100); assert(mod_arrest_active_count() && m.holsters == 1);
    puts("PASS unarmed officer approach, stop and verified grab/cuffs, task guards and wait diagnostics");
}

static void test_crew_handoff(void) {
    reset(); m.crew = SUS; ctrl.cfg.crime_report_gang_members = 0;
    tick(0); expect_threat(3);
    assert(!mod_arrest_active_count() && !m.guards[COP] && !m.clamps);
    reset(); m.crew = COP; tick(0);
    assert(!mod_arrest_active_count() && !m.guards[COP]);
    reset(); m.crew = SUS; m.armed = 1; tick(0); expect_threat(3);
    assert(!mod_arrest_active_count() && !m.guards[COP] && !m.clamps);
    reset(); m.crew = SUS; STARS = 2; tick(0); expect_threat(3);
    assert(!mod_arrest_active_count() && !m.guards[COP] && !m.clamps);
    reset(); m.crew = SUS; m.guards[SUS] = m.keeps[SUS] = 1;
    m.pos[COP].x = 15.f; tick(0); expect_threat(2);
    assert(g_sessions[0].inherited_crew && g_peo_shared_arrests[0].active && m.guards[COP]);
    m.crew = 0; ++CASE_ID; tick(50);
    assert(!m.guards[SUS] && !m.keeps[SUS] && !m.guards[COP] && !m.clears);
    reset(); m.crew = SUS; m.guards[SUS] = m.keeps[SUS] = 1;
    tick(0); assert(g_sessions[0].inherited_crew); m.crew = 0;
    for (int i = 0; i < 30; ++i) tick(100);
    assert(m.cuffed && m.enters == 1 && m.guards[SUS] && m.keeps[SUS]);
    mod_arrest_shutdown(&frame);
    assert(!m.guards[SUS] && !m.keeps[SUS] && !m.guards[COP] && !m.keeps[COP]);
    puts("PASS unarmed one-star crew custody, inherited task flags, disabled and armed crew exclusion");
}

static void test_custody_handoff(void) {
    for (int phase = 0; phase < 6; ++phase) {
        if (phase == 2 || phase == 3) {
            board();
            m.pos[CAR].x = 40;
            if (phase == 3) {
                m.slow_clear = 1;
                tick(6000);
                assert(g_sessions[0].stage == ARR_CONFIRM_CLEAR && m.clears == 1);
                STARS = 0;
            }
        } else {
            reset();
            cuff();
            if (phase == 1) {
                tick(50);
                m.vehicles[SUS] = REF(CAR);
                m.seats[2] = REF(SUS);
            }
        }
        FLAGS |= 8;
        ARREST_COP = OTHER;
        m.owned = 1;
        if (phase == 4) frame.mission_suspended = 1;
        if (phase == 5) m.incapacitated = SUS;
        int enters = m.enters, orders = m.driver_orders, drives = m.drives, clears = m.clears;
        tick(phase == 2 ? 6000 : 50);
        assert(!mod_arrest_active_count() && !g_peo_shared_arrests[0].active);
        assert(!m.cuffs_off && m.cuffed && !m.success && m.clears == clears);
        assert(m.enters == enters && m.driver_orders == orders && m.drives == drives);
    }
    reset(); cuff();
    FLAGS |= 8; ARREST_COP = COP;
    tick(50);
    assert(m.enters == 1 && g_sessions[0].active && !m.cuffs_off);
    puts("PASS officer handoff during transport, delayed clearance, suspension and abandonment");
}

static void test_vehicle(void) {
    reset(); cuff(); m.seats[0] = REF(OTHER); tick(50); assert(!m.enters);
    reset(); cuff(); m.seat_count = 2; tick(50); assert(!m.enters);
    reset(); cuff(); m.seats[2] = m.seats[3] = REF(OTHER); tick(50); assert(!m.enters);
    reset(); cuff(); m.vehicles[PLAYER] = REF(CAR); tick(50); assert(!m.enters);
    reset(); cuff(); m.vehicles[PARTNER] = REF(CAR); tick(50); assert(!m.enters);
    reset(); cuff(); tick(50); m.lost = CAR; tick(50); assert(!m.clears && m.cuffs_off);
    reset(); cuff(); tick(50); tick(22000); assert(!m.clears && m.cuffs_off && !m.driver_orders);
    reset(); cuff(); tick(50); m.vehicles[SUS] = REF(OTHER); tick(50);
    assert(!m.driver_orders && !m.drives && m.cuffs_off && !m.clears);
    reset(); cuff(); tick(50); m.vehicles[SUS] = REF(CAR); m.seats[3] = REF(SUS); tick(50);
    assert(!m.driver_orders && !m.drives && m.cuffs_off && !m.clears);
    board(); m.seats[0] = REF(OTHER); tick(50); assert(!m.clears && m.cuffs_off);
    board(); tick(6000); assert(!m.clears); tick(9000); assert(!m.clears && !m.cuffs_off && m.drives >= 2);
    tick(75000); assert(!m.clears && m.cuffs_off && !m.success);
    board(); m.pos[CAR].x = 12; tick(6000); tick(50);
    assert(!m.clears && !m.cuffs_off && m.cuffed && m.guards[COP]);
    m.pos[CAR].x = 40; tick(100); tick(50);
    assert(m.clears == 1 && !m.cuffs_off && m.cuffed && g_peo_shared_arrests[0].in_cruiser);
    m.pos[CAR].x = 90; tick(5999);
    assert(!m.cuffs_off && m.cuffed && !m.success);
    tick(1);
    assert(m.clears == 1 && m.cuffs_off == 1 && !mod_arrest_active_count());
    assert(!m.guards[COP] && !m.guards[SUS] && !m.keeps[COP] && !m.keeps[SUS]);
}

static void test_secure_departure(void) {
    /* The base game may drop the wanted level or the cuff flag on its own. */
    board(); STARS = 0; CASE_ID = 0; m.cuffed = 0; tick(50); tick(50);
    assert(m.cuffs_on == 2 && m.cuffed && !m.cuffs_off && !m.clears && g_sessions[0].cleared);
    m.pos[CAR].x = frame.player_pos.x = 85; tick(6100);
    assert(g_sessions[0].active && !m.cuffs_off && !m.success && !m.clears);
    frame.player_pos.x = 0; tick(50);
    assert(!g_sessions[0].active && m.cuffs_off && m.success && !m.clears);

    board(); m.pos[CAR].x = 38; tick(6000);
    assert(m.clears && !m.cuffs_off && STARS == 0);
    m.seats[2] = (PeoEntityRef){0}; tick(100); tick(500);
    assert(m.enters == 2 && !m.cuffs_off && !m.success);
    m.vehicles[SUS] = (PeoEntityRef){0}; m.pos[SUS] = m.pos[CAR]; tick(50); tick(100);
    assert(m.enters == 3 && !m.cuffs_off && !m.success && m.guards[SUS]);
    m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS); tick(100);
    settle_seats();
    assert(m.drives == 2 && m.clears == 1);
    m.vehicles[COP] = m.seats[0] = (PeoEntityRef){0}; m.pos[COP] = m.pos[CAR];
    tick(50); tick(500);
    assert(m.driver_orders == 2 && !m.cuffs_off && m.guards[COP]);
    m.vehicles[COP] = REF(CAR); m.seats[0] = REF(COP); tick(50);
    settle_seats();
    assert(m.drives == 3 && !m.cuffs_off && !m.success);
    m.pos[CAR].x = 85; tick(6000);
    assert(m.clears == 1 && m.success && m.cuffs_off == 1);

    board(); STARS = 0; CASE_ID = 0; tick(50);
    ++CASE_ID; STARS = 1; tick(50);
    assert(!m.clears && !m.success && !g_sessions[0].active && !m.keeps[SUS]);
    board(); STARS = 0; CASE_ID = 0; tick(50); m.seats[0] = REF(OTHER); tick(50);
    assert(!m.clears && !m.success && !g_sessions[0].active && m.enters == 2);

    /* Incident cleared one tick before stars, then both seat and cuffs dropped. */
    board(); m.slow_clear = 1; m.pos[CAR].x = 40; tick(6000);
    CASE_ID = 0; tick(500);
    assert(STARS == 1 && g_sessions[0].active && !m.cuffs_off && m.clears == 1);
    STARS = m.cuffed = 0; m.pos[COP] = m.pos[CAR]; m.pos[SUS].x = 41;
    m.vehicles[SUS] = m.seats[2] = (PeoEntityRef){0}; tick(100);
    assert(m.cuffs_on == 2 && m.cuffed && m.enters == 2 && !m.cuffs_off);
    tick(100); tick(500);
    assert(m.enters == 3 && !m.cuffs_off && m.clears == 1);
    m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS); tick(50);
    settle_seats();
    m.pos[CAR].x = 85; tick(6000);
    assert(m.success && m.cuffs_off == 1 && !g_sessions[0].active);

    board(); STARS = m.cuffed = 0; CASE_ID = 0; m.pos[SUS].x = 10;
    m.vehicles[SUS] = m.seats[2] = (PeoEntityRef){0}; tick(50); tick(2000);
    assert(!m.success && m.cuffs_on == 1 && !g_sessions[0].active && m.enters == 2);
    board(); m.slow_clear = 1; m.pos[CAR].x = 40; tick(6000); CASE_ID = 0; tick(100);
    CASE_ID = 456; tick(100);
    assert(!m.success && !g_sessions[0].active && m.clears == 1 && m.enters == 2);
    puts("PASS early zero stars, post-clear custody, nearby reseating and foreign case handoff");
}

static void test_transit_recovery(void) {
    /* The suspect leaves the rear seat during transport.
     * Neither a missing reference nor an accepted command is a seat receipt. */
    board(); assert(m.locked == 1 && !m.halts);
    m.pos[CAR].x = m.pos[COP].x = 15.f; m.pos[SUS].x = 14.f; m.speed[CAR] = 9.f;
    m.seats[2] = (PeoEntityRef){0}; tick(50);
    assert(m.door_held && !m.halts && m.drives == 1 && m.enters == 2);
    m.vehicles[SUS] = (PeoEntityRef){0}; tick(50); tick(600);
    assert(m.halts == 1 && m.braking && !m.door_held && m.enters == 2);
    m.speed[CAR] = 0; tick(50);
    assert(m.enters == 3 && m.drives == 1 && !m.cuffs_off && !m.clears);
    CASE_ID = 0; tick(50); tick(900);
    assert(g_sessions[0].waiting_case && !m.cuffs_off && !m.assisted && m.enters == 3);
    CASE_ID = 123; tick(1250);
    assert(!g_sessions[0].waiting_case && m.assisted == 1 && m.drives == 1 && m.braking);
    m.seats[2] = REF(SUS); tick(100);
    assert(m.assisted == 1 && m.drives == 1 && m.braking && !m.door_held && !m.clears);
    m.vehicles[SUS] = REF(CAR); tick(100);
    assert(m.braking && m.drives == 1);
    settle_seats();
    assert(!m.braking && m.resumed == 1 && m.locked == 2 && m.drives == 2 && m.cuffed);
    m.pos[CAR].x = 45; m.speed[CAR] = 10.f; tick(6000);
    assert(!m.clears && !m.cuffs_off); /* Displacement restarts at 15 m. */
    m.pos[CAR].x = 51; tick(50); tick(50);
    assert(m.clears == 1 && !m.cuffs_off && m.door_held);
    m.pos[CAR].x = 90; tick(6000);
    assert(m.success && !m.door_held && m.locked == m.unlocked && m.cuffs_off == 1);

    board(); FLAGS = 0x20; tick(100); tick(1499);
    assert(g_sessions[0].waiting_case && m.door_held && !m.cuffs_off);
    FLAGS = 0; tick(1);
    assert(!g_sessions[0].waiting_case && m.door_held && !m.cuffs_off && m.drives == 1);
    CASE_ID = 0; tick(50); tick(1500);
    assert(!mod_arrest_active_count() && !m.door_held && !m.clears && !m.success);

    for (int reason = 0; reason < 7; ++reason) {
        board(); m.seats[2] = m.vehicles[SUS] = (PeoEntityRef){0}; tick(50); tick(500);
        assert(m.braking && m.enters == 3 && !m.cuffs_off);
        if (reason == 0) ++CASE_ID;
        if (reason == 1) ++TARGET;
        if (reason == 2) STARS = 2;
        if (reason == 3) m.seats[2] = REF(OTHER);
        if (reason == 4) { FLAGS = 8; ARREST_COP = OTHER; }
        if (reason == 5) m.vehicles[PARTNER] = REF(CAR);
        if (reason == 6) m.other_fight = 1;
        tick(2300);
        assert(!m.assisted && !m.braking && !m.door_held && !mod_arrest_active_count());
        assert(m.drives == 1 && !m.clears && !m.success && m.cuffs_off == (reason != 4));
    }
    board(); m.seats[2] = m.vehicles[SUS] = (PeoEntityRef){0}; tick(50); tick(500);
    m.pos[SUS].x = 7.f; tick(2300); m.pos[SUS].x = 1.f; m.blocked = 1; tick(500);
    assert(!m.assisted && !m.cuffs_off && m.braking && !m.clears && m.drives == 1);
    tick(6000);
    assert(!m.braking && !m.success && !m.clears && !mod_arrest_active_count());
    board(); m.seats[1] = REF(OTHER); tick(50);
    assert(!m.door_held && !m.clears && !mod_arrest_active_count());
    board(); m.slow_clear = 1; m.pos[CAR].x = 40; tick(6000);
    CASE_ID = 0; m.seats[1] = REF(OTHER); tick(50);
    assert(!m.door_held && m.clears == 1 && !m.success && !mod_arrest_active_count());
    board(); m.vehicles[PLAYER] = REF(CAR); tick(50);
    assert(!m.door_held && !m.clears && !mod_arrest_active_count());
    board(); mod_arrest_shutdown(&frame);
    assert(!m.door_held && !m.clears && !mod_arrest_active_count());
    puts("PASS in-transit doors, brake, delayed seat recovery, case gaps and safe handoffs");
}

static void test_escort_timing(void) {
    reset(); cuff();
    m.other_first = 1;
    m.pos[CAR].x = 47;
    tick(50);
    assert(m.enters == 1 && m.approaches == 1 && m.walk_ms > 45000);
    m.pos[SUS].x = 7;
    tick(4000);
    /* The prisoner covered seven metres. Only the stationary escort needs a reminder. */
    assert(m.enters == 1 && m.approaches == 2);
    m.speed[COP] = 1.5f;
    tick(22500);
    assert(g_sessions[0].active && !m.driver_orders && m.enters == 2 && m.approaches == 2);
    m.vehicles[SUS] = REF(CAR);
    tick(100);
    assert(g_sessions[0].active && !m.driver_orders && !m.clears);
    m.seats[2] = REF(SUS);
    tick(100);
    assert(m.driver_orders == 1 && !m.drives);
    m.seats[0] = REF(COP);
    tick(100);
    assert(m.driver_orders == 1 && !m.drives);
    m.vehicles[COP] = REF(CAR);
    tick(100);
    tick(200); m.seats[0] = (PeoEntityRef){0}; tick(200);
    assert(!m.drives && !m.door_held);
    m.seats[0] = REF(COP); tick(100); tick(251);
    settle_seats();
    assert(m.drives == 1 && !m.clears);
    m.pos[CAR].x = 86; m.slow_clear = 1;
    tick(6000); tick(500);
    assert(g_sessions[0].stage == ARR_CONFIRM_CLEAR && m.clears == 1 && !m.success);
    STARS = 0;
    tick(100);
    assert(m.clears == 1 && g_sessions[0].active && !m.cuffs_off);
    tick(6000);
    assert(m.clears == 1 && !g_sessions[0].active && m.success == 1);
    board(); m.slow_clear = 1; m.pos[CAR].x = 40;
    tick(6000); ++CASE_ID; tick(100);
    assert(!g_sessions[0].active && m.clears == 1 && !m.success);
    board(); m.slow_clear = 1; m.pos[CAR].x = 40;
    tick(6000); tick(2000); assert(g_sessions[0].active && !m.cuffs_off);
    tick(82000);
    assert(!g_sessions[0].active && !m.success && m.clears == 1);
    reset(); m.owned = 1; cuff(); tick(50); m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS);
    tick(100); tick(12000);
    assert(m.driver_orders == 1 && !g_sessions[0].active && !m.clears);
    reset(); m.owned = 1; cuff(); tick(50); m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS);
    m.pos[COP].x = 25; tick(100); tick(12000);
    assert(m.driver_orders == 2 && g_sessions[0].active && !m.clears && !m.cuffs_off);
    m.vehicles[COP] = REF(CAR); m.seats[0] = REF(COP); tick(5000);
    settle_seats();
    assert(m.drives == 1 && !m.cuffs_off && !m.clears);
    puts("PASS cruiser selection, long escort, delayed seat updates, driver timeout and confirmed clearance");
}

static void test_standing_arrest(void) {
    reset();
    m.drawn = 1;
    m.pos[COP].x = 16.f;
    tick(0);
    assert(g_sessions[0].active && m.holsters == 1 && !m.drawn && !m.style && m.approaches == 1);
    assert(!m.stops && !m.arrests && !m.grapple_requests);
    m.drawn = 1;
    tick(400);
    assert(m.holsters == 2 && !m.drawn);
    m.pos[COP].x = 2.9f;
    tick(1100);
    assert(m.hands_up == 1 && !m.stops && !m.grapple_requests);
    m.pos[COP].x = 1.2f;
    tick(1199);
    assert(!m.grapple_requests && !m.cuffs_on);
    tick(1);
    assert(m.grapple_requests == 1 && !m.cuffs_on && !m.arrests);
    m.grappler = COP;
    m.melee = 1;
    tick(100);
    assert(g_sessions[0].grapple_paired && m.action_reads == 1);
    for (int i = 0; i < 32; ++i) tick(100);
    assert(!m.cuffs_on && !m.enters && m.grapple_requests == 1 && m.action_reads == 1);
    m.cuffed = 1;
    tick(50);
    assert(g_sessions[0].stage == ARR_CUFFING && !m.enters);
    m.grappler = m.melee = 0;
    tick(50); tick(50);
    assert(g_sessions[0].stage == ARR_ESCORT_IN_VEH && !m.cuffs_on && m.enters == 1);
    m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS); tick(50);
    m.vehicles[COP] = REF(CAR); m.seats[0] = REF(COP); tick(50);
    settle_seats();
    assert(m.drives == 1 && !m.clears);
    m.pos[CAR].x = 75; tick(6000); tick(50); tick(6000);
    assert(m.clears == 1 && !m.cuffs_off && m.success == 1 && !mod_arrest_active_count());

    reset(); tick(0); tick(50); m.grappler = COP; tick(50);
    for (int i = 0; i < 11; ++i) tick(100);
    m.grappler = 0; tick(50);
    assert(m.cuffs_on == 1 && !m.enters && !m.success);
    tick(50); assert(g_sessions[0].stage == ARR_FIND_CRUISER);
    reset(); tick(0); tick(50); m.grappler = OTHER; tick(50);
    assert(!mod_arrest_active_count() && !m.cuffs_on && !m.enters && !m.clears);
    reset(); m.grapple_rejected = 1; cuff();
    assert(m.grapple_requests == 2 && !m.action_reads && !m.success && !m.standing_events);
    reset(); m.other_fight = 1; tick(0);
    assert(!mod_arrest_active_count() && !m.holsters && !m.approaches);
    reset(); m.cop_firing = 1; tick(0);
    assert(!mod_arrest_active_count() && !m.holsters && !m.approaches);
    reset(); m.pos[COP].x = 19; tick(0); m.other_fight = 1; tick(500);
    assert(!mod_arrest_active_count() && !m.grapple_requests && !m.clears);
    reset(); m.pos[COP].x = 21; tick(0);
    assert(!mod_arrest_active_count() && !m.holsters && !m.approaches);
    reset(); m.pos[COP].x = 9; ctrl.cfg.arrest_nonlethal_radius = 8; tick(0);
    assert(!mod_arrest_active_count() && !m.holsters);
    puts("PASS direct unarmed approach, grapple ownership and cuff readback through cruiser departure");
}

static void test_grapple_receipts(void) {
    /* A submitted command or unrelated grapple is never proof of this action. */
    reset(); tick(0); tick(50); m.grappler = COP; m.officer_action = 0xBAD; tick(50);
    assert(g_sessions[0].grapple_paired && !m.standing_events && !g_sessions[0].standing_seen);
    m.suspect_action = PEO_ARREST_STANDING_ACTION; tick(199); assert(!m.standing_events);
    tick(1); assert(m.standing_events == 1 && g_sessions[0].standing_seen);
    m.cuffed = 1;
    for (int i = 0; i < 65; ++i) tick(100);
    assert(g_sessions[0].holding && !m.enters && !m.cuffs_on && !m.clears && m.standing_events == 1);
    m.grappler = 0; tick(50); tick(50);
    assert(g_sessions[0].cuffs_confirmed && m.enters == 1 && !m.cuffs_on);

    reset(); tick(0); tick(50); m.grappler = COP; m.officer_action = 0; tick(50);
    for (int i = 0; i < 20; ++i) tick(100);
    m.grappler = 0; tick(50);
    assert(!m.standing_events && !m.cuffs_on && !m.enters && !g_sessions[0].standing_seen);
    for (int i = 0; i < 24; ++i) tick(100);
    assert(!m.cuffs_on && m.grapple_requests == 1);
    tick(100); tick(50);
    assert(m.cuffs_on == 1 && !m.standing_events && g_sessions[0].cuffs_confirmed);

    reset(); tick(0); tick(50); m.grappler = COP; m.reverse = OTHER; tick(50);
    assert(!m.standing_events && !mod_arrest_active_count() && !m.enters && !m.cuffs_on);
    reset(); tick(0); tick(50); m.grappler = COP; tick(50); m.cuffed = 1; tick(14000);
    assert(!mod_arrest_active_count() && !m.enters && !m.cuffs_off && !m.clears && !m.success);

    reset(); m.grapple_rejected = 1; tick(0); tick(50);
    m.grapple_rejected = 0;
    for (int i = 0; i < 5; ++i) tick(100);
    assert(m.grapple_requests == 2 && !m.standing_events && !m.cuffs_on);
    m.grappler = COP; tick(50);
    assert(m.standing_events == 1 && !m.cuffs_on);
    reset(); m.grapple_rejected = 1; tick(0); tick(50);
    m.grappler = COP; tick(50);
    assert(m.grapple_requests == 1 && m.standing_events == 1);

    reset(); m.speed[COP] = 1.2f; tick(0); tick(50); tick(100);
    assert(!m.grapple_requests && m.brakes == 1 && !m.cuffs_on);
    m.speed[COP] = .2f; m.drawn = 1; tick(250);
    assert(!m.grapple_requests && !m.drawn);
    tick(50); assert(m.grapple_requests == 1 && !m.standing_events);
    puts("PASS verified holder and action, delayed action, active animation, stop, holster and one retry");
}

static void test_release_receipts(void) {
    reset(); cuff(); STARS = 0; tick(50);
    assert(m.cuffs_off == 1 && !m.release_off && !m.release_still_on);
    tick(50); assert(m.release_off == 1 && !m.release_still_on);
    reset(); cuff(); m.ignored_release = 1; STARS = 0; tick(50);
    tick(1199); assert(!m.release_off && !m.release_still_on);
    tick(1); assert(m.cuffs_off == 1 && !m.release_off && m.release_still_on == 1);
    reset(); cuff(); m.ignored_release = 1; STARS = 0; tick(50);
    m.stale = 1; tick(500); tick(1200);
    assert(!m.release_off && !m.release_still_on && m.cuffs_off == 1);
    puts("PASS delayed uncuff observation, unchanged cuffs and stale actor isolation");
}

static void two_star_stun(void) {
    reset();
    STARS = frame.peds[0].wanted_level = 2;
    m.owned = m.stunned = m.prone = 1;
}

static void test_two_star_stun(void) {
    two_star_stun();
    tick(0); tick(599);
    assert(mod_arrest_active_count() && !m.wakes && !m.ko_requests && !m.clamps);
    assert(!g_peo_shared_arrests[0].native_escort_stars && !g_peo_shared_arrests[0].escort_incident);
    expect_threat(3);
    tick(1);
    assert(m.wakes == 1 && !m.guards[SUS] && !m.cuffs_on && !m.grapple_requests);
    m.getting_up = 1; m.stunned = 0; tick(2000);
    assert(m.wakes == 1 && !m.ko_requests && !m.cuffs_on && !m.grapple_requests);
    m.prone = m.getting_up = 0;
    tick(50); tick(199); assert(!m.grapple_requests && !m.cuffs_on);
    tick(1); assert(m.grapple_requests == 1 && !m.cuffs_on);
    for (int i = 0; i < 25; ++i) tick(100);
    assert(m.cuffs_on == 1 && !g_peo_shared_arrests[0].native_escort_stars);
    tick(50);
    assert(g_peo_shared_arrests[0].native_escort_stars == 2 &&
           g_peo_shared_arrests[0].escort_incident == CASE_ID && g_peo_shared_arrests[0].cuffed);
    tick(50);
    assert(m.enters == 1 && !m.clears && !m.clamps && STARS == 2);
    expect_threat(3);

    two_star_stun(); FLAGS |= 0x20;
    tick(0); tick(600); m.stunned = m.prone = 0; tick(50); tick(200);
    assert(m.wakes == 1 && !m.ko_requests && !m.grapple_requests && !m.cuffs_on &&
           !m.clears && !m.clamps && !mod_arrest_active_count() && !m.guards[COP] && STARS == 2);

    for (int i = 0; i < 12; ++i) {
        two_star_stun();
        switch (i) {
            case 0: m.owned = 0; break;
            case 1: m.stunned = 0; break;
            case 2: m.stunned = 0; m.knocked = 1; break;
            case 3: m.armed = 1; break;
            case 4: m.kidnapped = 1; break;
            case 5: m.crew = SUS; break;
            case 6: FLAGS |= 8; ARREST_COP = COP; break;
            case 7: ctrl.cfg.arrest_nonlethal_force = 0; break;
            case 8: ctrl.cfg.arrest_native_escort = 0; break;
            case 9: tick(0); frame.peds[1].incident_id = 456; break;
            case 10: tick(0); ++CASE_ID; break;
            case 11: tick(0); m.owned = 0; break;
        }
        tick(0); tick(700);
        assert(!m.wakes && !m.ko_requests && !m.grapple_requests && !m.cuffs_on &&
               !m.clears && !m.clamps && !mod_arrest_active_count());
    }
    puts("PASS verified two-star stun, no threat downgrade, native denial and cuffed escort handoff");
}

static void test_getup_retry(void) {
    reset(); m.stunned = m.prone = 1;
    tick(0); m.blocked = 1; tick(600);
    m.blocked = 0; m.task_owner = SUS; tick(200);
    m.task_owner = COP; tick(200);
    m.task_owner = 0; m.kidnapped = 1; tick(200);
    assert(!m.wakes && !m.ko_requests);
    m.kidnapped = 0; m.getup_refused = 1; tick(50);
    assert(m.wakes == 1 && !g_sessions[0].getup_sent);
    m.getup_refused = m.stunned = 0;
    tick(1899); assert(m.wakes == 1);
    tick(1); assert(m.wakes == 2 && g_sessions[0].getup_sent == 1);
    tick(1900); tick(1900);
    assert(m.wakes == 3 && !m.ko_requests && !m.grapple_requests && !m.cuffs_on && !m.clears);
    tick(ctrl.cfg.arrest_timeout_ms);
    tick(3100); tick(800);
    assert(!mod_arrest_active_count() && !m.guards[COP] && !m.guards[SUS] && !m.clears);
    puts("PASS get-up recheck, refused dispatch, bounded retries and timeout release");
}

static void test_stun_recovery(void) {
    /* When the game denies arrest, only the same tased subject can get help. */
    reset(); m.stunned = m.prone = m.owned = 1; FLAGS |= 0x20;
    tick(0); tick(600);
    assert(m.wakes == 1 && !m.ko_requests && !m.clamps && !m.grapple_requests);
    m.prone = m.stunned = 0;
    tick(50); tick(200);
    assert(!mod_arrest_active_count() && !m.cuffs_on && !m.clears && !m.clamps && !m.guards[COP]);
    reset(); m.stunned = m.prone = 1; m.owned = 0; FLAGS |= 0x20;
    tick(0); tick(600);
    assert(!m.wakes && !mod_arrest_active_count());

    reset(); m.native = m.stunned = m.prone = 1; m.pos[COP].x = 6.f;
    tick(0); tick(50); tick(549);
    assert(m.approaches == 1 && !m.wakes && !m.arrests && !m.cuffs_on);
    m.stunned = 0;
    tick(1);
    assert(!m.wakes);
    m.pos[COP].x = 3.f;
    tick(100); tick(500);
    assert(m.wakes == 1 && !m.cuffs_on && !m.enters);
    m.pos[COP].x = 1.f; m.prone = 0; m.getting_up = 1;
    tick(100); tick(400);
    assert(!m.stops && !m.grapple_requests && !m.arrests && !m.cuffs_on);
    m.getting_up = 0; tick(50); tick(199);
    assert(!m.upright_events && !m.grapple_requests && g_sessions[0].getup_seen);
    tick(1); assert(m.upright_events == 1);
    assert(!m.stops && m.grapple_requests == 1 && !m.arrests);
    for (int i = 0; i < 24; ++i) tick(100);
    tick(99);
    assert(!m.cuffs_on && !m.enters && !m.clears);
    tick(1);
    assert(m.cuffs_on == 1 && !m.enters && !m.arrests);
    tick(50); tick(50);
    assert(m.enters == 1 && !m.clears);
    m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS); tick(50);
    m.vehicles[COP] = REF(CAR); m.seats[0] = REF(COP); tick(50);
    settle_seats();
    assert(m.driver_orders == 1 && m.drives == 1 && !m.clears);
    m.pos[CAR].x = 75; tick(6000); tick(50); tick(6000);
    assert(m.clears == 1 && !mod_arrest_active_count());
    /* Preserve a native officer already paired with the suspect. */
    reset(); m.stunned = m.arresting = 1; FLAGS |= 8; ARREST_COP = COP;
    tick(0); tick(800); m.cuffed = 1; tick(100); tick(800);
    assert(!m.wakes && !m.enters && !m.stops && !m.cuffs_on);
    m.stunned = 0; tick(100); tick(200);
    assert(m.enters == 1 && !m.cuffs_off);
    reset(); m.owned = m.stunned = 1; tick(0); tick(600);
    m.incapacitated = SUS; tick(7400);
    assert(m.wakes == 1 && !m.clears && !m.enters && !m.cuffs_on && mod_arrest_active_count());
    tick(6000);
    assert(!m.clears && !mod_arrest_active_count() && !m.guards[SUS] && !m.guards[COP]);
    m.incapacitated = 0; tick(3100); tick(600);
    assert(!m.clears && !mod_arrest_active_count() && m.wakes == 1);
    m.stunned = 0; tick(100);
    assert(!m.clears && mod_arrest_active_count());
    reset(); m.owned = m.stunned = 1; tick(0); tick(600);
    m.stunned = 0; m.knocked = 1; m.incapacitated = SUS; tick(3184);
    expect_threat(2);
    assert(m.wakes == 1 && !m.ko_requests && !m.clears && !m.cuffs_on &&
           !m.grapple_requests && m.guards[COP]);
    m.incapacitated = m.knocked = 0; m.getting_up = 1; tick(100);
    assert(!m.grapple_requests && !m.cuffs_on && !m.clears);
    m.getting_up = 0;
    for (int i = 0; i < 30; ++i) tick(100);
    assert(m.grapple_requests == 1 && m.cuffs_on == 1 && m.enters == 1 && !m.clears);
    reset(); m.stunned = 1; tick(0); ++CASE_ID; tick(800);
    assert(!m.wakes && !m.cuffs_on && !mod_arrest_active_count());
    reset(); m.stunned = m.knocked = 1; m.pos[COP].x = 10.f;
    tick(0); tick(3000); m.pos[COP].x = 1.f; tick(100);
    assert(m.ko_requests == 1 && !m.wakes && !m.upright_events);
    tick(249); assert(!m.wakes);
    tick(1); assert(m.wakes == 1 && m.ko_requests == 1);
    tick(1649); assert(m.ko_requests == 1); tick(1); assert(m.ko_requests == 2 && m.wakes == 1);
    m.stunned = m.knocked = 0; tick(100); tick(100); m.prone = 1; tick(100);
    m.prone = 0; tick(100); tick(251); tick(199);
    assert(!m.upright_events && !m.grapple_requests && !m.cuffs_on && !m.enters);
    tick(1); assert(m.upright_events == 1 && m.grapple_requests == 1);
    /* Taser during the request window takes priority over an unpaired task.
     * A previous combat flag while down is not a new attack. */
    reset(); tick(0); tick(50); m.stunned = m.combat = 1; tick(100); tick(600);
    assert(m.wakes == 1 && !m.upright_events && !m.cuffs_on && g_sessions[0].active);
    m.stunned = m.combat = 0; tick(100); tick(200);
    assert(m.upright_events == 1 && !m.cuffs_on && !m.enters);
    puts("PASS stun recovery, standing contact, cuff readback, escort, native ownership and timeout");
}

static void test_ko_before_officer(void) {
    reset();
    m.owned = m.knocked = m.combat = m.fleeing = 1;
    m.speed[SUS] = .45f;
    m.pos[COP].x = 46.f;
    tick(0); tick(1538); tick(6500);
    assert(!m.wakes && !m.clears && !mod_arrest_active_count());
    m.pos[COP].x = 6.f; tick(100); tick(50);
    assert(g_sessions[0].recovery == PEO_RECOVERY_KO && m.holsters == 1 && m.approaches == 1);
    assert(!m.wakes && !m.grapple_requests && !m.cuffs_on);
    m.speed[SUS] = 0;
    m.pos[COP].x = 1.f;
    tick(550); tick(1900); tick(2000);
    assert(m.ko_requests == 2 && m.wakes == 1 && !m.clears && !m.cuffs_on && !m.enters && !m.grapple_requests);
    m.knocked = m.combat = m.fleeing = 0;
    m.getting_up = 1; tick(200);
    m.getting_up = 0; tick(50); tick(199);
    assert(!m.cuffs_on && !m.enters && !m.grapple_requests);
    tick(1);
    assert(m.upright_events == 1 && m.grapple_requests == 1);
    for (int i = 0; i < 28; ++i) tick(100);
    assert(m.cuffs_on == 1 && m.enters == 1 && !m.clears && !m.arrests && !m.style);
    reset(); m.owned = m.prone = 1;
    tick(0); tick(800); tick(4200);
    assert(!m.wakes && !m.grapple_requests && !m.cuffs_on && !m.clears);
    m.knocked = 1; tick(100);
    assert(m.ko_requests == 1 && !m.wakes && g_sessions[0].recovery == PEO_RECOVERY_KO);
    ++CASE_ID; tick(100);
    assert(!m.clears && !mod_arrest_active_count());
    puts("PASS delayed officer after KO without stun, recovery before cuffs, no wake on a simple fall");
}

static void test_abandonment(void) {
    for (int linked = 0; linked <= 1; ++linked) {
        reset(); m.native = 1; tick(0); tick(50);
        m.arresting = 1; FLAGS |= 8; ARREST_COP = linked ? COP : OTHER;
        m.incapacitated = SUS; tick(100);
        assert(!mod_arrest_active_count() && !m.stopped_arrests);
    }
    reset(); m.native = m.arresting = 1; FLAGS |= 8; ARREST_COP = COP;
    tick(0); tick(50); m.incapacitated = SUS; tick(100);
    assert(!m.stopped_arrests && !mod_arrest_active_count());
    reset(); m.incapacitated = SUS; tick(0); tick(3000);
    expect_threat(3);
    assert(!m.clamps && !m.clears && !mod_arrest_active_count());
    reset(); m.incapacitated = COP; tick(0);
    assert(!m.approaches && !mod_arrest_active_count());
    reset(); m.owned = 1; tick(0); tick(50);
    m.incapacitated = COP; tick(100);
    assert(!m.clears && !m.style && !mod_arrest_active_count());

    /* Stable incapacitation after assisted cuffing releases the handcuffs.
     * A delayed native clear must not allow the stale frame to rearm the case. */
    reset(); m.owned = m.slow_clear = 1; cuff();
    m.incapacitated = SUS; tick(100);
    assert(m.cuffs_off == 1 && !m.enters && !m.backup && m.clears == 1);
    m.incapacitated = 0; tick(4000);
    expect_threat(3);
    assert(m.clears == 1 && !mod_arrest_active_count() && !g_peo_shared_arrests[0].active);
    reset(); cuff(); m.incapacitated = SUS; tick(100);
    assert(m.cuffs_off == 1 && !m.enters && !m.clears && !mod_arrest_active_count());
    reset(); m.owned = 1; tick(0); ++CASE_ID; m.incapacitated = SUS; tick(100);
    assert(!m.clears && !mod_arrest_active_count());

    reset(); m.owned = 1; tick(0); tick(50);
    m.closed = 1; tick(50); tick(4000);
    expect_threat(3);
    assert(!m.clears && !m.style && !mod_arrest_active_count());
    reset(); m.owned = 1; m.pos[COP].x = 3; tick(0); tick(ctrl.cfg.arrest_timeout_ms);
    assert(!m.clears && !m.cuffs_on && !mod_arrest_active_count());
    m.pos[COP].x = 1.f;
    tick(RETRY_DELAY_MS - 1); assert(!mod_arrest_active_count());
    tick(1); tick(50);
    assert(mod_arrest_active_count() && m.grapple_requests == 1 && !m.clears && CASE_ID == 123);
    reset(); m.owned = 1; tick(0); m.pos[COP].x = 12; tick(100);
    assert(!m.clears && !mod_arrest_active_count());
    reset(); m.owned = 1; tick(0); m.pos[COP].x = 12; m.speed[SUS] = 4.f; tick(100);
    assert(!m.clears && !mod_arrest_active_count());
    reset(); m.owned = m.no_car = 1; cuff(); tick(25000);
    assert(!m.clears && !m.closed && m.cuffs_off == 1 && !m.success && !mod_arrest_active_count());
    puts("PASS arrest incapacitation, owned case timeout, delayed closure and external case isolation");
}

static void test_delayed_case_in_full_scan(void) {
    reset();
    frame.peds[PEO_MAX_SCANNED_PEDS-1] = frame.peds[0];
    frame.peds[0] = (PeoPedSnap){0};
    frame.ped_count = PEO_MAX_SCANNED_PEDS;
    frame.peds[PEO_MAX_SCANNED_PEDS-1].incident_id = CASE_ID = 0;
    tick(50);
    assert(!mod_arrest_active_count());
    frame.peds[PEO_MAX_SCANNED_PEDS-1].incident_id = CASE_ID = 123;
    tick(150);
    assert(mod_arrest_active_count() == 1 && m.holsters == 1);
    m.stale = 1;
    tick(50);
    assert(!mod_arrest_active_count());
    mod_arrest_shutdown(&frame);
    mod_arrest_shutdown(&frame);
    assert(!mod_arrest_active_count());
    puts("PASS scan saturation, late case, stale generation and repeated shutdown");
}

static void test_arrest_scene_integration(void) {
    /* 1. 站立抓捕未配对时启动原版双人上铐动画，完成戴铐后直接进入押送找车 */
    reset();
    mock_scene.allow = 1;
    tick(0);
    assert(mod_arrest_active_count() == 1);
    for (int i = 0; i < 20 && !mock_scene.starts; ++i) tick(200);
    assert(mock_scene.starts == 1 && !mock_scene.last_player && !mock_scene.last_prone);
    assert(g_sessions[0].scene_active && g_sessions[0].stage == ARR_CUFFING);
    mock_scene.applied = 1;
    m.cuffed = 1;
    mock_scene.state = ARREST_SCENE_DONE;
    tick(200);
    assert(!g_sessions[0].scene_active && mock_scene.consumes == 1);
    assert(g_sessions[0].stage >= ARR_FIND_CRUISER && g_sessions[0].cuffs_confirmed);

    /* 2. 电击倒地且已尝试唤醒仍未起身时，启动倒地跪压上铐，且会话中断会强制取消防粘死 */
    reset();
    mock_scene.allow = 1;
    m.stunned = 1;
    m.pos[COP].x = 1.6f;
    tick(0);
    assert(mod_arrest_active_count() == 1);
    for (int i = 0; i < 10 && !mock_scene.starts; ++i) tick(200);
    assert(m.wakes >= 1 && mock_scene.starts == 1 && mock_scene.last_prone == 1 && g_sessions[0].scene_active);
    mod_arrest_shutdown(&frame);
    assert(mock_scene.cancels == 1 && !mod_arrest_active_count());
    puts("PASS arrest scene standing/prone integration and safe cancel");
}

#include "parity_cases.h"
#include "native_custody_cases.h"

int main(void) {
    test_arrest_scene_integration();
    test_native_two_star_escort();
    test_native_escort_filters();
    test_preboarding_recovery();
    test_case_assignment();
    test_contact_alignment();
    test_patrol_pickup();
    test_patrol_exclusions();
    test_snapshots();
    test_contact();
    test_transport_wait();
    test_approach_and_handoff();
    test_surrender_and_refusal();
    test_deescalation();
    test_unarmed_interception();
    test_crew_handoff();
    test_custody_handoff();
    test_vehicle();
    test_secure_departure();
    test_transit_recovery();
    test_escort_timing();
    test_standing_arrest();
    test_grapple_receipts();
    test_release_receipts();
    test_stun_recovery();
    test_two_star_stun();
    test_getup_retry();
    test_ko_before_officer();
    test_abandonment();
    test_delayed_case_in_full_scan();
    puts("PASS arrest snapshot, contact, cuffs, vehicle and completion");
    return 0;
}
