/* 滴滴占点：围绕 hold_center 动态半径区域持续清场与巡逻，
 * 严禁帮派队员逃跑，支持多轮增援，仅在玩家手机下达撤退或全部增援阵亡后结束。 */
#pragma once

#define GANG_HOLD_CMD_MS            1200U
#define GANG_HOLD_LAND_MS            100U /* 独立的一次离车后复查 */
#define GANG_HOLD_FIRE_GRACE_MS      500U /* 连射间隔内不切换任务 */

static PeoPedSnap s_hold_enemies[PEO_MAX_SCANNED_PEDS];
static uint8_t s_hold_assigned[PEO_MAX_SCANNED_PEDS];

static float hold_radius_val(void) {
    float r = g_order.hold_radius;
    if (!(r >= 5.0f && r <= 30.0f)) r = 20.0f;
    return r;
}

static float hold_retaliate_radius(void) {
    float r = hold_radius_val() + 35.0f;
    return r < 55.0f ? 55.0f : r;
}

/* 仅向独立警察组建立队伍单向敌意，不改变警方对任何阵营的判断。
 * 通用组、保护对象共用的组、超出可回收容量的组，均只按个体接敌。 */
static void hold_register_enemy_group(const PeoFrameCtx *ctx, uint32_t group) {
    if (!group || !g_rel_gang_crew || group == g_rel_gang_crew || group == g_rel_gang_target ||
        group == PEO_REL_PLAYER || group == PEO_REL_CIVMALE || group == PEO_REL_CIVFEMALE ||
        g_order.exiting) return;
    for (uint8_t i = 0; i < g_order.hold_enemy_group_cnt; ++i) {
        if (g_order.hold_enemy_groups[i] == group) return;
    }
    if (g_order.hold_enemy_group_cnt >= sizeof(g_order.hold_enemy_groups) / sizeof(g_order.hold_enemy_groups[0]) ||
        (ctx->player_valid && group == peo_ped_get_rel_group(ctx->player_ref)) ||
        (peo_ref_valid(ctx->partner_ref) && peo_ent_exists(ctx->partner_ref) &&
         group == peo_ped_get_rel_group(ctx->partner_ref))) return;
    g_order.hold_enemy_groups[g_order.hold_enemy_group_cnt++] = group;
    peo_ped_set_rel_between(5, g_rel_gang_crew, group);
}

static void hold_apply_no_flee(GangMember *m, uint32_t now, int force) {
    if (!force && m->hold_no_flee_ms && now - m->hold_no_flee_ms < 2000U) return;
    m->hold_no_flee_ms = now;
    ensure_crew_group(m->ref);
    peo_ped_set_flee_attr(m->ref, 0x7FF, 0);
    peo_ped_set_combat_attr(m->ref, 5, 1);
    peo_ped_set_combat_attr(m->ref, 46, 1);
    peo_ped_set_block_events(m->ref, 1);
    peo_ped_set_keep_task(m->ref, 1);
    peo_ped_set_can_law_arrest(m->ref, 0);
}

static void hold_enter_stage(const PeoFrameCtx *ctx) {
    g_order.stage = GANG_HOLD;
    g_order.stage_enter_ms = ctx->now_ms;
    int inside = 0;
    float radius = hold_radius_val();
    for (int v = 0; v < GANG_MAX_VEHICLES; ++v) {
        GangVehicle *gv = &g_order.vehs[v];
        if (!gv->active || !peo_ref_valid(gv->ref) || !peo_ent_exists(gv->ref) || peo_ent_is_dead(gv->ref))
            continue;
        peo_veh_set_engine_on(gv->ref, 0);
        peo_veh_set_doors_locked(gv->ref, 2);
    }
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || !peo_ent_exists(m->ref) || peo_ent_is_dead(m->ref)) continue;
        if (peo_dist_sq(peo_ent_coords(m->ref), g_order.hold_center) <= radius * radius) inside = 1;
    }
    int r_int = (int)(radius + 0.5f);
    peo_logf("[GangHold] 队员离车 order=%d wave=%u inside=%d radius=%dm center=(%.1f,%.1f,%.1f)",
             g_order.order_id, (unsigned)g_order.wave_num, inside, r_int,
             (double)g_order.hold_center.x, (double)g_order.hold_center.y, (double)g_order.hold_center.z);
    char msg[96];
    peo_snprintf(msg, sizeof(msg), inside ? "已进入目标区域 (%dm)，下达撤退前将持续清场巡逻" :
                                          "队员已下车，正在步行赶往目标区域 (%dm)", r_int);
    peo_hud_show_text(msg);
}

/* 先核对身份再查询交战关系。快照可能早于本帧的归还、抓捕和上车。 */
static int hold_enemy_valid(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (!p || !p->slot || p->is_dead || p->is_cuffed || p->is_being_arrested ||
        p->is_player || p->is_partner ||
        (ctx->player_ptr && p->ptr == ctx->player_ptr) ||
        peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref) ||
        !peo_ref_valid(p->ref) || peo_is_virtual_anchor_slot(p->slot) ||
        peo_is_gang_member_slot(p->slot) || is_crew_ref(p->ref) ||
        peo_is_suspect_in_arrest_session(p->slot) || (p->is_cop && mod_arrest_has_officer(p->slot)) ||
        !peo_ent_exists(p->ref))
        return 0;
    void *ptr = peo_resolve_entity_ref(&p->ref);
    return ptr && (!p->ptr || p->ptr == ptr) && peo_entity_slot(ptr) == p->slot &&
           !peo_ent_is_dead(p->ref) && !peo_ped_is_fatally_injured(p->ref) &&
           !peo_ped_is_being_arrested(p->ref) && !peo_ped_is_cuffed(p->ref);
}

static int hold_enemy_in_zone(const PeoPedSnap *p, const GangMember *members, int member_cnt) {
    float r = hold_radius_val();
    float d2 = peo_dist_sq(p->pos, g_order.hold_center);
    /* 圈内仍按个体清场，外圈把全部到场警力作为敌方，无须等每名警员先开火。 */
    if (d2 <= r * r || p->is_cop) return 1;
    for (int i = 0; i < member_cnt; ++i) {
        if (!members[i].active || !peo_ent_exists(members[i].ref)) continue;
        if (peo_ped_in_combat_with(p->ref, members[i].ref) ||
            peo_ent_damaged_by(members[i].ref, p->ref)) return 1;
    }
    return 0;
}

#include "gang_hold_path.h"

static void hold_forget_target(GangMember *m) {
    hold_walk_reset(m);
    m->last_cmd_ms = m->hold_engage_ms = m->hold_last_fire_ms = 0U;
    m->hold_burst_stage = 0U;
    m->hold_target = (PeoEntityRef){0};
}

static int hold_visible_in_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    for (int i = 0; i < ctx->ped_count; ++i)
        if (peo_ref_equal(ctx->peds[i].ref, ref)) return 1;
    return 0;
}

static int hold_ready(const GangMember *m, uint32_t now) {
    return m->active && m->dismounted && now - m->hold_exit_ms >= GANG_HOLD_LAND_MS &&
           crew_member_exists(m) && !peo_ent_is_dead(m->ref) && !peo_ped_is_fatally_injured(m->ref) &&
           !gang_member_in_custody(m) && peo_task_can_issue(m->ref);
}

/* 车队分批下车时，队员实际位置可能离圆心几十米。只要看得见身边
 * 的警员就地接战，同时保留据点外原有的警戒范围。 */
static int hold_in_reach(const PeoPedSnap *p, float dist, float from_center, float r, int ranged) {
    if (p->is_cop && dist <= 35.f) return 1;
    float alert = hold_retaliate_radius();
    float zone = peo_dist_sq(p->pos, g_order.hold_center);
    if (!(zone <= alert * alert)) return 0;
    if (zone > r * r && (!ranged || from_center > r + 5.f)) return 0;
    return from_center <= r + 10.f || dist <= 30.f;
}

static int hold_command_squad(const PeoFrameCtx *ctx, GangMember *members, int wave_index,
                              const PeoPedSnap *enemies, int enemy_count) {
    uint32_t now = ctx->now_ms;
    float r = hold_radius_val();
    float r2 = r * r;
    int at_post = 0;

    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &members[i];
        if (!hold_ready(m, now)) continue;

        if (peo_ped_is_in_any_vehicle(m->ref)) {
            if (now - m->last_cmd_ms >= 2500U && peo_ref_valid(peo_ped_get_vehicle(m->ref))) {
                m->last_cmd_ms = now;
                m->hold_exit_ms = now;
                peo_task_leave_any_vehicle(m->ref, 0, 0);
            }
            continue;
        }
        if (peo_ref_valid(peo_ped_get_vehicle(m->ref)) ||
            peo_ped_is_ragdoll(m->ref) || peo_ped_is_stunned(m->ref) ||
            peo_ped_was_knocked_out(m->ref) || peo_ped_is_getting_up(m->ref)) continue;

        PeoVec3 mpos = peo_ent_coords(m->ref);
        float d_center = peo_dist(mpos, g_order.hold_center);
        /* 首波负责开路。增援未进圈或已追出圈时只响应真实交火，
         * 不因途中看见巡警改派。下方的走位逻辑在脱战后继续回防。 */
        int defend = wave_index == 0 || d_center <= r;
        at_post |= defend;
        int candidates = defend ? enemy_count : 0;

        /* 追捕、占点和绑架共用遇警反击。让出任务的同时废弃上一条移动路线。 */
        if (gang_police_fight(ctx, m)) {
            hold_walk_reset(m);
            m->hold_idle_ms = 0;
            continue;
        }

        /* 首枪、近战和原生接敌优先于惊慌纠偏、配装、换目标及守点走位。
         * 只有确认正在攻击受保护角色时才中止已有交战。 */
        int friendly = targeting_ally(m, ctx, m->hold_target);
        if (!friendly && (peo_ped_is_shooting(m->ref) || peo_ped_is_in_melee(m->ref))) {
            if (!(m->ground_logged & GROUND_OBSERVED)) {
                m->ground_logged |= GROUND_OBSERVED;
                if (peo_ctrl()->cfg.debug_log)
                    peo_logf("[GangHold] observed order=%d member=0x%X assigned=%d t=%u",
                             g_order.order_id, m->slot, peo_ref_valid(m->hold_target), now);
            }
            hold_walk_reset(m);
            m->hold_idle_ms = 0;
            m->hold_last_fire_ms = m->last_cmd_ms = m->hold_engage_ms = now;
            m->hold_burst_stage = 0U;
            continue;
        }
        if (!friendly && m->hold_last_fire_ms && now - m->hold_last_fire_ms < GANG_HOLD_FIRE_GRACE_MS)
            continue;
        int fighting = !friendly && peo_ped_is_in_combat(m->ref);
        int assigned = fighting && peo_ref_valid(m->hold_target) && peo_ent_exists(m->hold_target) &&
                       peo_ped_in_combat_with(m->ref, m->hold_target);
        int lost_line = 0, idle_officer = 0;
        if (fighting && !assigned) {
            /* 原生接战标记可能长留。先给游戏让行，再允许没有任何攻击动作的
             * 队员重新找可见目标或继续进圈。绝不清除不属于本单的原生任务。 */
            if (peo_ref_valid(m->hold_target)) hold_forget_target(m);
            if (!m->hold_idle_ms) m->hold_idle_ms = now;
            if (now - m->hold_idle_ms < 4500U) {
                hold_walk_reset(m);
                continue;
            }
        } else m->hold_idle_ms = 0;
        int ranged = m->gear.role != GR_MELEE && peo_ped_is_armed(m->ref, 4);
        if (assigned) {
            int engaged = 0;
            for (int e = 0; e < candidates; ++e) {
                if (!peo_ref_equal(enemies[e].ref, m->hold_target)) continue;
                if (!hold_in_reach(&enemies[e], peo_dist(mpos, enemies[e].pos), d_center, r, ranged)) break;
                if (!peo_ent_has_los(m->ref, m->hold_target)) {
                    lost_line = 1;
                    break;
                }
                /* 原生已接战并不保证真开火。对持续可见警员，连续五秒
                 * 没有任何攻击动作才走下方的跟瞄和点射恢复。 */
                idle_officer = enemies[e].is_cop && ranged &&
                               m->gear.role != GR_GRENADE && m->gear.role != GR_ROCKET &&
                               now - m->hold_engage_ms >= 5000U;
                if (!idle_officer && s_hold_assigned[e] < 255U) ++s_hold_assigned[e];
                engaged = 1;
                break;
            }
            if (engaged && !idle_officer) {
                m->last_cmd_ms = now;
                m->hold_burst_stage = 0U;
                continue;
            }
            if (!engaged && now - m->last_cmd_ms < SNAPSHOT_GRACE_MS &&
                !hold_visible_in_snapshot(ctx, m->hold_target)) continue;
        }
        hold_apply_no_flee(m, now, 0);
        /* 逃跑标志可迟于任务结束才消失，给新任务留出完整的跟瞄、点射时间。 */
        int fleeing = peo_ped_is_fleeing(m->ref);
        if (!fleeing) m->hold_panic_ms = 0U;
        int panic = fleeing && (!m->hold_panic_ms || now - m->hold_panic_ms >= 4500U);
        /* 误伤标记可能连续多帧有效，避免重复清理并重派同一目标。 */
        if (friendly && m->hold_guard_ms && now - m->hold_guard_ms < 2000U &&
            !peo_ped_is_shooting(m->ref) && !peo_ped_is_in_melee(m->ref)) continue;
        if (panic || friendly) {
            if (friendly) m->hold_guard_ms = now;
            if (panic) m->hold_panic_ms = now;
            if (friendly || peo_ref_valid(m->hold_target) || m->patrol_ms) peo_task_clear(m->ref);
            hold_apply_no_flee(m, now, 1);
            hold_forget_target(m);
        }

        if (g_order.scanning) check_ground_gear(m, now);

        int best = -1;
        int best_in_zone = 0;
        float best_dist = 0.0f;
        int best_score = -100000;

        for (int e = 0; e < candidates; ++e) {
            const PeoPedSnap *ep = &enemies[e];
            /* 圈内隔墙人群曾在数帧内夺走走位。没有直视不主动追人，
             * 实际遭警员攻击由上方共用反击处理。 */
            float d = peo_dist(mpos, ep->pos);
            if (!hold_in_reach(ep, d, d_center, r, ranged) || !peo_ent_has_los(m->ref, ep->ref)) continue;
            int in_zone = peo_dist_sq(ep->pos, g_order.hold_center) <= r2;

            int score = 0;
            if (peo_ped_in_combat_with(ep->ref, m->ref)) score += 350;
            if (in_zone) score += 220;
            if (ep->is_cop) score += peo_ped_is_shooting(ep->ref) ? 550 : 380;
            else if (peo_ped_is_armed(ep->ref, 4)) score += 160;
            if (peo_ref_equal(m->hold_target, ep->ref)) score += 100;
            score -= (int)s_hold_assigned[e] * 70;
            score -= (int)d;
            if (score > best_score) {
                best_score = score;
                best = e;
                best_in_zone = in_zone;
                best_dist = d;
            }
        }

        if (best >= 0) {
            if (s_hold_assigned[best] < 255U) ++s_hold_assigned[best];
            const PeoPedSnap *target = &enemies[best];
            if (!hold_enemy_valid(ctx, target)) continue;
            int same_tgt = peo_ref_equal(m->hold_target, target->ref);
            if (!same_tgt) {
                hold_walk_reset(m);
                m->hold_idle_ms = 0;
                m->hold_target = target->ref;
                m->hold_engage_ms = now;
                m->last_cmd_ms = now;
                m->hold_burst_stage = 0U;
                if (peo_ctrl()->cfg.debug_log)
                    peo_logf("[GangHold] engage order=%d member=0x%X target=0x%X cop=%u los=1 t=%u",
                             g_order.order_id, m->slot, target->slot, (unsigned)target->is_cop, now);
                peo_ped_register_target(m->ref, target->ref);
                peo_task_combat_ped(m->ref, target->ref);
                continue;
            }

            uint32_t engaged_ms = now - m->hold_engage_ms;
            if (!idle_officer && peo_ped_in_combat_with(m->ref, target->ref)) continue;

            if (engaged_ms >= 2800U && ranged &&
                m->gear.role != GR_GRENADE && m->gear.role != GR_ROCKET) {
                if (m->hold_burst_stage == 0U) {
                    m->hold_burst_stage = 1U;
                    m->last_cmd_ms = now;
                    peo_ped_register_target(m->ref, target->ref);
                    float stop = best_in_zone ? 6.0f : best_dist + 1.0f;
                    peo_task_follow_entity_aiming(m->ref, target->ref, target->ref, 2000, stop, 1.8f);
                } else if (m->hold_burst_stage == 1U && now - m->last_cmd_ms >= 500U) {
                    m->hold_burst_stage = 2U;
                    m->last_cmd_ms = now;
                    peo_task_force_shoot_at_entity(m->ref, target->ref, 1200);
                } else if (m->hold_burst_stage >= 2U && now - m->last_cmd_ms >= 1400U) {
                    m->hold_burst_stage = 0U;
                    m->hold_engage_ms = now;
                    m->last_cmd_ms = now;
                    peo_task_combat_ped(m->ref, target->ref);
                }
                continue;
            }

            if (now - m->last_cmd_ms >= GANG_HOLD_CMD_MS) {
                m->last_cmd_ms = now;
                peo_ped_register_target(m->ref, target->ref);
                peo_task_combat_ped(m->ref, target->ref);
            }
            continue;
        }

        if (lost_line && now - m->last_cmd_ms < GANG_HOLD_CMD_MS) continue;
        if (fighting && !assigned && d_center <= r && m->walk_phase == HOLD_WALK_NONE) continue;
        /* 旧目标离场后停止追击，再恢复守点。 */
        if (peo_ref_valid(m->hold_target)) {
            if (assigned) peo_task_clear(m->ref);
            hold_forget_target(m);
        }
        /* 同一路口下车的多波队员错开进圈位置，避免在老兵身后排队。 */
        hold_walk(m, (i + wave_index * 5) % GANG_MAX_MEMBERS, mpos, now);
    }
    return at_post;
}

/* 警员离开现场就撤掉该组的敌意。警民混用的组始终按个体处理。 */
static void hold_sync_police_groups(const PeoFrameCtx *ctx, const PeoPedSnap *enemies, int count) {
    uint32_t groups[PEO_MAX_SCANNED_PEDS];
    int n = 0;
    float radius = hold_retaliate_radius();
    for (int i = 0; i < count; ++i) {
        /* 圈外队员的近身警员只作个体接战，不扩大关系组敌意范围。 */
        if (!enemies[i].is_cop || peo_dist_sq(enemies[i].pos, g_order.hold_center) > radius * radius)
            continue;
        uint32_t group = peo_ped_get_rel_group(enemies[i].ref);
        int j = 0;
        while (j < n && groups[j] != group) ++j;
        if (group && j == n) groups[n++] = group;
    }
    for (int i = 0; n && i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->is_cop || p->is_dead || !peo_ref_valid(p->ref) || !peo_ent_exists(p->ref)) continue;
        uint32_t group = peo_ped_get_rel_group(p->ref);
        for (int j = 0; j < n; ++j) {
            if (groups[j] == group) {
                groups[j] = groups[--n];
                break;
            }
        }
    }
    uint8_t keep = 0;
    for (uint8_t i = 0; i < g_order.hold_enemy_group_cnt; ++i) {
        uint32_t group = g_order.hold_enemy_groups[i];
        int j = 0;
        while (j < n && groups[j] != group) ++j;
        if (j < n) g_order.hold_enemy_groups[keep++] = group;
        else peo_ped_set_rel_between(3, g_rel_gang_crew, group);
    }
    g_order.hold_enemy_group_cnt = keep;
    for (int i = 0; i < n; ++i) hold_register_enemy_group(ctx, groups[i]);
}

static int hold_collect_enemies(const PeoFrameCtx *ctx, PeoPedSnap *out, int cap) {
    int n = 0;
    float radius = hold_retaliate_radius();
    for (int i = 0; i < ctx->ped_count && n < cap; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if ((!p->is_cop && !(peo_dist_sq(p->pos, g_order.hold_center) <= radius * radius)) ||
            !hold_enemy_valid(ctx, p)) continue;
        if (!hold_enemy_in_zone(p, g_order.members, GANG_MAX_MEMBERS)) {
            int aggro_evac = 0;
            for (int w = 0; w < GANG_MAX_WAVES && !aggro_evac; ++w) {
                if (g_order.evac[w].active &&
                    hold_enemy_in_zone(p, g_order.evac[w].members, GANG_MAX_MEMBERS))
                    aggro_evac = 1;
            }
            if (!aggro_evac) continue;
        }
        if (p->in_vehicle || peo_ped_is_in_any_vehicle(p->ref)) {
            PeoEntityRef car = peo_ped_get_vehicle(p->ref);
            if (peo_ref_valid(car) &&
                ((ctx->player_valid && peo_ref_equal(car, peo_ped_get_vehicle(ctx->player_ref))) ||
                 (peo_ref_valid(ctx->partner_ref) && peo_ent_exists(ctx->partner_ref) &&
                  peo_ref_equal(car, peo_ped_get_vehicle(ctx->partner_ref))))) continue;
        }
        out[n++] = *p;
    }
    return n;
}

/* 增援换波后，留守队员也走同一套阵亡、重伤和失联注销流程。 */
static int hold_count_garrison(const PeoFrameCtx *ctx) {
    int alive = 0;
    for (int i = 0; i < GANG_MAX_WAVES; ++i) {
        EvacWave *w = &g_order.evac[i];
        if (!w->active) continue;
        int remaining = 0;
        for (int j = 0; j < GANG_MAX_MEMBERS; ++j)
            remaining += retained_alive(ctx, w, &w->members[j]);
        if (!remaining) {
            release_group(w->members, w->vehs, 0);
            w->active = 0;
        }
        alive += remaining;
    }
    return alive;
}

/* 先下车的小队和留守老兵共享一次索敌与分配，避免各波重复改派。 */
static void hold_dispatch(const PeoFrameCtx *ctx, int current) {
    hold_path_begin();
    int enemy_cnt = hold_collect_enemies(ctx, s_hold_enemies, PEO_MAX_SCANNED_PEDS);
    peo_memset(s_hold_assigned, 0, sizeof(s_hold_assigned));
    int defending = 0;
    if (current) defending = hold_command_squad(ctx, g_order.members, g_order.wave_num - 1, s_hold_enemies, enemy_cnt);
    for (int w = 0; w < GANG_MAX_WAVES; ++w) {
        if (!g_order.evac[w].active) continue;
        defending |= hold_command_squad(ctx, g_order.evac[w].members, w, s_hold_enemies, enemy_cnt);
    }
    if (!defending) hold_restore_enemy_groups();
    else if (g_order.scanning || !g_order.hold_enemy_group_cnt)
        hold_sync_police_groups(ctx, s_hold_enemies, enemy_cnt);
}

static void hold_tick_garrison(const PeoFrameCtx *ctx) {
    if (!g_order.hold_mode || g_order.exiting) return;
    int early = 0;
    if (g_order.stage == GANG_DRIVING) {
        for (int i = 0; i < GANG_MAX_MEMBERS; ++i)
            if (g_order.members[i].active && g_order.members[i].dismounted) { early = 1; break; }
    }
    if (hold_count_garrison(ctx) || early) hold_dispatch(ctx, early);
    else hold_restore_enemy_groups();
}

/* 同一订单只允许一支在途车队。按所有仍受本单调度的守军计数，
 * 失联和已移交拘捕的队员同样不再占编制，单纯交火不消耗波次。 */
static int hold_needs_backup(unsigned alive) {
    return g_order.wave_num < g_order.max_waves && alive * 2U <= g_order.crew_size;
}

/* 本波全灭或增援派送失败。旧波留在原槽守点，绝不转入追杀恢复。 */
static void hold_wave_lost(const PeoFrameCtx *ctx, const char *failure) {
    release_wave_entities(0);
    g_order.spawned_members = 0;
    unsigned alive = mod_gang_hit_active_members();
    if (!alive) hold_restore_enemy_groups();
    g_order.stage_enter_ms = ctx->now_ms;
    peo_logf("[GangHold] order=%d wave=%u/%u remaining=%u loss=%s", g_order.order_id,
             (unsigned)g_order.wave_num, (unsigned)g_order.max_waves, alive, failure ? failure : "wiped");
    if (hold_needs_backup(alive)) {
        g_order.stage = GANG_WAIT_REINFORCE;
        peo_set_status("滴滴占点: 守军剩 %u 人，准备第 %u/%u 轮增援",
                       alive, (unsigned)g_order.wave_num, (unsigned)(g_order.max_waves - 1U));
    } else if (alive) {
        g_order.stage = GANG_HOLD;
        peo_set_status("滴滴占点: 剩余 %u 人继续守点", alive);
    } else {
        finish_order(failure ? failure : "hold_all_wiped", 0,
                     failure ? "滴滴占点: 增援无法到场，已无守军" : "滴滴占点: 守军全部损失，占领任务结束");
    }
}

static void hold_dispatch_failed(const PeoFrameCtx *ctx, const char *reason) {
    /* 多车分批到达时，一辆车故障不能把已经到场的队员一并收走。 */
    if (g_order.stage == GANG_DRIVING) {
        uint8_t arrived[GANG_MAX_VEHICLES] = {0};
        int ready = 0;
        for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
            GangMember *m = &g_order.members[i];
            if (!m->active) continue;
            if (!m->dismounted) release_member(m, 0);
            else {
                arrived[m->veh_idx] = 1;
                ++ready;
            }
        }
        if (ready) {
            for (int v = 0; v < GANG_MAX_VEHICLES; ++v)
                if (!arrived[v]) release_gang_vehicle(&g_order.vehs[v], 0);
            g_order.spawned_members = (uint8_t)ready;
            peo_logf("[GangHold] 增援部分到场 order=%d ready=%d failure=%s", g_order.order_id, ready, reason);
            hold_enter_stage(ctx);
            return;
        }
    }
    hold_wave_lost(ctx, reason);
}

static void step_hold_order(const PeoFrameCtx *ctx) {
    int retained = hold_count_garrison(ctx);
    int current = count_survivors(ctx);
    unsigned alive = (unsigned)(retained + current);
    if (alive) hold_dispatch(ctx, 1);
    if (!alive || (!current && hold_needs_backup(alive))) {
        hold_wave_lost(ctx, NULL);
    } else if (hold_needs_backup(alive)) {
        /* 此处不设置撤离支援的 requested 标志，撤退立即取消在途增援。 */
        peo_logf("[GangHold] 守军不足 order=%d remaining=%u crew=%u", g_order.order_id,
                 alive, (unsigned)g_order.crew_size);
        store_wave(ctx);
        begin_wave(ctx, (uint8_t)(g_order.wave_num + 1U));
    }
}
