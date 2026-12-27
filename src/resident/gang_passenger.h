/* 追车期间仅乘客可以领射击任务，司机、离车、绑架、撤离各有独立任务。 */
#pragma once

enum { PASSENGER_RETRY_MS = 2500U };

static int passenger_owned(const GangMember *m) {
    return m->active && crew_member_exists(m) && !peo_ent_is_dead(m->ref) &&
           !peo_ped_is_fatally_injured(m->ref) && !gang_member_in_custody(m);
}

static void passenger_stop(GangMember *m, uint32_t now, const char *reason) {
    if (!peo_ref_valid(m->passenger_target)) return;
    /* Stop immediately. Losing LOS or changing seats must not
     * erase the per-member deadline from the last request or observed shot. */
    m->passenger_target = (PeoEntityRef){0};
    m->passenger_observed = 0;
    peo_logf("[GangHit] 乘客停火 order=%d ms=%u car=%u seat=%d slot=0x%X reason=%s",
             g_order.order_id, now, (unsigned)m->veh_idx, m->seat, m->slot, reason);
    if (!passenger_owned(m)) return;
    peo_ped_set_combat_attr(m->ref, 2, 0);
    /* The seat may already have changed. CLEAR_PED_TASKS also cancels driving. */
    if (m->seat < 0 || m->dismounted || m->exit_task || m->veh_idx >= g_order.want_vehicles) return;
    PeoEntityRef car = g_order.vehs[m->veh_idx].ref;
    PeoEntityRef current = peo_ped_get_vehicle(m->ref);
    if (!peo_ref_valid(car) || !peo_ent_exists(car) || peo_ent_is_dead(car) ||
        (peo_ref_valid(current) && !peo_ref_equal(current, car)) ||
        peo_veh_seat_count(car) <= m->seat + 1 ||
        !peo_ref_equal(peo_veh_ped_in_seat(car, m->seat), m->ref) ||
        peo_ref_equal(peo_veh_ped_in_seat(car, -1), m->ref)) return;
    peo_task_clear(m->ref);
}

static void passenger_stop_all(uint32_t now, const char *reason) {
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) passenger_stop(&g_order.members[i], now, reason);
}

/* A seat readback can lag GET_VEHICLE_PED_IS_USING. Verify the photographed
 * person in both directions, and protect both protagonists even mid-entry. */
static PeoEntityRef passenger_target_car(const PeoFrameCtx *ctx, PeoEntityRef target) {
    PeoEntityRef none = {0};
    if (!ctx->player_valid || ctx->mission_suspended || !g_order.active ||
        g_order.kidnap_mode || g_order.exiting || !peo_ref_valid(target) ||
        !peo_ref_equal(target, g_order.target_ref)) return none;
    unsigned t = 0;
    while (t < g_order.target_count && !peo_ref_equal(g_order.targets[t].ref, target)) ++t;
    if (t == g_order.target_count || g_order.targets[t].state != TARGET_LIVE ||
        !same_target(&g_order.targets[t]) || !peo_ped_is_in_any_vehicle(target) || peo_ent_is_dead(target) ||
        peo_ped_is_fatally_injured(target)) return none;
    PeoEntityRef car = peo_ped_get_vehicle(target);
    if (!peo_ref_valid(car) || !peo_ent_exists(car) || peo_ent_is_dead(car) ||
        peo_ref_equal(car, peo_ped_get_vehicle(ctx->player_ref)) ||
        (peo_ref_valid(ctx->partner_ref) && peo_ent_exists(ctx->partner_ref) &&
         peo_ref_equal(car, peo_ped_get_vehicle(ctx->partner_ref)))) return none;
    int seats = peo_veh_seat_count(car), found = 0;
    if (seats < 1 || seats > 32) return none;
    for (int s = -1; s < seats - 1; ++s) {
        PeoEntityRef who = peo_veh_ped_in_seat(car, s);
        if (!peo_ref_valid(who)) continue;
        if (peo_ref_equal(who, ctx->player_ref) || peo_ref_equal(who, ctx->partner_ref) ||
            !peo_ent_exists(who)) return none;
        void *p = peo_resolve_entity_ref(&who);
        uint32_t slot = p ? peo_entity_slot(p) : 0;
        if (!slot || peo_is_gang_member_slot(slot) || peo_is_virtual_anchor_slot(slot) ||
            peo_is_suspect_in_arrest_session(slot) || mod_arrest_has_officer(slot) ||
            peo_ped_is_cop_fast(p, who) || peo_ped_is_cuffed(who) ||
            peo_ped_is_being_arrested(who)) return none;
        if (peo_ref_equal(who, target)) found = 1;
    }
    return found ? car : none;
}

/* One seat snapshot per chasing vehicle. An empty passenger seat is fine,
 * a replaced driver, a stranger or a member in the wrong seat is not. */
static unsigned passenger_seats(const PeoFrameCtx *ctx, unsigned vidx, PeoEntityRef target_car) {
    const GangVehicle *v = &g_order.vehs[vidx];
    if (!v->active || !v->routed || !v->chasing || v->braking || v->dismount_ordered ||
        v->departing || v->abandoned || peo_ref_equal(v->ref, target_car) ||
        !peo_ent_exists(v->ref) || peo_ent_is_dead(v->ref)) return 0;
    int seats = peo_veh_seat_count(v->ref);
    if (seats < 2 || seats > 32) return 0;
    unsigned ready = 0;
    for (int s = -1; s < seats - 1; ++s) {
        PeoEntityRef who = peo_veh_ped_in_seat(v->ref, s);
        if (!peo_ref_valid(who)) {
            if (s < 0) return 0;
            continue;
        }
        if (peo_ref_equal(who, ctx->player_ref) || peo_ref_equal(who, ctx->partner_ref)) return 0;
        int i;
        for (i = 0; i < GANG_MAX_MEMBERS; ++i) {
            const GangMember *m = &g_order.members[i];
            if (m->veh_idx == vidx && m->seat == s && peo_ref_equal(m->ref, who)) break;
        }
        if (i == GANG_MAX_MEMBERS) return 0;
        const GangMember *m = &g_order.members[i];
        /* count_survivors retains fallen members until their bodies leave the car. */
        if (s >= 0 && !m->active && peo_ent_exists(who) && peo_ent_is_dead(who)) continue;
        if (m->dismounted || m->exit_task || !passenger_owned(m)) return 0;
        if (!peo_ped_is_in_any_vehicle(who) || !peo_ref_equal(peo_ped_get_vehicle(who), v->ref)) {
            if (s < 0) return 0;
            continue;
        }
        if (s >= 0) ready |= 1U << i;
    }
    return ready;
}

static float passenger_range(unsigned role) {
    switch (role) {
        case GR_SHOTGUN: return 16.f;
        case GR_PISTOL:  return 25.f;
        case GR_SMG:     return 32.f;
        case GR_RIFLE:   return 40.f;
        default:         return 0.f;
    }
}

static void passenger_engage(GangMember *m, const PeoFrameCtx *ctx, PeoEntityRef target, float dist) {
    uint32_t now = ctx->now_ms;
    int pending = peo_ref_valid(m->passenger_target);
    if (pending && !peo_ref_equal(target, m->passenger_target)) {
        passenger_stop(m, now, "retarget");
        return;
    }
    int armed = peo_ped_is_armed(m->ref, 4);
    if (pending && !armed) {
        passenger_stop(m, now, "unarmed");
        return;
    }
    if (pending && peo_ped_is_shooting(m->ref)) {
        if (!m->passenger_observed)
            peo_logf("[GangHit] 观察到乘客开火 order=%d ms=%u slot=0x%X", g_order.order_id, now, m->slot);
        m->passenger_observed = 1;
        m->passenger_fire_ms = now;
        return;
    }
    /* Zero is a valid timestamp, including at timer rollover. Apply the
     * cooldown even after a stop and to unsuccessful draw attempts. */
    if (m->passenger_cooldown && now - m->passenger_fire_ms < PASSENGER_RETRY_MS) return;
    m->passenger_cooldown = 1;
    m->passenger_fire_ms = now;
    if (!armed) {
        peo_weapon_select(m->ref, m->gear.spec);
        if (!peo_ped_is_armed(m->ref, 4)) return;
    }
    if (!pending) peo_ped_set_combat_attr(m->ref, 2, 1);
    /* Shared vehicle wrapper. TASK_DRIVE_BY takes the order's ped directly. */
    peo_task_gang_air_fire(m->ref, target, 0);
    m->passenger_target = target;
    m->passenger_observed = 0;
    peo_logf("[GangHit] 请求乘客射击 order=%d ms=%u car=%u seat=%d slot=0x%X dist=%.1f retry=%d",
             g_order.order_id, now, (unsigned)m->veh_idx, m->seat, m->slot, dist, pending);
}

static void passenger_chase(const PeoFrameCtx *ctx) {
    if (!ctx->player_valid || ctx->mission_suspended || !g_order.active || g_order.exiting ||
        g_order.kidnap_mode || g_order.stage != GANG_DRIVING ||
        !g_order.chase.mobile || !g_order.chase.riding) {
        passenger_stop_all(ctx->now_ms, "not_chasing");
        return;
    }
    if (!g_order.scanning) return;
    PeoEntityRef target = g_order.target_ref;
    PeoEntityRef car = passenger_target_car(ctx, target);
    if (!peo_ref_valid(car) || !peo_ref_equal(car, g_order.chase.car)) {
        passenger_stop_all(ctx->now_ms, "unsafe_target_car");
        return;
    }
    PeoVec3 pos = peo_ent_coords(target);
    unsigned ready = 0;
    for (unsigned v = 0; v < g_order.want_vehicles; ++v) ready |= passenger_seats(ctx, v, car);
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        float range = passenger_range(m->gear.role);
        if (!(ready & (1U << i)) || !range || !m->gear.spec) {
            passenger_stop(m, ctx->now_ms, "seat_or_loadout");
            continue;
        }
        float dist = peo_dist(peo_ent_coords(m->ref), pos);
        if (!(dist <= range)) passenger_stop(m, ctx->now_ms, "range");
        else if (!peo_ent_has_los(m->ref, target)) passenger_stop(m, ctx->now_ms, "los");
        else if (!peo_ped_has_weapon(m->ref, m->gear.spec) || peo_ped_is_stunned(m->ref) ||
                 peo_ped_is_ragdoll(m->ref) || peo_ped_was_knocked_out(m->ref))
            passenger_stop(m, ctx->now_ms, "unavailable");
        else if (targeting_ally(m, ctx, target)) passenger_stop(m, ctx->now_ms, "ally");
        else passenger_engage(m, ctx, target, dist);
    }
}
