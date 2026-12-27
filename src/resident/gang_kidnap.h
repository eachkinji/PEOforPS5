/*
 * 滴滴绑架 9 阶段黑帮押赴偏僻处决与逃离状态机（内联包含于 mod_gang_hit.c）
 *
 * 演出顺序：
 *   1. KIDNAP_APPROACH     : 2 名看守端枪威慑并喊原版威吓，目标举手播原版投降/惊恐求饶，动手者收枪跑近
 *   2. KIDNAP_GRAPPLE      : 低速近身单发站立擒抱。未配对时由看守掩护重新确认近身控制，上铐后回读
 *   3. KIDNAP_BOARD_TARGET : 2 看守端枪押送，按距离单发上车指令让目标进后排（卡步 4 秒才补发 1 次）并双向确认入座
 *   4. KIDNAP_BOARD_CREW   : 3 名帮派单发上车双向确认入座
 *   5. KIDNAP_DRIVE_REMOTE : 锁死车门，将目标押赴 120m~195m 外避警避人群偏僻处
 *   6. KIDNAP_UNLOAD_SITE  : 抵偏僻处刹停、解锁车门、单发下车指令让帮派与拷着手的目标全部下车
 *   7. KIDNAP_THREATEN_BEG : 3 名帮派端枪半弧围住威慑，目标举手（易处决）连播 2 句原版求饶/啜泣语音
 *   8. KIDNAP_EXECUTE      : 关系切死敌，目标惊叫，帮派端枪直接开枪处决（辅以补枪）直至目标确认死亡
 *   9. KIDNAP_ESCAPE       : 保留目标尸体在偏僻处，帮派收枪单发上车双向确认后猛踩油门逃离并结单
 */
#pragma once

#define KIDNAP_APPROACH_TIMEOUT_MS 11000U
#define KIDNAP_APPROACH_RADIUS      3.0f
#define KIDNAP_CONTACT_TIMEOUT_MS   7500U
#define KIDNAP_CONTACT_RADIUS       1.85f
#define KIDNAP_CONTACT_MAX_SPEED    1.5f
#define KIDNAP_GRAPPLE_PAIR_MS      2200U
#define KIDNAP_GRAPPLE_MIN_ANIM_MS  3800U
#define KIDNAP_GRAPPLE_MAX_ANIM_MS  6000U
#define KIDNAP_HOLD_MS              1200U
#define KIDNAP_HOLD_MAX_GAP_MS       500U
#define KIDNAP_HOLD_RADIUS          1.55f
#define KIDNAP_COVER_RADIUS         8.0f
#define KIDNAP_SEAT_CONFIRM_MS      1200U
#define KIDNAP_DRIVE_TIMEOUT_MS     30000U
#define KIDNAP_BRAKE_TIMEOUT_MS     3500U
#define KIDNAP_ARRIVAL_RADIUS       18.0f
#define KIDNAP_STOP_SPEED           2.0f

enum GangKidnapStage {
    KIDNAP_NONE = 0,
    KIDNAP_APPROACH,
    KIDNAP_GRAPPLE,
    KIDNAP_BOARD_TARGET,
    KIDNAP_BOARD_CREW,
    KIDNAP_DRIVE_REMOTE,
    KIDNAP_UNLOAD_SITE,
    KIDNAP_THREATEN_BEG,
    KIDNAP_EXECUTE,
    KIDNAP_ESCAPE
};

/* 已在 PS5 01.002.001 eboot.bin 反汇编核实的原版语音上下文（未收尾 joaat_partial） */
static const uint32_t k_kidnap_threat_ctx[]      = { 0x7544FF0BU, 0xD24FF087U };
static const uint32_t k_kidnap_surrender_ctx[]   = { 0xF1A2F0CBU, 0x5826C8E7U, 0x15D35A6FU };
static const uint32_t k_kidnap_shock_ctx[]       = { 0x3780E306U, 0x2AA99E7AU, 0x37A619B9U };
static const uint32_t k_kidnap_beg_whimper_ctx[] = { 0x60C3A8E7U, 0x37A619B9U, 0x2AA99E7AU, 0x3780E306U };

enum {
    KIDNAP_V_APPROACH_THREAT = 1U << 0,
    KIDNAP_V_APPROACH_BEG    = 1U << 1,
    KIDNAP_V_BOARD_WHIMPER   = 1U << 2,
    KIDNAP_V_SITE_THREAT     = 1U << 3,
    KIDNAP_V_SITE_BEG1       = 1U << 4,
    KIDNAP_V_SITE_BEG2       = 1U << 5,
    KIDNAP_V_EXEC_SHOCK      = 1U << 6
};

typedef struct GangKidnapState {
    uint8_t  stage;
    uint8_t  target_cuffed;
    uint8_t  target_controlled;
    uint8_t  target_exec_vuln;
    uint8_t  grapple_sent;
    uint8_t  grapple_paired;
    uint8_t  guarded_hold;
    uint8_t  holding;
    uint8_t  available_crew;
    uint8_t  relief_sent;
    uint8_t  cuff_requested;
    uint8_t  target_board_sent;
    uint8_t  target_board_retried;
    uint8_t  seat_fallback_sent;
    uint8_t  crew_board_sent;
    uint8_t  crew_board_retried;
    uint8_t  unload_sent;
    uint8_t  unload_retried;
    uint8_t  target_executed;
    int8_t   target_seat;
    int8_t   enforcer_idx;
    uint8_t  doors_locked;
    uint8_t  site_selected;
    uint8_t  drive_ordered;
    uint8_t  braking;
    uint8_t  unload_ordered;
    uint8_t  exec_fired;
    uint8_t  escape_cleared;
    uint8_t  escape_driving;
    uint16_t voice_flags;
    uint32_t stage_ms;
    uint32_t grapple_sent_ms;
    uint32_t grapple_hit_ms;
    uint32_t hold_start_ms;
    uint32_t hold_sample_ms;
    uint32_t cuff_req_ms;
    uint32_t walk_ms;
    uint32_t last_cmd_ms;
    uint32_t last_guard_ms;
    uint32_t seat_fallback_ms;
    uint32_t brake_ms;
    uint32_t exec_done_ms;
    uint32_t escape_drive_ms;
    PeoVec3  origin_pos;
    PeoVec3  site_pos;
    float    site_hdg;
    PeoVec3  escape_origin;
} GangKidnapState;

static GangKidnapState g_kidnap;

static int kidnap_phone_phase(void) {
    switch (g_kidnap.stage) {
        case KIDNAP_APPROACH:
        case KIDNAP_GRAPPLE:      return PEO_GANG_PHASE_CONTROL;
        case KIDNAP_BOARD_TARGET:
        case KIDNAP_BOARD_CREW:   return PEO_GANG_PHASE_BOARDING;
        case KIDNAP_DRIVE_REMOTE: return PEO_GANG_PHASE_TRANSPORT;
        case KIDNAP_UNLOAD_SITE:
        case KIDNAP_THREATEN_BEG:
        case KIDNAP_EXECUTE:      return PEO_GANG_PHASE_ON_SITE;
        case KIDNAP_ESCAPE:       return PEO_GANG_PHASE_LEAVING;
        default:                  return PEO_GANG_PHASE_ASSEMBLING;
    }
}

static int kidnap_is_executing(void) {
    return g_kidnap.stage == KIDNAP_EXECUTE;
}

static int kidnap_allows_dead_target(void) {
    return g_kidnap.stage == KIDNAP_EXECUTE || g_kidnap.stage == KIDNAP_ESCAPE;
}

static int kidnap_is_offsite_phase(void) {
    return g_kidnap.stage >= KIDNAP_DRIVE_REMOTE;
}

static int kidnap_target_executed(void) {
    return g_kidnap.target_executed != 0U;
}

static int kidnap_external_control(PeoEntityRef grappler, int cuffed) {
    if (mod_arrest_has_officer(g_order.targets[0].slot) || (cuffed && !g_kidnap.cuff_requested)) return 1;
    if (!peo_ref_valid(grappler)) {
        return peo_ped_is_being_arrested(g_order.target_ref) ||
               (!g_kidnap.grapple_sent && peo_ped_grapple_action(g_order.target_ref) != 0U);
    }
    int i = g_kidnap.enforcer_idx;
    return !g_kidnap.grapple_sent || i < 0 || i >= GANG_MAX_MEMBERS ||
           !peo_ref_equal(grappler, g_order.members[i].ref);
}

static void kidnap_release_target_control(void) {
    if (!g_kidnap.target_controlled && !g_kidnap.cuff_requested && !g_kidnap.target_exec_vuln) return;
    const GangTarget *t = &g_order.targets[0];
    if (!g_order.target_count || !same_target(t)) return;
    PeoEntityRef target = t->ref;
    int dead = peo_ent_is_dead(target);
    int cuffed = !dead && peo_ped_is_cuffed(target);
    /* 撤单也可能早于下一帧 update_targets。交接后只还原本单设置的标志，保留接手方的任务和手铐。 */
    int external = !dead && (t->state == TARGET_LOST || peo_is_suspect_in_arrest_session(t->slot) ||
                             kidnap_external_control(peo_ped_grappler(target), cuffed));
    if (g_kidnap.target_exec_vuln) {
        peo_ped_set_vulnerable_to_execution(target, 0);
        g_kidnap.target_exec_vuln = 0U;
    }
    if (g_kidnap.cuff_requested && cuffed && !external) {
        peo_task_uncuff_ped(target);
        peo_ped_set_handcuffs(target, 0);
    }
    g_kidnap.cuff_requested = g_kidnap.target_cuffed = 0U;
    if (g_kidnap.target_controlled) {
        peo_ped_set_keep_task(target, 0);
        peo_ped_set_block_events(target, 0);
        if (!dead && !external && !peo_ref_valid(peo_ped_grappler(target)) && peo_ped_grapple_action(target) == 0U)
            peo_task_clear(target);
        g_kidnap.target_controlled = 0U;
    }
}

static void kidnap_unlock_vehicle(void) {
    if (!g_kidnap.doors_locked) return;
    const GangVehicle *v = &g_order.vehs[0];
    if (v->active && peo_ref_valid(v->ref) && peo_ent_exists(v->ref)) {
        peo_veh_set_doors_locked(v->ref, 1);
    }
    g_kidnap.doors_locked = 0U;
}

static void kidnap_reset(void) {
    /* Leave a live two-actor task intact on cancellation or timeout. */
    int idx = g_kidnap.enforcer_idx;
    if (g_kidnap.grapple_sent && idx >= 0 && idx < GANG_MAX_MEMBERS &&
        g_order.target_count && same_target(&g_order.targets[0]) && !peo_ent_is_dead(g_order.target_ref) &&
        (peo_ped_grapple_action(g_order.target_ref) ||
         peo_ref_equal(peo_ped_grappler(g_order.target_ref), g_order.members[idx].ref))) {
        release_member(&g_order.members[idx], 0);
    }
    kidnap_unlock_vehicle();
    kidnap_release_target_control();
    peo_memset(&g_kidnap, 0, sizeof(g_kidnap));
}

/* 被警察接手的成员不能继续收到追人、上车或战斗任务。仅被目击或通缉不解除分工。 */
static void kidnap_update_crew(void) {
    g_kidnap.available_crew = 0U;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || !peo_ref_valid(m->ref) || !peo_ent_exists(m->ref) || peo_ent_is_dead(m->ref)) continue;
        void *actor = peo_resolve_entity_ref(&m->ref);
        if (!actor || peo_entity_slot(actor) != m->slot || gang_member_in_custody(m)) continue;
        PeoEntityRef other = peo_ped_grappler(m->ref);
        if (peo_ref_valid(other) && !(i == g_kidnap.enforcer_idx && g_kidnap.grapple_sent &&
                                     peo_ref_equal(other, g_order.target_ref))) continue;
        g_kidnap.available_crew |= (uint8_t)(1U << i);
    }
}

static int kidnap_crew_ready(int i) {
    return i >= 0 && i < GANG_MAX_MEMBERS && (g_kidnap.available_crew & (1U << i));
}

static int kidnap_pick_alive_enforcer(void) {
    int idx = g_kidnap.enforcer_idx;
    if (kidnap_crew_ready(idx)) return idx;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (kidnap_crew_ready(i)) {
            g_kidnap.enforcer_idx = (int8_t)i;
            return i;
        }
    }
    return -1;
}

static PeoEntityRef kidnap_first_guard_ref(int enforcer_idx) {
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (i == enforcer_idx) continue;
        GangMember *m = &g_order.members[i];
        if (kidnap_crew_ready(i)) return m->ref;
    }
    if (kidnap_crew_ready(enforcer_idx)) {
        return g_order.members[enforcer_idx].ref;
    }
    return (PeoEntityRef){0};
}

static void kidnap_ensure_member_armed(GangMember *m, uint32_t now_ms) {
    check_ground_gear(m, now_ms);
    if (!peo_ped_is_armed(m->ref, 7) && m->gear.spec && peo_ped_has_weapon(m->ref, m->gear.spec)) {
        peo_weapon_select(m->ref, m->gear.spec);
        m->weapon_equipped = 1U;
    }
}

static int kidnap_standing(PeoEntityRef ped) {
    return !peo_ped_is_ragdoll(ped) && !peo_ped_is_stunned(ped) &&
           !peo_ped_was_knocked_out(ped) && !peo_ped_is_getting_up(ped) &&
           !peo_ped_is_fatally_injured(ped);
}

/* 到场后可能被枪声、报警等事件打断。只在重新下达本职任务时打断逃窜/反击，
 * 不在擒抱动画、上下车动画中循环清任务，也不改变警察对成员的通缉。 */
static void kidnap_refocus(PeoEntityRef ped) {
    if (!peo_ped_is_fleeing(ped) && !peo_ped_is_in_combat(ped)) return;
    peo_task_clear(ped);
    peo_ped_set_block_events(ped, 1);
    peo_ped_set_flee_attr(ped, 0, 0);
    peo_ped_set_keep_task(ped, 1);
}

static int kidnap_has_cover(int enforcer_idx, PeoEntityRef target) {
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (i == enforcer_idx || !kidnap_crew_ready(i)) continue;
        PeoEntityRef guard = g_order.members[i].ref;
        if (peo_dist(peo_ent_coords(guard), peo_ent_coords(target)) <= KIDNAP_COVER_RADIUS &&
            !peo_ped_is_in_any_vehicle(guard) && kidnap_standing(guard) &&
            !peo_ped_is_fleeing(guard) && !peo_ped_is_in_combat(guard) &&
            peo_ped_is_armed(guard, 7) && peo_ent_has_los(guard, target)) return 1;
    }
    return 0;
}

/* 原动手者卡在车边时只换位一次。已经发出擒抱后，任何换人都不能继承配对或近身计时。 */
static void kidnap_relieve_stalled(const PeoFrameCtx *ctx, PeoEntityRef target) {
    int old = g_kidnap.enforcer_idx;
    if (g_kidnap.relief_sent || !kidnap_crew_ready(old) || g_kidnap.grapple_sent || g_kidnap.guarded_hold ||
        ctx->now_ms - g_kidnap.stage_ms < 3200U || peo_ped_is_in_any_vehicle(target)) return;
    PeoEntityRef current = g_order.members[old].ref;
    if (peo_ent_speed(current) > 0.4f ||
        peo_dist(peo_ent_coords(current), peo_ent_coords(target)) <= KIDNAP_APPROACH_RADIUS) return;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (i == old || !kidnap_crew_ready(i)) continue;
        PeoEntityRef candidate = g_order.members[i].ref;
        if (peo_dist(peo_ent_coords(candidate), peo_ent_coords(target)) > 5.0f ||
            peo_ped_is_in_any_vehicle(candidate) || !kidnap_standing(candidate) ||
            !peo_ent_has_los(candidate, target)) continue;
        g_kidnap.enforcer_idx = (int8_t)i;
        g_kidnap.relief_sent = 1U;
        return;
    }
}

static int kidnap_guarded_contact(const PeoFrameCtx *ctx, int enf_idx, PeoEntityRef target,
                                  float distance, int due) {
    PeoEntityRef actor = g_order.members[enf_idx].ref;
    int ready = distance <= KIDNAP_HOLD_RADIUS && kidnap_standing(target) && kidnap_standing(actor) &&
                peo_ent_speed(target) <= 0.65f && peo_ent_speed(actor) <= 0.8f &&
                !peo_ped_is_fleeing(target) && !peo_ped_is_fleeing(actor) &&
                !peo_ped_is_in_combat(target) && !peo_ped_is_in_combat(actor) &&
                peo_ent_has_los(actor, target) && kidnap_has_cover(enf_idx, target);
    if (!ready) {
        g_kidnap.holding = 0U;
        if (due) {
            g_kidnap.last_cmd_ms = ctx->now_ms;
            if (kidnap_standing(target) && peo_ent_has_los(actor, target)) {
                kidnap_refocus(target);
                peo_task_hands_up(target, 6000, actor);
            }
            if (kidnap_standing(actor)) {
                kidnap_refocus(actor);
                peo_ped_holster(actor);
                peo_task_go_to_entity(actor, target, 3500, 1.0f, 2.2f);
            }
        }
        return 0;
    }
    if (!g_kidnap.holding || ctx->now_ms - g_kidnap.hold_sample_ms > KIDNAP_HOLD_MAX_GAP_MS) {
        g_kidnap.holding = 1U;
        g_kidnap.hold_start_ms = ctx->now_ms;
        peo_ped_holster(actor);
        peo_task_gang_face(actor, target);
        peo_task_hands_up(target, 6000, actor);
    }
    g_kidnap.hold_sample_ms = ctx->now_ms;
    return ctx->now_ms - g_kidnap.hold_start_ms >= KIDNAP_HOLD_MS;
}

/* 与 mod_arrest.c 对齐：同时确认车座位与角色载具引用双向一致 */
static int kidnap_seat_empty(PeoEntityRef veh, int seat) {
    return peo_veh_seat_free(veh, seat) && !peo_ref_valid(peo_veh_ped_in_seat(veh, seat));
}

static int kidnap_seat_state(PeoEntityRef ped, PeoEntityRef veh, int seat) {
    PeoEntityRef occ = peo_veh_ped_in_seat(veh, seat);
    if (peo_ref_valid(occ) && !peo_ref_equal(occ, ped)) return -1;
    if (!peo_ped_is_in_any_vehicle(ped)) return 0;
    PeoEntityRef cur = peo_ped_get_vehicle(ped);
    if (!peo_ref_valid(cur)) return 0;
    if (!peo_ref_equal(cur, veh)) return -1;
    if (peo_ref_equal(occ, ped)) return 1;
    int n = peo_veh_seat_count(veh);
    for (int i = -1; i < n - 1 && i < 15; ++i) {
        if (i != seat && peo_ref_equal(peo_veh_ped_in_seat(veh, i), ped)) return -1;
    }
    return 0;
}

static uint32_t kidnap_walk_timeout_ms(PeoVec3 from, PeoVec3 to) {
    float dist = peo_dist(from, to);
    uint32_t ms = 12000U + (uint32_t)(dist * 900.0f);
    if (ms > 45000U) ms = 45000U;
    return ms;
}

static int kidnap_pick_rear_seat(PeoEntityRef veh) {
    int seats = peo_veh_seat_count(veh);
    for (int s = 1; s < seats - 1; ++s) {
        if (kidnap_seat_empty(veh, s)) return s;
    }
    if (seats >= 2 && kidnap_seat_empty(veh, 0)) return 0;
    return -1;
}

/* 强制入座没有返回值。仅对空座发起一次，之后由原阶段跨帧回读人和座位。 */
static int kidnap_wait_for_seat(uint32_t now_ms, PeoEntityRef ped, PeoEntityRef veh, int seat) {
    if (!g_kidnap.seat_fallback_sent) {
        g_kidnap.seat_fallback_sent = 1U;
        g_kidnap.seat_fallback_ms = now_ms;
        if (!peo_ped_is_in_any_vehicle(ped) && kidnap_seat_empty(veh, seat) &&
            peo_dist(peo_ent_coords(ped), peo_ent_coords(veh)) <= 4.5f &&
            peo_ent_speed(veh) <= KIDNAP_STOP_SPEED) {
            peo_ped_set_into_vehicle(ped, veh, seat);
            peo_logf("[GangKidnap] 补发入座，等待确认 order=%d seat=%d", g_order.order_id, seat);
        }
    }
    return now_ms - g_kidnap.seat_fallback_ms < KIDNAP_SEAT_CONFIRM_MS;
}

/* 押送和撤离都要核对本单司机。1 已就绪，0 等待，-1 司机入座失败。 */
static int kidnap_board_crew(const PeoFrameCtx *ctx, PeoEntityRef veh, int enf_idx,
                             int reserved_seat, float speed) {
    uint32_t elapsed = ctx->now_ms - g_kidnap.stage_ms;
    int next_passenger_seat = 0;
    int all_in     = 1;
    int driver_in  = 0;

    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!kidnap_crew_ready(i)) continue;
        if (next_passenger_seat == reserved_seat) ++next_passenger_seat;
        int want_seat = (i == enf_idx) ? -1 : next_passenger_seat++;
        int st = kidnap_seat_state(m->ref, veh, want_seat);
        if (st == 1) {
            if (want_seat == -1) driver_in = 1;
            continue;
        }
        all_in = 0;
        if (st < 0 || elapsed >= g_kidnap.walk_ms) continue;
        uint8_t bit = (uint8_t)(1U << i);
        if (!(g_kidnap.crew_board_sent & bit)) {
            g_kidnap.crew_board_sent |= bit;
            kidnap_refocus(m->ref);
            peo_ped_holster(m->ref);
            peo_task_enter_vehicle(m->ref, veh, (int)g_kidnap.walk_ms, want_seat, speed, 1);
        } else if (elapsed >= 4000U && !(g_kidnap.crew_board_retried & bit) &&
                   g_kidnap.walk_ms > elapsed + 3000U &&
                   !peo_ped_is_in_any_vehicle(m->ref) &&
                   (peo_ent_speed(m->ref) <= 0.25f || peo_ped_is_fleeing(m->ref)) &&
                   kidnap_seat_empty(veh, want_seat)) {
            g_kidnap.crew_board_retried |= bit;
            kidnap_refocus(m->ref);
            peo_ped_holster(m->ref);
            peo_task_enter_vehicle(m->ref, veh, (int)(g_kidnap.walk_ms - elapsed), want_seat, speed, 1);
        }
    }

    if (driver_in) return all_in || elapsed >= g_kidnap.walk_ms;
    if (elapsed < g_kidnap.walk_ms) return 0;
    return kidnap_wait_for_seat(ctx->now_ms, g_order.members[enf_idx].ref, veh, -1) ? 0 : -1;
}

static void kidnap_enter_stage(const PeoFrameCtx *ctx, uint8_t next) {
    g_kidnap.stage                = next;
    g_kidnap.stage_ms             = ctx->now_ms;
    g_kidnap.last_cmd_ms          = 0U;
    /* 接近时的掩护仍有效。切入控制阶段时避免同帧重发跟瞄和擒抱。 */
    g_kidnap.last_guard_ms        = next == KIDNAP_GRAPPLE ? ctx->now_ms : 0U;
    g_kidnap.target_board_sent    = 0U;
    g_kidnap.target_board_retried = 0U;
    g_kidnap.seat_fallback_sent   = 0U;
    g_kidnap.crew_board_sent      = 0U;
    g_kidnap.crew_board_retried   = 0U;
    g_kidnap.unload_sent          = 0U;
    g_kidnap.unload_retried       = 0U;
    g_kidnap.walk_ms              = 0U;
    peo_logf("[GangKidnap] 切换阶段 order=%d stage=%u", g_order.order_id, (unsigned)next);
}

static void kidnap_begin(const PeoFrameCtx *ctx) {
    kidnap_reset();
    g_kidnap.enforcer_idx  = 0;
    g_kidnap.target_seat   = 1;
    g_kidnap.origin_pos    = peo_ent_coords(g_order.target_ref);
    g_order.stage          = GANG_KIDNAP;
    g_order.stage_enter_ms = ctx->now_ms;
    kidnap_enter_stage(ctx, KIDNAP_APPROACH);
    peo_hud_show_text("滴滴绑架: 帮派已到场，正在控制目标");
}

static void kidnap_order_guards_aim(int enforcer_idx, PeoEntityRef target, int follow_mode, uint32_t now_ms) {
    int rear = 0;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (i == enforcer_idx) continue;
        GangMember *m = &g_order.members[i];
        if (!kidnap_crew_ready(i)) continue;
        if (peo_ped_is_in_any_vehicle(m->ref)) {
            peo_task_leave_any_vehicle(m->ref, 0, 0);
            continue;
        }
        if (!kidnap_standing(m->ref)) continue;
        kidnap_refocus(m->ref);
        kidnap_ensure_member_armed(m, now_ms);
        float radius = rear++ ? 4.4f : 2.8f;
        if (follow_mode) {
            peo_task_follow_entity_aiming(m->ref, target, target, 14000, radius, 1.8f);
        } else {
            peo_task_go_to_entity_aiming(m->ref, target, target, 1.85f, radius);
        }
    }
}

static void kidnap_order_all_aim(PeoEntityRef target, uint32_t now_ms) {
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!kidnap_crew_ready(i)) continue;
        if (peo_ped_is_in_any_vehicle(m->ref)) {
            peo_task_leave_any_vehicle(m->ref, 0, 0);
            continue;
        }
        kidnap_ensure_member_armed(m, now_ms);
        peo_task_go_to_entity_aiming(m->ref, target, target, 1.70f, 3.4f);
    }
}

/* 在起点 120m~195m 范围挑选远离警员与人群的偏僻可行车路点 */
static void kidnap_pick_remote_site(const PeoFrameCtx *ctx, PeoVec3 origin, PeoEntityRef target) {
    static const float radii[2] = { 165.0f, 130.0f };
    float base_angle = (float)(peo_rand_u32() % 360U);
    int   found      = 0;
    float best_score = -1e9f;
    PeoVec3 best_pos = origin;
    float best_hdg   = 0.0f;

    for (unsigned r = 0U; r < 2U; ++r) {
        for (int i = 0; i < 12; ++i) {
            float s, c, hdg = 0.0f;
            peo_sincosf_deg(base_angle + 30.0f * (float)i, &s, &c);
            PeoVec3 probe = { origin.x + c * radii[r], origin.y + s * radii[r], origin.z };
            PeoVec3 node;
            if (!peo_path_closest_veh_node(probe, &node, &hdg) ||
                !(hdg >= -6.283186f && hdg <= 6.283186f)) continue;
            float d_origin = peo_dist(node, origin);
            if (!(d_origin >= 105.0f && d_origin <= 220.0f)) continue;

            float dp = peo_dist(node, ctx->player_pos);
            float score = (dp > 220.0f ? 220.0f : dp) * 0.25f +
                          (d_origin > 195.0f ? 195.0f : d_origin) * 0.15f;
            for (int k = 0; k < ctx->ped_count; ++k) {
                const PeoPedSnap *p = &ctx->peds[k];
                if (p->is_dead || p->is_player || p->is_partner) continue;
                if (peo_ref_equal(p->ref, target) || is_crew_ref(p->ref)) continue;
                float d_ped = peo_dist(node, p->pos);
                if (p->is_cop) {
                    if (d_ped < 65.0f) score -= 120.0f;
                } else {
                    if (d_ped < 45.0f) score -= 15.0f;
                }
            }
            if (!found || score > best_score) {
                found      = 1;
                best_score = score;
                best_pos   = node;
                best_hdg   = hdg;
            }
        }
    }

    if (!found) {
        float s, c, hdg = 0.0f;
        peo_sincosf_deg(base_angle, &s, &c);
        PeoVec3 fb = { origin.x + c * 150.0f, origin.y + s * 150.0f, origin.z };
        PeoVec3 node;
        if (peo_path_closest_veh_node(fb, &node, &hdg) &&
            hdg >= -6.283186f && hdg <= 6.283186f && peo_dist(node, origin) >= 50.0f) {
            best_pos = node;
            best_hdg = hdg;
        } else {
            best_pos = fb;
            best_hdg = 0.0f;
        }
    }

    g_kidnap.site_pos      = best_pos;
    g_kidnap.site_hdg      = best_hdg;
    g_kidnap.site_selected = 1U;
    peo_logf("[GangKidnap] 选定偏僻处决点 dist=%.1f score=%.1f pos=(%.1f,%.1f,%.1f)",
             peo_dist(best_pos, origin), found ? best_score : -1.0f,
             best_pos.x, best_pos.y, best_pos.z);
}

static void kidnap_finish_escape(const PeoFrameCtx *ctx) {
    if (!kidnap_target_executed()) {
        finish_order("kidnap_execution_timeout", 0, "滴滴绑架: 行动超时，订单未完成");
        return;
    }
    g_completed = 1U;
    g_completed_ms = ctx->now_ms;
    finish_order("kidnap_executed", 0, "滴滴绑架: 目标已被处决，行动结束");
}

/* Keep the handler on the captive. Reserve fighting guards only for this
 * tick so aim, fake restraint checks and the cover task cannot overlap.
 * Vehicle entry, driving, unloading and escape retain exclusive ownership. */
static void kidnap_defend_guards(const PeoFrameCtx *ctx, int handler) {
    int on_foot = g_kidnap.stage == KIDNAP_APPROACH || g_kidnap.stage == KIDNAP_GRAPPLE ||
                  g_kidnap.stage == KIDNAP_BOARD_TARGET || g_kidnap.stage == KIDNAP_THREATEN_BEG ||
                  g_kidnap.stage == KIDNAP_EXECUTE;
    /* An unpaired grapple needs a real guard. Keep one available if the
     * other can fight and this one is not under direct attack. */
    int close_guard = -1;
    if (g_kidnap.stage == KIDNAP_GRAPPLE && g_kidnap.guarded_hold) {
        unsigned guards = g_kidnap.available_crew & ~(1U << handler);
        if (guards && (guards & (guards - 1U))) {
            float nearest = 1e9f;
            PeoVec3 captive = peo_ent_coords(g_order.target_ref);
            for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                GangMember *m = &g_order.members[i];
                if (!(guards & (1U << i)) || gang_under_attack(m, ctx->now_ms) ||
                    !gang_defender_ready(m)) continue;
                float dist = peo_dist_sq(peo_ent_coords(m->ref), captive);
                if (dist < nearest) { nearest = dist; close_guard = i; }
            }
        }
    }
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (!kidnap_crew_ready(i)) continue;
        GangMember *m = &g_order.members[i];
        int covered = m->exit_task == EXIT_COVER;
        if (on_foot && i != handler && i != close_guard && gang_police_fight(ctx, m)) {
            g_kidnap.available_crew &= (uint8_t)~(1U << i);
        } else if (covered) {
            /* The new handler or boarding command replaces cover itself. */
            m->exit_task = EXIT_FREE;
            m->fire_stage = GROUND_COMBAT;
            g_kidnap.last_guard_ms = 0U;
        }
    }
}

static void step_kidnap(const PeoFrameCtx *ctx) {
    int alive = count_survivors(ctx);
    PeoEntityRef target = g_order.target_ref;
    GangVehicle *gv = &g_order.vehs[0];
    int veh_ok = gv->active && peo_ent_exists(gv->ref) && !peo_ent_is_dead(gv->ref);

    if (g_kidnap.stage < KIDNAP_EXECUTE) {
        if (!peo_ref_valid(target) || !peo_ent_exists(target) || peo_ent_is_dead(target)) {
            finish_order("kidnap_target_dead", 0, "滴滴绑架: 目标已死亡，行动中止");
            return;
        }
        if (alive <= 0 || !veh_ok) {
            finish_order("kidnap_crew_or_veh_lost", 0, "滴滴绑架: 行动失败，目标已脱困");
            return;
        }
    } else if (g_kidnap.stage == KIDNAP_EXECUTE) {
        if (alive <= 0) {
            finish_order("kidnap_crew_wiped_exec", 0, "滴滴绑架: 帮派已阵亡，行动结束");
            return;
        }
    } else if (g_kidnap.stage == KIDNAP_ESCAPE) {
        if (alive <= 0 || !veh_ok) {
            kidnap_finish_escape(ctx);
            return;
        }
    }

    kidnap_update_crew();
    int previous_enforcer = g_kidnap.enforcer_idx;
    if (g_kidnap.stage == KIDNAP_APPROACH || g_kidnap.stage == KIDNAP_GRAPPLE)
        kidnap_relieve_stalled(ctx, target);
    int enf_idx = kidnap_pick_alive_enforcer();
    if (enf_idx < 0) {
        finish_order("kidnap_no_enforcer", 0, "滴滴绑架: 无人可继续行动，行动中止");
        return;
    }
    GangMember *enf  = &g_order.members[enf_idx];
    PeoEntityRef cur_grappler = {0};
    int cuffed = 0;
    if (g_kidnap.stage <= KIDNAP_EXECUTE && g_order.targets[0].state == TARGET_LIVE) {
        cur_grappler = peo_ped_grappler(target);
        cuffed = peo_ped_is_cuffed(target);
        if (kidnap_external_control(cur_grappler, cuffed)) {
            finish_order("kidnap_external_control", 0, "滴滴绑架: 目标已被他人控制，行动中止");
            return;
        }
        if (g_kidnap.target_cuffed && !cuffed) {
            finish_order("kidnap_cuffs_lost", 0, "滴滴绑架: 目标已脱困，行动中止");
            return;
        }
    }
    if (previous_enforcer != enf_idx) {
        if (g_kidnap.stage == KIDNAP_GRAPPLE) {
            if (g_kidnap.grapple_paired || g_kidnap.cuff_requested ||
                peo_ref_valid(cur_grappler) || peo_ped_grapple_action(target) != 0U) {
                finish_order("kidnap_enforcer_lost", 0, "滴滴绑架: 控制中断，行动中止");
                return;
            }
            g_kidnap.grapple_sent = g_kidnap.guarded_hold = g_kidnap.holding = 0U;
        }
        g_kidnap.last_cmd_ms = g_kidnap.last_guard_ms = 0U;
        peo_logf("[GangKidnap] 成员换位 order=%d old=%d new=%d", g_order.order_id, previous_enforcer, enf_idx);
    }
    PeoEntityRef veh = veh_ok ? gv->ref : (PeoEntityRef){0};
    if ((g_kidnap.stage == KIDNAP_BOARD_CREW || g_kidnap.stage == KIDNAP_DRIVE_REMOTE) &&
        kidnap_seat_state(target, veh, g_kidnap.target_seat) != 1) {
        finish_order("kidnap_target_seat_lost", 0, "滴滴绑架: 目标已离开座位，行动中止");
        return;
    }
    kidnap_defend_guards(ctx, enf_idx);
    uint32_t elapsed = ctx->now_ms - g_kidnap.stage_ms;
    int due       = (g_kidnap.last_cmd_ms == 0U || ctx->now_ms - g_kidnap.last_cmd_ms >= 1400U);
    int guard_due = (g_kidnap.last_guard_ms == 0U || ctx->now_ms - g_kidnap.last_guard_ms >= 2400U);

    switch (g_kidnap.stage) {
        case KIDNAP_APPROACH: {
            PeoEntityRef guard = kidnap_first_guard_ref(enf_idx);
            if (!g_kidnap.target_controlled) {
                peo_ped_set_block_events(target, 1);
                peo_ped_set_flee_attr(target, 0, 0);
                peo_ped_set_keep_task(target, 1);
                g_kidnap.target_controlled = 1U;
            }
            if (peo_ped_is_in_any_vehicle(target)) {
                if (!(g_kidnap.unload_sent & 1U)) {
                    peo_task_leave_any_vehicle(target, 0, 0);
                    g_kidnap.unload_sent |= 1U;
                } else if (elapsed >= 4000U && !(g_kidnap.unload_retried & 1U)) {
                    peo_task_leave_any_vehicle(target, 0, 0);
                    g_kidnap.unload_retried |= 1U;
                }
            } else if (guard_due && kidnap_standing(target)) {
                kidnap_refocus(target);
                peo_task_hands_up(target, 18000, guard);
            }
            if (guard_due) {
                g_kidnap.last_guard_ms = ctx->now_ms;
                kidnap_order_guards_aim(enf_idx, target, 0, ctx->now_ms);
                if (!(g_kidnap.voice_flags & KIDNAP_V_APPROACH_THREAT) && peo_ref_valid(guard)) {
                    peo_speech_play_ped_any(guard, k_kidnap_threat_ctx, 2U);
                    g_kidnap.voice_flags |= KIDNAP_V_APPROACH_THREAT;
                }
            }
            if (due && kidnap_standing(enf->ref)) {
                g_kidnap.last_cmd_ms = ctx->now_ms;
                kidnap_refocus(enf->ref);
                peo_ped_holster(enf->ref);
                peo_task_go_to_entity(enf->ref, target, 6000, 1.05f, 2.2f);
            }
            if (!(g_kidnap.voice_flags & KIDNAP_V_APPROACH_BEG) && elapsed >= 650U) {
                peo_speech_play_ped_any(target, k_kidnap_surrender_ctx, 3U);
                g_kidnap.voice_flags |= KIDNAP_V_APPROACH_BEG;
            }

            float dist_enf = peo_dist(peo_ent_coords(enf->ref), peo_ent_coords(target));
            int target_on_foot = !peo_ped_is_in_any_vehicle(target);
            if (target_on_foot && ((dist_enf <= 2.0f && elapsed >= 1500U) ||
                                   (dist_enf <= KIDNAP_APPROACH_RADIUS && elapsed >= 5500U))) {
                kidnap_enter_stage(ctx, KIDNAP_GRAPPLE);
            } else if (elapsed >= KIDNAP_APPROACH_TIMEOUT_MS) {
                finish_order("kidnap_approach_timeout", 0, target_on_foot
                             ? "滴滴绑架: 未能接近目标，行动中止"
                             : "滴滴绑架: 目标未能下车，行动中止");
                return;
            }
            break;
        }

        case KIDNAP_GRAPPLE: {
            float dist_enf = peo_dist(peo_ent_coords(enf->ref), peo_ent_coords(target));
            int on_foot = !peo_ped_is_in_any_vehicle(target) && !peo_ped_is_in_any_vehicle(enf->ref);
            /* 未配对时允许短距离追上。确认配对或已上铐后不再把脱离当作持续接触。 */
            float limit = (g_kidnap.grapple_paired || g_kidnap.cuff_requested)
                        ? KIDNAP_APPROACH_RADIUS : KIDNAP_COVER_RADIUS;
            if ((g_kidnap.grapple_sent || g_kidnap.guarded_hold) && (!on_foot || !(dist_enf <= limit))) {
                finish_order("kidnap_contact_lost", 0, "滴滴绑架: 目标已脱离控制，行动中止");
                return;
            }
            if (guard_due && !g_kidnap.cuff_requested && !g_kidnap.grapple_paired) {
                g_kidnap.last_guard_ms = ctx->now_ms;
                kidnap_order_guards_aim(enf_idx, target, 0, ctx->now_ms);
                if (!g_kidnap.grapple_sent && !g_kidnap.guarded_hold) break;
            }

            /* ECS 上铐后等待跨帧回读 peo_ped_is_cuffed 确认生效，不提前清任务 */
            if (g_kidnap.cuff_requested) {
                if (cuffed) {
                    g_kidnap.target_cuffed = 1U;
                    g_kidnap.target_seat = (int8_t)kidnap_pick_rear_seat(veh);
                    if (g_kidnap.target_seat < 0) {
                        finish_order("kidnap_no_seat", 0, "滴滴绑架: 车辆无空位，行动中止");
                        return;
                    }
                    peo_veh_set_doors_locked(veh, 1);
                    kidnap_enter_stage(ctx, KIDNAP_BOARD_TARGET);
                    peo_hud_show_text("滴滴绑架: 已制服目标，正在押送上车");
                } else if (ctx->now_ms - g_kidnap.cuff_req_ms >= 1200U) {
                    finish_order("kidnap_cuffs_unconfirmed", 0, "滴滴绑架: 上铐未生效，行动中止");
                    return;
                }
                break;
            }

            if (!g_kidnap.grapple_sent && !g_kidnap.guarded_hold) {
                int target_ready = on_foot && kidnap_standing(target) && kidnap_standing(enf->ref) &&
                                   !peo_ped_is_fleeing(target) && !peo_ped_is_fleeing(enf->ref) &&
                                   peo_ped_grapple_action(target) == 0U;
                int close_contact = target_ready && dist_enf <= KIDNAP_CONTACT_RADIUS &&
                                    peo_ent_speed(target) <= KIDNAP_CONTACT_MAX_SPEED &&
                                    peo_ent_speed(enf->ref) <= KIDNAP_CONTACT_MAX_SPEED &&
                                    peo_ent_has_los(enf->ref, target);
                if (close_contact && elapsed < KIDNAP_CONTACT_TIMEOUT_MS &&
                    !peo_ped_is_shooting(enf->ref) && !peo_ped_is_shooting(target) &&
                    !peo_ped_is_in_melee(enf->ref) && !peo_ped_is_in_melee(target) &&
                    !peo_ped_is_in_combat(enf->ref) && !peo_ped_is_in_combat(target) &&
                    !peo_ref_valid(peo_ped_grappler(enf->ref)) && !peo_ped_grapple_action(enf->ref)) {
                    if (peo_ped_is_armed(enf->ref, 7)) {
                        if (due) {
                            peo_ped_holster(enf->ref);
                            g_kidnap.last_cmd_ms = ctx->now_ms;
                        }
                        break;
                    }
                    /* 减员时只接受有看守的稳定近身控制。 */
                    if (g_kidnap.available_crew != 7U) {
                        g_kidnap.grapple_sent_ms = ctx->now_ms;
                        g_kidnap.guarded_hold = 1;
                        peo_logf("[GangKidnap] guarded_only order=%d mask=%u", g_order.order_id,
                                 (unsigned)g_kidnap.available_crew);
                        break;
                    }
                    peo_logf("[GangKidnap] grapple_begin order=%d actor=0x%X target=0x%X",
                             g_order.order_id, enf->slot, g_order.targets[0].slot);
                    g_kidnap.grapple_sent = (uint8_t)!!peo_task_standing_arrest(enf->ref, target);
                    g_kidnap.guarded_hold = !g_kidnap.grapple_sent;
                    g_kidnap.grapple_sent_ms = ctx->now_ms;
                    peo_logf("[GangKidnap] 单发站立擒抱请求 order=%d d=%.2f accepted=%u",
                             g_order.order_id, dist_enf, (unsigned)g_kidnap.grapple_sent);
                    break;
                }
                if (elapsed >= KIDNAP_CONTACT_TIMEOUT_MS) {
                    finish_order("kidnap_contact_timeout", 0, "滴滴绑架: 未能近身，行动中止");
                    return;
                }
                if (due) {
                    g_kidnap.last_cmd_ms = ctx->now_ms;
                    if (on_foot && kidnap_standing(target) && peo_ped_grapple_action(target) == 0U &&
                        peo_ent_has_los(enf->ref, target)) {
                        kidnap_refocus(target);
                        peo_task_hands_up(target, 8000, enf->ref);
                    }
                    if (kidnap_standing(enf->ref)) {
                        kidnap_refocus(enf->ref);
                        peo_ped_holster(enf->ref);
                        peo_task_go_to_entity(enf->ref, target, 4000, 1.05f, 2.2f);
                    }
                }
                break;
            }

            /* 迟到的真实配对优先。单独的动作值不能证明是本单配对，也不打断它。 */
            if (!g_kidnap.grapple_paired && peo_ref_equal(cur_grappler, enf->ref)) {
                g_kidnap.grapple_paired = 1U;
                g_kidnap.guarded_hold = g_kidnap.holding = 0U;
                g_kidnap.grapple_hit_ms = ctx->now_ms;
                peo_speech_play_ped_any(target, k_kidnap_shock_ctx, 3U);
                peo_logf("[GangKidnap] 站立擒抱配对确认 order=%d action=0x%X",
                         g_order.order_id, peo_ped_grapple_action(target));
                break;
            }

            uint32_t anim_ms = 0U;
            if (g_kidnap.grapple_paired) {
                anim_ms = ctx->now_ms - g_kidnap.grapple_hit_ms;
                if (anim_ms < KIDNAP_GRAPPLE_MIN_ANIM_MS) break;
                if (peo_ref_equal(cur_grappler, enf->ref) || peo_ped_grapple_action(target) != 0U) {
                    if (anim_ms >= KIDNAP_GRAPPLE_MAX_ANIM_MS) {
                        finish_order("kidnap_grapple_still_active", 0, "滴滴绑架: 控制动作未结束");
                        return;
                    }
                    break;
                }
            } else {
                uint32_t since = ctx->now_ms - g_kidnap.grapple_sent_ms;
                if (since >= KIDNAP_CONTACT_TIMEOUT_MS) {
                    finish_order("kidnap_hold_timeout", 0, "滴滴绑架: 未能稳定控制目标，行动中止");
                    return;
                }
                if (!g_kidnap.guarded_hold && since < KIDNAP_GRAPPLE_PAIR_MS) break;
                if (peo_ped_grapple_action(target) != 0U) {
                    g_kidnap.holding = 0U;
                    break;
                }
                if (!g_kidnap.guarded_hold) {
                    g_kidnap.guarded_hold = 1U;
                    peo_logf("[GangKidnap] 擒抱未配对，转近身看守 order=%d d=%.2f", g_order.order_id, dist_enf);
                }
                if (!kidnap_guarded_contact(ctx, enf_idx, target, dist_enf, due)) break;
            }
            if (!peo_ped_set_handcuffs(target, 1)) {
                finish_order("kidnap_cuffs_unavailable", 0, "滴滴绑架: 无法上铐，行动中止");
                return;
            }
            g_kidnap.cuff_requested = 1U;
            g_kidnap.cuff_req_ms = ctx->now_ms;
            peo_logf("[GangKidnap] 已写入手铐组件等待回读 order=%d paired=%u anim_ms=%u",
                     g_order.order_id, (unsigned)g_kidnap.grapple_paired, anim_ms);
            break;
        }

        case KIDNAP_BOARD_TARGET: {
            if (!g_kidnap.walk_ms) {
                g_kidnap.walk_ms = kidnap_walk_timeout_ms(peo_ent_coords(target), peo_ent_coords(veh));
            }

            int pstate = kidnap_seat_state(target, veh, (int)g_kidnap.target_seat);
            if (pstate == 1) {
                peo_logf("[GangKidnap] 目标后座双向确认 order=%d seat=%d",
                         g_order.order_id, (int)g_kidnap.target_seat);
                kidnap_enter_stage(ctx, KIDNAP_BOARD_CREW);
                break;
            }
            if (elapsed >= g_kidnap.walk_ms) {
                if (!kidnap_wait_for_seat(ctx->now_ms, target, veh, g_kidnap.target_seat)) {
                    finish_order("kidnap_target_board_failed", 0, "滴滴绑架: 目标未能上车，行动中止");
                    return;
                }
                break;
            }
            if (pstate < 0) {
                int alt = kidnap_pick_rear_seat(veh);
                if (alt < 0 || peo_ped_is_in_any_vehicle(target)) {
                    finish_order("kidnap_seat_conflict", 0, "滴滴绑架: 目标座位冲突，行动中止");
                    return;
                }
                if (alt != (int)g_kidnap.target_seat) {
                    g_kidnap.target_seat          = (int8_t)alt;
                    g_kidnap.target_board_sent    = 0U;
                    g_kidnap.target_board_retried = 0U;
                }
            }

            if (!(g_kidnap.voice_flags & KIDNAP_V_BOARD_WHIMPER)) {
                peo_speech_play_ped_any(target, k_kidnap_beg_whimper_ctx, 4U);
                g_kidnap.voice_flags |= KIDNAP_V_BOARD_WHIMPER;
            }

            /* 对齐 mod_arrest.c：只发一次上车任务防卡门，仅在 4 秒后停步不动时最多补发一次 */
            if (!g_kidnap.target_board_sent) {
                g_kidnap.target_board_sent = 1U;
                peo_task_enter_vehicle(target, veh, (int)g_kidnap.walk_ms,
                                       (int)g_kidnap.target_seat, 1.5f, 1);
                peo_logf("[GangKidnap] 单发目标押送上车 order=%d seat=%d timeout=%u",
                         g_order.order_id, (int)g_kidnap.target_seat, g_kidnap.walk_ms);
            } else if (elapsed >= 4000U && !g_kidnap.target_board_retried &&
                       g_kidnap.walk_ms > elapsed + 4000U &&
                       !peo_ped_is_in_any_vehicle(target) &&
                       (peo_ent_speed(target) <= 0.25f || peo_ped_is_fleeing(target)) &&
                       kidnap_seat_empty(veh, (int)g_kidnap.target_seat)) {
                g_kidnap.target_board_retried = 1U;
                kidnap_refocus(target);
                peo_task_enter_vehicle(target, veh, (int)(g_kidnap.walk_ms - elapsed),
                                       (int)g_kidnap.target_seat, 1.5f, 1);
                peo_logf("[GangKidnap] 目标卡步补发一次上车 order=%d seat=%d",
                         g_order.order_id, (int)g_kidnap.target_seat);
            }

            if (guard_due) {
                g_kidnap.last_guard_ms = ctx->now_ms;
                /* 动手者贴身跟送，给车门留出空间，再由两名看守外围跟进。 */
                if (!peo_ped_is_in_any_vehicle(enf->ref) && kidnap_standing(enf->ref)) {
                    kidnap_refocus(enf->ref);
                    peo_ped_holster(enf->ref);
                    peo_task_go_to_entity(enf->ref, target, 5000, 1.9f, 1.8f);
                }
                kidnap_order_guards_aim(enf_idx, target, 1, ctx->now_ms);
            }
            break;
        }

        case KIDNAP_BOARD_CREW: {
            if (!g_kidnap.walk_ms) {
                g_kidnap.walk_ms = kidnap_walk_timeout_ms(peo_ent_coords(enf->ref), peo_ent_coords(veh));
                if (g_kidnap.walk_ms < 14000U) g_kidnap.walk_ms = 14000U;
            }
            int ready = kidnap_board_crew(ctx, veh, enf_idx, g_kidnap.target_seat, 2.0f);
            if (ready > 0) {
                kidnap_enter_stage(ctx, KIDNAP_DRIVE_REMOTE);
            } else if (ready < 0) {
                finish_order("kidnap_driver_board_failed", 0, "滴滴绑架: 司机未能上车，行动中止");
                return;
            }
            break;
        }

        case KIDNAP_DRIVE_REMOTE: {
            PeoEntityRef driver = enf->ref;
            if (kidnap_seat_state(driver, veh, -1) != 1) {
                finish_order("kidnap_driver_lost", 0, "滴滴绑架: 司机已离开驾驶座，行动中止");
                return;
            }
            if (!g_kidnap.doors_locked) {
                peo_veh_set_doors_locked(veh, 4);
                peo_veh_set_engine_on(veh, 1);
                g_kidnap.doors_locked = 1U;
            }
            if (!g_kidnap.site_selected) {
                kidnap_pick_remote_site(ctx, g_kidnap.origin_pos, target);
                peo_hud_show_text("滴滴绑架: 押送途中");
            }
            PeoVec3 vpos = peo_ent_coords(veh);
            float dist_site = peo_dist(vpos, g_kidnap.site_pos);
            float spd = peo_ent_speed(veh);
            /* 抵达必须同时满足位置和车速。刹车期间也要重查，防止滑出目的地。 */
            if (dist_site <= KIDNAP_ARRIVAL_RADIUS && spd <= KIDNAP_STOP_SPEED) {
                peo_logf("[GangKidnap] 抵达偏僻处 distSite=%.1f speed=%.1f", dist_site, spd);
                kidnap_unlock_vehicle();
                kidnap_enter_stage(ctx, KIDNAP_UNLOAD_SITE);
                break;
            }
            if (elapsed >= KIDNAP_DRIVE_TIMEOUT_MS) {
                peo_logf("[GangKidnap] 押送超时 distSite=%.1f speed=%.1f", dist_site, spd);
                finish_order("kidnap_drive_timeout", 0, "滴滴绑架: 押送超时，行动中止");
                return;
            }
            if (dist_site <= KIDNAP_ARRIVAL_RADIUS) {
                if (!g_kidnap.braking) {
                    g_kidnap.braking = 1U;
                    g_kidnap.brake_ms = ctx->now_ms;
                    peo_veh_halt(veh, 6.0f, 3);
                } else if (ctx->now_ms - g_kidnap.brake_ms >= KIDNAP_BRAKE_TIMEOUT_MS) {
                    finish_order("kidnap_brake_timeout", 0, "滴滴绑架: 车辆未能停稳，行动中止");
                    return;
                }
                break;
            }
            g_kidnap.braking = 0U;
            if (!g_kidnap.drive_ordered || ctx->now_ms - g_kidnap.last_cmd_ms >= 2400U) {
                g_kidnap.last_cmd_ms   = ctx->now_ms;
                g_kidnap.drive_ordered = 1U;
                peo_task_veh_drive_to_dest(driver, veh, g_kidnap.site_pos, 22.0f, 0x000C002CU);
            }
            break;
        }

        case KIDNAP_UNLOAD_SITE: {
            if (!g_kidnap.unload_ordered) {
                g_kidnap.unload_ordered = 1U;
                peo_hud_show_text("滴滴绑架: 已抵偏僻处，帮派正在押目标下车");
            }

            int all_out = 1;
            int target_in = peo_ped_is_in_any_vehicle(target);
            if (target_in) {
                all_out = 0;
                if (!(g_kidnap.unload_sent & 0x10U)) {
                    g_kidnap.unload_sent |= 0x10U;
                    peo_task_leave_any_vehicle(target, 0, 0);
                } else if (elapsed >= 4000U && !(g_kidnap.unload_retried & 0x10U)) {
                    g_kidnap.unload_retried |= 0x10U;
                    peo_task_leave_any_vehicle(target, 0, 0);
                } else if (elapsed >= 6500U && !(g_kidnap.unload_retried & 0x20U)) {
                    g_kidnap.unload_retried |= 0x20U;
                    peo_task_leave_any_vehicle(target, 0, 16);
                }
            } else if (guard_due) {
                peo_task_hands_up(target, 12000, enf->ref);
            }

            for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                GangMember *m = &g_order.members[i];
                if (!kidnap_crew_ready(i)) continue;
                uint8_t bit = (uint8_t)(1U << i);
                if (peo_ped_is_in_any_vehicle(m->ref)) {
                    all_out = 0;
                    if (!(g_kidnap.unload_sent & bit)) {
                        g_kidnap.unload_sent |= bit;
                        peo_task_leave_any_vehicle(m->ref, 0, 0);
                    } else if (elapsed >= 4000U && !(g_kidnap.unload_retried & bit)) {
                        g_kidnap.unload_retried |= bit;
                        peo_task_leave_any_vehicle(m->ref, 0, 0);
                    }
                } else if (guard_due) {
                    kidnap_ensure_member_armed(m, ctx->now_ms);
                    peo_task_go_to_entity_aiming(m->ref, target, target, 1.75f, 3.6f);
                }
            }
            if (guard_due) g_kidnap.last_guard_ms = ctx->now_ms;

            if (all_out && elapsed >= 1200U) {
                kidnap_enter_stage(ctx, KIDNAP_THREATEN_BEG);
                peo_hud_show_text("滴滴绑架: 帮派举枪威胁，目标正在求饶");
            } else if (elapsed >= 9000U) {
                finish_order("kidnap_unload_timeout", 0, "滴滴绑架: 未能完成下车，行动中止");
                return;
            }
            break;
        }

        case KIDNAP_THREATEN_BEG: {
            if (!g_kidnap.target_exec_vuln) {
                peo_ped_set_block_events(target, 1);
                peo_ped_set_flee_attr(target, 0, 0);
                peo_ped_set_keep_task(target, 1);
                peo_ped_set_vulnerable_to_execution(target, 1);
                g_kidnap.target_exec_vuln = 1U;
            }
            if (guard_due) {
                g_kidnap.last_guard_ms = ctx->now_ms;
                if (peo_ped_is_in_any_vehicle(target)) {
                    peo_task_leave_any_vehicle(target, 0, 16);
                } else {
                    peo_task_hands_up(target, 10000, enf->ref);
                }
                kidnap_order_all_aim(target, ctx->now_ms);
            }

            if (!(g_kidnap.voice_flags & KIDNAP_V_SITE_THREAT) && elapsed >= 150U) {
                peo_speech_play_ped_any(enf->ref, k_kidnap_threat_ctx, 2U);
                g_kidnap.voice_flags |= KIDNAP_V_SITE_THREAT;
            }
            if (!(g_kidnap.voice_flags & KIDNAP_V_SITE_BEG1) && elapsed >= 1100U) {
                peo_speech_play_ped_any(target, k_kidnap_surrender_ctx, 3U);
                g_kidnap.voice_flags |= KIDNAP_V_SITE_BEG1;
            }
            if (!(g_kidnap.voice_flags & KIDNAP_V_SITE_BEG2) && elapsed >= 3200U) {
                peo_speech_play_ped_any(target, k_kidnap_beg_whimper_ctx, 4U);
                g_kidnap.voice_flags |= KIDNAP_V_SITE_BEG2;
            }

            if (elapsed >= 5200U) {
                kidnap_enter_stage(ctx, KIDNAP_EXECUTE);
                ensure_gang_rel_groups(ctx);
                peo_hud_show_text("滴滴绑架: 帮派正在处决目标");
            }
            break;
        }

        case KIDNAP_EXECUTE: {
            /* 只采用 update_targets 核实同一实体死亡的结果，重伤、失联或超时都不算完成。 */
            if (g_order.targets[0].state == TARGET_DEAD) {
                if (!g_kidnap.target_executed) {
                    g_kidnap.target_executed = 1U;
                    g_kidnap.exec_done_ms    = ctx->now_ms;
                    kidnap_release_target_control();
                    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                        GangMember *m = &g_order.members[i];
                        if (!kidnap_crew_ready(i)) continue;
                        peo_task_clear(m->ref);
                        if (peo_ent_exists(target)) peo_task_gang_face(m->ref, target);
                    }
                    peo_logf("[GangKidnap] 目标已确认处决死亡 order=%d", g_order.order_id);
                }
                if (ctx->now_ms - g_kidnap.exec_done_ms >= 900U) {
                    kidnap_enter_stage(ctx, KIDNAP_ESCAPE);
                    ensure_gang_rel_groups(ctx);
                    peo_hud_show_text("滴滴绑架: 目标已被处决，帮派正在逃离现场");
                }
                break;
            }

            if (!g_kidnap.exec_fired) {
                g_kidnap.exec_fired  = 1U;
                g_kidnap.last_cmd_ms = ctx->now_ms;
                ensure_gang_rel_groups(ctx);
                if (!(g_kidnap.voice_flags & KIDNAP_V_EXEC_SHOCK)) {
                    peo_speech_play_ped_any(target, k_kidnap_shock_ctx, 3U);
                    g_kidnap.voice_flags |= KIDNAP_V_EXEC_SHOCK;
                }
                for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                    GangMember *m = &g_order.members[i];
                    if (!kidnap_crew_ready(i)) continue;
                    kidnap_ensure_member_armed(m, ctx->now_ms);
                    peo_task_force_shoot_at_entity(m->ref, target, 4500);
                }
            } else if (ctx->now_ms - g_kidnap.last_cmd_ms >= 2000U) {
                g_kidnap.last_cmd_ms = ctx->now_ms;
                for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                    GangMember *m = &g_order.members[i];
                    if (!kidnap_crew_ready(i)) continue;
                    kidnap_ensure_member_armed(m, ctx->now_ms);
                    if (elapsed < 2400U) {
                        peo_task_force_shoot_at_entity(m->ref, target, 3500);
                    } else {
                        peo_ped_register_target(m->ref, target);
                        peo_task_combat_ped(m->ref, target);
                    }
                }
            }

            if (elapsed >= 14000U) {
                peo_logf("[GangKidnap] 处决超时兜底转入逃离 order=%d", g_order.order_id);
                kidnap_release_target_control();
                kidnap_enter_stage(ctx, KIDNAP_ESCAPE);
                ensure_gang_rel_groups(ctx);
                peo_hud_show_text("滴滴绑架: 行动超时，帮派正在撤离");
            }
            break;
        }

        case KIDNAP_ESCAPE: {
            if (!g_kidnap.escape_cleared) {
                g_kidnap.escape_cleared = 1U;
                g_kidnap.escape_origin  = peo_ent_coords(veh);
                g_kidnap.walk_ms        = kidnap_walk_timeout_ms(peo_ent_coords(enf->ref), peo_ent_coords(veh));
                if (g_kidnap.walk_ms < 12000U) g_kidnap.walk_ms = 12000U;
                ensure_gang_rel_groups(ctx);
                peo_veh_set_doors_locked(veh, 1);
                for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                    GangMember *m = &g_order.members[i];
                    if (!kidnap_crew_ready(i)) continue;
                    peo_task_clear(m->ref);
                    peo_ped_holster(m->ref);
                }
            }

            if (!g_kidnap.escape_driving) {
                int ready = kidnap_board_crew(ctx, veh, enf_idx, -1, 2.2f);
                if (ready < 0) {
                    kidnap_finish_escape(ctx);
                    return;
                }
                if (ready > 0) {
                    g_kidnap.escape_driving  = 1U;
                    g_kidnap.escape_drive_ms = ctx->now_ms;
                    g_kidnap.last_cmd_ms     = 0U;
                    peo_veh_set_engine_on(veh, 1);
                }
                break;
            }

            PeoEntityRef driver = enf->ref;
            if (kidnap_seat_state(driver, veh, -1) != 1) {
                kidnap_finish_escape(ctx);
                return;
            }
            if (g_kidnap.last_cmd_ms == 0U || ctx->now_ms - g_kidnap.last_cmd_ms >= 2400U) {
                g_kidnap.last_cmd_ms = ctx->now_ms;
                peo_task_veh_flee_coord(driver, veh, g_kidnap.escape_origin, 28.0f);
            }

            float dist_escape = peo_dist(peo_ent_coords(veh), g_kidnap.escape_origin);
            if (dist_escape >= 140.0f || ctx->now_ms - g_kidnap.escape_drive_ms >= 14000U) {
                kidnap_finish_escape(ctx);
            }
            break;
        }

        default:
            finish_order("kidnap_invalid", 0, NULL);
            break;
    }
}
