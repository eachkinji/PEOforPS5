/* Included only by duty_fleet.c. Local services and explicitly requested
 * specialist units own their own queue handles. No orders to ambient officers. */
#pragma once

#define BACKUP_AMBULANCE 0x3B0670BEA7102573ULL
#define BACKUP_EMT       0x903978ED51A7B94AULL
#define BACKUP_TRUCK     0x3F0D910B190DB6FCULL
#define BACKUP_OPERATOR  0x4A2710A23AF0756AULL
#define BACKUP_LIMIT     4

enum BackupStep { BK_FREE, BK_CAR, BK_DRIVER, BK_SEAT, BK_ROAD, BK_SITE, BK_RETURN };
typedef struct {
    int step, kind;
    uint32_t started, checked, seated, arrived, incident;
    uint32_t target_slot, report, sight, motion, order;
    PeoEntityRef owner, target, stopped;
    PeoVec3 origin, goal, moving_from;
    float heading;
    DutyUnit car, driver;
    PeoAsyncVehLoad vehicle;
    PeoAsyncPedSpawn recruit;
    uint8_t approached, siren, halted, searching, retries;
} BackupUnit;

static struct {
    BackupUnit units[BACKUP_LIMIT];
    uint32_t last[DUTY_BACKUP_CANCEL], sent;
    unsigned cooling;
} backup;

static PeoEntityRef driver_vehicle(PeoEntityRef ref) {
    if (peo_ref_valid(ref) && peo_ent_exists(ref) && peo_ped_is_in_any_vehicle(ref)) {
        PeoEntityRef vehicle = peo_ped_get_vehicle(ref);
        if (peo_ref_valid(vehicle) && peo_ent_exists(vehicle) && !peo_ent_is_dead(vehicle) &&
            peo_ref_equal(peo_veh_ped_in_seat(vehicle, -1), ref)) return vehicle;
    }
    return (PeoEntityRef){0};
}

static const PeoPedSnap *backup_suspect(const PeoFrameCtx *ctx, PeoEntityRef subject, PeoLawResponse *out) {
    PeoLawResponse call;
    const PeoPedSnap *p = peo_ref_valid(subject) ? sample(ctx, subject) : NULL;
    if (!p || p->is_cop || !p->wanted_level ||
        !peo_law_has_incident(p->incident_id) || peo_is_suspect_in_arrest_session(p->slot) ||
        !peo_law_response(p, &call) || !call.visible ||
        !peo_law_police_sight(ctx, subject, p->incident_id) || !p->in_vehicle ||
        !peo_ref_valid(driver_vehicle(subject)) || peo_ped_incapacitated(ctx, subject)) return NULL;
    if (out) *out = call;
    return p;
}

static PeoEntityRef stopped_vehicle(const PeoFrameCtx *ctx, PeoEntityRef subject) {
    for (int i = 0; i < 2; ++i) {
        if (!i && (!peo_ref_valid(subject) || !sample(ctx, subject))) continue;
        PeoEntityRef vehicle = driver_vehicle(i ? ctx->player_ref : subject);
        if (peo_ref_valid(vehicle) && peo_ent_speed(vehicle) <= 1.f &&
            peo_dist_sq(peo_ent_coords(vehicle), ctx->player_pos) < 35.f * 35.f) return vehicle;
    }
    return (PeoEntityRef){0};
}

static int backup_slots(int kind) { return kind == DUTY_BACKUP_CHASE ? 2 : 1; }

int duty_backup_status(const PeoFrameCtx *ctx, int kind, PeoEntityRef subject) {
    if (!ctx || !ctx->player_valid || !ctx->player_on_duty || ctx->player_wanted_level ||
        ctx->mission_suspended || ctx->duty_agency >= 3 || (unsigned)kind >= DUTY_BACKUP_COUNT)
        return DUTY_BACKUP_UNAVAILABLE;
    int free_slots = 0, state = DUTY_BACKUP_UNAVAILABLE;
    for (int i = 0; i < BACKUP_LIMIT; ++i) {
        const BackupUnit *u = &backup.units[i];
        if (!u->step) { ++free_slots; continue; }
        if (!peo_ref_equal(ctx->player_ref, u->owner) || u->step == BK_RETURN) continue;
        if (kind == DUTY_BACKUP_CANCEL) return DUTY_BACKUP_READY;
        if (u->kind == kind) {
            if (u->step == BK_SITE) return DUTY_BACKUP_ON_SCENE;
            state = DUTY_BACKUP_EN_ROUTE;
        }
    }
    if (kind == DUTY_BACKUP_CANCEL || state) return state;
    if (kind == DUTY_BACKUP_CHASE && !backup_suspect(ctx, subject, NULL)) return DUTY_BACKUP_UNAVAILABLE;
    if (kind == DUTY_BACKUP_LANE && !peo_ref_valid(stopped_vehicle(ctx, subject)))
        return DUTY_BACKUP_UNAVAILABLE;
    if (free_slots < backup_slots(kind)) return DUTY_BACKUP_UNAVAILABLE;
    if ((backup.cooling && ctx->now_ms - backup.sent < 2000U) ||
        ((backup.cooling & (1U << kind)) && ctx->now_ms - backup.last[kind] < 20000U))
        return DUTY_BACKUP_COOLDOWN;
    return DUTY_BACKUP_READY;
}

static void backup_claim(DutyUnit *unit, PeoEntityRef ref) {
    if (!peo_ref_valid(ref) || !peo_ent_exists(ref) || peo_ent_model(ref) != unit->model) return;
    void *ptr = peo_resolve_entity_ref(&ref);
    if (!ptr) return;
    unit->ref = ref;
    unit->slot = peo_entity_slot(ptr);
}

/* Code 4 must drain submitted queues. Never clear a native task or delete a
 * vehicle. A different player/world must not touch an old entity reference. */
static void backup_return(BackupUnit *u, const PeoFrameCtx *ctx) {
    u->step = BK_RETURN;
    if (!ctx || !ctx->player_valid || !peo_ref_valid(ctx->player_ref)) return;
    const PeoControlPage *ctrl = peo_ctrl();
    int same = peo_ref_equal(ctx->player_ref, u->owner);
    int drain = same && !ctx->mission_suspended && !(ctrl && ctrl->shutdown_req);
    PeoEntityRef ref = {0};
    if (drain && u->vehicle.model_key && u->vehicle.submitted) {
        int rc = peo_async_veh_poll(&u->vehicle, ctx->now_ms, &ref);
        if (!rc) return;
        if (rc > 0) backup_claim(&u->car, ref);
    }
    if (u->vehicle.model_key) peo_async_veh_release(&u->vehicle);
    if (drain && u->recruit.active && u->recruit.spawn_sent) {
        void *ptr = NULL;
        int rc = peo_async_ped_poll(&u->recruit, ctx, &ref, &ptr);
        if (!rc) return;
        if (rc > 0 && ptr && peo_resolve_entity_ref(&ref) == ptr) backup_claim(&u->driver, ref);
    }
    if (u->recruit.active) peo_async_ped_cancel(&u->recruit);
    int officer = same && current(&u->driver) && !peo_ref_equal(u->driver.ref, ctx->player_ref) &&
                  !peo_ref_equal(u->driver.ref, ctx->partner_ref);
    if (same && current(&u->car) && !peo_ent_is_dead(u->car.ref)) {
        if (u->halted) peo_veh_stop_halt(u->car.ref);
        if (u->siren && officer && peo_ref_equal(driver_vehicle(u->driver.ref), u->car.ref) &&
            !peo_ref_valid(police_assignment_target(u->driver.ref)) && !peo_ped_is_in_combat(u->driver.ref))
            peo_veh_set_siren_ai(u->car.ref, 0);
    }
    if (officer) peo_ped_set_no_longer_needed(u->driver.ref);
    if (same && current(&u->car)) peo_veh_set_no_longer_needed(u->car.ref);
    *u = (BackupUnit){0};
}

void duty_backup_reset(const PeoFrameCtx *ctx) {
    for (int i = 0; i < BACKUP_LIMIT; ++i)
        if (backup.units[i].step) backup_return(&backup.units[i], ctx);
    backup.cooling = 0;
}

static int backup_road(PeoVec3 probe, PeoVec3 *node, float *heading) {
    return peo_path_closest_veh_node(probe, node, heading) && *heading >= -6.283186f &&
           *heading <= 6.283186f && node->z >= probe.z - 4.f && node->z <= probe.z + 4.f &&
           peo_dist_sq(probe, *node) <= 24.f * 24.f;
}

static int backup_origin(BackupUnit *u, const PeoFrameCtx *ctx, int sequence) {
    static const int8_t offsets[][2] = {{0,-70},{-65,30},{70,0},{0,75},{45,-50},{-50,-45}};
    for (unsigned i = 0; i < 6; ++i) {
        unsigned k = (i + 2U * sequence + u->kind) % 6;
        PeoVec3 probe = ctx->player_pos;
        probe.x += offsets[k][0];
        probe.y += offsets[k][1];
        PeoEntityRef nearby;
        if (!backup_road(probe, &u->origin, &u->heading) ||
            peo_dist_sq(u->origin, ctx->player_pos) < 40.f * 40.f ||
            !site_clear(ctx, u->origin, 6.f) || peo_find_police_vehicles(u->origin, 7.f, &nearby, 1)) continue;
        int clear = 1;
        for (int j = 0; j < BACKUP_LIMIT; ++j) {
            const BackupUnit *other = &backup.units[j];
            if (other != u && other->step && peo_dist_sq(other->origin, u->origin) < 12.f * 12.f) clear = 0;
        }
        if (clear) return 1;
    }
    return 0;
}

int duty_backup_request(const PeoFrameCtx *ctx, int kind, PeoEntityRef subject) {
    if (duty_backup_status(ctx, kind, subject) != DUTY_BACKUP_READY) return 0;
    if (kind == DUTY_BACKUP_CANCEL) {
        for (int i = 0; i < BACKUP_LIMIT; ++i)
            if (backup.units[i].step) backup_return(&backup.units[i], ctx);
        return 1;
    }
    if (peo_ent_interior(ctx->player_ref)) return 0;
    PeoLawResponse call;
    const PeoPedSnap *chase = kind == DUTY_BACKUP_CHASE ? backup_suspect(ctx, subject, &call) : NULL;
    if (kind == DUTY_BACKUP_CHASE && !chase) return 0;
    PeoEntityRef stopped = {0};
    PeoVec3 probe = ctx->player_pos, goal;
    float heading;
    if (kind == DUTY_BACKUP_TOW) stopped = stopped_vehicle(ctx, subject);
    if (kind == DUTY_BACKUP_LANE) {
        stopped = stopped_vehicle(ctx, subject);
        if (!peo_ref_valid(stopped)) return 0;
        float angle = peo_ent_heading(stopped), s, c;
        if (!(angle >= -6.283186f && angle <= 6.283186f)) return 0;
        peo_sincosf_rad(angle, &s, &c);
        probe = peo_ent_coords(stopped);
        probe.x += 14.f * s;
        probe.y -= 14.f * c;
    }
    if (!backup_road(probe, &goal, &heading) ||
        (kind == DUTY_BACKUP_LANE && (peo_dist_sq(probe, goal) > 7.f * 7.f ||
                                      !site_clear(ctx, goal, 4.f)))) return 0;
    int swat = kind == DUTY_BACKUP_SWAT;
    uint64_t officer = kind == DUTY_BACKUP_EMS ? BACKUP_EMT : kind == DUTY_BACKUP_TOW ?
                       BACKUP_OPERATOR : officers[ctx->duty_agency][swat];
    uint64_t car = kind == DUTY_BACKUP_EMS ? BACKUP_AMBULANCE : kind == DUTY_BACKUP_TOW ?
                   BACKUP_TRUCK : swat ? RIOT : STANIER_G2;
    if (!peo_model_is_ped(officer)) return 0;
    BackupUnit *created[2];
    int count = 0;
    for (int i = 0; i < BACKUP_LIMIT && count < backup_slots(kind); ++i) {
        BackupUnit *u = &backup.units[i];
        if (u->step) continue;
        *u = (BackupUnit){.owner=ctx->player_ref, .kind=kind, .goal=goal, .stopped=stopped,
                          .started=ctx->now_ms, .driver.model=officer, .car.model=car};
        if (chase) {
            u->target = chase->ref;
            u->target_slot = chase->slot;
            u->incident = chase->incident_id;
            u->report = call.reported_ms;
            u->sight = ctx->now_ms;
            u->goal = call.pos;
        }
        if (!backup_origin(u, ctx, count)) continue;
        peo_async_veh_start(&u->vehicle, car, u->origin, u->heading, ctx->now_ms);
        if (!u->vehicle.model_key) continue;
        u->step = BK_CAR;
        created[count++] = u;
    }
    if (count != backup_slots(kind)) {
        while (count) backup_return(created[--count], ctx);
        return 0;
    }
    backup.cooling |= 1U << kind;
    backup.last[kind] = backup.sent = ctx->now_ms;
    return 1;
}

/* Queue result -> fresh generation/model/role -> vacant driver seat.
 * A Stanier may be a civilian variant. Only a newly delivered, empty
 * vehicle is eligible for replacement by the verified police model. */
static int backup_car(BackupUnit *u, const PeoFrameCtx *ctx) {
    PeoEntityRef ref = {0};
    int rc = peo_async_veh_poll(&u->vehicle, ctx->now_ms, &ref);
    if (!rc) return 1;
    peo_async_veh_release(&u->vehicle);
    if (rc < 0) return 0;
    backup_claim(&u->car, ref);
    if (!current(&u->car) || peo_ent_is_dead(ref) || !vacant(ref)) return 0;
    void *ptr = peo_resolve_entity_ref(&ref);
    if (!ptr) return 0;
    if (u->kind < DUTY_BACKUP_EMS && !peo_veh_is_police_ptr(ptr, ref)) {
        if (u->car.model != STANIER_G2 || !current(&u->car) || !vacant(ref)) return 0;
        peo_veh_delete(ref);
        u->car = (DutyUnit){.model = RIOT};
        peo_async_veh_start(&u->vehicle, RIOT, u->origin, u->heading, ctx->now_ms);
        return !!u->vehicle.model_key;
    }
    peo_ent_set_mission(ref, 1);
    peo_veh_set_on_ground(ref);
    peo_veh_set_doors_locked(ref, 1);
    u->step = BK_DRIVER;
    return 1;
}

static int backup_free_driver(PeoEntityRef ref) {
    return !peo_ref_valid(police_assignment_target(ref)) && !peo_ped_is_in_combat(ref) &&
           !peo_ped_is_shooting(ref) && !peo_ped_is_in_melee(ref) && peo_task_can_issue(ref);
}

static int backup_driver(BackupUnit *u, const PeoFrameCtx *ctx) {
    int police = u->kind < DUTY_BACKUP_EMS;
    PeoEntityRef car = u->car.ref;
    if (!u->recruit.active) {
        if (!vacant(car) || peo_ent_speed(car) > 1.f) return 0;
        PeoVec3 pos = peo_ent_coords(car);
        float s, c;
        peo_sincosf_rad(u->heading, &s, &c);
        pos.x += 3.f * c;
        pos.y += 3.f * s;
        if (!site_clear(ctx, pos, 1.25f)) return 0;
        return peo_async_ped_start(&u->recruit, ctx, u->driver.model, pos, u->heading,
                                   police ? PEO_DUTY_BUDDY_TAG : 9U, 0) >= 0;
    }
    PeoEntityRef ref = {0};
    void *ptr = NULL;
    int rc = peo_async_ped_poll(&u->recruit, ctx, &ref, &ptr);
    if (!rc) return 1;
    if (rc < 0 || !ptr || !peo_ref_valid(ref) || peo_resolve_entity_ref(&ref) != ptr ||
        peo_ref_equal(ref, ctx->player_ref) || peo_ref_equal(ref, ctx->partner_ref)) return 0;
    backup_claim(&u->driver, ref);
    if (!current(&u->driver) || peo_ent_is_dead(ref) || !!peo_ped_is_cop_fast(ptr, ref) != police ||
        !backup_free_driver(ref) || peo_ped_is_in_any_vehicle(ref) ||
        !current(&u->car) || peo_ent_speed(car) > 1.f || !vacant(car)) return 0;
    peo_ent_set_mission(ref, 1);
    if (police) {
        int swat = u->kind == DUTY_BACKUP_SWAT;
        uint32_t weapon = swat ? 0x298D4E30U : 0x5875B5DCU;
        peo_ped_set_armour(ref, swat ? 100 : 50);
        if (!peo_ped_has_weapon(ref, weapon)) peo_weapon_give_finite(ref, weapon, swat ? 120 : 48);
    }
    peo_ped_set_driver_ability(ref, police ? 1.f : .85f);
    if (!current(&u->car) || !vacant(car) || !current(&u->driver)) return 0;
    peo_ped_set_into_vehicle(ref, car, -1);
    u->seated = ctx->now_ms;
    u->step = BK_SEAT;
    return 1;
}

static PeoEntityRef patient(const PeoFrameCtx *ctx, PeoVec3 pos) {
    PeoEntityRef best = {0};
    float distance = 30.f * 30.f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = ctx->peds + i;
        float d = peo_dist_sq(pos, p->pos);
        if (p->is_player || p->is_partner || p->is_dead || p->is_cuffed || p->is_being_arrested ||
            p->in_vehicle || !(d < distance) || !peo_ref_valid(p->ref) || !peo_ped_snapshot_current(p) ||
            !peo_ped_incapacitated(ctx, p->ref)) continue;
        best = p->ref;
        distance = d;
    }
    return best;
}

static int backup_site(BackupUnit *u, const PeoFrameCtx *ctx) {
    uint32_t age = ctx->now_ms - u->arrived;
    if (age > 30000U) return 0;
    if (u->kind == DUTY_BACKUP_LANE)
        return peo_ref_equal(driver_vehicle(u->driver.ref), u->car.ref);
    PeoEntityRef driver = u->driver.ref;
    if (peo_ped_is_in_any_vehicle(driver)) {
        if (age > 6500U || !peo_ref_equal(driver_vehicle(driver), u->car.ref)) return 0;
        if (!u->approached && peo_ent_speed(u->car.ref) <= 1.5f && backup_free_driver(driver)) {
            peo_task_leave_any_vehicle(driver, 0, 0);
            u->approached = 1;
        }
        return 1;
    }
    return 1;
}

/* The requested unit owns its driver. Replace the entity chase with a fixed
 * search waypoint on loss of sight, never refresh it from an unseen actor.
 * A busy driver keeps their current task and does not consume a retry. */
static int backup_chase(BackupUnit *u, const PeoFrameCtx *ctx, int visible, int suspect_on_foot) {
    PeoEntityRef car = u->car.ref, driver = u->driver.ref;
    uint32_t now = ctx->now_ms;
    int first = u->step == BK_SEAT;
    PeoVec3 pos = peo_ent_coords(car);
    float d = peo_dist_sq(pos, u->goal);
    if (first || peo_dist_sq(pos, u->moving_from) >= 2.f*2.f) {
        u->moving_from = pos;
        u->motion = now;
        u->retries = 0;
    }
    if (visible && suspect_on_foot && d <= 24.f * 24.f) {
        if (!u->approached && backup_free_driver(driver)) {
            if (u->siren) { peo_veh_set_siren_ai(car, 0); u->siren = 0; }
            peo_veh_halt(car, 4.f, 2);
            u->halted = 1;
            peo_task_leave_any_vehicle(driver, 0, 256);
            u->approached = 1;
            u->order = now;
        }
        u->step = BK_SITE;
        return 1;
    }
    if (!first) u->step = visible && d <= 35.f*35.f ? BK_SITE : BK_ROAD;
    int resume = visible && u->searching && now - u->order >= 800U;
    int search = !visible && !u->searching;
    int foot_drive = visible && suspect_on_foot && (!u->searching || now - u->order >= 2200U);
    int stalled = visible && !suspect_on_foot && !u->searching && d > 20.f*20.f &&
                  peo_ent_speed(car) <= 1.5f && now - u->motion >= 2500U &&
                  now - u->order >= 2500U && u->retries < 8;
    if (!first && !search && !resume && !stalled && !foot_drive) return 1;
    if (peo_is_cop_in_arrest_session(u->driver.slot) || !backup_free_driver(driver) ||
        (peo_ped_is_in_any_vehicle(ctx->player_ref) &&
         peo_ref_equal(peo_ped_get_vehicle(ctx->player_ref), car)) ||
        (peo_ref_valid(ctx->partner_ref) && peo_ped_is_in_any_vehicle(ctx->partner_ref) &&
         peo_ref_equal(peo_ped_get_vehicle(ctx->partner_ref), car))) return 1;
    if (visible && !suspect_on_foot && !backup_suspect(ctx, u->target, NULL)) return 1;
    if (first) { peo_veh_set_siren_ai(car, 1); u->siren = 1; }
    if (visible && suspect_on_foot) {
        peo_task_veh_drive_to_dest(driver, car, u->goal, 34.f, 0x00110214U);
    } else if (visible) {
        /* 首次停滞先重连 TASK_VEHICLE_CHASE，再次停滞则切高速绕障路线脱困。 */
        if (stalled && !first && (u->retries & 1U))
            peo_task_veh_drive_to_dest(driver, car, u->goal, 36.f, 0x00110214U);
        else
            peo_task_veh_chase(driver, u->target);
    } else {
        peo_task_veh_drive_to_dest(driver, car, u->goal, 34.f, 0x00110214U);
    }
    if (stalled && !first) ++u->retries;
    u->searching = !visible;
    u->order = now;
    u->step = BK_ROAD;
    return 1;
}

static int backup_tick(BackupUnit *u, const PeoFrameCtx *ctx, PeoEntityRef subject) {
    if (u->step == BK_RETURN || !ctx->player_on_duty || !ctx->player_valid ||
        ctx->mission_suspended || ctx->player_wanted_level || !peo_ref_equal(ctx->player_ref, u->owner))
        return 0;
    uint32_t age = ctx->now_ms - u->started;
    int pursuit = u->kind == DUTY_BACKUP_CHASE;
    if (u->step < BK_ROAD && age > 23000U) return 0;
    if (pursuit && u->step >= BK_ROAD) {
        if (ctx->now_ms - u->motion > 55000U) return 0;
    } else if (age > 90000U || (u->step == BK_ROAD && age > 55000U)) return 0;
    if (ctx->now_ms - u->checked < (u->step < BK_ROAD ? 100U : 400U)) return 1;
    u->checked = ctx->now_ms;
    int visible = 0, suspect_on_foot = 0;
    if (pursuit) {
        const PeoPedSnap *p = peo_ref_equal(u->target, subject) ? sample(ctx, subject) : NULL;
        if (!p || p->slot != u->target_slot || p->incident_id != u->incident ||
            p->is_cop || !p->wanted_level || peo_is_suspect_in_arrest_session(p->slot)) return 0;
        PeoLawResponse call;
        if (!peo_law_response(p, &call) || call.reported_ms != u->report) return 0;
        visible = call.visible && peo_law_police_sight(ctx, subject, u->incident);
        if (visible) {
            if (peo_ped_incapacitated(ctx, subject)) return 0;
            suspect_on_foot = !p->in_vehicle || !peo_ref_valid(driver_vehicle(subject));
            u->goal = call.pos;
            u->sight = ctx->now_ms;
        } else if (ctx->now_ms - u->sight > 28000U) return 0;
    }
    if (u->kind == DUTY_BACKUP_LANE && (!peo_ent_exists(u->stopped) || peo_ent_is_dead(u->stopped) ||
        peo_ent_speed(u->stopped) > 1.5f || peo_dist_sq(peo_ent_coords(u->stopped), u->goal) > 25.f*25.f))
        return 0;
    if (u->step == BK_CAR) return backup_car(u, ctx);
    PeoEntityRef car = u->car.ref, driver = u->driver.ref;
    if (!current(&u->car) || peo_ent_is_dead(car)) return 0;
    if (u->step == BK_DRIVER) return backup_driver(u, ctx);
    if (!current(&u->driver) || peo_ent_is_dead(driver) || peo_ref_equal(ctx->partner_ref, driver) ||
        peo_ref_equal(ctx->player_ref, driver)) return 0;
    if (u->step == BK_SITE && !pursuit) {
        if (!backup_site(u, ctx)) return 0;
        if (u->approached == 1 && !peo_ped_is_in_any_vehicle(driver)) {
            u->approached = 2;
            PeoEntityRef dest = u->kind == DUTY_BACKUP_EMS ? patient(ctx, u->goal) : ctx->player_ref;
            if (u->kind == DUTY_BACKUP_TOW && peo_ref_valid(u->stopped) && peo_ent_exists(u->stopped) &&
                !peo_ent_is_dead(u->stopped) && peo_ent_speed(u->stopped) <= 1.f) dest = u->stopped;
            if (peo_ref_valid(dest) && peo_dist_sq(peo_ent_coords(dest), u->goal) <= 40.f*40.f &&
                backup_free_driver(driver)) peo_task_go_to_entity(driver, dest, 10000, 3.f, 2.f);
        }
        return 1;
    }
    /* 追捕支援警员下车后继续徒步冲刺追捕可见目标，不中途放弃。 */
    if (pursuit && !peo_ped_is_in_any_vehicle(driver) && u->approached) {
        u->motion = ctx->now_ms;
        if (visible && ctx->now_ms - u->order >= 2200U && backup_free_driver(driver)) {
            peo_task_go_to_entity(driver, u->target, 10000, 2.5f, 3.0f);
            u->order = ctx->now_ms;
        }
        return 1;
    }
    if (!peo_ref_equal(driver_vehicle(driver), car))
        return u->step == BK_SEAT && ctx->now_ms - u->seated < 1500U &&
               !peo_ref_valid(peo_veh_ped_in_seat(car, -1));
    if (pursuit) return backup_chase(u, ctx, visible, suspect_on_foot);
    if (u->step == BK_SEAT) {
        if (!backup_free_driver(driver)) return 0;
        if (u->kind != DUTY_BACKUP_TOW) { peo_veh_set_siren_ai(car, 1); u->siren = 1; }
        peo_task_veh_drive_to_dest(driver, car, u->goal, u->kind == DUTY_BACKUP_TOW ? 13.f : 20.f,
                                  0x000C002CU);
        u->step = BK_ROAD;
        return 1;
    }
    PeoVec3 pos = peo_ent_coords(car);
    int lane = u->kind == DUTY_BACKUP_LANE;
    if (peo_dist_sq(pos, u->goal) <= (lane ? 6.f*6.f : 12.f*12.f) && peo_ent_speed(car) <= 4.f) {
        if (!backup_free_driver(driver)) return 0;
        if (lane) { peo_veh_halt(car, 2.f, 30); u->halted = 1; }
        else if (u->siren) { peo_veh_set_siren_ai(car, 0); u->siren = 0; }
        u->step = BK_SITE;
        u->arrived = ctx->now_ms;
    }
    return 1;
}

void duty_backup_update(const PeoFrameCtx *ctx, PeoEntityRef subject) {
    for (int i = 0; i < BACKUP_LIMIT; ++i) {
        BackupUnit *u = &backup.units[i];
        if (!u->step || backup_tick(u, ctx, subject)) continue;
        if (u->step != BK_RETURN && u->step < BK_SITE && ctx->player_on_duty &&
            peo_ref_equal(ctx->player_ref, u->owner))
            peo_hud_try_notice(peo_language_chinese() ? "增援中止或车辆不可用" : "Backup unavailable or stood down");
        backup_return(u, ctx);
    }
}
