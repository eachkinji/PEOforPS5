/* Private to mod_arrest.c. Native dispatch supplies the crew. Only a verified
 * police car with an available crew may replace the arresting officer as driver. */
#ifndef PEO_ARREST_PATROL_H
#define PEO_ARREST_PATROL_H

#define PICKUP_RADIUS 16.f

static void remember_cruisers(const PeoFrameCtx *ctx) {
    if (g_patrol_ms && ctx->now_ms - g_patrol_ms < 500U) return;
    g_patrol_ms = ctx->now_ms;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop || !p->in_vehicle || p->is_player || p->is_partner || p->is_dead ||
            !p->ptr || peo_ref_equal(p->ref, ctx->duty_buddy) || peo_is_cop_in_arrest_session(p->slot) ||
            same_ped(p->ref, p->slot) != p->ptr || !peo_ped_is_in_any_vehicle(p->ref)) continue;
        PeoEntityRef car = peo_ped_get_vehicle(p->ref);
        if (!valid_cruiser(ctx, car) ||
            (!peo_ref_equal(peo_veh_ped_in_seat(car, -1), p->ref) &&
             !peo_ref_equal(peo_veh_ped_in_seat(car, 0), p->ref))) continue;
        PatrolCar *dst = g_patrol;
        for (unsigned j = 0; j < sizeof(g_patrol) / sizeof(*g_patrol); ++j) {
            PatrolCar *item = &g_patrol[j];
            if (!item->slot || item->slot == p->slot) {
                dst = item;
                break;
            }
            if (ctx->now_ms - item->seen_ms > ctx->now_ms - dst->seen_ms) dst = item;
        }
        *dst = (PatrolCar){p->ref, car, p->slot, ctx->now_ms};
    }
}

static int patrol_officer(const ArrestSession *s, const PeoFrameCtx *ctx,
                          PeoEntityRef ref, uint32_t slot, int taking) {
    if (peo_ref_equal(ref, ctx->duty_buddy)) return 0;
    void *ptr = same_ped(ref, slot);
    if (!eligible_actor(ctx, ptr, ref, slot, 1) || peo_ped_is_shooting(ref) ||
        peo_ped_is_in_combat(ref) || peo_ped_is_in_melee(ref) ||
        peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref) || peo_ped_is_arresting_any(ref)) return 0;
    if (taking && (slot == s->cop_slot || peo_is_cop_in_arrest_session(slot) ||
                   police_assignment_intercepting(ref) ||
                   mod_police_ai_busy_elsewhere(ref, s->suspect_ref))) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->slot != slot) continue;
        return p->ptr == ptr && peo_ref_equal(ref, p->ref) && p->is_cop && !p->is_dead &&
               !p->is_player && !p->is_partner && !p->wanted_level && !p->is_cuffed &&
               !p->is_being_arrested && (!taking || p->in_vehicle) &&
               (!peo_law_has_incident(p->incident_id) || p->incident_id == s->incident_id);
    }
    /* Departure can take a verified officer out of the scan radius. */
    return !taking && s->stage >= ARR_DRIVE_AWAY;
}

static int patrol_available(const ArrestSession *s, const PeoFrameCtx *ctx) {
    PeoEntityRef car = s->cruiser_ref;
    if (!valid_cruiser(ctx, car) ||
        !patrol_officer(s, ctx, s->transport_driver, s->transport_driver_slot, 0) ||
        (s->transport_partner_slot &&
         !patrol_officer(s, ctx, s->transport_partner, s->transport_partner_slot, 0))) return 0;
    if (s->stage >= ARR_DRIVE_AWAY) return 1; /* step_vehicle can recover a transient seat loss */
    if (seat_state(s->transport_driver, car, -1) != 1) return 0;
    return s->stage != ARR_FIND_CRUISER ||
           (exclusive_cruiser(s, car, s->suspect_seat) && empty_seat(car, s->suspect_seat));
}

static void reserve_patrol_officer(PeoEntityRef ref) {
    peo_ped_set_block_events(ref, 1);
    peo_ped_set_keep_task(ref, 1);
}

static int claim_patrol(ArrestSession *s, const PeoFrameCtx *ctx,
                        const PeoConfig *cfg, PeoVec3 pos) {
    float radius = s->backup_called ? cfg->arrest_backup_spawn_distance : cfg->arrest_search_cruiser_r;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop || !p->in_vehicle || !p->ptr || p->is_player || p->is_partner ||
            !patrol_officer(s, ctx, p->ref, p->slot, 1) || !peo_ped_is_in_any_vehicle(p->ref)) continue;
        PeoEntityRef car = peo_ped_get_vehicle(p->ref);
        if (peo_ref_equal(car, s->rejected_car) || !valid_cruiser(ctx, car) ||
            seat_state(p->ref, car, -1) != 1) continue;
        float distance = peo_dist(pos, peo_ent_coords(car));
        if (!(distance <= radius)) continue;
        /* A missing case ID does not authorize taking a passing patrol. Only
         * accept a stopped crew beside the scene after a confirmed dispatch. */
        if (!peo_law_has_incident(p->incident_id) &&
            (!s->backup_called || !s->backup_owned || ctx->active_incidents != 1 ||
             ctx->now_ms - s->backup_ms < 8000U || distance > PICKUP_RADIUS ||
             !(peo_ent_speed(car) <= .5f))) continue;
        int n = peo_veh_seat_count(car);
        if (n < 4 || n > 16) continue;
        int free = 1;
        for (int j = 0; j < PEO_MAX_ARREST_SLOTS; ++j)
            if (g_sessions[j].active && peo_ref_equal(g_sessions[j].cruiser_ref, car)) free = 0;
        for (int j = 1; free && j < n - 1; ++j) free = empty_seat(car, j);
        if (!free) continue;
        PeoEntityRef partner = peo_veh_ped_in_seat(car, 0);
        uint32_t partner_slot = 0;
        if (peo_ref_valid(partner)) {
            for (int j = 0; j < ctx->ped_count; ++j) {
                if (peo_ref_equal(ctx->peds[j].ref, partner)) {
                    partner_slot = ctx->peds[j].slot;
                    break;
                }
            }
            if (!partner_slot || partner_slot == p->slot ||
                !patrol_officer(s, ctx, partner, partner_slot, 1) ||
                seat_state(partner, car, 0) != 1) continue;
        } else if (!empty_seat(car, 0)) continue;
        PeoVec3 goal = {0};
        if (distance > PICKUP_RADIUS) {
            PeoVec3 loc = peo_ent_coords(car);
            PeoVec3 probe = {pos.x + (loc.x - pos.x) * 8.f / distance,
                             pos.y + (loc.y - pos.y) * 8.f / distance, pos.z};
            float heading;
            if (!peo_path_closest_veh_node(probe, &goal, &heading) ||
                !(peo_dist_sq(goal, pos) >= 16.f && peo_dist_sq(goal, pos) <= 225.f &&
                  goal.z >= pos.z - 3.f && goal.z <= pos.z + 3.f)) continue;
        }
        s->transport_driver_slot = p->slot;
        s->transport_driver = p->ref;
        s->transport_partner_slot = partner_slot;
        s->transport_partner = partner;
        s->cruiser_ref = car;
        s->suspect_seat = 1;
        s->pullover = goal;
        s->pickup_ms = ctx->now_ms;
        sync_shared_slots();
        reserve_patrol_officer(p->ref);
        if (partner_slot) reserve_patrol_officer(partner);
        peo_logf("[ArrestNPC] 押送警车接手 driver=0x%X partner=0x%X sus=0x%X d=%.1f",
                 p->slot, partner_slot, s->suspect_slot, distance);
        return 1;
    }
    return 0;
}

static void hold_patrol(ArrestSession *s, const PeoFrameCtx *ctx) {
    if (s->halt_sent && ctx->now_ms - s->halt_ms < 2500U) return;
    peo_veh_halt(s->cruiser_ref, 4.f, 3);
    s->halt_ms = ctx->now_ms;
    s->halt_sent = 1;
}

static void pickup_patrol(ArrestSession *s, const PeoFrameCtx *ctx,
                          const PeoConfig *cfg, PeoVec3 pos) {
    PeoEntityRef car = s->cruiser_ref;
    float distance = peo_dist(pos, peo_ent_coords(car));
    if (ctx->now_ms - s->pickup_ms >= 18000U || !(distance <= 500.f)) {
        reselect_cruiser(s, ctx, "pickup_timeout");
    } else if (distance <= PICKUP_RADIUS) {
        hold_patrol(s, ctx);
        if (peo_ent_speed(car) <= .5f) begin_boarding(s, ctx, pos);
    } else if (s->halt_sent) {
        reselect_cruiser(s, ctx, "pickup_departed");
    } else if (!s->pickup_retry || (s->pickup_retry == 1 && ctx->now_ms - s->route_ms >= 7000U &&
                                   peo_ent_speed(car) < 1.f)) {
        peo_task_veh_drive_to_dest(s->transport_driver, car, s->pullover,
                                   cfg->arrest_backup_drive_speed, 0x000C002CU);
        s->route_ms = ctx->now_ms;
        ++s->pickup_retry;
    }
}
#endif
