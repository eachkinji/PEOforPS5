/* 真实警员接管、原生角色切换镜头、安全屋下岗回位、车内接管与全池寻真警专项单测 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "game_api.h"

typedef struct SimEnt {
    PeoEntityRef ref;
    uint32_t slot;
    PeoVec3 pos;
    float heading;
    uint64_t model;
    int exists;
    int dead;
    int fatal;
    int hp;
    int max_hp;
    int armour;
    int invincible;
    int frozen;
    int collision;
    int visible;
    int mission;
    int block_events;
    int armed;
    int no_longer_needed;
    uint32_t rel_group;
    uint32_t default_rel;
    uint32_t personality;
    uint32_t brawling;
    uint32_t interact;
    float hp_recharge;
    int walk_cleared;
    int task_cleared;
    int loadout_given;
    int config_flags[1024];
    PeoEntityRef vehicle;
    int seat;
} SimEnt;

static PeoControlPage page;
static PeoFrameCtx frame;
static SimEnt ents[16];
static int ent_count;
static PeoEntityRef sim_car = {900, 1};
static PeoEntityRef sim_car_seats[4];
static int sim_car_wanted_inf = 1, sim_car_doors_locked, sim_car_halt_stopped;
static int sim_max_wanted = 5, sim_police_ignore, sim_rel_affects = 1, sim_wanted_clears;
static int sim_player_dead;
static float sim_player_recharge = 1.0f, sim_ai_defense = 1.0f;
static int sim_focus_pos_calls, sim_focus_ent_calls;
static PeoEntityRef sim_focus_ent;
static int sim_change_calls, sim_change_fail;
static int sim_switch_active, sim_switch_state, sim_switch_starts, sim_switch_stops, sim_switch_guard;
static int sim_has_safehouse;
static PeoVec3 sim_safehouse_pos;

static SimEnt *find_ent(PeoEntityRef ref) {
    for (int i = 0; i < ent_count; ++i)
        if (peo_ref_equal(ents[i].ref, ref)) return &ents[i];
    return NULL;
}

static SimEnt *add_ent(uint64_t lo, uint32_t slot, PeoVec3 pos, int max_hp, int hp,
                       uint64_t model, uint32_t rel) {
    SimEnt *e = &ents[ent_count++];
    memset(e, 0, sizeof(*e));
    e->ref = (PeoEntityRef){lo, 1};
    e->slot = slot;
    e->pos = pos;
    e->model = model;
    e->exists = 1;
    e->hp = hp;
    e->max_hp = max_hp;
    e->collision = 1;
    e->visible = 1;
    e->rel_group = rel;
    e->default_rel = rel;
    e->hp_recharge = 1.0f;
    e->personality = 0x11110000U + slot;
    e->brawling = 0x22220000U + slot;
    e->interact = 0x33330000U + slot;
    e->config_flags[25] = e->config_flags[131] = e->config_flags[197] = e->config_flags[724] = 1;
    e->seat = -1;
    return e;
}

#define TEST_REL_COP 0xA49E591CU

static void sync_peds_from_ents(void) {
    frame.ped_count = 0;
    for (int i = 0; i < ent_count; ++i) {
        SimEnt *e = &ents[i];
        if (!e->exists) continue;
        PeoPedSnap *p = &frame.peds[frame.ped_count++];
        memset(p, 0, sizeof(*p));
        p->ref = e->ref;
        p->ptr = e;
        p->slot = e->slot;
        p->pos = e->pos;
        p->is_dead = (uint8_t)e->dead;
        p->is_player = (uint8_t)peo_ref_equal(e->ref, frame.player_ref);
        p->is_cop = (uint8_t)(e->default_rel == TEST_REL_COP);
        p->in_vehicle = (uint8_t)peo_ref_valid(e->vehicle);
        p->incident_id = PEO_INCIDENT_NONE;
    }
}

/* 引擎接口桩 */
#define peo_ctrl() (&page)
#define peo_memset memset
#define peo_logf(...) ((void)0)
float peo_sqrtf(float x) { return sqrtf(x); }
uint32_t peo_joaat(const char *s) {
    uint32_t h = 0;
    while (s && *s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c += 32;
        h += (uint8_t)c; h += h << 10; h ^= h >> 6;
    }
    h += h << 3; h ^= h >> 11; h += h << 15;
    return h;
}
int peo_language_chinese(void) { return 1; }
int peo_hud_try_notice(const char *msg) { (void)msg; return 1; }
uint32_t peo_entity_slot(void *ptr) { return ptr ? ((SimEnt *)ptr)->slot : 0U; }
void *peo_resolve_entity_ref(const PeoEntityRef *ref) {
    SimEnt *e = ref ? find_ent(*ref) : NULL;
    return (e && e->exists) ? e : NULL;
}
int peo_ent_exists(PeoEntityRef ref) {
    if (peo_ref_equal(ref, sim_car)) return 1;
    SimEnt *e = find_ent(ref);
    return e && e->exists;
}
int peo_ent_is_dead(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return !e || e->dead; }
int peo_ped_is_fatally_injured(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e && e->fatal; }
int peo_player_is_dead(void) { return sim_player_dead; }
PeoVec3 peo_ent_coords(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->pos : (PeoVec3){0}; }
void peo_ent_set_coords(PeoEntityRef ref, PeoVec3 pos) { SimEnt *e = find_ent(ref); if (e) e->pos = pos; }
float peo_ent_heading(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->heading : 0.f; }
int peo_ent_get_health(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->hp : 0; }
int peo_ped_get_max_health(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->max_hp : 0; }
void peo_ent_set_health(PeoEntityRef ref, int hp) { SimEnt *e = find_ent(ref); if (e) e->hp = hp; }
void peo_ent_set_max_health(PeoEntityRef ref, int hp) { SimEnt *e = find_ent(ref); if (e) e->max_hp = hp; }
void peo_ped_set_max_health(PeoEntityRef ref, int hp) { SimEnt *e = find_ent(ref); if (e) e->max_hp = hp; }
void peo_ped_set_armour(PeoEntityRef ref, int a) { SimEnt *e = find_ent(ref); if (e) e->armour = a; }
void peo_ent_set_mission(PeoEntityRef ref, int m) { SimEnt *e = find_ent(ref); if (e) e->mission = m; }
void peo_ent_set_invincible(PeoEntityRef ref, int v) { SimEnt *e = find_ent(ref); if (e) e->invincible = v; }
void peo_ent_freeze(PeoEntityRef ref, int v) { SimEnt *e = find_ent(ref); if (e) e->frozen = v; }
void peo_ent_set_collision(PeoEntityRef ref, int v) { SimEnt *e = find_ent(ref); if (e) e->collision = v; }
void peo_ent_set_visible(PeoEntityRef ref, int v) { SimEnt *e = find_ent(ref); if (e) e->visible = v; }
void peo_ped_set_block_events(PeoEntityRef ref, int v) { SimEnt *e = find_ent(ref); if (e) e->block_events = v; }
void peo_ped_set_no_longer_needed(PeoEntityRef ref) { SimEnt *e = find_ent(ref); if (e) e->no_longer_needed = 1; }
uint32_t peo_ped_get_rel_group(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->rel_group : 0U; }
uint32_t peo_ped_get_default_rel_group(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->default_rel : 0U; }
void peo_ped_set_rel_group(PeoEntityRef ref, uint32_t g) { SimEnt *e = find_ent(ref); if (e) e->rel_group = g; }
uint32_t peo_ped_get_personality(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->personality : 0U; }
void peo_ped_set_personality(PeoEntityRef ref, uint32_t v) { SimEnt *e = find_ent(ref); if (e) e->personality = v; }
uint32_t peo_ped_get_brawling_style(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->brawling : 0U; }
void peo_ped_set_brawling_style(PeoEntityRef ref, uint32_t v) { SimEnt *e = find_ent(ref); if (e) e->brawling = v; }
uint32_t peo_ped_get_interact_personality(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->interact : 0U; }
void peo_ped_set_interact_personality(PeoEntityRef ref, uint32_t v) { SimEnt *e = find_ent(ref); if (e) e->interact = v; }
void peo_ped_clear_walk_style(PeoEntityRef ref) { SimEnt *e = find_ent(ref); if (e) ++e->walk_cleared; }
void peo_ped_set_config_flag(PeoEntityRef ref, int f, int v) {
    SimEnt *e = find_ent(ref);
    if (e && f >= 0 && f < 1024) e->config_flags[f] = v;
}
void peo_ped_set_health_recharge_mult(PeoEntityRef ref, float m) { SimEnt *e = find_ent(ref); if (e) e->hp_recharge = m; }
void peo_player_set_health_recharge_mult(float m) { sim_player_recharge = m; }
void peo_player_set_ai_defense_mult(float m) { sim_ai_defense = m; }
void peo_player_set_max_wanted(int m) { sim_max_wanted = m; }
void peo_player_set_police_ignore(PeoEntityRef ref, int ig) { (void)ref; sim_police_ignore = ig; }
void peo_ped_set_rel_group_affects_wanted(uint32_t g, int a) { (void)g; sim_rel_affects = a; }
void peo_player_clear_wanted(PeoEntityRef ref) { (void)ref; ++sim_wanted_clears; }
int peo_ped_is_armed(PeoEntityRef ref, int mask) { (void)mask; SimEnt *e = find_ent(ref); return e && e->armed; }
void peo_weapon_give_basic_loadout(PeoEntityRef ref) { SimEnt *e = find_ent(ref); if (e) { e->armed = 1; ++e->loadout_given; } }
int peo_ped_is_in_any_vehicle(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e && peo_ref_valid(e->vehicle); }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef ref) { SimEnt *e = find_ent(ref); return e ? e->vehicle : (PeoEntityRef){0}; }
int peo_veh_seat_count(PeoEntityRef v) { (void)v; return 4; }
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef v, int seat) {
    if (!peo_ref_equal(v, sim_car) || seat < -1 || seat > 2) return (PeoEntityRef){0};
    return sim_car_seats[seat + 1];
}
void peo_ped_set_into_vehicle(PeoEntityRef ped, PeoEntityRef v, int seat) {
    SimEnt *e = find_ent(ped);
    if (!e || !peo_ref_equal(v, sim_car) || seat < -1 || seat > 2) return;
    e->vehicle = v;
    e->seat = seat;
    sim_car_seats[seat + 1] = ped;
}
void peo_veh_stop_halt(PeoEntityRef v) { if (peo_ref_equal(v, sim_car)) sim_car_halt_stopped = 1; }
void peo_veh_set_doors_locked(PeoEntityRef v, int locked) { if (peo_ref_equal(v, sim_car)) sim_car_doors_locked = locked; }
void peo_veh_set_influences_wanted(PeoEntityRef v, int inf) { if (peo_ref_equal(v, sim_car)) sim_car_wanted_inf = inf; }
int peo_task_can_issue(PeoEntityRef ref) { (void)ref; return 1; }
void peo_task_clear_immediately(PeoEntityRef ref) { SimEnt *e = find_ent(ref); if (e) ++e->task_cleared; }
int peo_player_change_ped(PeoEntityRef ref, int keep_tasks) {
    (void)keep_tasks;
    ++sim_change_calls;
    if (sim_change_fail) return 0;
    return find_ent(ref) != NULL;
}
int peo_path_closest_veh_node(PeoVec3 pos, PeoVec3 *out, float *hdg) {
    *out = (PeoVec3){ pos.x + 10.f, pos.y + 5.f, pos.z };
    *hdg = 90.f;
    return 1;
}
void peo_streaming_set_focus_pos(PeoVec3 pos, PeoVec3 vel) { (void)pos; (void)vel; ++sim_focus_pos_calls; }
void peo_streaming_set_focus_entity(PeoEntityRef e) { sim_focus_ent = e; ++sim_focus_ent_calls; }
void peo_takeover_set_switch_guard(int active) { sim_switch_guard = active; }
void peo_player_switch_start(PeoEntityRef from, PeoEntityRef to, uint32_t flags) {
    (void)from; (void)to; (void)flags;
    ++sim_switch_starts;
    sim_switch_active = 1;
    sim_switch_state = 2;
}
void peo_player_switch_stop(void) {
    ++sim_switch_stops;
    sim_switch_active = 0;
    sim_switch_state = 0;
}
int peo_player_switch_in_progress(void) { return sim_switch_active; }
int peo_player_switch_state(void) { return sim_switch_state; }
int peo_find_safehouse_pos(PeoVec3 ref_pos, PeoVec3 *out_pos) {
    (void)ref_pos;
    if (!sim_has_safehouse) return 0;
    *out_pos = sim_safehouse_pos;
    return 1;
}
int duty_station_nearest_pos(PeoVec3 from, int skip_index, PeoVec3 *out_pos) {
    (void)from;
    *out_pos = (PeoVec3){ -2770.f + skip_index * 100.f, -6238.f, 4.f };
    return 1;
}
int peo_find_real_officer_in_pool(const PeoFrameCtx *ctx, PeoVec3 anchor,
                                  PeoEntityRef orig_ref, PeoEntityRef dead_ref,
                                  uint32_t dead_slot, int prefer_agency,
                                  PeoEntityRef *out_ref, uint32_t *out_slot, PeoVec3 *out_pos) {
    (void)prefer_agency;
    SimEnt *best = NULL;
    float best_score = -1e30f;
    for (int i = 0; i < ent_count; ++i) {
        SimEnt *e = &ents[i];
        if (!e->exists || e->dead || e->default_rel != TEST_REL_COP) continue;
        if (peo_ref_equal(e->ref, ctx->player_ref) || peo_ref_equal(e->ref, orig_ref)) continue;
        if (peo_ref_equal(e->ref, dead_ref) || (dead_slot && e->slot == dead_slot)) continue;
        float score = -peo_dist(e->pos, anchor);
        if (peo_ref_valid(e->vehicle)) score += 600.f;
        if (!best || score > best_score) { best = e; best_score = score; }
    }
    if (!best) return 0;
    *out_ref = best->ref;
    *out_slot = best->slot;
    *out_pos = best->pos;
    return 1;
}

#include "duty_takeover.c"

static void reset_sim(void) {
    memset(&page, 0, sizeof(page));
    memset(&frame, 0, sizeof(frame));
    memset(ents, 0, sizeof(ents));
    memset(sim_car_seats, 0, sizeof(sim_car_seats));
    ent_count = 0;
    sim_car_wanted_inf = 1;
    sim_car_doors_locked = 0;
    sim_car_halt_stopped = 0;
    sim_max_wanted = 5;
    sim_police_ignore = 0;
    sim_rel_affects = 1;
    sim_wanted_clears = 0;
    sim_player_dead = 0;
    sim_player_recharge = 1.0f;
    sim_ai_defense = 1.0f;
    sim_focus_pos_calls = sim_focus_ent_calls = 0;
    sim_focus_ent = (PeoEntityRef){0};
    sim_change_calls = sim_change_fail = 0;
    sim_switch_active = sim_switch_state = sim_switch_starts = sim_switch_stops = sim_switch_guard = 0;
    sim_has_safehouse = 0;
    sim_safehouse_pos = (PeoVec3){0};
    duty_takeover_reset(NULL);
    frame.now_ms = 10000U;
    frame.player_valid = 1;
}

static void step(uint32_t dt, PeoVec3 hint, int has_hint) {
    frame.now_ms += dt;
    sync_peds_from_ents();
    duty_takeover_tick(&frame, hint, has_hint);
}

static void test_native_switch_car_cop_and_safehouse_exit(void) {
    reset_sim();
    SimEnt *orig = add_ent(1, 10, (PeoVec3){0, 0, 5}, 250, 220, 0x1001ULL, PEO_REL_PLAYER);
    SimEnt *foot_cop = add_ent(2, 20, (PeoVec3){20, 0, 5}, 200, 200, 0x905a787467808668ULL, TEST_REL_COP);
    SimEnt *car_cop  = add_ent(3, 30, (PeoVec3){60, 0, 5}, 200, 200, 0xd7514b926f90f07dULL, TEST_REL_COP);
    car_cop->vehicle = sim_car;
    car_cop->seat = -1;
    sim_car_seats[0] = car_cop->ref;
    sim_has_safehouse = 1;
    sim_safehouse_pos = (PeoVec3){ -1000.f, -2000.f, 12.f };

    frame.player_ref = orig->ref;
    frame.player_ptr = orig;
    frame.player_pos = orig->pos;
    sync_peds_from_ents();

    /* 1. 上岗应拉起原生角色切换镜头，优先选中驾车真实警员 */
    assert(duty_takeover_begin_shift(&frame, 0, DUTY_ROLE_PATROL, (PeoVec3){0}, 0));
    assert(duty_takeover_stage() == DT_NATIVE_SWITCH && duty_takeover_switching());
    assert(sim_switch_starts == 1 && sim_switch_guard == 1);

    /* 切镜进入高空切换点(state=5)后执行换人，清AI驾驶任务、解除驻车制动、解锁车门、保留真实警员关系组 */
    sim_switch_state = 5;
    step(200U, (PeoVec3){0}, 0);
    assert(peo_ref_equal(frame.player_ref, car_cop->ref));
    assert(duty_takeover_take_handoff() == 1 && duty_takeover_take_started() == 1);
    assert(car_cop->task_cleared == 1 && sim_car_halt_stopped == 1 && sim_car_doors_locked == 1);
    assert(sim_car_wanted_inf == 0);
    assert(car_cop->rel_group == TEST_REL_COP);
    assert(car_cop->max_hp == DT_PATROL_HP_CAP && car_cop->hp == DT_PATROL_HP_CAP);
    assert(sim_max_wanted == 0 && sim_police_ignore == 1 && sim_rel_affects == 0);

    sim_switch_active = 0;
    step(300U, (PeoVec3){0}, 0);
    assert(duty_takeover_stage() == DT_ACTIVE && !duty_takeover_switching() && sim_switch_guard == 0);

    /* 2. 血量守护阻止自愈 */
    car_cop->hp = 72;
    step(200U, (PeoVec3){0}, 0);
    car_cop->hp = 110;
    step(200U, (PeoVec3){0}, 0);
    assert(car_cop->hp == 72);

    /* 3. 阵亡后自动全池切换至下一名真实警员 */
    car_cop->hp = 0;
    car_cop->dead = 1;
    PeoVec3 case_pos = {25, 0, 5};
    step(50U, case_pos, 1);
    assert(duty_takeover_stage() == DT_DYING_HOLD);
    step(DT_DYING_HOLD_MS, case_pos, 1);
    assert(duty_takeover_stage() == DT_NATIVE_SWITCH && sim_switch_starts == 2);
    sim_switch_state = 5;
    step(200U, case_pos, 1);
    assert(peo_ref_equal(frame.player_ref, foot_cop->ref));
    assert(duty_takeover_take_respawned() == 1 && duty_takeover_officer_count() == 2U);
    assert(car_cop->no_longer_needed == 1 && foot_cop->task_cleared == 1);
    sim_switch_active = 0;
    step(300U, case_pos, 1);
    assert(duty_takeover_stage() == DT_ACTIVE);

    /* 4. 下岗切回当前游戏阶段安全屋 */
    assert(duty_takeover_begin_exit(&frame));
    assert(duty_takeover_exiting() && duty_takeover_stage() == DT_NATIVE_SWITCH);
    assert(orig->pos.x == -1000.f && orig->pos.y == -2000.f && orig->pos.z == 12.f);
    sim_switch_state = 5;
    step(200U, (PeoVec3){0}, 0);
    assert(peo_ref_equal(frame.player_ref, orig->ref));
    assert(orig->visible && orig->collision && !orig->frozen && !orig->invincible);
    assert(orig->max_hp == 250 && orig->hp == 220 && sim_max_wanted == 5 && sim_police_ignore == 0);
    sim_switch_active = 0;
    step(300U, (PeoVec3){0}, 0);
    assert(duty_takeover_stage() == DT_IDLE && !duty_takeover_active());
    puts("PASS native player switch, car cop takeover/unlock, COP rel preserved, death auto-switch and safehouse exit");
}

static void test_station_stream_search_never_spawns_fake(void) {
    reset_sim();
    SimEnt *orig = add_ent(1, 10, (PeoVec3){100, 100, 5}, 200, 200, 0x1001ULL, PEO_REL_PLAYER);
    frame.player_ref = orig->ref;
    frame.player_ptr = orig;
    frame.player_pos = orig->pos;
    sync_peds_from_ents();

    /* 无现成警员时进入流式寻警，聚焦最近警局，绝不凭空刷假警员 */
    assert(duty_takeover_begin_shift(&frame, 1, DUTY_ROLE_SWAT, (PeoVec3){0}, 0));
    assert(duty_takeover_stage() == DT_FINDING_REAL_COP && sim_focus_pos_calls == 1);

    /* 模拟引擎原生在警局附近刷出真实警员 */
    SimEnt *streamed = add_ent(5, 50, (PeoVec3){-2765.f, -6235.f, 4.f}, 200, 200, 0x3242bde393884576ULL, TEST_REL_COP);
    step(DT_FIND_POLL_MS, (PeoVec3){0}, 0);
    assert(duty_takeover_stage() == DT_NATIVE_SWITCH && sim_switch_starts == 1);
    sim_switch_state = 5;
    step(200U, (PeoVec3){0}, 0);
    assert(peo_ref_equal(frame.player_ref, streamed->ref));
    assert(streamed->max_hp == DT_SWAT_HP_CAP && streamed->hp == DT_SWAT_HP_CAP && streamed->armour == 30);
    duty_takeover_reset(&frame);
    assert(duty_takeover_stage() == DT_IDLE && orig->visible && !orig->frozen && sim_max_wanted == 5);
    puts("PASS station streaming real-cop search without fake spawns");
}

int main(void) {
    test_native_switch_car_cop_and_safehouse_exit();
    test_station_stream_search_never_spawns_fake();
    return 0;
}
