/* Ground pursuit follows the selected ped. A vehicle is only a routing hint,
 * never an alternative target. Called after this frame's actor validation. */
#define CHASE_STOP_MS 3000U
#define CHASE_EXIT_MS 450U
#define CHASE_GAP_MS 6000U
#define CHASE_RANGE 800.f

static void invalidate_chase_routes(void) {
    for (unsigned i = 0; i < g_order.want_vehicles; ++i) {
        GangVehicle *v = &g_order.vehs[i];
        v->routed = v->corrections = v->using_drop = v->via_active = v->intercepting = 0;
        v->stall_since_ms = 0;
        v->closest = 0.f;
    }
}

static int chase_driver_present(unsigned index) {
    const GangVehicle *v = &g_order.vehs[index];
    PeoEntityRef driver = peo_veh_ped_in_seat(v->ref, -1);
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (m->active && !m->dismounted && m->veh_idx == index && m->seat == -1 &&
            peo_ref_equal(m->ref, driver) && peo_ent_exists(driver) && !peo_ent_is_dead(driver) &&
            !gang_member_in_custody(m) && peo_ped_is_in_any_vehicle(driver) &&
            peo_ref_equal(peo_ped_get_vehicle(driver), v->ref)) return 1;
    }
    return 0;
}

static void sample_chase(const PeoFrameCtx *ctx, PeoVec3 pos) {
    ChaseTrack *c = &g_order.chase;
    uint32_t now = ctx->now_ms;
    PeoEntityRef actor = g_order.target_ref;
    int riding = peo_ped_is_in_any_vehicle(actor);
    PeoEntityRef car = riding ? peo_ped_get_vehicle(actor) : (PeoEntityRef){0};
    if (peo_ref_valid(car) && !peo_ent_exists(car)) car = (PeoEntityRef){0};
    int previous_mobile = c->mobile;
    if (!peo_ref_equal(actor, c->target)) {
        *c = (ChaseTrack){.target=actor, .sample=pos, .sample_ms=now};
    }
    int change = riding != c->riding || (riding && peo_ref_valid(car) && !peo_ref_equal(c->car, car));
    c->last = pos;
    if (change) {
        passenger_stop_all(now, "vehicle_change");
        air_cease_fire();
        invalidate_chase_routes();
        c->lead = (PeoVec3){0};
        c->sample = pos;
        c->sample_ms = now;
        c->car = car;
        c->stopping = 0;
        peo_logf("[GangHit] chase_vehicle order=%d mounted=%d car=0x%llX",
                 g_order.order_id, riding, (unsigned long long)car.lo);
    }
    c->riding = (uint8_t)riding;
    if (riding) {
        c->vehicle_ms = now;
        c->vehicle_seen = 1;
        float speed = peo_ent_speed(peo_ref_valid(car) ? car : actor);
        uint32_t dt = now - c->sample_ms;
        if (dt >= 250U) {
            float distance = peo_dist(pos, c->sample);
            c->lead = (PeoVec3){0};
            if (dt <= 1200U && distance > .25f && distance < .08f * (float)dt) {
                float scale = 850.f / (float)dt;
                if (scale * distance > 22.f) scale = 22.f / distance;
                c->lead.x = (pos.x - c->sample.x) * scale;
                c->lead.y = (pos.y - c->sample.y) * scale;
            }
            c->sample = pos;
            c->sample_ms = now;
        }
        /* A traffic light, corner or one stale speed sample must not send
         * everyone out of their vehicle. Require sustained low displacement. */
        if (!(speed >= 0.f && speed <= 1.2f)) c->stopping = 0;
        else if (!c->stopping || peo_dist_sq(c->stopped_pos, pos) > 2.25f) {
            c->stopping = 1;
            c->stop_ms = now;
            c->stopped_pos = pos;
        }
        c->mobile = (uint8_t)(!c->stopping || now - c->stop_ms < CHASE_STOP_MS);
    } else {
        /* Seat and ped state can disagree for a few frames during a car swap. */
        c->mobile = (uint8_t)(c->vehicle_seen && now - c->vehicle_ms < CHASE_EXIT_MS);
    }
    if (previous_mobile && !c->mobile && g_order.stage == GANG_DRIVING) {
        g_order.stage_enter_ms = now;
        peo_logf("[GangHit] chase_settled order=%d mounted=%d", g_order.order_id, riding);
    }
}

/* When the engine chase stalls, send one brief bypass command towards
 * the target's current road. Reconnect the native pursuit after that leg. */
static PeoVec3 chase_bypass_point(PeoVec3 pos) {
    PeoVec3 lead = g_order.chase.lead;
    PeoVec3 probe = {pos.x + lead.x, pos.y + lead.y, pos.z};
    PeoVec3 road;
    float heading;
    if (peo_path_closest_veh_node(probe, &road, &heading) && peo_dist_sq(road, probe) <= 144.f &&
        road.z - pos.z < 4.f && pos.z - road.z < 4.f) return road;
    return pos;
}
