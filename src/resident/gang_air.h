/* Optional helicopter. Ground dispatch never waits for aircrew.
 * The pilot and gunner share one spawn request sequentially. */
enum { GUN_OFF, GUN_PENDING, GUN_BOARDING, GUN_EQUIPPING, GUN_BACKUP, GUN_UNARMED, GUN_READY };
enum { AIR_OFF, AIR_WAIT_GROUND, AIR_PILOT, AIR_LOAD, AIR_BOARDING, AIR_ESCORT, AIR_DEPART };
static struct {
    uint8_t stage, side;
    uint32_t since_ms, check_ms, slot, board_ms, board_retry_ms;
    PeoAsyncVehLoad load;
    PeoAsyncPedSpawn request;
    PeoEntityRef pilot, heli, gunner;
    uint32_t pilot_rel, gunner_rel;
    uint8_t gun_stage, firing, alternate, observed;
    uint32_t recruit_ms, gun_slot, shot_ms, gun_spec, gear_ms, gun_board_ms, gun_retry_ms;
    int seat;
    PeoVec3 origin;
} g_air;

static int air_seated(void) {
    return peo_ref_valid(g_air.heli) && peo_ent_exists(g_air.heli) && !peo_ent_is_dead(g_air.heli) &&
           peo_ref_valid(g_air.pilot) && peo_ent_exists(g_air.pilot) && !peo_ent_is_dead(g_air.pilot) &&
           peo_ref_equal(peo_veh_ped_in_seat(g_air.heli, -1), g_air.pilot);
}

/* A reserved seat may be temporarily unavailable without a passenger in
 * it. Only boarding can choose around that reservation. Both firing and
 * deleting the aircraft require a completely accounted-for cabin. */
static int air_cabin_blocked(int boarding) {
    int seats = peo_veh_seat_count(g_air.heli);
    if (seats < 1 || seats > 32) return 1;
    for (int i = 0; i < seats - 1; ++i) {
        PeoEntityRef occupant = peo_veh_ped_in_seat(g_air.heli, i);
        if (peo_ref_valid(g_air.gunner) && peo_ref_equal(occupant, g_air.gunner)) continue;
        if (peo_ref_valid(occupant) || (!boarding && !peo_veh_seat_free(g_air.heli, i))) return 1;
    }
    return 0;
}

/* The pilot owns the flight task. Only this order's seated passenger may
 * receive a shooting task. Neither aircrew member counts towards the ground wave. */
static void air_cease_fire(void) {
    if (!g_air.firing) return;
    g_air.firing = 0;
    if (peo_ref_valid(g_air.gunner) && peo_ent_exists(g_air.gunner) &&
        !peo_ent_is_dead(g_air.gunner)) peo_task_clear(g_air.gunner);
}

static void air_cancel_recruitment(void) {
    if (g_air.gun_stage != GUN_PENDING) return;
    peo_async_ped_cancel(&g_air.request);
    g_air.gun_stage = GUN_OFF;
}

static void air_release_gunner(int remove) {
    air_cease_fire();
    g_air.gun_stage = GUN_OFF;
    if (g_air.gun_slot) peo_unregister_gang_member_slot(g_air.gun_slot);
    if (peo_ref_valid(g_air.gunner) && peo_ent_exists(g_air.gunner)) {
        if (remove) peo_ent_delete(g_air.gunner);
        else {
            release_crew_group(g_air.gunner, g_air.gunner_rel);
            peo_ped_set_block_events(g_air.gunner, 0);
            peo_ped_set_keep_task(g_air.gunner, 0);
            peo_ent_set_mission(g_air.gunner, 0);
            peo_ped_set_no_longer_needed(g_air.gunner);
        }
    }
    g_air.gunner = (PeoEntityRef){0};
    g_air.gun_slot = 0;
}

static int air_open_seat(void) {
    static const int seats[] = {1, 2, 0};
    int count = peo_veh_seat_count(g_air.heli);
    if (count < 2 || count > 32 || air_cabin_blocked(1)) return -1;
    for (unsigned i = 0; i < sizeof(seats) / sizeof(*seats); ++i) {
        int s = seats[i];
        if (s < count - 1 && peo_veh_seat_free(g_air.heli, s) &&
            !peo_ref_valid(peo_veh_ped_in_seat(g_air.heli, s))) return s;
    }
    return -1;
}

static void air_finish_gunner_setup(const PeoFrameCtx *ctx) {
    PeoEntityRef ref = g_air.gunner;
    /* Keep the same team for the air and ground units. Cabin fire still uses
     * the explicitly selected target and the existing sight/range checks. */
    const GangWeaponPool *pool = &g_weapons[GR_SMG];
    unsigned index = g_order.faction == PEO_FACTION_BLACK_MOTH ? 0U : 1U;
    g_air.gun_spec = pool->spec[index];
    g_air.gear_ms = ctx->now_ms;
    g_air.gun_stage = peo_weapon_give_to_ped(ref, g_air.gun_spec, pool->ammo) ? GUN_READY : GUN_EQUIPPING;
    peo_ped_set_armour(ref, g_profiles[g_order.faction].armour);
    peo_ped_set_accuracy(ref, 60);
    peo_ped_set_combat_attr(ref, 2, 1);  /* CanDoDrivebys */
    peo_logf("[GangHit] 机舱枪手就位 seat=%d equipped=%d", g_air.seat, g_air.gun_stage == GUN_READY);
}

static int air_board_gunner(PeoEntityRef ref, void *ptr, const PeoFrameCtx *ctx) {
    if (!ptr || !peo_ref_valid(ref) || !peo_ent_exists(ref) ||
        peo_ref_equal(ref, g_air.pilot) || order_target(ref) ||
        peo_ref_equal(ref, ctx->player_ref) || peo_ref_equal(ref, ctx->partner_ref)) return 0;
    uint32_t slot = peo_entity_slot(ptr);
    if (!slot || peo_is_gang_member_slot(slot)) return 0;
    g_air.gunner = ref;
    g_air.seat = air_open_seat();
    if (g_air.seat < 0 || peo_ent_is_dead(ref)) return 0;
    g_air.gun_slot = slot;
    peo_register_gang_member_slot(slot);
    g_air.gunner_rel = join_crew_group(ref);
    peo_ent_set_mission(ref, 1);
    peo_ped_set_block_events(ref, 1);
    peo_ped_set_into_vehicle(ref, g_air.heli, g_air.seat);
    if (peo_ref_equal(peo_veh_ped_in_seat(g_air.heli, g_air.seat), ref)) {
        air_finish_gunner_setup(ctx);
    } else {
        /* 实机 SET_PED_INTO_VEHICLE 可能跨帧生效，进入 1500ms 跨帧确认阶段 */
        g_air.gun_stage = GUN_BOARDING;
        g_air.gun_board_ms = g_air.gun_retry_ms = ctx->now_ms;
    }
    return 1;
}

static void air_recruit(const PeoFrameCtx *ctx) {
    if (ctx->now_ms - g_air.recruit_ms >= 6000U) {
        air_cancel_recruitment();
        peo_logf("[GangHit] 机舱枪手超时，保留伴飞");
        return;
    }
    if (!g_air.request.active) {
        PeoVec3 pos = g_air.origin;
        pos.x -= 3.f;
        if (air_open_seat() < 0 ||
            peo_async_ped_start(&g_air.request, ctx, g_order.ped_model_key, pos, 0.f, 6U, 0U) < 0)
            air_cancel_recruitment();
        return;
    }
    PeoEntityRef ref = {0};
    void *ptr = NULL;
    int rc = peo_async_ped_poll(&g_air.request, ctx, &ref, &ptr);
    if (!rc) return;
    if (rc < 0 || !air_board_gunner(ref, ptr, ctx)) {
        air_release_gunner(1);
        peo_logf("[GangHit] 机舱枪手未就绪，保留伴飞");
    }
}

static void air_engage(const PeoFrameCtx *ctx, PeoVec3 pos) {
    PeoEntityRef gunner = g_air.gunner, target = g_order.target_ref;
    int seats = peo_veh_seat_count(g_air.heli);
    if (g_air.gun_stage == GUN_BOARDING) {
        if (!peo_ent_exists(gunner) || peo_ent_is_dead(gunner) ||
            g_air.seat < 0 || seats > 32 || seats <= g_air.seat + 1) {
            air_release_gunner(1);
            peo_logf("[GangHit] 机舱枪手未就绪，保留伴飞");
            return;
        }
        PeoEntityRef occ = peo_veh_ped_in_seat(g_air.heli, g_air.seat);
        if (peo_ref_equal(occ, gunner)) {
            air_finish_gunner_setup(ctx);
        } else {
            if (peo_ref_valid(occ) || ctx->now_ms - g_air.gun_board_ms >= 1500U) {
                air_release_gunner(1);
                peo_logf("[GangHit] 机舱枪手入座超时，保留伴飞");
                return;
            }
            if (ctx->now_ms - g_air.gun_retry_ms >= 300U) {
                peo_ped_set_into_vehicle(gunner, g_air.heli, g_air.seat);
                g_air.gun_retry_ms = ctx->now_ms;
            }
            return;
        }
    }
    if (!peo_ent_exists(gunner) || peo_ent_is_dead(gunner) ||
        g_air.seat < 0 || seats > 32 || seats <= g_air.seat + 1 ||
        !peo_ref_equal(peo_veh_ped_in_seat(g_air.heli, g_air.seat), gunner)) {
        air_release_gunner(0);
        return;
    }
    if (g_order.scanning) ensure_crew_group(gunner);
    if (g_air.gun_stage == GUN_UNARMED) return;
    if (g_air.gun_stage != GUN_READY) {
        /* Wait for the inventory to settle, then try one standard loadout.
         * Do not delete a seated passenger on a failed weapon readback. */
        if (ctx->now_ms - g_air.gear_ms < 700U) return;
        if (peo_ped_has_weapon(gunner, g_air.gun_spec)) {
            peo_weapon_select(gunner, g_air.gun_spec);
        } else if (g_air.gun_stage == GUN_EQUIPPING) {
            peo_weapon_give_basic_loadout(gunner);
            g_air.gear_ms = ctx->now_ms;
            g_air.gun_stage = GUN_BACKUP;
            return;
        } else if (peo_ped_has_weapon(gunner, g_weapons[GR_PISTOL].spec[0])) {
            peo_weapon_select(gunner, g_weapons[GR_PISTOL].spec[0]);
        } else if (!peo_ped_is_armed(gunner, 4)) {
            g_air.gun_stage = GUN_UNARMED;
            peo_logf("[GangHit] 机舱武器未确认，保留伴飞");
            return;
        }
        g_air.gun_stage = GUN_READY;
    }
    if (!peo_ref_valid(target) || peo_ref_equal(target, ctx->player_ref) ||
        peo_ref_equal(target, ctx->partner_ref) || air_cabin_blocked(0) ||
        !peo_ent_exists(target) || peo_ent_is_dead(target) ||
        (peo_ped_is_in_any_vehicle(target) && !peo_ref_valid(passenger_target_car(ctx, target))) ||
        !(peo_dist(peo_ent_coords(gunner), pos) <= 115.f) || !peo_ent_has_los(gunner, target)) {
        air_cease_fire();
        return;
    }
    uint32_t now = ctx->now_ms;
    if (g_air.firing) {
        if (peo_ped_is_shooting(gunner)) {
            if (!g_air.observed) {
                g_air.observed = 1;
                peo_logf("[GangHit] 游戏报告机舱枪手开火 task=%u", (unsigned)g_air.alternate);
            }
            g_air.shot_ms = now;
            return;
        }
        /* Give the game time to aim or reload. Never replace a working
         * task every tick. A sampled shooting flag does not prove a hit. */
        if (now - g_air.shot_ms < 2500U) return;
        g_air.alternate ^= 1U;
    }
    peo_task_gang_air_fire(gunner, target, g_air.alternate);
    g_air.firing = 1;
    g_air.shot_ms = now;
    peo_logf("[GangHit] 已请求机舱射击 task=%u", (unsigned)g_air.alternate);
}

static void air_stop(int remove) {
    if (!g_air.stage) return;
    peo_async_ped_cancel(&g_air.request);
    peo_async_veh_release(&g_air.load);
    if (g_air.slot) peo_unregister_gang_member_slot(g_air.slot);
    const int vehicle = peo_ref_valid(g_air.heli) && peo_ent_exists(g_air.heli);
    /* Never remove the pilot mid-flight if someone else boarded. */
    if (vehicle && air_cabin_blocked(0)) remove = 0;
    air_release_gunner(remove);
    if (peo_ref_valid(g_air.pilot) && peo_ent_exists(g_air.pilot)) {
        if (remove) {
            peo_ent_delete(g_air.pilot);
        } else {
            release_crew_group(g_air.pilot, g_air.pilot_rel);
            peo_ped_set_block_events(g_air.pilot, 0);
            peo_ped_set_keep_task(g_air.pilot, g_air.stage == AIR_DEPART);
            peo_ent_set_mission(g_air.pilot, 0);
            peo_ped_set_no_longer_needed(g_air.pilot);
        }
    }
    if (vehicle && peo_ent_exists(g_air.heli)) {
        if (remove && empty_vehicle(g_air.heli)) peo_veh_delete(g_air.heli);
        else {
            peo_ent_set_mission(g_air.heli, 0);
            peo_veh_set_no_longer_needed(g_air.heli);
        }
    }
    peo_memset(&g_air, 0, sizeof(g_air));
}

static void air_depart(void) {
    air_cancel_recruitment();
    air_cease_fire();
    if (g_air.stage == AIR_ESCORT && air_seated()) {
        PeoVec3 pos = peo_ent_coords(g_air.heli);
        pos.x += 360.f;
        pos.y += 230.f;
        pos.z += 35.f;
        peo_task_gang_flight(g_air.pilot, g_air.heli, pos);
        g_air.stage = AIR_DEPART;
    } else if (g_air.stage != AIR_DEPART) {
        /* A pilot waiting on the ground has no departure task. */
        air_stop(g_air.stage == AIR_LOAD || g_air.stage == AIR_BOARDING);
    }
}

static void air_orbit(PeoVec3 pos, uint32_t now) {
    /* Four offset waypoints keep the passenger side facing the scene. */
    static const int8_t dx[4] = {68, 0, -68, 0}, dy[4] = {0, 68, 0, -68};
    pos.x += dx[g_air.side];
    pos.y += dy[g_air.side];
    pos.z += 65.f;
    peo_task_gang_flight(g_air.pilot, g_air.heli, pos);
    int right = g_air.gun_stage == GUN_READY && g_air.seat != 1;
    g_air.side = (uint8_t)((g_air.side + (right ? 3U : 1U)) & 3U);
    g_air.since_ms = g_air.check_ms = now;
}

static int air_pilot_ready(void) {
    return peo_ref_valid(g_air.pilot) && peo_ent_exists(g_air.pilot) &&
           !peo_ent_is_dead(g_air.pilot) && !peo_ped_is_fatally_injured(g_air.pilot) &&
           !peo_ped_is_in_any_vehicle(g_air.pilot);
}

/* Reserve a confirmed pilot before requesting a vehicle at altitude. */
static int air_request_heli(const PeoFrameCtx *ctx, PeoEntityRef pilot, void *ptr) {
    if (!ptr || !peo_ref_valid(pilot) || order_target(pilot) ||
        peo_ref_equal(pilot, ctx->player_ref) || peo_ref_equal(pilot, ctx->partner_ref)) return 0;
    uint32_t slot = peo_entity_slot(ptr);
    if (!slot || peo_is_gang_member_slot(slot)) return 0;
    g_air.pilot = pilot;
    if (!air_pilot_ready()) return 0;
    g_air.slot = slot;
    peo_register_gang_member_slot(slot);
    g_air.pilot_rel = join_crew_group(pilot);
    peo_ent_set_mission(pilot, 1);
    peo_ped_set_block_events(pilot, 1);
    uint64_t model = g_order.faction == PEO_FACTION_GUARDIA
                   ? 0x7261F9EAA39B720EULL  /* Maverick */
                   : 0x964E35F77D2E6F77ULL; /* Buzzard */
    PeoVec3 pos = g_air.origin;
    pos.z += 80.f;
    peo_async_veh_start(&g_air.load, model, pos, 0.f, ctx->now_ms);
    g_air.stage = AIR_LOAD;
    return 1;
}

static void air_complete_launch(PeoVec3 target, uint32_t now) {
    peo_veh_set_engine_on(g_air.heli, 1);
    peo_veh_heli_ready(g_air.heli);
    g_air.stage = AIR_ESCORT;
    g_air.gun_stage = GUN_PENDING;
    g_air.recruit_ms = now;
    air_orbit(target, now);
    peo_logf("[GangHit] 已派出直升机 %s",
             g_order.faction == PEO_FACTION_GUARDIA ? "Maverick" : "Buzzard");
}

static int air_launch(PeoVec3 target, uint32_t now) {
    if (!peo_ref_valid(g_air.heli) || !peo_ent_exists(g_air.heli) ||
        peo_ent_is_dead(g_air.heli) || !empty_vehicle(g_air.heli)) return 0;
    peo_ent_set_mission(g_air.heli, 1);
    peo_ped_set_keep_task(g_air.pilot, 1);
    peo_ped_set_driver_ability(g_air.pilot, 1.f);
    peo_ped_set_into_vehicle(g_air.pilot, g_air.heli, -1);
    if (air_seated()) {
        air_complete_launch(target, now);
        return 1;
    }
    /* 实机 SET_PED_INTO_VEHICLE 可能在后续帧更新座位，宽限 1500ms 复核 */
    g_air.stage = AIR_BOARDING;
    g_air.board_ms = g_air.board_retry_ms = now;
    return 1;
}

static void air_tick(const PeoFrameCtx *ctx, PeoVec3 target) {
    uint32_t now = ctx->now_ms;
    if (!g_air.stage || g_air.stage == AIR_DEPART || g_order.exiting) return;
    if (g_air.stage == AIR_ESCORT) {
        if (now - g_air.check_ms < 200U) return;
        g_air.check_ms = now;
        if (!air_seated()) {
            air_stop(0);
            return;
        }
        if (g_order.scanning) ensure_crew_group(g_air.pilot);
        if (g_air.gun_stage == GUN_PENDING) air_recruit(ctx);
        if (g_air.gun_slot) air_engage(ctx, target);
        if (now - g_air.since_ms >= 6500U) air_orbit(target, now);
        return;
    }
    if (g_air.stage == AIR_WAIT_GROUND) {
        if (g_order.stage != GANG_DRIVING && g_order.stage != GANG_COMBAT) return;
        g_air.origin = g_order.vehs[0].spawn_pos;
        g_air.since_ms = now;
        g_air.stage = AIR_PILOT;
    }
    if (now - g_air.since_ms >= 12000U) {
        peo_logf("[GangHit] 空中支援准备超时，地面车队继续行动");
        air_stop(1);
        return;
    }
    if (g_air.stage == AIR_PILOT) {
        if (!g_air.request.active) {
            PeoVec3 pos = g_air.origin;
            pos.x -= 3.f;
            if (peo_async_ped_start(&g_air.request, ctx, g_order.ped_model_key, pos, 0.f, 5U, 0U) < 0)
                air_stop(1);
            return;
        }
        PeoEntityRef pilot = {0};
        void *ptr = NULL;
        int rc = peo_async_ped_poll(&g_air.request, ctx, &pilot, &ptr);
        if (rc < 0 || (rc > 0 && !air_request_heli(ctx, pilot, ptr))) air_stop(1);
        return;
    }
    if (g_air.stage == AIR_BOARDING) {
        if (air_seated()) {
            air_complete_launch(target, now);
            return;
        }
        if (!peo_ref_valid(g_air.heli) || !peo_ent_exists(g_air.heli) ||
            peo_ent_is_dead(g_air.heli) || !empty_vehicle(g_air.heli) ||
            !peo_ref_valid(g_air.pilot) || !peo_ent_exists(g_air.pilot) ||
            peo_ent_is_dead(g_air.pilot) || peo_ped_is_fatally_injured(g_air.pilot) ||
            now - g_air.board_ms >= 1500U) {
            peo_logf("[GangHit] 飞行员入座确认失败，地面车队继续行动");
            air_stop(1);
            return;
        }
        if (now - g_air.board_retry_ms >= 300U) {
            peo_ped_set_into_vehicle(g_air.pilot, g_air.heli, -1);
            g_air.board_retry_ms = now;
        }
        return;
    }
    if (!air_pilot_ready()) {
        air_stop(1);
        return;
    }
    /* Once the aircraft exists, seat the pilot and confirm before escorting. */
    int rc = peo_async_veh_poll(&g_air.load, now, &g_air.heli);
    if (!rc) return;
    peo_async_veh_release(&g_air.load);
    if (rc < 0 || !air_launch(target, now)) {
        peo_logf("[GangHit] 直升机未就绪，地面车队继续行动");
        air_stop(1);
        return;
    }
}
