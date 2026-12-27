/* 滴滴绑架 9 阶段偏僻处求饶、端枪处决与驾车逃离端到端离线测试：
 * 1. 配置为 1 人 + 摩托车 + 近战棒棍时，绑架单依然强制派 4 座车 + 3 名配枪成员 + 初始中立防误杀；
 * 2. 验证对齐 VCPD 实机防坑机制：
 *    - 站立擒抱仅在 1.85m 内低速单发 1 次，动画完整等待 >=3.8s 不被 peo_task_clear 截断；
 *    - 通过 peo_ped_set_handcuffs 写入并跨帧 peo_ped_is_cuffed 回读确认，不再发自抵消的 peo_task_cuff_ped；
 *    - 步行上车延迟 2.4 秒入座期间仅下发 1 次 peo_task_enter_vehicle 防卡门，卡步超 4 秒最多补发 1 次；
 *    - 双向核对座位与车引用后进入下一阶段；
 * 3. 完整演完 9 阶段：现场控制 -> 擒抱上铐 -> 押进后排 -> 不标记车辆 -> 避警选偏僻处 ->
 *    偏僻处下车 -> 举枪威胁 + 2 句原版求饶语音 -> 端枪处决击毙 -> 保留尸体 + 全员收枪上车逃离；
 * 4. 锁车后撤单或任务中止时还原车门、解除控制；
 * 5. 上铐失败、他人接手或目标存活时不误报完成，不清除外部手铐和任务；
 * 6. 目标和司机确认入座后才发车，原地受阻和途中丢失目标不误报抵达；
 * 7. 刹车或下车失败时中止并清理订单，不继续后续动作；
 * 8. 未配对时须另行核实连续近身、视线和武装掩护。距离、遮挡、外部接管等失败路径不强铐。 */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "mod_gang_hit.c"

enum { ENT_PLAYER = 1, ENT_TARGET = 2, ENT_VEH = 3, ENT_CREW0 = 4, ENT_CREW1 = 5, ENT_CREW2 = 6,
       ENT_COP1 = 7, ENT_COP2 = 8, ENT_CIV1 = 9, ENT_CIV2 = 10, ENT_ORIGINAL_CAR = 11, ENT_MAX = 16 };
#define EREF(id) ((PeoEntityRef){ (uint64_t)(id), 0x88ULL })

static PeoControlPage g_ctrl_page;
uint64_t peo_ctrl_page_va;

typedef struct PendingEnter {
    int      active;
    int      veh_id;
    int      seat;
    uint32_t ready_ms;
} PendingEnter;


static struct {
    int exists[ENT_MAX];
    int dead[ENT_MAX];
    int deleted[ENT_MAX];
    int in_veh[ENT_MAX];
    int seat[ENT_MAX];
    int cuffed[ENT_MAX];
    int block_ev[ENT_MAX];
    int keep_task[ENT_MAX];
    int holstered[ENT_MAX];
    int exec_vuln[ENT_MAX];
    float ped_speed[ENT_MAX];
    uint32_t weapon[ENT_MAX];
    uint32_t rel_group[ENT_MAX];
    PeoVec3 pos[ENT_MAX];
    PendingEnter pending_enter[ENT_MAX];
    uint32_t now_ms;
    int rel_crew_target;
    int veh_seats;
    int doors_locked;
    float veh_speed;
    int next_crew_id;
    uint32_t registered[ENT_MAX];
    /* Blip 跟踪 */
    int blips;
    /* 动作与语音计数器 */
    int hands_up_calls;
    int aim_goto_calls;
    int aim_follow_calls;
    int grapple_calls;
    uint32_t grapple_start_ms;
    int grapple_active;
    int stale_action;
    int no_pair;
    int no_los;
    int fleeing[ENT_MAX];
    int arrested[ENT_MAX];
    int crew_task_clears[ENT_MAX];
    int escort_orders;
    uint64_t grapple_actor;
    int freeze_enforcer;
    int reject_grapple;
    int hide_grappler;
    int external_grappler;
    int arrest_session;
    int target_task_clears;
    int clear_during_grapple;
    int cuff_task_calls;
    int handcuff_set_calls;
    int handcuff_clear_calls;
    int reject_cuffs;
    int ignore_cuffs;
    int cuff_readbacks;
    int uncuff_calls;
    int enter_veh_calls[ENT_MAX];
    int leave_veh_calls[ENT_MAX];
    int drive_dest_calls;
    int force_shoot_calls;
    int combat_calls;
    int flee_calls;
    int speech_threat_calls;
    int speech_surrender_calls;
    int speech_whimper_calls;
    int speech_shock_calls;
    int exec_hits;
    int target_survives;
    int stall_target_first_enter;
    uint64_t stalled_boarder;
    int forced_attempts;
    int delayed_force;
    int blocked_route;
    int brake_failure;
    int ignored_brakes;
    int stuck_target;
    uint64_t requested_veh_model;
    char last_hud[128];
} ksim;

void *peo_memset(void *p, int v, size_t n) { return memset(p, v, n); }
float peo_sqrtf(float x) { return sqrtf(x); }
float peo_fabsf(float x) { return fabsf(x); }
void peo_ped_set_rel_group_affects_wanted(uint32_t g, int a) { (void)g; (void)a; }
void peo_ped_set_can_law_arrest(PeoEntityRef r, int a) { (void)r; (void)a; }
uint32_t peo_rand_u32(void) { static uint32_t s = 1234567U; s = s * 1664525U + 1013904223U; return s; }
int peo_snprintf(char *b, size_t n, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt); int r = vsnprintf(b, n, fmt, ap); va_end(ap); return r;
}
void peo_logf(const char *fmt, ...) { (void)fmt; }
void peo_set_status(const char *fmt, ...) { (void)fmt; }
void peo_hud_show_text(const char *s) { snprintf(ksim.last_hud, sizeof(ksim.last_hud), "%s", s ? s : ""); }

static void advance_sim_physics(uint32_t now_ms) {
    ksim.now_ms = now_ms;
    /* 擒抱动画自然持续 4200ms 后松手 */
    if (ksim.grapple_active && !ksim.stale_action && now_ms - ksim.grapple_start_ms >= 4200U) {
        ksim.grapple_active = 0;
    }
    /* 模拟步行走向车门并拉门坐进座位的真实耗时 */
    for (int i = 1; i < ENT_MAX; ++i) {
        PendingEnter *pe = &ksim.pending_enter[i];
        if (!pe->active) continue;
        if (now_ms >= pe->ready_ms) {
            ksim.in_veh[i] = pe->veh_id;
            ksim.seat[i]   = pe->seat;
            ksim.pos[i]    = ksim.pos[pe->veh_id];
            ksim.ped_speed[i] = 0.0f;
            pe->active = 0;
        }
    }
}

int peo_ent_exists(PeoEntityRef r) { return r.lo > 0 && r.lo < ENT_MAX && ksim.exists[r.lo]; }
int peo_ent_is_dead(PeoEntityRef r) { return ksim.dead[r.lo]; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) { return peo_ent_exists(*r) ? &ksim.exists[r->lo] : NULL; }
uint32_t peo_entity_slot(void *p) { return (uint32_t)((int *)p - ksim.exists); }
PeoVec3 peo_ent_coords(PeoEntityRef r) { return ksim.pos[r.lo]; }
float peo_ent_speed(PeoEntityRef r) { return r.lo == ENT_VEH ? ksim.veh_speed : ksim.ped_speed[r.lo]; }
int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) { (void)a; (void)b; return !ksim.no_los; }
int peo_ent_damaged_by(PeoEntityRef a, PeoEntityRef b) { (void)a; (void)b; return 0; }
void peo_ent_set_mission(PeoEntityRef r, int on) { (void)r; (void)on; }
void peo_ent_delete(PeoEntityRef r) { ksim.exists[r.lo] = 0; ksim.deleted[r.lo]++; ksim.in_veh[r.lo] = 0; }

int peo_is_virtual_anchor_slot(uint32_t s) { (void)s; return 0; }
int peo_is_suspect_in_arrest_session(uint32_t s) { return s == ENT_TARGET && ksim.arrest_session; }
int peo_is_cop_in_arrest_session(uint32_t s) { (void)s; return 0; }
int peo_is_gang_member_slot(uint32_t s) { return s < ENT_MAX && ksim.registered[s]; }
void peo_register_gang_member_slot(uint32_t s) { if (s < ENT_MAX) ksim.registered[s] = 1U; }
void peo_unregister_gang_member_slot(uint32_t s) { if (s < ENT_MAX) ksim.registered[s] = 0U; }
void peo_clear_all_gang_member_slots(void) { memset(ksim.registered, 0, sizeof(ksim.registered)); }

int peo_ped_is_cop_fast(void *p, PeoEntityRef r) { (void)p; return r.lo == ENT_COP1 || r.lo == ENT_COP2; }
int peo_ped_is_human(PeoEntityRef r) { (void)r; return 1; }
int peo_model_is_ped(uint64_t k) { return k != 0ULL; }
int peo_ped_is_in_any_vehicle(PeoEntityRef r) { return ksim.in_veh[r.lo] != 0; }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef r) { return ksim.in_veh[r.lo] ? EREF(ksim.in_veh[r.lo]) : (PeoEntityRef){0}; }
int peo_ped_is_fatally_injured(PeoEntityRef r) { return ksim.dead[r.lo]; }
int peo_ped_is_ragdoll(PeoEntityRef r) { (void)r; return 0; }
int peo_ped_is_stunned(PeoEntityRef r) { (void)r; return 0; }
int peo_ped_was_knocked_out(PeoEntityRef r) { (void)r; return 0; }
int peo_ped_is_getting_up(PeoEntityRef r) { (void)r; return 0; }
int peo_ped_is_in_melee(PeoEntityRef r) { (void)r; return 0; }
int peo_ped_is_shooting(PeoEntityRef r) { (void)r; return 0; }
int peo_ped_is_in_combat(PeoEntityRef r) { (void)r; return 0; }
int peo_ped_is_fleeing(PeoEntityRef r) { return ksim.fleeing[r.lo]; }
int mod_arrest_has_officer(uint32_t s) { return ksim.arrested[s]; }
int peo_ped_is_being_arrested(PeoEntityRef r) { return ksim.arrested[r.lo]; }
int peo_ped_in_combat_with(PeoEntityRef a, PeoEntityRef b) { (void)a; (void)b; return 0; }
int peo_ped_incapacitated(const PeoFrameCtx *c, PeoEntityRef r) { (void)c; (void)r; return 0; }
PeoEntityRef peo_ped_get_melee_target(PeoEntityRef r) { (void)r; return (PeoEntityRef){0}; }
void peo_ped_set_block_events(PeoEntityRef r, int b) { ksim.block_ev[r.lo] = b; }
void peo_ped_set_keep_task(PeoEntityRef r, int k) { ksim.keep_task[r.lo] = k; }
void peo_ped_set_flee_attr(PeoEntityRef r, int a, int e) { (void)r; (void)a; (void)e; }
void peo_ped_set_combat_attr(PeoEntityRef r, int a, int e) { (void)r; (void)a; (void)e; }
void peo_ped_set_armour(PeoEntityRef r, int a) { (void)r; (void)a; }
void peo_ped_set_accuracy(PeoEntityRef r, int a) { (void)r; (void)a; }
void peo_ped_set_combat_ability(PeoEntityRef r, int l) { (void)r; (void)l; }
void peo_ped_set_combat_range(PeoEntityRef r, int l) { (void)r; (void)l; }
void peo_ped_set_combat_movement(PeoEntityRef r, int l) { (void)r; (void)l; }
void peo_ped_set_driver_ability(PeoEntityRef r, float v) { (void)r; (void)v; }
void peo_ped_set_driver_aggr(PeoEntityRef r, float v) { (void)r; (void)v; }
int peo_task_can_issue(PeoEntityRef r) { (void)r; return 1; }
void peo_task_release_crew(PeoEntityRef r) { (void)r; }
void peo_ped_set_no_longer_needed(PeoEntityRef r) { (void)r; }
void peo_ped_register_target(PeoEntityRef a, PeoEntityRef b) {
    (void)a; (void)b;
    assert(g_kidnap.stage == KIDNAP_EXECUTE && "only execute stage may register hostile target");
}
int peo_ped_set_handcuffs(PeoEntityRef r, int en) {
    if (en) {
        ++ksim.handcuff_set_calls;
        if (ksim.reject_cuffs) return 0;
        if (ksim.ignore_cuffs) return 1;
    } else {
        ++ksim.handcuff_clear_calls;
    }
    ksim.cuffed[r.lo] = en;
    return 1;
}
int peo_ped_is_cuffed(PeoEntityRef r) {
    ++ksim.cuff_readbacks;
    return ksim.cuffed[r.lo];
}
void peo_ped_holster(PeoEntityRef r) { ksim.holstered[r.lo] = 1; }
void peo_ped_set_vulnerable_to_execution(PeoEntityRef r, int en) { ksim.exec_vuln[r.lo] = en; }

int peo_speech_play_ped_any(PeoEntityRef ped, const uint32_t *ctxs, unsigned n) {
    assert(peo_ref_valid(ped) && ctxs && n > 0U);
    if (ctxs[0] == 0x7544FF0BU) ++ksim.speech_threat_calls;
    else if (ctxs[0] == 0xF1A2F0CBU) ++ksim.speech_surrender_calls;
    else if (ctxs[0] == 0x60C3A8E7U) ++ksim.speech_whimper_calls;
    else if (ctxs[0] == 0x3780E306U) ++ksim.speech_shock_calls;
    return 1;
}

/* Only the police module may draw a search radius. */
int32_t peo_blip_add_radius(uint32_t style, PeoVec3 pos, float radius) {
    (void)style; (void)pos; (void)radius;
    ++ksim.blips;
    assert(!"kidnap should not mark people or vehicles");
    return 0;
}
int  peo_blip_exists(int32_t h) { (void)h; return 0; }
void peo_blip_remove(int32_t h) { (void)h; }
void peo_blip_add_modifier(int32_t h, uint32_t key) { (void)h; (void)key; }

uint32_t peo_ped_add_rel_group(const char *s) { return strstr(s, "CREW") ? 10U : 20U; }
void peo_ped_set_rel_between(int rel, uint32_t g1, uint32_t g2) {
    if (g1 == 10U && g2 == 20U) ksim.rel_crew_target = rel;
    if (g1 == 20U && g2 == 10U) assert(rel == 3);
}
uint32_t peo_ped_get_rel_group(PeoEntityRef r) { return ksim.rel_group[r.lo] ? ksim.rel_group[r.lo] : 1U; }
uint32_t peo_ped_get_default_rel_group(PeoEntityRef r) { (void)r; return 1U; }
void peo_ped_set_rel_group(PeoEntityRef r, uint32_t g) { ksim.rel_group[r.lo] = g; }

int peo_weapon_give_to_ped(PeoEntityRef p, uint32_t w, int ammo) {
    (void)ammo;
    assert(w != 0x29E48687U && w != 0xED6E6008U && w != 0xD39BACD9U && w != 0x1FEF3CBDU);
    ksim.weapon[p.lo] = w;
    ksim.holstered[p.lo] = 0;
    return 1;
}
int peo_ped_has_weapon(PeoEntityRef p, uint32_t w) { return ksim.weapon[p.lo] == w; }
int peo_ped_is_armed(PeoEntityRef p, int f) { (void)f; return ksim.weapon[p.lo] != 0U && !ksim.holstered[p.lo]; }
void peo_weapon_select(PeoEntityRef p, uint32_t w) { ksim.weapon[p.lo] = w; ksim.holstered[p.lo] = 0; }
void peo_weapon_give_basic_loadout(PeoEntityRef p) { ksim.weapon[p.lo] = 0x5875B5DCU; }

int peo_veh_seat_count(PeoEntityRef v) { (void)v; return ksim.veh_seats; }
int peo_veh_seat_free(PeoEntityRef v, int s) {
    (void)v;
    for (int i = 1; i < ENT_MAX; ++i) {
        if (ksim.exists[i] && ksim.in_veh[i] == ENT_VEH && ksim.seat[i] == s) return 0;
    }
    return 1;
}
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef v, int s) {
    (void)v;
    for (int i = 1; i < ENT_MAX; ++i) {
        if (ksim.exists[i] && ksim.in_veh[i] == ENT_VEH && ksim.seat[i] == s) return EREF(i);
    }
    return (PeoEntityRef){0};
}
void peo_ped_set_into_vehicle(PeoEntityRef p, PeoEntityRef v, int s) {
    if (p.lo == ksim.stalled_boarder) {
        ++ksim.forced_attempts;
        if (ksim.delayed_force) {
            ksim.pending_enter[p.lo] = (PendingEnter){1, (int)v.lo, s, ksim.now_ms + 200U};
        }
        return;
    }
    ksim.pending_enter[p.lo].active = 0;
    ksim.in_veh[p.lo] = (int)v.lo;
    ksim.seat[p.lo] = s;
    ksim.pos[p.lo] = ksim.pos[v.lo];
}
int  peo_veh_set_on_ground(PeoEntityRef v) { (void)v; return 1; }
void peo_veh_set_engine_on(PeoEntityRef v, int on) { (void)v; (void)on; }
void peo_veh_set_doors_locked(PeoEntityRef v, int st) { (void)v; ksim.doors_locked = st; }
void peo_veh_set_no_longer_needed(PeoEntityRef v) { (void)v; }
void peo_veh_delete(PeoEntityRef v) { ksim.exists[v.lo] = 0; }
void peo_ent_freeze(PeoEntityRef v, int hold) { (void)v; (void)hold; }
void peo_veh_stop_halt(PeoEntityRef v) { (void)v; }
void peo_veh_halt(PeoEntityRef v, float d, int s) {
    (void)v; (void)d; (void)s;
    if (ksim.brake_failure && g_kidnap.stage == KIDNAP_DRIVE_REMOTE) {
        ++ksim.ignored_brakes;
        return;
    }
    ksim.veh_speed = 0.0f;
}
void peo_veh_heli_ready(PeoEntityRef v) { (void)v; }

int peo_path_closest_veh_node(PeoVec3 in, PeoVec3 *out, float *hdg) {
    *out = in;
    *hdg = 0.0f;
    return 1;
}
void peo_async_veh_start(PeoAsyncVehLoad *st, uint64_t mk, PeoVec3 pos, float hdg, uint32_t now) {
    memset(st, 0, sizeof(*st));
    st->model_key = mk;
    st->pos = pos;
    st->heading_rad = hdg;
    st->stage = VEH_LOAD_WAIT_ENTITY;
    st->stage_start_ms = now;
    ksim.requested_veh_model = mk;
}
int peo_async_veh_poll(PeoAsyncVehLoad *st, uint32_t now, PeoEntityRef *out) {
    (void)now;
    ksim.exists[ENT_VEH] = 1;
    ksim.pos[ENT_VEH] = st->pos;
    *out = EREF(ENT_VEH);
    st->stage = VEH_LOAD_DONE;
    return 1;
}
void peo_async_veh_release(PeoAsyncVehLoad *st) { memset(st, 0, sizeof(*st)); }

int peo_async_ped_start(PeoAsyncPedSpawn *req, const PeoFrameCtx *ctx, uint64_t mk,
                        PeoVec3 pos, float hdg, uint8_t tag, uint8_t ex) {
    (void)ctx; (void)mk; (void)hdg; (void)tag; (void)ex;
    memset(req, 0, sizeof(*req));
    req->active = 1;
    req->pos = pos;
    return 1;
}
int peo_async_ped_poll(PeoAsyncPedSpawn *req, const PeoFrameCtx *ctx, PeoEntityRef *out_ref, void **out_ptr) {
    (void)ctx;
    int id = ksim.next_crew_id++;
    ksim.exists[id] = 1;
    ksim.pos[id] = req->pos;
    *out_ref = EREF(id);
    *out_ptr = &ksim.exists[id];
    req->active = 0;
    return 1;
}
void peo_async_ped_cancel(PeoAsyncPedSpawn *req) { memset(req, 0, sizeof(*req)); }

void peo_task_clear(PeoEntityRef p) {
    if (p.lo == ENT_TARGET) ++ksim.target_task_clears;
    else ++ksim.crew_task_clears[p.lo];
    ksim.fleeing[p.lo] = 0;
    if (ksim.grapple_active && (p.lo == ENT_TARGET || p.lo == ENT_CREW0)) {
        ++ksim.clear_during_grapple;
    }
}
void peo_task_stand_still(PeoEntityRef p, int ms) { (void)p; (void)ms; }
void peo_task_combat_ped(PeoEntityRef a, PeoEntityRef b) {
    (void)a;
    assert(g_kidnap.stage == KIDNAP_EXECUTE && b.lo == ENT_TARGET);
    ++ksim.combat_calls;
}
void peo_task_force_shoot_at_entity(PeoEntityRef ped, PeoEntityRef target, int duration_ms) {
    assert(g_kidnap.stage == KIDNAP_EXECUTE && target.lo == ENT_TARGET && duration_ms > 0);
    assert(ksim.rel_crew_target == 5);
    assert(ksim.exec_vuln[ENT_TARGET] == 1);
    assert(peo_ped_is_armed(ped, 7));
    ++ksim.force_shoot_calls;
    ++ksim.exec_hits;
    if (!ksim.target_survives && ksim.exec_hits >= 3) {
        ksim.dead[ENT_TARGET] = 1;
    }
}
void peo_task_gang_face(PeoEntityRef a, PeoEntityRef b) { (void)a; (void)b; }
void peo_task_gang_run_to(PeoEntityRef p, PeoVec3 d) { ksim.pos[p.lo] = d; }
void peo_task_gang_flight(PeoEntityRef a, PeoEntityRef b, PeoVec3 c) { (void)a; (void)b; (void)c; }
void peo_task_gang_air_fire(PeoEntityRef a, PeoEntityRef b, int c) { (void)a; (void)b; (void)c; }
void peo_task_veh_chase(PeoEntityRef a, PeoEntityRef b) { (void)a; (void)b; }
void peo_task_veh_drive_wander(PeoEntityRef a, PeoEntityRef b, float s, int st) { (void)a; (void)b; (void)s; (void)st; }

static void sync_passengers_with_veh(PeoEntityRef v) {
    for (int i = 1; i < ENT_MAX; ++i) {
        if (ksim.exists[i] && ksim.in_veh[i] == (int)v.lo) {
            ksim.pos[i] = ksim.pos[v.lo];
        }
    }
}

void peo_task_veh_drive_to_dest(PeoEntityRef p, PeoEntityRef v, PeoVec3 dest, float sp, uint32_t st) {
    (void)p; (void)sp; (void)st;
    ++ksim.drive_dest_calls;
    if (g_order.stage == GANG_KIDNAP && g_kidnap.stage == KIDNAP_DRIVE_REMOTE) {
        if (ksim.blocked_route) {
            ksim.veh_speed = 0.0f;
            return;
        }
        float d = peo_dist(ksim.pos[v.lo], dest);
        if (d > 60.0f) {
            ksim.pos[v.lo].x = (ksim.pos[v.lo].x + dest.x) * 0.5f;
            ksim.pos[v.lo].y = (ksim.pos[v.lo].y + dest.y) * 0.5f;
            ksim.veh_speed = 18.0f;
        } else {
            ksim.pos[v.lo] = dest;
            ksim.veh_speed = 8.0f;
        }
    } else {
        ksim.pos[v.lo] = (PeoVec3){ dest.x + 6.0f, dest.y, dest.z };
        ksim.veh_speed = 0.0f;
    }
    sync_passengers_with_veh(v);
}
void peo_task_leave_any_vehicle(PeoEntityRef p, int d, int f) {
    (void)d; (void)f;
    ++ksim.leave_veh_calls[p.lo];
    if (ksim.stuck_target && p.lo == ENT_TARGET) return;
    ksim.in_veh[p.lo] = 0;
    ksim.pos[p.lo] = (PeoVec3){ ksim.pos[ENT_VEH].x + 2.0f, ksim.pos[ENT_VEH].y, ksim.pos[ENT_VEH].z };
}
void peo_task_go_to_entity(PeoEntityRef p, PeoEntityRef t, int dur, float dist, float sp) {
    (void)dur; (void)dist; (void)sp;
    if (g_kidnap.stage == KIDNAP_BOARD_TARGET) {
        assert(p.lo == g_order.members[g_kidnap.enforcer_idx].ref.lo && t.lo == ENT_TARGET);
        ++ksim.escort_orders;
    }
    if (ksim.freeze_enforcer) return;
    ksim.pos[p.lo] = (PeoVec3){ ksim.pos[t.lo].x + 1.2f, ksim.pos[t.lo].y, ksim.pos[t.lo].z };
    ksim.ped_speed[p.lo] = 0.2f;
}
void peo_task_go_to_entity_aiming(PeoEntityRef p, PeoEntityRef w, PeoEntityRef a, float sp, float r) {
    (void)p; (void)w; (void)a; (void)sp; (void)r;
    ++ksim.aim_goto_calls;
}
void peo_task_follow_entity_aiming(PeoEntityRef p, PeoEntityRef f, PeoEntityRef a, int dur, float r, float sp) {
    (void)p; (void)f; (void)a; (void)dur; (void)r; (void)sp;
    ++ksim.aim_follow_calls;
}
void peo_task_hands_up(PeoEntityRef p, int dur, PeoEntityRef face) {
    (void)dur; (void)face;
    assert(p.lo == ENT_TARGET);
    ++ksim.hands_up_calls;
}
int peo_task_standing_arrest(PeoEntityRef cop, PeoEntityRef suspect) {
    assert(suspect.lo == ENT_TARGET);
    /* 验证对齐 VCPD 实机门槛：1.85m 内低速单发 1 次 */
    assert(peo_dist(ksim.pos[cop.lo], ksim.pos[suspect.lo]) <= KIDNAP_CONTACT_RADIUS);
    ++ksim.grapple_calls;
    ksim.grapple_actor = cop.lo;
    if (ksim.reject_grapple) return 0;
    if (ksim.no_pair) return 1;
    ksim.grapple_active   = 1;
    ksim.grapple_start_ms = ksim.now_ms;
    return 1;
}
PeoEntityRef peo_ped_grappler(PeoEntityRef p) {
    if (p.lo == ENT_TARGET && ksim.external_grappler) return EREF(ENT_COP1);
    return (p.lo == ENT_TARGET && ksim.grapple_active && !ksim.hide_grappler) ? EREF(ksim.grapple_actor) : (PeoEntityRef){0};
}
uint32_t peo_ped_grapple_action(PeoEntityRef p) {
    return (p.lo == ENT_TARGET && ksim.grapple_active) ? PEO_ARREST_STANDING_ACTION : 0U;
}
void peo_task_cuff_ped(PeoEntityRef p) {
    (void)p;
    ++ksim.cuff_task_calls;
}
void peo_task_uncuff_ped(PeoEntityRef p) {
    ++ksim.uncuff_calls;
    ksim.cuffed[p.lo] = 0;
}
void peo_task_enter_vehicle(PeoEntityRef p, PeoEntityRef v, int tm, int seat, float sp, int fl) {
    (void)tm; (void)sp; (void)fl;
    ++ksim.enter_veh_calls[p.lo];
    if (p.lo == ksim.stalled_boarder) return;
    if (ksim.stall_target_first_enter && p.lo == ENT_TARGET && ksim.enter_veh_calls[p.lo] == 1) {
        /* 模拟目标第一次上车卡步不动，验证 4 秒后自动补发 1 次 */
        ksim.ped_speed[p.lo] = 0.0f;
        ksim.pending_enter[p.lo].active = 0;
        return;
    }
    /* 模拟正常步行到车门并拉门坐入需 2400ms，期间保持移动速度 */
    ksim.ped_speed[p.lo] = 1.4f;
    ksim.pending_enter[p.lo] = (PendingEnter){
        .active   = 1,
        .veh_id   = (int)v.lo,
        .seat     = seat,
        .ready_ms = ksim.now_ms + 2400U
    };
}
void peo_task_veh_flee_coord(PeoEntityRef p, PeoEntityRef v, PeoVec3 from, float sp) {
    (void)p; (void)from; (void)sp;
    ++ksim.flee_calls;
    ksim.pos[v.lo].x += 80.0f;
    sync_passengers_with_veh(v);
}

static void init_world(PeoFrameCtx *ctx) {
    memset(&ksim, 0, sizeof(ksim));
    memset(&g_ctrl_page, 0, sizeof(g_ctrl_page));
    memset(ctx, 0, sizeof(*ctx));
    peo_ctrl_page_va = (uintptr_t)&g_ctrl_page;
    peo_config_set_defaults(&g_ctrl_page.cfg);
    g_ctrl_page.cfg.gang_enabled = 1;
    g_ctrl_page.cfg.gang_wave_size = 1;
    g_ctrl_page.cfg.gang_vehicle_style = 2; /* 摩托 */
    g_ctrl_page.cfg.gang_weapon_tier = 0;   /* 街头近战 */
    g_ctrl_page.cfg.gang_faction = PEO_FACTION_FINAL_CHAPTER;
    ksim.exists[ENT_PLAYER] = 1;
    ksim.exists[ENT_TARGET] = 1;
    ksim.exists[ENT_COP1]   = 1;
    ksim.exists[ENT_COP2]   = 1;
    ksim.exists[ENT_CIV1]   = 1;
    ksim.exists[ENT_CIV2]   = 1;
    ksim.pos[ENT_PLAYER] = (PeoVec3){ 0.0f, 0.0f, 0.0f };
    ksim.pos[ENT_TARGET] = (PeoVec3){ 12.0f, 0.0f, 0.0f };
    ksim.pos[ENT_COP1]   = (PeoVec3){ 165.0f, 0.0f, 0.0f };
    ksim.pos[ENT_COP2]   = (PeoVec3){ 150.0f, 15.0f, 0.0f };
    ksim.pos[ENT_CIV1]   = (PeoVec3){ 170.0f, -10.0f, 0.0f };
    ksim.pos[ENT_CIV2]   = (PeoVec3){ 160.0f, 20.0f, 0.0f };
    ksim.veh_seats = 4;
    ksim.next_crew_id = ENT_CREW0;

    ctx->player_valid = 1;
    ctx->player_ref   = EREF(ENT_PLAYER);
    ctx->player_pos   = ksim.pos[ENT_PLAYER];
    ctx->now_ms       = 1000U;
    ksim.now_ms       = 1000U;
    ctx->ped_count    = 4;
    ctx->peds[0] = (PeoPedSnap){ .ref = EREF(ENT_COP1), .pos = ksim.pos[ENT_COP1], .is_cop = 1 };
    ctx->peds[1] = (PeoPedSnap){ .ref = EREF(ENT_COP2), .pos = ksim.pos[ENT_COP2], .is_cop = 1 };
    ctx->peds[2] = (PeoPedSnap){ .ref = EREF(ENT_CIV1), .pos = ksim.pos[ENT_CIV1], .is_cop = 0 };
    ctx->peds[3] = (PeoPedSnap){ .ref = EREF(ENT_CIV2), .pos = ksim.pos[ENT_CIV2], .is_cop = 0 };
    mod_gang_hit_init();
}

static void advance_ms(PeoFrameCtx *ctx, uint32_t ms) {
    ctx->now_ms += ms;
    advance_sim_physics(ctx->now_ms);
    mod_gang_hit_tick(ctx);
    assert(!ksim.blips);
}

static void advance_tick(PeoFrameCtx *ctx) {
    advance_ms(ctx, 200U);
}

static void run_until_stage(PeoFrameCtx *ctx, uint8_t stage) {
    for (int i = 0; i < 650 && g_kidnap.stage != stage && mod_gang_hit_is_active(); ++i) {
        advance_tick(ctx);
    }
    assert(mod_gang_hit_is_active() && g_kidnap.stage == stage);
}

static void run_until_finished(PeoFrameCtx *ctx) {
    for (int i = 0; i < 650 && mod_gang_hit_is_active(); ++i) advance_tick(ctx);
    assert(!mod_gang_hit_is_active());
}

static void test_kidnap_remote_execution_and_escape(void) {
    PeoFrameCtx ctx;
    init_world(&ctx);

    assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0) == 1);
    assert(g_order.kidnap_mode == 1U && g_order.crew_size == 3U && g_order.max_waves == 1U);
    assert(ksim.rel_crew_target == 1);
    assert(g_gang_vehs[g_order.veh_spec_idx].seats >= 4U && g_gang_vehs[g_order.veh_spec_idx].style != 2U);

    int saw_drive_remote = 0;
    int saw_threaten_beg = 0;
    int saw_execute      = 0;
    int saw_escape       = 0;
    PeoVec3 picked_site  = {0};

    for (int step = 0; step < 650 && mod_gang_hit_is_active(); ++step) {
        advance_tick(&ctx);
        if (g_order.stage == GANG_KIDNAP) {
            if (g_kidnap.stage == KIDNAP_GRAPPLE) {
                assert(mod_gang_hit_phase() == PEO_GANG_PHASE_CONTROL);
                assert(!ksim.blips);
            }
            if (g_kidnap.stage == KIDNAP_DRIVE_REMOTE) {
                assert(mod_gang_hit_phase() == PEO_GANG_PHASE_TRANSPORT);
                if (saw_drive_remote) {
                    assert(!ksim.blips && ksim.in_veh[ENT_TARGET] == ENT_VEH);
                }
                saw_drive_remote = 1;
                if (g_kidnap.site_selected) picked_site = g_kidnap.site_pos;
            }
            if (g_kidnap.stage == KIDNAP_THREATEN_BEG) {
                assert(!ksim.in_veh[ENT_TARGET] && !ksim.blips);
                saw_threaten_beg = 1;
            }
            if (g_kidnap.stage == KIDNAP_EXECUTE) saw_execute = 1;
            if (g_kidnap.stage == KIDNAP_ESCAPE) {
                assert(mod_gang_hit_phase() == PEO_GANG_PHASE_LEAVING);
                assert(ksim.dead[ENT_TARGET] && !ksim.blips);
                saw_escape = 1;
            }
        }
    }

    assert(!mod_gang_hit_is_active());
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_DONE);
    assert(saw_drive_remote && saw_threaten_beg && saw_execute && saw_escape);
    /* 验证对齐 VCPD 的 3 项防坑改进：
     * 1) 站立擒抱只发 1 次且播完 4.2s 动画期间绝未被 peo_task_clear 截断；
     * 2) 用 peo_ped_set_handcuffs + peo_ped_is_cuffed 回读，不发自抵消的 peo_task_cuff_ped；
     * 3) 2.4s 步行拉门上车期间，目标仅发 1 次上车指令，3 名帮派（押送 + 逃离）各仅发 2 次，绝不刷屏卡门！ */
    assert(ksim.grapple_calls == 1 && ksim.clear_during_grapple == 0);
    assert(ksim.cuff_task_calls == 0 && ksim.handcuff_set_calls == 1 && ksim.cuff_readbacks >= 1);
    assert(ksim.enter_veh_calls[ENT_TARGET] == 1);
    assert(ksim.enter_veh_calls[ENT_CREW0] == 2);
    assert(ksim.enter_veh_calls[ENT_CREW1] == 2);
    assert(ksim.enter_veh_calls[ENT_CREW2] == 2);

    /* 验证选中的偏僻处远离东侧警员 */
    assert(peo_dist(picked_site, ksim.pos[ENT_COP1]) >= 65.0f);
    assert(peo_dist(picked_site, (PeoVec3){ 12.0f, 0.0f, 0.0f }) >= 105.0f);
    /* 验证原版威吓/求饶/啜泣/惊叫语音 */
    assert(ksim.hands_up_calls >= 2);
    assert(ksim.speech_threat_calls >= 2);
    assert(ksim.speech_surrender_calls >= 2);
    assert(ksim.speech_whimper_calls >= 2);
    assert(ksim.speech_shock_calls >= 2);
    /* 验证偏僻处下车、端枪处决击毙、保留尸体与驾车逃离 */
    assert(ksim.leave_veh_calls[ENT_TARGET] == 1);
    assert(ksim.force_shoot_calls >= 3);
    assert(ksim.flee_calls >= 1);
    assert(ksim.dead[ENT_TARGET] == 1 && ksim.exists[ENT_TARGET] == 1 && ksim.deleted[ENT_TARGET] == 0);
    assert(!ksim.blips);
    assert(ksim.rel_crew_target == 1);
    assert(strstr(ksim.last_hud, "处决"));
}

static void start_locked_drive(PeoFrameCtx *ctx) {
    assert(!mod_gang_hit_is_kidnap_target(EREF(ENT_TARGET)));
    assert(mod_gang_hit_start_kidnap(ctx, EREF(ENT_TARGET), 0) == 1);
    assert(mod_gang_hit_is_kidnap_target(EREF(ENT_TARGET)));
    PeoEntityRef other = EREF(ENT_TARGET);
    ++other.hi;
    assert(!mod_gang_hit_is_kidnap_target(other));
    run_until_stage(ctx, KIDNAP_DRIVE_REMOTE);
    advance_tick(ctx); /* 进入行驶的下一帧才真正锁车。 */
    assert(g_kidnap.doors_locked && ksim.doors_locked == 4);
    assert(ksim.in_veh[ENT_TARGET] == ENT_VEH && ksim.cuffed[ENT_TARGET]);
    assert(mod_gang_hit_is_kidnap_target(EREF(ENT_TARGET)));
}

static void test_kidnap_stalled_boarding_retries_once(void) {
    PeoFrameCtx ctx;
    init_world(&ctx);
    ksim.stall_target_first_enter = 1;
    start_locked_drive(&ctx);
    /* 首次卡步 4 秒后最多补发 1 次（合计 2 次）即可顺利上车，绝不频繁刷屏 */
    assert(ksim.enter_veh_calls[ENT_TARGET] == 2);
    mod_gang_hit_cancel_all(&ctx);
    assert(!mod_gang_hit_is_kidnap_target(EREF(ENT_TARGET)));
    assert(!mod_gang_hit_is_active());
    assert(ksim.exists[ENT_VEH] && ksim.doors_locked == 1);
    assert(ksim.uncuff_calls == 1 && ksim.cuffed[ENT_TARGET] == 0 && ksim.block_ev[ENT_TARGET] == 0);
    assert(!ksim.blips);
    assert(!ksim.blips);
    assert(ksim.exists[ENT_TARGET] == 1 && ksim.dead[ENT_TARGET] == 0);
}

static void assert_transport_aborted(void) {
    assert(!mod_gang_hit_is_active() && mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE);
    assert(!ksim.blips);
    assert(ksim.doors_locked == 1 && !ksim.cuffed[ENT_TARGET] && !ksim.block_ev[ENT_TARGET]);
    assert(!ksim.dead[ENT_TARGET] && !ksim.force_shoot_calls);
    assert(!strstr(ksim.last_hud, "订单完成"));
}

static void test_kidnap_boarding_confirmation(void) {
    for (int driver = 0; driver <= 1; ++driver) {
        for (int delayed = 0; delayed <= 1; ++delayed) {
            PeoFrameCtx ctx;
            init_world(&ctx);
            assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0) == 1);
            run_until_stage(&ctx, KIDNAP_BOARD_TARGET);
            ksim.stalled_boarder = driver ? g_order.members[g_kidnap.enforcer_idx].ref.lo : ENT_TARGET;
            ksim.delayed_force = delayed;
            for (int i = 0; i < 650 && mod_gang_hit_is_active(); ++i) {
                /* 已到车门旁但上车任务不推进。 */
                if (ksim.enter_veh_calls[ksim.stalled_boarder]) {
                    ksim.pos[ksim.stalled_boarder] = ksim.pos[ENT_VEH];
                    ksim.pos[ksim.stalled_boarder].y += 1.8f;
                }
                advance_tick(&ctx);
                if (mod_gang_hit_phase() == PEO_GANG_PHASE_TRANSPORT) break;
                assert(ksim.doors_locked != 4);
            }
            assert(ksim.enter_veh_calls[ksim.stalled_boarder] && ksim.forced_attempts == 1);
            if (!delayed) {
                assert_transport_aborted();
                continue;
            }
            /* 强制入座只会在下一帧生效，不能发出请求就切到押送。 */
            assert(mod_gang_hit_phase() == PEO_GANG_PHASE_TRANSPORT);
            assert(ksim.in_veh[ENT_TARGET] == ENT_VEH);
            assert(peo_veh_ped_in_seat(EREF(ENT_VEH), -1).lo == g_order.members[g_kidnap.enforcer_idx].ref.lo);
            mod_gang_hit_cancel_all(&ctx);
        }
    }

    /* 目标卡在远处，不能把空座当作将人从街上直接送进车里的许可。 */
    PeoFrameCtx ctx;
    init_world(&ctx);
    assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
    run_until_stage(&ctx, KIDNAP_BOARD_TARGET);
    ksim.stalled_boarder = ENT_TARGET;
    ksim.pos[ENT_TARGET].x = ksim.pos[ENT_VEH].x + 25.f;
    run_until_finished(&ctx);
    assert(!ksim.forced_attempts && !ksim.in_veh[ENT_TARGET]);
    assert_transport_aborted();
}

static void test_kidnap_transport_failures(void) {
    for (int lost = 0; lost <= 1; ++lost) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        ksim.blocked_route = !lost;
        start_locked_drive(&ctx);
        PeoVec3 origin = ksim.pos[ENT_VEH];
        if (lost) ksim.in_veh[ENT_TARGET] = 0;
        /* 允许短暂回读延迟，堵车则覆盖完整 30 秒行驶期限。 */
        int ticks = lost ? 25 : 155;
        for (int i = 0; i < ticks && mod_gang_hit_is_active(); ++i) {
            advance_tick(&ctx);
            assert(mod_gang_hit_phase() != PEO_GANG_PHASE_ON_SITE);
            assert(!strstr(ksim.last_hud, "已抵"));
        }
        if (!lost) assert(peo_dist(origin, ksim.pos[ENT_VEH]) == 0.0f);
        assert_transport_aborted();
    }

    /* 换成其他乘客驾驶时，不能将行车任务发给陌生人。 */
    PeoFrameCtx ctx;
    init_world(&ctx);
    start_locked_drive(&ctx);
    int driver = peo_veh_ped_in_seat(EREF(ENT_VEH), -1).lo;
    ksim.in_veh[driver] = 0;
    peo_ped_set_into_vehicle(EREF(ENT_CIV1), EREF(ENT_VEH), -1);
    advance_tick(&ctx);
    assert_transport_aborted();
}

static void test_kidnap_stall_then_resume(void) {
    PeoFrameCtx ctx;
    init_world(&ctx);
    start_locked_drive(&ctx);
    /* 首次行驶已经离开起点 65 米，停车超过 5.5 秒仍不算抵达。 */
    assert(peo_dist(ksim.pos[ENT_VEH], g_kidnap.origin_pos) >= 65.0f);
    assert(peo_dist(ksim.pos[ENT_VEH], g_kidnap.site_pos) > 18.0f);
    ksim.blocked_route = 1;
    ksim.veh_speed = 0.0f;
    for (int i = 0; i < 35; ++i) {
        advance_tick(&ctx);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_TRANSPORT);
    }
    ksim.blocked_route = 0;
    for (int i = 0; i < 60 && !g_kidnap.braking; ++i) advance_tick(&ctx);
    assert(g_kidnap.braking);
    /* 刹车后滑出目的地，需要再次靠近，不能原地转入下车。 */
    ksim.pos[ENT_VEH].x += 30.0f;
    sync_passengers_with_veh(EREF(ENT_VEH));
    advance_tick(&ctx);
    assert(mod_gang_hit_phase() == PEO_GANG_PHASE_TRANSPORT && ksim.doors_locked == 4);
    run_until_stage(&ctx, KIDNAP_UNLOAD_SITE);
    assert(peo_dist(ksim.pos[ENT_VEH], g_kidnap.site_pos) <= 18.0f);
    assert(ksim.veh_speed <= 2.0f && ksim.doors_locked == 1);
    mod_gang_hit_cancel_all(&ctx);
}

static void test_kidnap_escape_driver(void) {
    for (int delayed = 0; delayed <= 1; ++delayed) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        start_locked_drive(&ctx);
        run_until_stage(&ctx, KIDNAP_ESCAPE);
        ksim.stalled_boarder = g_order.members[g_kidnap.enforcer_idx].ref.lo;
        ksim.delayed_force = delayed;
        for (int i = 0; i < 400 && mod_gang_hit_is_active(); ++i) {
            advance_tick(&ctx);
            if (g_kidnap.escape_driving)
                assert(peo_veh_ped_in_seat(EREF(ENT_VEH), -1).lo == ksim.stalled_boarder);
        }
        assert(!mod_gang_hit_is_active() && !ksim.blips);
        assert(ksim.forced_attempts == 1 && (ksim.flee_calls > 0) == delayed);
    }
}

static void test_kidnap_brake_and_unload_failures(void) {
    PeoFrameCtx ctx;
    init_world(&ctx);
    ksim.brake_failure = 1;
    start_locked_drive(&ctx);
    for (int i = 0; i < 180 && mod_gang_hit_is_active(); ++i) {
        advance_tick(&ctx);
        assert(mod_gang_hit_phase() != PEO_GANG_PHASE_ON_SITE);
        assert(!strstr(ksim.last_hud, "已抵"));
    }
    assert(ksim.ignored_brakes && ksim.veh_speed == 8.0f);
    assert(!ksim.leave_veh_calls[ENT_TARGET]);
    assert_transport_aborted();

    init_world(&ctx);
    ksim.stuck_target = 1;
    start_locked_drive(&ctx);
    run_until_stage(&ctx, KIDNAP_UNLOAD_SITE);
    uint32_t start = ctx.now_ms;
    while (ctx.now_ms - start < 9000U && mod_gang_hit_is_active()) {
        advance_tick(&ctx);
        assert(!mod_gang_hit_is_active() || g_kidnap.stage == KIDNAP_UNLOAD_SITE);
    }
    assert(ksim.leave_veh_calls[ENT_TARGET] >= 2 && ksim.in_veh[ENT_TARGET] == ENT_VEH);
    assert(!ksim.exec_vuln[ENT_TARGET]);
    assert_transport_aborted();
}

static void test_kidnap_drive_interrupted(void) {
    PeoFrameCtx ctx;
    init_world(&ctx);
    start_locked_drive(&ctx);
    ctx.mission_suspended = 1;
    advance_tick(&ctx);
    assert(!mod_gang_hit_is_active() && ksim.doors_locked == 1);
    assert(!ksim.blips && !ksim.cuffed[ENT_TARGET] && !ksim.block_ev[ENT_TARGET]);

    init_world(&ctx);
    start_locked_drive(&ctx);
    ksim.arrest_session = 1;
    advance_tick(&ctx);
    assert(!mod_gang_hit_is_active() && ksim.doors_locked == 1);
    assert(!ksim.blips && !ksim.block_ev[ENT_TARGET]);
    assert(ksim.cuffed[ENT_TARGET] && !ksim.uncuff_calls && !ksim.handcuff_clear_calls);
    assert(!ksim.target_task_clears);
}

static void assert_control_aborted(void) {
    assert(!mod_gang_hit_is_active() && mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE);
    assert(!ksim.keep_task[ENT_TARGET] && !ksim.block_ev[ENT_TARGET] && !ksim.cuffed[ENT_TARGET]);
    assert(ksim.rel_group[ENT_TARGET] == 1 && !ksim.blips && ksim.doors_locked != 4);
    assert(!ksim.enter_veh_calls[ENT_TARGET] && !ksim.force_shoot_calls);
    assert(strstr(ksim.last_hud, "行动中止"));
}

static void test_kidnap_approach_failures(void) {
    for (int mode = 0; mode < 3; ++mode) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
        run_until_stage(&ctx, mode == 2 ? KIDNAP_GRAPPLE : KIDNAP_APPROACH);
        if (mode == 0) {
            ksim.exists[ENT_ORIGINAL_CAR] = 1;
            ksim.in_veh[ENT_TARGET] = ENT_ORIGINAL_CAR;
            ksim.stuck_target = 1;
        } else {
            /* 到场就被挡住，或已走近却在发出擒抱请求前丢失目标。 */
            ksim.freeze_enforcer = 1;
            for (int actor = ENT_CREW0; actor <= ENT_CREW2; ++actor) {
                ksim.pos[actor] = ksim.pos[ENT_TARGET];
                ksim.pos[actor].x += 25.0f;
            }
        }
        uint32_t start = ctx.now_ms;
        uint32_t limit = mode == 2 ? 7500U : 11000U;
        while (ctx.now_ms - start < limit && mod_gang_hit_is_active()) advance_tick(&ctx);
        assert_control_aborted();
        assert(!ksim.grapple_calls && !ksim.handcuff_set_calls);
        if (mode == 0) assert(ksim.leave_veh_calls[ENT_TARGET] == 2 && ksim.in_veh[ENT_TARGET] == ENT_ORIGINAL_CAR);
    }
}

static void test_kidnap_grapple_failures(void) {
    /* Never pair an armed actor on the first control tick. */
    {
        PeoFrameCtx ctx;
        init_world(&ctx);
        assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
        run_until_stage(&ctx, KIDNAP_GRAPPLE);
        ksim.holstered[ENT_CREW0] = 0;
        ksim.weapon[ENT_CREW0] = 2;
        advance_tick(&ctx);
        assert(!ksim.grapple_calls && !ksim.aim_follow_calls && ksim.holstered[ENT_CREW0]);
        advance_tick(&ctx);
        assert(ksim.grapple_calls == 1);
        ksim.stale_action = 1;
        run_until_finished(&ctx);
        assert(!ksim.handcuff_set_calls && !ksim.clear_during_grapple);
    }
    for (int reject = 0; reject <= 1; ++reject) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
        run_until_stage(&ctx, KIDNAP_GRAPPLE);
        ksim.reject_grapple = reject;
        ksim.hide_grappler = !reject; /* 有动作值但没有本单执行人配对。 */
        advance_tick(&ctx);
        /* 单独出现动作值或请求被拒，且始终没有看守到场掩护。 */
        ksim.pos[ENT_CREW1].x = ksim.pos[ENT_CREW2].x = 80.f;
        run_until_finished(&ctx);
        assert_control_aborted();
        assert(ksim.grapple_calls == 1 && !ksim.handcuff_set_calls);
    }

    for (int after_write = 0; after_write <= 1; ++after_write) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
        run_until_stage(&ctx, KIDNAP_GRAPPLE);
        advance_tick(&ctx);
        advance_tick(&ctx);
        assert(g_kidnap.grapple_paired);
        if (after_write) {
            for (int i = 0; i < 35 && !ksim.handcuff_set_calls; ++i) advance_tick(&ctx);
            assert(ksim.cuffed[ENT_TARGET]);
        }
        ksim.pos[ENT_TARGET].x += 25.0f;
        advance_tick(&ctx);
        assert_control_aborted();
        assert(ksim.handcuff_set_calls == after_write && ksim.uncuff_calls == after_write);
    }
}

static void start_guarded_hold(PeoFrameCtx *ctx, int rejected) {
    init_world(ctx);
    ksim.reject_grapple = rejected;
    ksim.no_pair = !rejected;
    assert(mod_gang_hit_start_kidnap(ctx, EREF(ENT_TARGET), 0));
    run_until_stage(ctx, KIDNAP_GRAPPLE);
    ksim.pos[ENT_CREW1] = ksim.pos[ENT_CREW2] = ksim.pos[ENT_TARGET];
    ksim.pos[ENT_CREW1].y += 3.f;
    ksim.pos[ENT_CREW2].y -= 4.f;
    advance_tick(ctx);
    assert(ksim.grapple_calls == 1 && !g_kidnap.grapple_paired);
    if (!rejected) {
        for (int i = 0; i < 10; ++i) advance_tick(ctx);
        assert(!g_kidnap.guarded_hold && !ksim.handcuff_set_calls);
    }
    advance_tick(ctx);
    assert(g_kidnap.guarded_hold && g_kidnap.holding && !ksim.handcuff_set_calls);
}

static void test_kidnap_guarded_hold(void) {
    PeoFrameCtx ctx;
    for (int rejected = 0; rejected <= 1; ++rejected) {
        start_guarded_hold(&ctx, rejected);
        for (int i = 0; i < 5; ++i) advance_tick(&ctx);
        assert(!ksim.handcuff_set_calls);
        /* 打断控制后，恢复视线或跨长帧也不能沿用旧计时。 */
        ksim.no_los = 1;
        advance_tick(&ctx);
        assert(!g_kidnap.holding && !ksim.handcuff_set_calls);
        ksim.no_los = 0;
        advance_tick(&ctx);
        advance_ms(&ctx, 1300U);
        assert(g_kidnap.holding && !ksim.handcuff_set_calls);
        run_until_stage(&ctx, KIDNAP_BOARD_TARGET);
        assert(!g_kidnap.grapple_paired && ksim.grapple_calls == 1 && ksim.handcuff_set_calls == 1);
        assert(ksim.cuffed[ENT_TARGET] && g_kidnap.target_cuffed && !ksim.force_shoot_calls);
        run_until_stage(&ctx, KIDNAP_DRIVE_REMOTE);
        assert(ksim.escort_orders && !ksim.forced_attempts && ksim.in_veh[ENT_TARGET] == ENT_VEH);
        mod_gang_hit_cancel_all(&ctx);
        assert(!ksim.cuffed[ENT_TARGET] && !ksim.keep_task[ENT_TARGET] && !ksim.block_ev[ENT_TARGET]);
    }
    for (int mode = 0; mode < 5; ++mode) {
        start_guarded_hold(&ctx, 0);
        if (mode == 0) ksim.no_los = 1;
        if (mode == 1) ksim.ped_speed[ENT_TARGET] = 2.2f;
        if (mode == 2) ksim.external_grappler = 1;
        if (mode == 3) ksim.arrested[ENT_TARGET] = 1;
        if (mode == 4) ksim.pos[ENT_TARGET].x += 20.f;
        run_until_finished(&ctx);
        assert_control_aborted();
        assert(!ksim.handcuff_set_calls);
        if (mode == 2 || mode == 3) assert(!ksim.target_task_clears);
    }

    /* 即使枪手就在身旁，只有动作值一直为真也不能接管目标或清除动作。 */
    init_world(&ctx);
    assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
    run_until_stage(&ctx, KIDNAP_GRAPPLE);
    ksim.pos[ENT_CREW1] = ksim.pos[ENT_TARGET];
    ksim.pos[ENT_CREW1].y += 3.f;
    ksim.stale_action = ksim.hide_grappler = 1;
    run_until_finished(&ctx);
    assert_control_aborted();
    assert(!ksim.target_task_clears && !ksim.handcuff_set_calls);
}

static void test_kidnap_roles(void) {
    PeoFrameCtx ctx;
    init_world(&ctx);
    assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
    run_until_stage(&ctx, KIDNAP_APPROACH);
    ksim.fleeing[ENT_TARGET] = ksim.fleeing[ENT_CREW0] = ksim.fleeing[ENT_CREW1] = 1;
    advance_tick(&ctx);
    assert(!ksim.fleeing[ENT_TARGET] && !ksim.fleeing[ENT_CREW0] && !ksim.fleeing[ENT_CREW1]);
    assert(ksim.hands_up_calls && ksim.aim_goto_calls == 2 && !ksim.combat_calls);
    run_until_stage(&ctx, KIDNAP_GRAPPLE);
    ksim.arrested[ENT_CREW0] = 1;
    int clears = ksim.crew_task_clears[ENT_CREW0];
    run_until_stage(&ctx, KIDNAP_BOARD_TARGET);
    assert(!ksim.grapple_calls && ksim.crew_task_clears[ENT_CREW0] == clears);
    assert(ksim.handcuff_set_calls == 1 && g_kidnap.guarded_hold);
    mod_gang_hit_cancel_all(&ctx);

    init_world(&ctx);
    assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
    run_until_stage(&ctx, KIDNAP_APPROACH);
    ksim.freeze_enforcer = 1;
    ksim.pos[ENT_CREW0].x = 60.f;
    ksim.pos[ENT_CREW1] = ksim.pos[ENT_TARGET];
    ksim.pos[ENT_CREW1].y += 1.3f;
    run_until_stage(&ctx, KIDNAP_BOARD_TARGET);
    assert(ksim.grapple_actor == ENT_CREW1 && ksim.grapple_calls == 1);
    mod_gang_hit_cancel_all(&ctx);
}

static void test_kidnap_delayed_contact(void) {
    PeoFrameCtx ctx;
    init_world(&ctx);
    assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0));
    run_until_stage(&ctx, KIDNAP_APPROACH);
    ksim.freeze_enforcer = 1;
    ksim.pos[ENT_TARGET].x += 25.0f;
    for (int i = 0; i < 44; ++i) advance_tick(&ctx);
    assert(g_kidnap.stage == KIDNAP_APPROACH && !ksim.grapple_calls);
    ksim.freeze_enforcer = 0;
    run_until_stage(&ctx, KIDNAP_GRAPPLE);
    ksim.hide_grappler = 1;
    for (int i = 0; i < 10; ++i) advance_tick(&ctx);
    assert(!g_kidnap.grapple_paired && !ksim.handcuff_set_calls);
    ksim.hide_grappler = 0;
    run_until_stage(&ctx, KIDNAP_BOARD_TARGET);
    assert(ksim.grapple_calls == 1 && ksim.handcuff_set_calls == 1 && ksim.cuffed[ENT_TARGET]);
    mod_gang_hit_cancel_all(&ctx);
}

static void test_kidnap_cuff_failures(void) {
    for (int rejected = 0; rejected <= 1; ++rejected) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        ksim.reject_cuffs = rejected;
        ksim.ignore_cuffs = !rejected;
        assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0) == 1);
        run_until_stage(&ctx, KIDNAP_GRAPPLE);
        for (int i = 0; i < 100 && !ksim.handcuff_set_calls; ++i) advance_tick(&ctx);
        assert(ksim.handcuff_set_calls == 1 && !g_kidnap.target_cuffed);
        if (!rejected) {
            assert(g_kidnap.cuff_requested && mod_gang_hit_is_active());
            for (int i = 0; i < 5; ++i) advance_tick(&ctx);
            assert(g_kidnap.stage == KIDNAP_GRAPPLE);
            advance_tick(&ctx);
        }
        assert(!mod_gang_hit_is_active() && mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE);
        assert(!ksim.uncuff_calls && !ksim.handcuff_clear_calls && !ksim.block_ev[ENT_TARGET]);
        assert(!ksim.enter_veh_calls[ENT_TARGET] && !ksim.blips);
        assert(strstr(ksim.last_hud, "上铐"));
    }
}

static void test_kidnap_external_control(void) {
    for (int grapple = 0; grapple <= 1; ++grapple) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0) == 1);
        run_until_stage(&ctx, KIDNAP_GRAPPLE);
        ksim.external_grappler = grapple;
        ksim.cuffed[ENT_TARGET] = !grapple;
        advance_tick(&ctx);
        assert(!mod_gang_hit_is_active() && !ksim.handcuff_set_calls);
        assert(ksim.cuffed[ENT_TARGET] == !grapple && !ksim.uncuff_calls && !ksim.handcuff_clear_calls);
        assert(!ksim.target_task_clears && !ksim.block_ev[ENT_TARGET]);
    }
}

static void test_kidnap_timeout_is_not_success(void) {
    for (int lose_vehicle = 0; lose_vehicle <= 1; ++lose_vehicle) {
        PeoFrameCtx ctx;
        init_world(&ctx);
        ksim.target_survives = 1;
        assert(mod_gang_hit_start_kidnap(&ctx, EREF(ENT_TARGET), 0) == 1);
        run_until_stage(&ctx, KIDNAP_ESCAPE);
        assert(ksim.force_shoot_calls && !ksim.dead[ENT_TARGET] && !g_kidnap.target_executed);
        assert(!ksim.cuffed[ENT_TARGET] && !ksim.block_ev[ENT_TARGET] && !ksim.exec_vuln[ENT_TARGET]);
        if (lose_vehicle) ksim.exists[ENT_VEH] = 0;
        run_until_finished(&ctx);
        assert(lose_vehicle || ksim.flee_calls);
        assert(mod_gang_hit_phase() == PEO_GANG_PHASE_IDLE && !ksim.blips);
        assert(strstr(ksim.last_hud, "未完成") && !strstr(ksim.last_hud, "已被处决"));
    }
}

int main(void) {
    test_kidnap_remote_execution_and_escape();
    test_kidnap_stalled_boarding_retries_once();
    test_kidnap_boarding_confirmation();
    test_kidnap_transport_failures();
    test_kidnap_stall_then_resume();
    test_kidnap_escape_driver();
    test_kidnap_brake_and_unload_failures();
    test_kidnap_drive_interrupted();
    test_kidnap_approach_failures();
    test_kidnap_grapple_failures();
    test_kidnap_guarded_hold();
    test_kidnap_roles();
    test_kidnap_delayed_contact();
    test_kidnap_cuff_failures();
    test_kidnap_external_control();
    test_kidnap_timeout_is_not_success();
    puts("PASS GangKidnap pairing, guarded hold, crew relief, custody handoff, seat confirmation, interrupted drives, braking, unloading, locks and cleanup");
    return 0;
}
