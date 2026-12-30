/* 真实警员接管与原生角色切换镜头状态机
 * 1) 全程使用 GTA VI 原生角色切换镜头 (START_PLAYER_SWITCH)，废除自编脚本镜头；
 * 2) 下岗切回当前游戏阶段的安全屋 (实时读取安全屋 Blip 坐标)；
 * 3) 切入驾车警员时彻底清除 AI 巡逻驾驶任务并解锁车门，完整交还车辆操控与下车权；
 * 4) 保留真实警员原生关系组 (COP/原组) 与 LawComponent，禁止改为普通玩家关系组；
 * 5) 上岗与阵亡续接严格从全 Ped 对象池挑选真实原生警员，无现成警员时流式聚焦最近警局等待引擎刷出，绝不原地刷假警员。 */
#include "duty_takeover.h"
#include "duty_dispatch.h"
#include "bodycam_badges.h"
#include "peo_phone.h"

/* 解除 NPC 转为玩家控制时的引擎行为禁制位（对齐 LPDFR 实测经验） */
static const int g_unlock_config_flags[4] = { 25, 131, 197, 724 };

#define DT_DYING_HOLD_MS        550U
#define DT_FIND_TIMEOUT_MS      6500U
#define DT_SWITCH_TIMEOUT_MS    9000U
#define DT_FIND_POLL_MS         250U
#define DT_STATION_ROTATE_MS    2100U
#define DT_PATROL_HP_DEFAULT    118
#define DT_PATROL_HP_CAP        140
#define DT_SWAT_HP_DEFAULT      158
#define DT_SWAT_HP_CAP          178
#define DT_AI_DEFENSE_NPC       0.35f
#define PEO_REL_COP             (peo_joaat("COP"))

typedef struct TakeoverState {
    DutyTakeoverStage stage;
    int      agency;
    int      role;
    uint8_t  exiting;          /* 1=正在切回原主角下岗 */
    uint8_t  respawning;       /* 1=阵亡自动切新警员 */
    uint8_t  swapped;          /* 本次切镜是否已完成 CHANGE_PLAYER_PED */
    uint8_t  has_origin;       /* 已保存原主角档案 */
    uint8_t  origin_hidden;    /* 原主角当前处于冻结隐身保护态 */
    uint8_t  has_target_pos;
    uint8_t  handoff_pending;
    uint8_t  started_pending;
    uint8_t  respawned_pending;
    uint8_t  exited_pending;
    uint8_t  switch_started;   /* 已下发原生角色切换 */
    uint8_t  station_idx;      /* 当前流式寻警轮换的警局索引 */

    /* 原主角完整档案 */
    PeoEntityRef orig_ref;
    uint32_t     orig_slot;
    PeoVec3      orig_pos;
    PeoVec3      exit_pos;
    float        orig_heading;
    int          orig_max_hp;
    int          orig_hp;
    uint32_t     orig_rel_group;
    uint32_t     orig_personality;
    uint32_t     orig_brawling;
    uint32_t     orig_interact;

    /* 当前操控的真实警员档案 */
    PeoEntityRef cop_ref;
    uint32_t     cop_slot;
    uint32_t     cop_orig_rel;
    int          cop_max_hp;
    int          cop_min_hp;
    uint32_t     officer_seq;

    /* 本次切换的待接管目标与排除的已阵亡警员 */
    PeoEntityRef target_ref;
    uint32_t     target_slot;
    PeoVec3      target_pos;
    PeoEntityRef dead_ref;
    uint32_t     dead_slot;

    uint32_t     stage_ms;
    uint32_t     find_start_ms;
    uint32_t     find_poll_ms;
    uint32_t     station_ms;
    uint32_t     hp_guard_ms;
} TakeoverState;

static TakeoverState st;

static void stop_native_switch_if_needed(void) {
    if (st.switch_started || peo_player_switch_in_progress()) {
        peo_player_switch_stop();
    }
    st.switch_started = 0;
    peo_takeover_set_switch_guard(0);
}

static void save_origin_protagonist(const PeoFrameCtx *ctx) {
    if (st.has_origin || !ctx || !ctx->player_valid || !peo_ref_valid(ctx->player_ref)) return;
    PeoEntityRef p = ctx->player_ref;
    st.orig_ref         = p;
    st.orig_slot        = ctx->player_ptr ? peo_entity_slot(ctx->player_ptr) : 0U;
    st.orig_pos         = ctx->player_pos;
    st.exit_pos         = ctx->player_pos;
    st.orig_heading     = peo_ent_heading(p);
    st.orig_max_hp      = peo_ped_get_max_health(p);
    st.orig_hp          = peo_ent_get_health(p);
    if (st.orig_max_hp < 150 || st.orig_max_hp > 1000) st.orig_max_hp = 200;
    if (st.orig_hp < 50 || st.orig_hp > st.orig_max_hp) st.orig_hp = st.orig_max_hp;
    st.orig_rel_group   = peo_ped_get_rel_group(p);
    if (!st.orig_rel_group) st.orig_rel_group = PEO_REL_PLAYER;
    st.orig_personality = peo_ped_get_personality(p);
    st.orig_brawling    = peo_ped_get_brawling_style(p);
    st.orig_interact    = peo_ped_get_interact_personality(p);
    st.has_origin       = 1;
}

static void hide_origin_protagonist(void) {
    if (!st.has_origin || st.origin_hidden || !peo_ref_valid(st.orig_ref)) return;
    if (!peo_ent_exists(st.orig_ref)) return;
    st.orig_pos = peo_ent_coords(st.orig_ref);
    peo_ent_set_mission(st.orig_ref, 1);
    peo_ent_set_invincible(st.orig_ref, 1);
    peo_ent_freeze(st.orig_ref, 1);
    peo_ent_set_collision(st.orig_ref, 0);
    peo_ent_set_visible(st.orig_ref, 0);
    peo_ped_set_block_events(st.orig_ref, 1);
    st.origin_hidden = 1;
}

static void restore_origin_protagonist(int keep_invincible) {
    if (!st.has_origin || !peo_ref_valid(st.orig_ref)) return;
    if (peo_ent_exists(st.orig_ref)) {
        peo_ent_set_visible(st.orig_ref, 1);
        peo_ent_set_collision(st.orig_ref, 1);
        peo_ent_freeze(st.orig_ref, 0);
        peo_ent_set_invincible(st.orig_ref, keep_invincible ? 1 : 0);
        peo_ped_set_block_events(st.orig_ref, 0);
        if (!keep_invincible) peo_ent_set_mission(st.orig_ref, 0);
    }
    st.origin_hidden = 0;
}

static void release_previous_cop(PeoEntityRef cop, uint32_t orig_rel, int died) {
    if (!peo_ref_valid(cop) || !peo_ent_exists(cop)) return;
    if (!died) {
        uint32_t rel = orig_rel ? orig_rel : peo_ped_get_default_rel_group(cop);
        if (rel && rel != PEO_REL_PLAYER) peo_ped_set_rel_group(cop, rel);
        peo_ped_set_rel_group_affects_wanted(rel ? rel : PEO_REL_COP, 1);
        peo_ped_set_health_recharge_mult(cop, 1.0f);
    }
    peo_ent_set_mission(cop, 0);
    peo_ped_set_no_longer_needed(cop);
}

static int compute_npc_health_cap(PeoEntityRef target, int role) {
    int native_max = peo_ped_get_max_health(target);
    int cap = (role == DUTY_ROLE_SWAT) ? DT_SWAT_HP_CAP : DT_PATROL_HP_CAP;
    int def = (role == DUTY_ROLE_SWAT) ? DT_SWAT_HP_DEFAULT : DT_PATROL_HP_DEFAULT;
    if (native_max >= 80 && native_max <= cap) return native_max;
    if (native_max > cap) return cap;
    return def;
}

static void apply_npc_health_profile(PeoEntityRef ped, int max_hp, int reset_full) {
    if (!peo_ref_valid(ped) || !peo_ent_exists(ped)) return;
    peo_ped_set_max_health(ped, max_hp);
    peo_ent_set_max_health(ped, max_hp);
    if (reset_full) {
        peo_ent_set_health(ped, max_hp);
        peo_ped_set_armour(ped, st.role == DUTY_ROLE_SWAT ? 30 : 0);
        st.cop_min_hp = max_hp;
    } else {
        int cur = peo_ent_get_health(ped);
        if (cur > st.cop_min_hp && st.cop_min_hp > 0) {
            peo_ent_set_health(ped, st.cop_min_hp);
        } else if (cur > max_hp) {
            peo_ent_set_health(ped, max_hp);
            st.cop_min_hp = max_hp;
        } else if (cur > 0 && cur < st.cop_min_hp) {
            st.cop_min_hp = cur;
        }
    }
    peo_player_set_health_recharge_mult(0.0f);
    peo_ped_set_health_recharge_mult(ped, 0.0f);
    peo_player_set_ai_defense_mult(DT_AI_DEFENSE_NPC);
}

static void unlock_cop_player_controls(PeoEntityRef target, uint32_t cop_orig_rel) {
    peo_ped_clear_walk_style(target);
    if (st.orig_personality) peo_ped_set_personality(target, st.orig_personality);
    if (st.orig_brawling) peo_ped_set_brawling_style(target, st.orig_brawling);
    if (st.orig_interact) peo_ped_set_interact_personality(target, st.orig_interact);
    for (unsigned i = 0; i < 4U; ++i)
        peo_ped_set_config_flag(target, g_unlock_config_flags[i], 0);
    /* 保留真实警员的原生关系组 (COP/原始执法组)，绝不改为普通玩家关系组，
     * 使街面 NPC、帮派与同事将玩家视作真实警员，并保持对无辜平民的正常约束 */
    uint32_t keep_rel = (cop_orig_rel && cop_orig_rel != PEO_REL_PLAYER) ? cop_orig_rel : PEO_REL_COP;
    peo_ped_set_rel_group(target, keep_rel);
    peo_ped_set_rel_group_affects_wanted(keep_rel, 0);
    peo_player_set_max_wanted(0);
    peo_player_set_police_ignore(target, 1);
    peo_player_clear_wanted(target);
    peo_ped_set_block_events(target, 0);
    peo_ent_set_invincible(target, 0);
    if (!peo_ped_is_armed(target, 7)) peo_weapon_give_basic_loadout(target);
}

static int find_real_officer(const PeoFrameCtx *ctx, PeoVec3 anchor,
                             PeoEntityRef *out_ref, uint32_t *out_slot, PeoVec3 *out_pos) {
    return peo_find_real_officer_in_pool(ctx, anchor, st.orig_ref, st.dead_ref, st.dead_slot,
                                         st.agency, out_ref, out_slot, out_pos);
}

static void start_native_switch(PeoEntityRef from_ped, PeoEntityRef to_ped, PeoVec3 dest_pos, uint32_t now_ms) {
    peo_takeover_set_switch_guard(1);
    peo_streaming_set_focus_pos(dest_pos, (PeoVec3){0.0f, 0.0f, 0.0f});
    peo_player_switch_start(from_ped, to_ped, 0U);
    st.target_pos = dest_pos;
    st.has_target_pos = 1;
    st.switch_started = 1;
    st.swapped = 0;
    st.stage = DT_NATIVE_SWITCH;
    st.stage_ms = now_ms;
}

static void enter_finding_real_cop(const PeoFrameCtx *ctx, PeoVec3 anchor) {
    st.stage = DT_FINDING_REAL_COP;
    st.find_start_ms = ctx->now_ms;
    st.find_poll_ms = ctx->now_ms;
    st.station_ms = ctx->now_ms;
    st.station_idx = 0;
    PeoVec3 station_pos = anchor;
    if (duty_station_nearest_pos(anchor, 0, &station_pos)) {
        peo_streaming_set_focus_pos(station_pos, (PeoVec3){0.0f, 0.0f, 0.0f});
        peo_logf("[Takeover] 全池暂无现成真实警员，流式聚焦最近警局等待引擎原生生成 pos=(%.1f,%.1f,%.1f)",
                 (double)station_pos.x, (double)station_pos.y, (double)station_pos.z);
    }
}

static int perform_swap_to_cop(PeoFrameCtx *ctx) {
    if (!peo_ref_valid(st.target_ref) || !peo_ent_exists(st.target_ref) ||
        peo_ent_is_dead(st.target_ref)) return 0;

    int is_first_shift = !st.respawning && !peo_ref_valid(st.cop_ref);
    if (is_first_shift) {
        save_origin_protagonist(ctx);
        hide_origin_protagonist();
    } else if (peo_ref_valid(st.cop_ref)) {
        release_previous_cop(st.cop_ref, st.cop_orig_rel, st.respawning);
    }

    PeoEntityRef target = st.target_ref;
    uint32_t cop_rel = peo_ped_get_rel_group(target);
    int npc_max_hp = compute_npc_health_cap(target, st.role);

    /* 换人前记录目标警员是否在车内以及原座位与同车司机，并提前清除 AI 任务（避免换人后被玩家本体策略拦截） */
    int in_veh = peo_ped_is_in_any_vehicle(target);
    PeoEntityRef car = in_veh ? peo_ped_get_vehicle(target) : (PeoEntityRef){0};
    PeoEntityRef orig_driver = {0};
    int orig_seat = -1;
    if (in_veh && peo_ref_valid(car) && peo_ent_exists(car)) {
        int seats = peo_veh_seat_count(car);
        if (seats < 2 || seats > 16) seats = 4;
        for (int s = -1; s < seats - 1; ++s) {
            if (peo_ref_equal(peo_veh_ped_in_seat(car, s), target)) {
                orig_seat = s;
                break;
            }
        }
        if (orig_seat != -1) {
            PeoEntityRef driver = peo_veh_ped_in_seat(car, -1);
            if (peo_ref_valid(driver) && !peo_ref_equal(driver, target) && peo_ent_exists(driver)) {
                orig_driver = driver;
                if (peo_task_can_issue(driver)) peo_task_clear_immediately(driver);
            }
        }
    }
    if (peo_task_can_issue(target)) peo_task_clear_immediately(target);

    if (!peo_player_change_ped(target, 0)) {
        peo_logf("[Takeover] CHANGE_PLAYER_PED 失败 ref=%llX/%llX",
                 (unsigned long long)target.lo, (unsigned long long)target.hi);
        if (is_first_shift) restore_origin_protagonist(0);
        return 0;
    }

    st.cop_ref = target;
    void *ptr = peo_resolve_entity_ref(&target);
    st.cop_slot = ptr ? peo_entity_slot(ptr) : st.target_slot;
    st.cop_orig_rel = cop_rel;
    st.cop_max_hp = npc_max_hp;
    st.officer_seq++;

    /* 若在警车内，解除驻车制动、将原主驾移至副驾、玩家坐主驾位并解锁车门 */
    if (in_veh && peo_ref_valid(car) && peo_ent_exists(car)) {
        peo_veh_stop_halt(car);
        if (orig_seat != -1 && peo_ref_valid(orig_driver) && peo_ent_exists(orig_driver)) {
            peo_ped_set_into_vehicle(orig_driver, car, 0);
        }
        if (!peo_ped_is_in_any_vehicle(target) ||
            !peo_ref_equal(peo_veh_ped_in_seat(car, -1), target)) {
            peo_ped_set_into_vehicle(target, car, -1);
        }
        peo_veh_set_doors_locked(car, 1);
        peo_veh_set_influences_wanted(car, 0);
        peo_logf("[Takeover] 车内接管完成 slot=0x%X seat=%d，已清AI任务并解锁车门", st.cop_slot, orig_seat);
    }

    unlock_cop_player_controls(target, cop_rel);
    apply_npc_health_profile(target, npc_max_hp, 1);
    peo_streaming_set_focus_entity(target);

    ctx->player_ref = target;
    ctx->player_ptr = ptr;
    ctx->player_pos = peo_ent_coords(target);
    ctx->player_wanted_level = 0;
    st.target_pos = ctx->player_pos;
    st.has_target_pos = 1;
    st.swapped = 1;
    st.handoff_pending = 1;
    if (st.respawning) st.respawned_pending = 1;
    else st.started_pending = 1;
    peo_logf("[Takeover] 已接管真实警员 #%u slot=0x%X rel=0x%X hp=%d/%d agency=%d role=%d respawn=%d",
             st.officer_seq, st.cop_slot, peo_ped_get_rel_group(target),
             peo_ent_get_health(target), npc_max_hp, st.agency, st.role, (int)st.respawning);
    return 1;
}

static void perform_swap_to_origin(PeoFrameCtx *ctx) {
    PeoEntityRef prev_cop = st.cop_ref;
    uint32_t prev_rel = st.cop_orig_rel;
    if (st.has_origin && peo_ref_valid(st.orig_ref) && peo_ent_exists(st.orig_ref)) {
        restore_origin_protagonist(0);
        peo_ent_set_coords(st.orig_ref, st.exit_pos);
        if (peo_player_change_ped(st.orig_ref, 0)) {
            peo_ped_set_max_health(st.orig_ref, st.orig_max_hp);
            peo_ent_set_max_health(st.orig_ref, st.orig_max_hp);
            peo_ent_set_health(st.orig_ref, st.orig_hp);
            peo_player_set_health_recharge_mult(1.0f);
            peo_ped_set_health_recharge_mult(st.orig_ref, 1.0f);
            peo_player_set_ai_defense_mult(1.0f);
            peo_player_set_max_wanted(5);
            peo_player_set_police_ignore(st.orig_ref, 0);
            peo_ped_set_rel_group(st.orig_ref, st.orig_rel_group ? st.orig_rel_group : PEO_REL_PLAYER);
            peo_ped_set_rel_group_affects_wanted(PEO_REL_PLAYER, 1);
            peo_ped_set_rel_group_affects_wanted(PEO_REL_COP, 1);
            peo_streaming_set_focus_entity(st.orig_ref);
            ctx->player_ref = st.orig_ref;
            ctx->player_ptr = peo_resolve_entity_ref(&st.orig_ref);
            ctx->player_pos = peo_ent_coords(st.orig_ref);
            peo_logf("[Takeover] 下岗完成，已切回原主角 slot=0x%X pos=(%.1f,%.1f,%.1f)",
                     st.orig_slot, (double)ctx->player_pos.x,
                     (double)ctx->player_pos.y, (double)ctx->player_pos.z);
        }
    }
    if (peo_ref_valid(prev_cop)) release_previous_cop(prev_cop, prev_rel, 0);
    st.cop_ref = (PeoEntityRef){0};
    st.cop_slot = 0U;
    st.swapped = 1;
    st.handoff_pending = 1;
    st.exited_pending = 1;
}

static void begin_respawn_prepare(const PeoFrameCtx *ctx, PeoVec3 anchor) {
    st.dead_ref = st.cop_ref;
    st.dead_slot = st.cop_slot;
    st.respawning = 1;
    st.exiting = 0;
    st.swapped = 0;
    st.target_ref = (PeoEntityRef){0};
    st.target_slot = 0U;

    if (find_real_officer(ctx, anchor, &st.target_ref, &st.target_slot, &st.target_pos)) {
        st.has_target_pos = 1;
        peo_logf("[Takeover] 阵亡续接：全池锁定真实警员 slot=0x%X", st.target_slot);
    } else {
        st.has_target_pos = 0;
        peo_logf("[Takeover] 阵亡续接：全池暂无现成真实警员，将在停留结束后流式聚焦警局寻找");
    }
}

void duty_takeover_reset(const PeoFrameCtx *ctx) {
    stop_native_switch_if_needed();
    if (ctx && ctx->player_valid) {
        if (st.has_origin && (peo_ref_valid(st.cop_ref) || st.origin_hidden)) {
            PeoFrameCtx tmp = *ctx;
            st.exit_pos = st.orig_pos;
            perform_swap_to_origin(&tmp);
        } else if (st.stage != DT_IDLE) {
            peo_player_set_max_wanted(5);
            peo_player_set_health_recharge_mult(1.0f);
            peo_player_set_ai_defense_mult(1.0f);
            peo_ped_set_rel_group_affects_wanted(PEO_REL_PLAYER, 1);
            peo_ped_set_rel_group_affects_wanted(PEO_REL_COP, 1);
            peo_streaming_set_focus_entity(ctx->player_ref);
        }
    }
    peo_memset(&st, 0, sizeof(st));
}

int duty_takeover_begin_shift(const PeoFrameCtx *ctx, int agency, int role,
                              PeoVec3 focus_hint, int has_focus_hint) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ref_valid(ctx->player_ref))
        return 0;
    if (st.stage != DT_IDLE) return 0;

    peo_memset(&st, 0, sizeof(st));
    st.agency = agency;
    st.role = role;
    save_origin_protagonist(ctx);

    PeoVec3 anchor = has_focus_hint ? focus_hint : ctx->player_pos;
    if (find_real_officer(ctx, anchor, &st.target_ref, &st.target_slot, &st.target_pos)) {
        peo_logf("[Takeover] 上岗锁定真实警员 slot=0x%X dist=%.0f，启动原生切换镜头",
                 st.target_slot, (double)peo_dist(ctx->player_pos, st.target_pos));
        start_native_switch(ctx->player_ref, st.target_ref, st.target_pos, ctx->now_ms);
        return 1;
    }

    enter_finding_real_cop(ctx, anchor);
    return 1;
}

int duty_takeover_begin_exit(const PeoFrameCtx *ctx) {
    if (!ctx || !ctx->player_valid) {
        duty_takeover_reset(ctx);
        return 1;
    }
    if (st.stage == DT_IDLE) return 0;
    if (st.exiting) return 1;
    st.exiting = 1;
    st.respawning = 0;
    st.swapped = 0;
    if (!st.has_origin || !peo_ref_valid(st.cop_ref)) {
        duty_takeover_reset(ctx);
        st.exited_pending = 1;
        return 1;
    }

    /* 优先实时读取当前游戏阶段安全屋 Blip 坐标并把原主角放到安全屋 */
    PeoVec3 safehouse = st.orig_pos;
    if (peo_find_safehouse_pos(st.orig_pos, &safehouse)) {
        if (!(safehouse.z > -100.0f && safehouse.z < 2700.0f)) {
            PeoVec3 road = safehouse;
            float h = 0.0f;
            if (peo_path_closest_veh_node(safehouse, &road, &h)) safehouse = road;
        }
        st.exit_pos = safehouse;
        peo_logf("[Takeover] 下岗切回当前阶段安全屋 pos=(%.1f,%.1f,%.1f)",
                 (double)safehouse.x, (double)safehouse.y, (double)safehouse.z);
    } else {
        st.exit_pos = st.orig_pos;
        peo_logf("[Takeover] 未检测到安全屋Blip，下岗回退原位 pos=(%.1f,%.1f,%.1f)",
                 (double)st.exit_pos.x, (double)st.exit_pos.y, (double)st.exit_pos.z);
    }

    if (peo_ent_exists(st.orig_ref)) {
        restore_origin_protagonist(1);
        peo_ent_set_coords(st.orig_ref, st.exit_pos);
    }
    start_native_switch(st.cop_ref, st.orig_ref, st.exit_pos, ctx->now_ms);
    return 1;
}

void duty_takeover_tick(PeoFrameCtx *ctx, PeoVec3 focus_hint, int has_focus_hint) {
    if (!ctx) return;
    ctx->duty_switching = 0;
    ctx->duty_takeover_active = 0;
    if (st.stage == DT_IDLE) return;

    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctx->player_valid || ctx->mission_suspended || (ctrl && ctrl->shutdown_req)) {
        duty_takeover_reset(ctx);
        return;
    }

    PeoVec3 anchor = has_focus_hint ? focus_hint : ctx->player_pos;

    /* 1. 阵亡短暂停留阶段 */
    if (st.stage == DT_DYING_HOLD) {
        ctx->duty_switching = 1;
        ctx->duty_takeover_active = 1;
        if (!peo_ref_valid(st.target_ref) && ctx->now_ms - st.find_poll_ms >= DT_FIND_POLL_MS) {
            st.find_poll_ms = ctx->now_ms;
            if (find_real_officer(ctx, anchor, &st.target_ref, &st.target_slot, &st.target_pos)) {
                st.has_target_pos = 1;
            }
        }
        if (ctx->now_ms - st.stage_ms >= DT_DYING_HOLD_MS) {
            if (peo_ref_valid(st.target_ref) && peo_ent_exists(st.target_ref) &&
                !peo_ent_is_dead(st.target_ref)) {
                start_native_switch(ctx->player_ref, st.target_ref, st.target_pos, ctx->now_ms);
            } else {
                enter_finding_real_cop(ctx, anchor);
            }
        }
        return;
    }

    /* 2. 全池轮询 + 警局流式寻警（绝不原地刷假警员） */
    if (st.stage == DT_FINDING_REAL_COP) {
        ctx->duty_switching = 1;
        ctx->duty_takeover_active = 1;
        if (ctx->now_ms - st.find_poll_ms >= DT_FIND_POLL_MS) {
            st.find_poll_ms = ctx->now_ms;
            if (find_real_officer(ctx, anchor, &st.target_ref, &st.target_slot, &st.target_pos)) {
                peo_logf("[Takeover] 流式寻警成功锁定真实警员 slot=0x%X，启动原生切换镜头", st.target_slot);
                start_native_switch(ctx->player_ref, st.target_ref, st.target_pos, ctx->now_ms);
                return;
            }
        }
        if (ctx->now_ms - st.station_ms >= DT_STATION_ROTATE_MS && st.station_idx < 2) {
            st.station_ms = ctx->now_ms;
            st.station_idx++;
            PeoVec3 station_pos = anchor;
            if (duty_station_nearest_pos(anchor, st.station_idx, &station_pos)) {
                peo_streaming_set_focus_pos(station_pos, (PeoVec3){0.0f, 0.0f, 0.0f});
                peo_logf("[Takeover] 切换流式寻警焦点至第 %u 个最近警局", (unsigned)(st.station_idx + 1));
            }
        }
        if (ctx->now_ms - st.find_start_ms >= DT_FIND_TIMEOUT_MS) {
            peo_logf("[Takeover] 未找到可用真实原生警员，安全退出切换");
            peo_hud_try_notice(peo_language_chinese()
                ? "附近未加载真实警员，请前往城区或警局重试"
                : "No real officer loaded nearby. Try near a station.");
            duty_takeover_reset(ctx);
        }
        return;
    }

    /* 3. 原生角色切换镜头进行中 */
    if (st.stage == DT_NATIVE_SWITCH) {
        ctx->duty_switching = 1;
        ctx->duty_takeover_active = !st.exiting;
        peo_takeover_set_switch_guard(1);

        int active = peo_player_switch_in_progress();
        int sw_state = peo_player_switch_state();
        uint32_t elapsed = ctx->now_ms - st.stage_ms;

        if (!st.swapped && (sw_state >= 5 || elapsed >= 750U || (!active && elapsed >= 250U))) {
            if (st.exiting) {
                perform_swap_to_origin(ctx);
            } else if (!perform_swap_to_cop(ctx)) {
                stop_native_switch_if_needed();
                st.target_ref = (PeoEntityRef){0};
                enter_finding_real_cop(ctx, anchor);
                return;
            }
        }

        if (st.swapped && ((!active && elapsed >= 400U) || elapsed >= DT_SWITCH_TIMEOUT_MS)) {
            stop_native_switch_if_needed();
            if (st.exiting) {
                st.stage = DT_IDLE;
                st.exiting = 0;
                st.has_origin = 0;
                st.has_target_pos = 0;
            } else {
                st.stage = DT_ACTIVE;
                st.respawning = 0;
                st.stage_ms = ctx->now_ms;
                st.hp_guard_ms = ctx->now_ms;
            }
        }
        return;
    }

    /* 4. 活跃执勤中：血量守护 + 阵亡检测与无缝换真警 */
    if (st.stage == DT_ACTIVE) {
        ctx->duty_takeover_active = 1;
        if (!peo_ref_valid(st.cop_ref) || !peo_ref_equal(ctx->player_ref, st.cop_ref)) {
            peo_logf("[Takeover] 检测到外部玩家变更，结束接管状态");
            duty_takeover_reset(ctx);
            return;
        }
        int hp = peo_ent_get_health(st.cop_ref);
        int died = peo_ent_is_dead(st.cop_ref) || peo_ped_is_fatally_injured(st.cop_ref) ||
                   peo_player_is_dead() || hp <= 1;
        if (died) {
            peo_logf("[Takeover] 警员 #%u 阵亡 (hp=%d)，启动自动切换新真实警员", st.officer_seq, hp);
            st.stage = DT_DYING_HOLD;
            st.stage_ms = ctx->now_ms;
            st.find_poll_ms = ctx->now_ms;
            begin_respawn_prepare(ctx, anchor);
            ctx->duty_switching = 1;
            return;
        }
        if (ctx->now_ms - st.hp_guard_ms >= 200U) {
            st.hp_guard_ms = ctx->now_ms;
            apply_npc_health_profile(st.cop_ref, st.cop_max_hp, 0);
        }
        st.target_pos = ctx->player_pos;
        st.has_target_pos = 1;
    }
}

int duty_takeover_active(void)        { return st.stage != DT_IDLE && !st.exiting; }
int duty_takeover_switching(void)     { return st.stage == DT_FINDING_REAL_COP || st.stage == DT_NATIVE_SWITCH || st.stage == DT_DYING_HOLD; }
int duty_takeover_exiting(void)       { return st.exiting != 0; }
int duty_takeover_stage(void)         { return (int)st.stage; }
PeoEntityRef duty_takeover_current_cop(void)   { return st.cop_ref; }
PeoEntityRef duty_takeover_origin_player(void) { return st.orig_ref; }
PeoVec3      duty_takeover_target_pos(void)    { return st.target_pos; }
int          duty_takeover_has_target_pos(void){ return st.has_target_pos != 0; }
uint32_t     duty_takeover_officer_count(void) { return st.officer_seq; }
int          duty_takeover_cop_health_cap(void){ return st.cop_max_hp; }

int duty_takeover_take_handoff(void) {
    int v = st.handoff_pending;
    st.handoff_pending = 0;
    return v;
}

int duty_takeover_take_started(void) {
    int v = st.started_pending;
    st.started_pending = 0;
    return v;
}

int duty_takeover_take_respawned(void) {
    int v = st.respawned_pending;
    st.respawned_pending = 0;
    return v;
}

int duty_takeover_take_exited(void) {
    int v = st.exited_pending;
    st.exited_pending = 0;
    return v;
}
