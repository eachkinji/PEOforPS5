/* 普通订单的徒步接敌。每人跟随自己的目标，驾驶、绑架和收队有独立的任务。 */
#pragma once

enum GroundFireStage { GROUND_COMBAT, GROUND_AIM, GROUND_BURST };
enum GroundLineState { LINE_READY, LINE_LOST, LINE_REPOSITION };
enum { LINE_LOSS_MS = 600, REPOSITION_MS = 500, GROUND_BURST_MS = 1200 };
enum GroundLog { GROUND_PURSUED = 1, GROUND_ENGAGED = 2, GROUND_RETRIED = 4, GROUND_OBSERVED = 8,
                 GROUND_FLEE_STOPPED = 16, GROUND_COVER_OBSERVED = 32 };

/* A generic combat flag can survive an engine panic task. Only reclaim a
 * fighter on foot, not a wounded actor, a driver or a member evacuating. */
static int ground_stop_panic(GangMember *m, const PeoFrameCtx *ctx) {
    /* The fleeing flag can persist across successive combat tasks.
     * Only intervene once per assignment. Normal movement/aim retries still
     * apply if no shot follows. Do not interrupt a shot or melee action. */
    if ((m->ground_logged & GROUND_FLEE_STOPPED) || ctx->now_ms - m->last_cmd_ms < 500U ||
        !peo_ped_is_fleeing(m->ref) || peo_ped_is_shooting(m->ref) ||
        peo_ped_is_in_melee(m->ref) || !peo_task_can_issue(m->ref)) return 0;
    peo_ped_set_block_events(m->ref, 1);
    peo_ped_set_keep_task(m->ref, 1);
    peo_ped_set_flee_attr(m->ref, 0x7FF, 0);
    peo_ped_set_combat_attr(m->ref, 5, 1);
    peo_ped_set_combat_attr(m->ref, 46, 1);
    peo_ped_set_can_law_arrest(m->ref, 0);
    m->ground_logged |= GROUND_FLEE_STOPPED;
    peo_logf("[GangHit] 恢复交火 order=%d slot=0x%X reason=panic", g_order.order_id, m->slot);
    return 1;
}

static float ground_range(unsigned role) {
    switch (role) {
        case GR_MELEE:   return 2.2f;
        case GR_SHOTGUN: return 16.f;
        case GR_PISTOL:  return 20.f;
        case GR_SMG:     return 24.f;
        case GR_SNIPER:  return 50.f;
        default:         return 32.f;
    }
}

static void ground_pursue(GangMember *m, PeoEntityRef target, uint32_t now,
                          float dist, int visible, int melee) {
    /* 原生任务跟踪实体，移动中不重复打断。短暂受阻时允许提前重新寻路。 */
    uint32_t age = now - m->last_cmd_ms;
    if (m->approaching && age < 2500U && (age < 1000U || peo_ent_speed(m->ref) > 0.3f)) return;
    m->last_cmd_ms = now;
    m->approaching = 1;
    m->fire_stage = GROUND_COMBAT;
    float stop = melee ? 0.7f : visible ? 8.f : 1.f;
    peo_task_go_to_entity(m->ref, target, 6500, stop, melee ? 3.f : 2.5f);
    if (!(m->ground_logged & GROUND_PURSUED)) {
        m->ground_logged |= GROUND_PURSUED;
        peo_logf("[GangHit] 徒步追击 slot=0x%X dist=%.1f melee=%d los=%d", m->slot, dist, melee, visible);
    }
}

static void ground_engage(GangMember *m, PeoEntityRef target, uint32_t now, float dist) {
    /* 不先 CLEAR_PED_TASKS。追到出手距离就切换任务，无须等移动目标停下。 */
    m->last_cmd_ms = now;
    m->approaching = 0;
    m->fire_stage = GROUND_COMBAT;
    peo_ped_register_target(m->ref, target);
    peo_task_combat_ped(m->ref, target);
    if (!(m->ground_logged & GROUND_ENGAGED)) {
        m->ground_logged |= GROUND_ENGAGED;
        peo_logf("[GangHit] 接战请求 slot=0x%X dist=%.1f role=%u", m->slot, dist, (unsigned)m->gear.role);
    }
}

/* 通用战斗标志可在原地空等时一直为真。只用实际开火或近战动作延后重试。
 * 先给予原生 AI 独立行动的时间，再分帧跟瞄、复核视线并请求短点射。 */
static void ground_recover_fire(GangMember *m, PeoEntityRef target, uint32_t now, float dist) {
    uint32_t age = now - m->last_cmd_ms;
    if (age < (m->fire_stage == GROUND_AIM ? 400U : 1800U)) return;
    int armed = peo_ped_is_armed(m->ref, 4);
    if (!armed && m->gear.spec && peo_ped_has_weapon(m->ref, m->gear.spec))
        peo_weapon_select(m->ref, m->gear.spec);
    if (!armed || m->fire_stage == GROUND_BURST ||
        m->gear.role == GR_GRENADE || m->gear.role == GR_ROCKET) {
        ground_engage(m, target, now, dist);
        return;
    }
    if (m->fire_stage == GROUND_AIM) {
        if (age >= 2200U) { /* 跟瞄任务已经结束 */
            ground_engage(m, target, now, dist);
            return;
        }
        m->fire_stage = GROUND_BURST;
        peo_task_force_shoot_at_entity(m->ref, target, GROUND_BURST_MS);
    } else {
        m->fire_stage = GROUND_AIM;
        peo_ped_register_target(m->ref, target);
        peo_task_follow_entity_aiming(m->ref, target, target, 2200, 6.f, 1.8f);
        if (!(m->ground_logged & GROUND_RETRIED)) {
            m->ground_logged |= GROUND_RETRIED;
            peo_logf("[GangHit] 未观察到开火，切换跟瞄 slot=0x%X dist=%.1f", m->slot, dist);
        }
    }
    m->last_cmd_ms = now;
}

/* 短暂的视线中断不应导致射手反复切换点射与追击任务。
 * 仅对已接战的同一远程目标等待连续丢失射线，首次接敌和换目标仍立即响应。 */
static int wait_for_ground_line(GangMember *m, uint32_t now, int blocked) {
    uint32_t age = now - m->last_cmd_ms;
    if (!blocked) {
        if (m->line_state == LINE_REPOSITION && age < REPOSITION_MS) return 1;
        m->line_state = LINE_READY;
        return 0;
    }
    if (m->approaching) return 0;
    if (m->line_state != LINE_LOST) {
        m->line_state = LINE_LOST;
        m->line_lost_ms = now;
        /* 丢失视线即放弃待发点射，已经发出的点射则留足原有动作时间。 */
        if (m->fire_stage == GROUND_AIM) m->fire_stage = GROUND_COMBAT;
    }
    if (now - m->line_lost_ms < LINE_LOSS_MS ||
        (m->fire_stage == GROUND_BURST && age < GROUND_BURST_MS)) return 1;
    m->line_state = LINE_REPOSITION;
    return 0;
}

static void maintain_ground_attack(GangMember *m, const PeoFrameCtx *ctx) {
    if (g_order.exiting || g_order.kidnap_mode || g_order.hold_mode || !m->dismounted) return;
    uint32_t now = ctx->now_ms;
    if (!peo_task_can_issue(m->ref)) return;
    unsigned old = m->assignment;
    PeoEntityRef target = assigned_target(m);
    int changed = old != m->assignment;
    uint32_t age = now - m->last_cmd_ms;
    if (!peo_ref_valid(target) || (!changed && !g_order.scanning && age < 2500U &&
        (!m->foot_melee || now - m->ground_check_ms < 100U))) return;
    if (!peo_ent_exists(target) || peo_ent_is_dead(target) || peo_ped_is_fatally_injured(target)) return;
    m->ground_check_ms = now;
    if (peo_ped_is_in_any_vehicle(m->ref)) {
        if (changed || age >= 2500U) {
            m->last_cmd_ms = now;
            peo_task_leave_any_vehicle(m->ref, 0, 0);
        }
        return;
    }
    if (g_order.scanning) check_ground_gear(m, now);
    /* 配装和备用武器都没到账时，不能空手站在枪械射程上。延迟入袋后可交还远程 AI。 */
    int melee = m->gear.role == GR_MELEE || (m->gear_checks >= 4 &&
        !peo_ped_is_armed(m->ref, 7) && !peo_ped_has_weapon(m->ref, m->gear.spec));
    if (melee != m->foot_melee) {
        m->foot_melee = (uint8_t)melee;
        peo_ped_set_combat_attr(m->ref, 46, 1);
        peo_ped_set_combat_attr(m->ref, 5, 1);
        peo_ped_set_flee_attr(m->ref, 0x7FF, 0);
        peo_ped_set_combat_movement(m->ref, melee ? 3 : g_profiles[g_order.faction].movement);
        peo_ped_set_combat_range(m->ref, melee ? 0 : g_profiles[g_order.faction].range);
        changed = 1;
    }
    if (peo_ped_is_ragdoll(m->ref) || peo_ped_is_stunned(m->ref) ||
        peo_ped_was_knocked_out(m->ref) || peo_ped_is_getting_up(m->ref)) return;
    int friendly = g_order.scanning && targeting_ally(m, ctx, target);
    if ((old && old != m->assignment) || friendly) {
        peo_task_clear(m->ref);
        if (friendly) peo_logf("[GangHit] 阻止队内攻击 slot=0x%X", m->slot);
    }
    if (changed || friendly) {
        m->approaching = 0;
        m->fire_stage = GROUND_COMBAT;
    }
    if (!changed && !friendly && ground_stop_panic(m, ctx)) {
        m->approaching = 0;
        m->fire_stage = GROUND_COMBAT;
        changed = 1;
    }

    float dist = peo_dist(peo_ent_coords(m->ref), peo_ent_coords(target));
    int visible = peo_ent_has_los(m->ref, target);
    /* 视线检查期间可能换人。对消失或换槽的目标不改关系组，也不再下达追击任务。 */
    if (!m->assignment || m->assignment > g_order.target_count) return;
    GangTarget *t = &g_order.targets[m->assignment - 1U];
    void *tptr = peo_resolve_entity_ref(&target);
    if (!tptr || !peo_ref_equal(t->ref, target) || peo_entity_slot(tptr) != t->slot) {
        m->assignment = 0;
        return;
    }
    if (visible && t->original_rel) {
        /* 同一订单中一旦确认警员身份，拔枪或切换任务时不再把他改成普通目标组。 */
        if (!t->was_cop && peo_ped_is_cop_fast(tptr, target)) t->was_cop = 1;
        if (t->was_cop) {
            hold_register_enemy_group(ctx, t->original_rel);
        } else if (peo_ped_get_rel_group(target) == t->original_rel) {
            peo_ped_set_rel_group(target, g_rel_gang_target);
        }
    }
    if (!changed && !friendly) {
        int shooting = peo_ped_is_shooting(m->ref);
        int fighting = peo_ped_is_in_melee(m->ref);
        /* 近战状态在目标跑开后仍可暂留。不能因为旧状态一直停在原地。 */
        if ((shooting || fighting) && (!melee || dist <= 3.1f) &&
            (peo_ped_in_combat_with(m->ref, target) || m->fire_stage != GROUND_COMBAT)) {
            if (!(m->ground_logged & GROUND_OBSERVED)) {
                m->ground_logged |= GROUND_OBSERVED;
                peo_logf("[GangHit] 观察到队员动作 slot=0x%X shooting=%d melee=%d dist=%.1f",
                         m->slot, shooting, fighting, dist);
            }
            m->last_cmd_ms = now;
            m->fire_stage = GROUND_COMBAT;
            m->line_state = LINE_READY;
            m->approaching = 0;
            return;
        }
    }

    float range = melee ? ground_range(GR_MELEE) : ground_range(m->gear.role);
    if (!m->approaching && !changed && !friendly) range += melee ? 0.4f : 4.f;
    int blocked = dist > range || (!visible && dist > 1.5f);
    if (changed || friendly || melee) m->line_state = LINE_READY;
    else if (wait_for_ground_line(m, now, blocked)) return;
    if (blocked) {
        ground_pursue(m, target, now, dist, visible, melee);
        return;
    }
    if (changed || friendly || m->approaching) {
        ground_engage(m, target, now, dist);
        return;
    }
    if (melee) {
        if (age >= 1100U) ground_engage(m, target, now, dist);
        return;
    }
    if (!visible || peo_ped_is_fatally_injured(target) || peo_ped_is_ragdoll(target) ||
        peo_ped_is_stunned(target) || peo_ped_was_knocked_out(target)) {
        if (age >= 2500U) ground_engage(m, target, now, dist);
        return;
    }
    ground_recover_fire(m, target, now, dist);
}
