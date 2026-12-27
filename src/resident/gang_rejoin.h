/* Return a dismounted hit squad to its own car. The original road crew and
 * any earlier support waves keep their tasks while this car is boarding. */
#pragma once

enum { REJOIN_IDLE, REJOIN_BOARDING, REJOIN_BLOCKED };
enum { REJOIN_LIMIT_MS = 11500, REJOIN_RESET_MS = 6000 };

static int rejoin_near_target(const GangMember *m, PeoVec3 pos, int boarding) {
    float reach = ground_range(m->foot_melee ? GR_MELEE : m->gear.role);
    if (reach < 28.f) reach = 28.f;
    for (unsigned i = 0; i < g_order.target_count; ++i) {
        const GangTarget *t = &g_order.targets[i];
        if (t->state != TARGET_LIVE) continue;
        /* A small fluctuation at the edge of firing range should not cancel
         * boarding. Other live subjects in the photo still take priority. */
        float r = boarding && peo_ref_equal(t->ref, g_order.target_ref) ? 16.f : reach;
        if (peo_dist_sq(pos, peo_ent_coords(t->ref)) <= r * r) return 1;
    }
    return 0;
}

/* Validate the entire car before issuing even the first approach task. A
 * missing driver can be replaced by a passenger only while the car is empty. */
static GangMember *rejoin_driver(uint8_t v, PeoVec3 tpos, int boarding) {
    GangVehicle *car = &g_order.vehs[v];
    if (car->abandoned || car->departing || !peo_ent_exists(car->ref) ||
        peo_ent_is_dead(car->ref) || peo_ent_speed(car->ref) > 3.5f) return NULL;
    PeoVec3 parked = peo_ent_coords(car->ref);
    if (peo_dist_sq(parked, tpos) < 16.f * 16.f) return NULL;
    int seats = peo_veh_seat_count(car->ref);
    if (seats <= 0 || seats > 32) return NULL;
    GangMember *driver = NULL, *backup = NULL;
    uint32_t reserved = 0;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || m->veh_idx != v) continue;
        if (m->seat < -1 || m->seat + 1 >= seats || (!boarding && !m->dismounted) ||
            m->exit_task == EXIT_COVER || gang_member_in_custody(m)) return NULL;
        uint32_t bit = 1U << (m->seat + 1);
        if (reserved & bit) return NULL;
        reserved |= bit;
        PeoVec3 here = peo_ent_coords(m->ref);
        if (peo_dist_sq(here, parked) > 42.f * 42.f || rejoin_near_target(m, here, boarding)) return NULL;
        if (peo_ped_is_in_any_vehicle(m->ref) &&
            (!boarding || !peo_ref_equal(peo_ped_get_vehicle(m->ref), car->ref))) return NULL;
        if (m->seat == -1) driver = m;
        else if (!backup) backup = m;
    }
    if (!boarding) return empty_vehicle(car->ref) ? (driver ? driver : backup) : NULL;
    if (!driver) return NULL;
    for (int seat = -1; seat < seats - 1; ++seat) {
        PeoEntityRef who = peo_veh_ped_in_seat(car->ref, seat);
        if (!peo_ref_valid(who)) continue;
        int i;
        for (i = 0; i < GANG_MAX_MEMBERS; ++i) {
            const GangMember *m = &g_order.members[i];
            if (m->active && m->veh_idx == v && m->seat == seat && peo_ref_equal(m->ref, who)) break;
        }
        if (i == GANG_MAX_MEMBERS) return NULL;
    }
    return driver;
}

static void rejoin_cancel(const PeoFrameCtx *ctx, uint8_t v) {
    GangVehicle *car = &g_order.vehs[v];
    car->rejoin_state = REJOIN_BLOCKED;
    car->rejoin_ms = ctx->now_ms;
    car->dismount_ordered = 1;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || m->veh_idx != v) continue;
        m->exit_task = EXIT_FREE;
        m->dismounted = 1;
        if (gang_member_in_custody(m)) continue;
        if (!peo_ped_is_in_any_vehicle(m->ref)) peo_task_clear(m->ref);
        /* Assignment zero lets the normal ground controller issue one leave
         * task to a confirmed rider or resume pursuit for a foot member. */
        peo_ped_set_combat_attr(m->ref, 5, 1);
    }
    peo_logf("[GangHit] 回车中止 order=%d car=%u", g_order.order_id, (unsigned)v);
}

static int rejoin_board(const PeoFrameCtx *ctx, uint8_t v, GangMember *driver) {
    GangVehicle *car = &g_order.vehs[v];
    int starting = car->rejoin_state != REJOIN_BOARDING;
    if (starting) {
        car->rejoin_state = REJOIN_BOARDING;
        car->rejoin_ms = ctx->now_ms;
        if (driver->seat != -1) {
            driver->seat = -1;
            peo_ped_set_driver_ability(driver->ref, 1.f);
            peo_ped_set_driver_aggr(driver->ref, 1.f);
        }
        peo_logf("[GangHit] 返回原车 order=%d car=%u", g_order.order_id, (unsigned)v);
    }
    int ready = 1;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || m->veh_idx != v) continue;
        if (starting) {
            end_ground_assignment(m);
            peo_task_clear(m->ref);
            m->dismounted = m->approaching = m->foot_melee = m->ground_logged = 0;
            m->fire_stage = GROUND_COMBAT;
            m->exit_task = EXIT_FREE;
        }
        int riding = peo_ped_is_in_any_vehicle(m->ref);
        PeoEntityRef who = peo_veh_ped_in_seat(car->ref, m->seat);
        if (riding && peo_ref_equal(who, m->ref) &&
            peo_ref_equal(peo_ped_get_vehicle(m->ref), car->ref)) continue;
        ready = 0;
        if (!riding && !peo_ref_valid(who) && m->exit_task != EXIT_BOARD)
            return_to_car(ctx, m, car->ref, m->seat, REJOIN_LIMIT_MS - (ctx->now_ms - car->rejoin_ms));
    }
    return ready;
}

static int rejoin_chase(const PeoFrameCtx *ctx, PeoVec3 tpos, int mobile) {
    if (g_order.kidnap_mode || g_order.exiting || !g_order.wave_num) return 0;
    /* Never start a return on the initial stationary sample. A crew already
     * boarding can wait through a short stop, just like a pursuing driver. */
    int escaping = mobile && g_order.chase.riding && !g_order.chase.stopping;
    unsigned candidates = 0;
    for (uint8_t v = 0; v < g_order.want_vehicles; ++v) {
        GangVehicle *car = &g_order.vehs[v];
        if (!car->active || !car->dismount_ordered) continue;
        if (car->rejoin_state == REJOIN_BLOCKED) {
            /* Do not alternate board/leave on the same uninterrupted escape. */
            if (!mobile) car->rejoin_state = REJOIN_IDLE;
            continue;
        }
        if (car->rejoin_state == REJOIN_BOARDING || (escaping && g_order.scanning &&
            (!car->rejoin_ms || ctx->now_ms - car->rejoin_ms >= REJOIN_RESET_MS)))
            candidates |= 1U << v;
    }
    if (!candidates) return 0;
    EvacWave *w = &g_order.evac[g_order.wave_num - 1];
    w->casualties = g_order.casualties;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) retained_alive(ctx, w, &g_order.members[i]);
    g_order.casualties = w->casualties;
    int pursue = mobile && !under_fire(w, ctx->now_ms) && !recent_contact(w, ctx->now_ms);
    unsigned ready = 0;
    int waiting = 0;
    for (uint8_t v = 0; v < g_order.want_vehicles; ++v) {
        if (!(candidates & (1U << v))) continue;
        GangVehicle *car = &g_order.vehs[v];
        int boarding = car->rejoin_state == REJOIN_BOARDING;
        int expired = boarding && ctx->now_ms - car->rejoin_ms >= REJOIN_LIMIT_MS;
        /* A transient exit can mean a car swap. During that grace period
         * keep the seat requests but never chase someone already on foot. */
        if (boarding && pursue && !expired && !g_order.chase.riding) {
            waiting = 1;
            continue;
        }
        GangMember *driver = pursue && !expired ? rejoin_driver(v, tpos, boarding) : NULL;
        if (!driver) {
            if (boarding) {
                rejoin_cancel(ctx, v);
                if (!pursue) car->rejoin_state = REJOIN_IDLE;
            }
            continue;
        }
        if (!rejoin_board(ctx, v, driver)) {
            waiting = 1;
            continue;
        }
        peo_veh_stop_halt(car->ref);
        car->dismount_ordered = car->braking = car->movement_logged = car->progress = 0;
        car->routed = car->chasing = car->intercepting = car->corrections = 0;
        car->via_active = car->using_drop = 0;
        car->brake_ms = car->stall_since_ms = car->last_drive_ms = 0;
        ready |= 1U << v;
    }
    if (ready) {
        g_order.rejoin_mask = (uint8_t)ready;
        int sent = issue_drive_orders(ctx, tpos, 1);
        g_order.rejoin_mask = 0;
        for (uint8_t v = 0; v < g_order.want_vehicles; ++v) {
            if (!(ready & (1U << v))) continue;
            GangVehicle *car = &g_order.vehs[v];
            if (!car->routed) {
                rejoin_cancel(ctx, v);
                continue;
            }
            car->rejoin_state = REJOIN_IDLE;
            car->rejoin_ms = 0;
            for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                GangMember *m = &g_order.members[i];
                if (m->active && m->veh_idx == v) m->exit_task = EXIT_FREE;
            }
        }
        if (sent) {
            g_order.stage = GANG_DRIVING;
            g_order.stage_enter_ms = ctx->now_ms;
            peo_logf("[GangHit] 回车追击 order=%d cars=%d", g_order.order_id, sent);
            return 1;
        }
    }
    /* The road loop skips cars in REJOIN_BOARDING. Its other drivers still
     * need route and passenger updates while a second team is boarding. */
    if (waiting && g_order.stage == GANG_COMBAT) {
        for (int i = 0; i < GANG_MAX_MEMBERS; ++i)
            if (g_order.members[i].active) maintain_ground_attack(&g_order.members[i], ctx);
        return 1;
    }
    return 0;
}
