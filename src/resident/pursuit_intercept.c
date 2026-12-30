/* 旧模式的前方拦截与辅助模式的同案警车恢复互斥。只保留引用和已见位置。 */
#include "pursuit_intercept.h"
#include "mod_pursuit.h"
#include "mod_police_ai.h"
#include "police_assignment.h"
#include "law_events.h"

#define INTERCEPT_SAMPLES 8
#define PATROL_TRACK_MAX 16
#define INTERCEPT_INTERVAL 500U
#define INTERCEPT_COOLDOWN 20000U
#define PATROL_DRIVE_BYPASS 0x00110214U
#define RESUME_STOP_MS 1700U
#define RESUME_DIVERGE_MS 2400U
#define RESUME_RETRY_MS 2600U
#define RESUME_SEARCH_MS 28000U
#define BYPASS_HOLD_MS 2600U
#define FOOT_REISSUE_MS 2200U
#define RECRUIT_RADIUS_SQ (210.f * 210.f)
#define DISMOUNT_DIST_SQ (26.f * 26.f)
#define REBOARD_DIST_SQ (32.f * 32.f)

enum PatrolMode { PM_NONE = 0, PM_CHASE, PM_BYPASS, PM_SEARCH, PM_FOOT };

typedef struct {
    PeoEntityRef driver, car;
    uint32_t incident, slot;
    PeoVec3 pos;
} DriverSample;

typedef struct {
    DriverSample target;
    PeoEntityRef officer, patrol, partner;
    uint32_t officer_slot;
    PeoVec3 goal;
} Intercept;

typedef struct {
    DriverSample seen;
    PeoEntityRef officer, patrol;
    uint32_t slot, report, sampled, motion, sight, sent, progress_ms, bypass_ms, foot_ms;
    PeoVec3 origin, goal, prev_seen, lead;
    float closest_sq;
    unsigned issued, attempts;
    uint8_t mode, recruited, dismounted, has_prev, tuned;
} PatrolResume;

static struct {
    DriverSample samples[INTERCEPT_SAMPLES];
    Intercept route;
    uint32_t tick, sent;
    unsigned count, next;
    int sampled, cooling;
    PeoEntityRef owner;
    PatrolResume cars[PATROL_TRACK_MAX];
    int assisting;
} g_intercept;

void pursuit_intercept_reset(void) {
    police_assignment_end_intercept();
    peo_memset(&g_intercept, 0, sizeof(g_intercept));
}

static void release_route(void) {
    police_assignment_end_intercept();
    g_intercept.route = (Intercept){0};
}

static int same_driver(const DriverSample *a, const DriverSample *b) {
    return a->incident == b->incident && a->slot == b->slot &&
           peo_ref_equal(a->driver, b->driver) && peo_ref_equal(a->car, b->car);
}

static int checked_driver(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef *car) {
    if (!p->in_vehicle || p->is_dead || p->is_player || p->is_partner ||
        p->is_cuffed || p->is_being_arrested || !peo_ref_valid(p->ref) ||
        peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref) ||
        !peo_law_same_target(p->ref, p->ptr, p->slot) || peo_ent_is_dead(p->ref) ||
        peo_ped_is_fatally_injured(p->ref) || peo_ped_incapacitated(ctx, p->ref) ||
        !peo_ped_is_in_any_vehicle(p->ref)) return 0;
    *car = peo_ped_get_vehicle(p->ref);
    return peo_ref_valid(*car) && peo_ent_exists(*car) && !peo_ent_is_dead(*car) &&
           peo_ref_equal(peo_veh_ped_in_seat(*car, -1), p->ref);
}

static int aboard(PeoEntityRef ref, PeoEntityRef car) {
    return peo_ref_valid(ref) && peo_ent_exists(ref) && peo_ped_is_in_any_vehicle(ref) &&
           peo_ref_equal(peo_ped_get_vehicle(ref), car);
}

static int idle_cop(const PeoPedSnap *p, uint32_t now, uint32_t delay, uint32_t incident) {
    if (peo_ref_valid(g_intercept.route.officer)) {
        if (!police_assignment_intercepting(p->ref)) return 0;
    } else if (!police_assignment_ready(p, (PeoEntityRef){0}, POLICE_INTERCEPT, now, delay)) return 0;
    return p->is_cop && !p->is_cuffed && !p->is_being_arrested &&
           !p->wanted_level && (!peo_law_has_incident(p->incident_id) || p->incident_id == incident) &&
           (!incident || !peo_ref_valid(police_assignment_target(p->ref))) &&
           !peo_is_cop_in_arrest_session(p->slot) && !peo_is_suspect_in_arrest_session(p->slot) &&
           !mod_police_ai_responding(p->slot) &&
           !mod_police_ai_cop_engaged(p->ref) && peo_task_can_issue(p->ref) &&
           !peo_ped_is_shooting(p->ref) && !peo_ped_is_in_combat(p->ref) &&
           !peo_ped_is_arresting_any(p->ref) && !peo_ped_is_fleeing(p->ref) && !peo_ped_is_in_melee(p->ref);
}

static int available(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef *car,
                     const PeoPedSnap **partner, uint32_t delay, uint32_t incident) {
    *partner = NULL;
    if (!p->is_cop || peo_ref_equal(p->ref, ctx->duty_buddy) || !checked_driver(ctx, p, car) ||
        peo_ref_equal(*car, ctx->duty_car) || !idle_cop(p, ctx->now_ms, delay, incident)) return 0;
    void *ptr = peo_resolve_entity_ref(car);
    if (!ptr || !peo_veh_is_police_ptr(ptr, *car) || peo_veh_seat_count(*car) != 4 ||
        aboard(ctx->player_ref, *car) || aboard(ctx->partner_ref, *car)) return 0;
    /* 排除押送车和座位读取不一致的车辆。副驾如有人也须为空闲警员。 */
    for (int i = 1; i <= 2; ++i)
        if (!peo_veh_seat_free(*car, i) || peo_ref_valid(peo_veh_ped_in_seat(*car, i))) return 0;
    PeoEntityRef front = peo_veh_ped_in_seat(*car, 0);
    if (!peo_ref_valid(front)) return peo_veh_seat_free(*car, 0);
    if (peo_ref_equal(front, ctx->duty_buddy)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *other = &ctx->peds[i];
        if (peo_ref_equal(front, other->ref)) {
            *partner = other;
            return !other->is_dead && !other->is_player && !other->is_partner && other->in_vehicle &&
                   other->slot != p->slot &&
                   peo_law_same_target(front, other->ptr, other->slot) &&
                   !peo_ent_is_dead(front) && !peo_ped_is_fatally_injured(front) &&
                   !peo_ped_incapacitated(ctx, front) && aboard(front, *car) &&
                   idle_cop(other, ctx->now_ms, delay, incident);
        }
    }
    return 0;
}

/* 仅用相邻两次可见的驾驶位置预测。急转、跨层路段和传送跳点不沿用旧方向。 */
static int predict(const DriverSample *prev, const DriverSample *s, uint32_t dt, PeoVec3 *goal) {
    float dx = s->pos.x - prev->pos.x, dy = s->pos.y - prev->pos.y;
    float length = peo_sqrtf(dx*dx + dy*dy);
    float speed = length * 1000.f / (float)dt;
    float height = s->pos.z - prev->pos.z;
    if (!(speed >= 6.f && speed <= 55.f && height*height <= 16.f)) return 0;
    float ahead = speed * 4.f;
    if (ahead < 45.f) ahead = 45.f;
    if (ahead > 100.f) ahead = 100.f;
    PeoVec3 probe = {s->pos.x + ahead*dx/length, s->pos.y + ahead*dy/length, s->pos.z};
    float heading;
    if (!peo_path_closest_veh_node(probe, goal, &heading)) return 0;
    float dz = goal->z - probe.z;
    return dz*dz <= 16.f && peo_dist_sq(*goal, probe) <= 12.f*12.f;
}

static void request_route(const PeoFrameCtx *ctx, const DriverSample *s, PeoVec3 goal, uint32_t delay) {
    const PeoPedSnap *best = NULL, *partner;
    PeoEntityRef car = {0};
    float range = peo_dist_sq(s->pos, goal) * .36f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        float d = peo_dist_sq(p->pos, goal);
        PeoEntityRef candidate;
        if (!(d <= range && d <= 50.f*50.f) || !available(ctx, p, &candidate, &partner, delay, 0) ||
            peo_ref_equal(candidate, s->car) || !(peo_ent_speed(candidate) <= 12.f)) continue;
        best = p;
        range = d;
        car = candidate;
    }
    PeoEntityRef current;
    if (!best || !available(ctx, best, &current, &partner, delay, 0) || !peo_ref_equal(current, car) ||
        !peo_law_police_sight(ctx, s->driver, s->incident) ||
        !police_assignment_intercept(best, partner, s->driver, s->slot, s->incident, ctx->now_ms, delay)) return;
    g_intercept.route = (Intercept){*s, best->ref, car, partner ? partner->ref : (PeoEntityRef){0},
                                    best->slot, goal};
    g_intercept.cooling = 1;
    g_intercept.sent = ctx->now_ms;
    peo_logf("[Intercept] request slot=0x%X id=0x%X cop=0x%X t=%u", s->slot,
             s->incident, best->slot, ctx->now_ms);
    peo_task_veh_drive_to_dest(best->ref, car, goal, 16.f, 0x000C002CU);
}

static int follow_route(const PeoFrameCtx *ctx, const DriverSample *s, Intercept *r) {
    if (ctx->now_ms - g_intercept.sent >= 7000U) return 0;
    float dx = r->goal.x - s->pos.x, dy = r->goal.y - s->pos.y;
    float vx = s->pos.x - r->target.pos.x, vy = s->pos.y - r->target.pos.y;
    float dot = dx*vx + dy*vy;
    float cross = dx*vy - dy*vx, dz = r->goal.z - s->pos.z;
    float d = peo_dist_sq(s->pos, r->goal);
    if (!(dot > 0.f && cross*cross <= 12.f*12.f*(vx*vx + vy*vy) && dz*dz <= 16.f &&
          d >= 10.f*10.f && d < peo_dist_sq(r->target.pos, r->goal))) return 0;
    r->target.pos = s->pos;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (cop->slot != r->officer_slot || !peo_ref_equal(cop->ref, r->officer)) continue;
        PeoEntityRef patrol;
        const PeoPedSnap *partner;
        if (!available(ctx, cop, &patrol, &partner, 0, 0) || !peo_ref_equal(patrol, r->patrol) ||
            (partner ? !peo_ref_equal(partner->ref, r->partner) : peo_ref_valid(r->partner))) return 0;
        if (!(peo_dist_sq(peo_ent_coords(patrol), r->goal) <= 9.f*9.f)) return 1;
        peo_veh_halt(patrol, 3.f, 3);
        peo_logf("[Intercept] halt_requested slot=0x%X id=0x%X cop=0x%X t=%u",
                 s->slot, s->incident, cop->slot, ctx->now_ms);
        return 0;
    }
    return 0;
}

/* 辅助模式主动追车与步车衔接：同案警车和征调的附近巡逻车使用 TASK_VEHICLE_CHASE 贴身追击，
 * 卡堵或偏航时切高速绕障路线再重连追车，嫌犯弃车时下车冲刺追捕、再上车时回巡逻车续追。
 * 失视后绝不偷读实时坐标，仅沿已核实的最后目击点追索。 */
static PatrolResume *resume_slot(const PeoPedSnap *cop, uint32_t now) {
    PatrolResume *vacant = NULL;
    for (unsigned i = 0; i < PATROL_TRACK_MAX; ++i) {
        PatrolResume *r = &g_intercept.cars[i];
        if (r->slot == cop->slot && peo_ref_equal(r->officer, cop->ref)) return r;
        if (!r->slot || now - r->sampled > 2500U) vacant = r;
    }
    return vacant;
}

static PeoVec3 patrol_bypass_point(PeoVec3 pos, PeoVec3 lead) {
    PeoVec3 probe = {pos.x + lead.x, pos.y + lead.y, pos.z};
    PeoVec3 road;
    float heading;
    if (peo_path_closest_veh_node(probe, &road, &heading) &&
        peo_dist_sq(road, probe) <= 14.f * 14.f &&
        road.z - pos.z < 4.f && pos.z - road.z < 4.f) return road;
    return pos;
}

/* 按追车梯队序号分配贴尾 PIT / 侧翼包抄 / 后方压阵间距与警车动力补偿，防止全员堆尾追尾 */
static void tune_patrol_pursuit(const PeoPedSnap *cop, PeoEntityRef patrol,
                                PatrolResume *r, int stars) {
    unsigned rank = 0;
    for (unsigned i = 0; i < PATROL_TRACK_MAX; ++i) {
        const PatrolResume *other = &g_intercept.cars[i];
        if (!other->slot || other == r) continue;
        if (other->seen.incident == r->seen.incident &&
            peo_ref_equal(other->seen.driver, r->seen.driver)) {
            if (other < r) ++rank;
        }
    }
    float ideal_dist = rank == 0 ? 5.5f : rank == 1 ? 13.0f : 22.0f;
    int flags = rank == 0 ? (1 | 2 | 16 | 32) : rank == 1 ? (1 | 4 | 16) : (1 | 16);
    peo_task_set_chase_ideal_dist(cop->ref, ideal_dist);
    peo_task_set_chase_behavior(cop->ref, flags, 1);
    if (!r->tuned) {
        float star_bonus = stars >= 4 ? 0.08f : stars >= 2 ? 0.04f : 0.0f;
        float power = (rank == 0 ? 1.32f : rank == 1 ? 1.26f : 1.22f) + star_bonus;
        float top   = (rank == 0 ? 28.0f : rank == 1 ? 22.0f : 18.0f) + (stars >= 3 ? 6.0f : 0.0f);
        peo_veh_set_cheat_power(patrol, power);
        peo_veh_modify_top_speed(patrol, top);
        r->tuned = 1;
    }
}

static void record_patrol_order(const PeoPedSnap *cop, const PeoPedSnap *p, uint32_t now) {
    *police_assignment_last(cop->ref, now) = (PatrolResponse){
        .cop = cop->ref, .cop_slot = cop->slot, .target = p->ref, .target_slot = p->slot,
        .incident = p->incident_id, .sent_ms = now, .order = POLICE_RESPOND
    };
}

static int resume_patrol(const PeoFrameCtx *ctx, const PeoConfig *cfg, const PeoPedSnap *cop,
                         const PeoPedSnap *p, PeoEntityRef patrol, PatrolResume *r, int force_start) {
    PeoLawResponse call;
    uint32_t now = ctx->now_ms;
    float minimum = cfg->pursuit_flee_speed_min > .25f ? cfg->pursuit_flee_speed_min : .25f;
    if (!peo_law_case_owned(p->ref, p->incident_id) ||
        peo_is_suspect_in_arrest_session(p->slot) || !peo_law_response(p, &call)) return 0;
    int same = r->slot == cop->slot && peo_ref_equal(r->officer, cop->ref) &&
               peo_ref_equal(r->patrol, patrol) && now - r->sampled <= 2500U &&
               r->report == call.reported_ms && r->seen.incident == p->incident_id &&
               r->seen.slot == p->slot && peo_ref_equal(r->seen.driver, p->ref);
    int suspect_driving = 0;
    PeoEntityRef suspect_car = {0};
    if (call.visible) {
        if (!peo_law_police_sight(ctx, p->ref, p->incident_id) ||
            peo_ped_incapacitated(ctx, p->ref)) return 0;
        if (p->in_vehicle) {
            if (!checked_driver(ctx, p, &suspect_car) || peo_ref_equal(suspect_car, patrol)) return 0;
            suspect_driving = 1;
        } else if (!peo_ped_is_fleeing(p->ref) && !(peo_ent_speed(p->ref) >= minimum) &&
                   p->wanted_level < 2) {
            return 0;
        }
        if (!same || (suspect_driving && !peo_ref_equal(r->seen.car, suspect_car))) {
            if (suspect_driving && !force_start && !(peo_ent_speed(suspect_car) >= minimum) &&
                p->wanted_level < 2) return 0;
            uint8_t was_recruited = same ? r->recruited : (uint8_t)!!force_start;
            *r = (PatrolResume){.officer = cop->ref, .slot = cop->slot, .patrol = patrol,
                .report = call.reported_ms, .motion = now, .progress_ms = now,
                .origin = cop->pos, .recruited = was_recruited};
        }
        if (r->has_prev && now > r->sampled && now - r->sampled <= 1500U) {
            float dx = call.pos.x - r->prev_seen.x, dy = call.pos.y - r->prev_seen.y;
            float dist = peo_sqrtf(dx * dx + dy * dy);
            if (dist > 0.5f && dist < 55.f) {
                float scale = 1500.f / (float)(now - r->sampled);
                if (scale * dist > 28.f) scale = 28.f / dist;
                r->lead = (PeoVec3){dx * scale, dy * scale, 0.f};
            } else r->lead = (PeoVec3){0};
        }
        r->prev_seen = call.pos;
        r->has_prev = 1;
        r->seen = (DriverSample){p->ref, suspect_car, p->incident_id, p->slot, call.pos};
        r->sight = now;
    } else {
        if (!same || now - r->sight > RESUME_SEARCH_MS) return 0;
        /* The ledger can have a newer confirmed fix between our samples. */
        r->seen.pos = call.pos;
        r->lead = (PeoVec3){0};
    }
    r->sampled = now;
    r->dismounted = 0;

    PeoVec3 cpos = peo_ent_coords(patrol);
    float pspd = peo_ent_speed(patrol);
    if (pspd > 1.8f || peo_dist_sq(cpos, r->origin) > 2.f * 2.f) {
        r->origin = cpos;
        r->motion = now;
        r->attempts = 0;
    }
    float gap = peo_dist_sq(cpos, r->seen.pos);
    if (!r->closest_sq || gap < r->closest_sq) {
        r->closest_sq = gap;
        r->progress_ms = now;
    }
    if (gap > 220.f * 220.f) return 1;

    /* 嫌犯徒步且巡逻车已抵近：刹车并令警员下车冲刺抓捕/接战。 */
    if (call.visible && !suspect_driving && gap <= DISMOUNT_DIST_SQ) {
        PeoEntityRef current;
        const PeoPedSnap *partner = NULL;
        uint32_t expected_inc = r->recruited ? 0U : p->incident_id;
        if (available(ctx, cop, &current, &partner, 0U, expected_inc) &&
            peo_ref_equal(current, patrol) && peo_task_can_issue(cop->ref)) {
            peo_veh_halt(patrol, 4.f, 2);
            peo_task_leave_any_vehicle(cop->ref, 0, 256);
            if (partner && peo_task_can_issue(partner->ref))
                peo_task_leave_any_vehicle(partner->ref, 0, 256);
            r->mode = PM_FOOT;
            r->dismounted = 1;
            r->sent = now;
            r->issued = 1;
            record_patrol_order(cop, p, now);
            if (cfg->debug_log)
                peo_logf("[Patrol] dismount id=0x%X cop=0x%X slot=0x%X t=%u",
                         p->incident_id, cop->slot, p->slot, now);
        }
        return 1;
    }

    if (gap < 14.f * 14.f && suspect_driving && !force_start && r->mode == PM_CHASE) return 1;

    int stalled = now - r->motion >= RESUME_STOP_MS;
    int diverging = call.visible && suspect_driving && r->mode == PM_CHASE &&
                    gap > 28.f * 28.f && r->closest_sq > 0.f &&
                    now - r->progress_ms >= RESUME_DIVERGE_MS &&
                    peo_sqrtf(gap) > peo_sqrtf(r->closest_sq) + 15.f;
    int bypass_done = r->mode == PM_BYPASS &&
                      (now - r->bypass_ms >= BYPASS_HOLD_MS ||
                       peo_dist_sq(cpos, r->goal) <= 18.f * 18.f);
    int reacquired = call.visible && (r->mode == PM_SEARCH || r->mode == PM_FOOT);
    int moved = r->issued && peo_dist_sq(r->seen.pos, r->goal) >= 12.f * 12.f;
    int advance = moved && peo_dist_sq(cpos, r->goal) <= 35.f * 35.f;
    int need_search = !call.visible && (r->mode != PM_SEARCH || advance || stalled);
    int need_foot_approach = call.visible && !suspect_driving &&
                             (r->mode != PM_BYPASS || advance || stalled);

    if (!force_start && !reacquired && !bypass_done && !stalled && !diverging &&
        !advance && !need_search && !need_foot_approach) return 1;

    uint32_t cooldown = (force_start || reacquired || bypass_done) ? 500U :
                        advance ? 1800U : RESUME_RETRY_MS;
    if (r->issued && !force_start && now - r->sent < cooldown) return 1;
    if (!call.visible && r->mode == PM_SEARCH && !moved && !stalled) return 1;
    if (call.visible && suspect_driving && !force_start &&
        !(peo_ent_speed(suspect_car) >= minimum) && p->wanted_level < 2) return 1;

    PeoEntityRef current;
    const PeoPedSnap *partner = NULL;
    uint32_t expected_inc = r->recruited ? 0U : p->incident_id;
    uint32_t ready_delay = (force_start || reacquired || bypass_done) ? 0U : cfg->ai_reissue_ms;
    if (!available(ctx, cop, &current, &partner, ready_delay, expected_inc) ||
        !peo_ref_equal(current, patrol) || !peo_law_response(p, &call) ||
        call.reported_ms != r->report || peo_is_suspect_in_arrest_session(p->slot)) return 1;
    if (call.visible && !peo_law_police_sight(ctx, p->ref, p->incident_id)) return 1;
    if (call.visible && suspect_driving &&
        (!checked_driver(ctx, p, &current) || !peo_ref_equal(current, r->seen.car))) return 1;
    if (!peo_task_can_issue(cop->ref)) return 1;

    peo_veh_set_siren_ai(patrol, 1);
    r->sent = now;
    r->issued = 1;
    ++r->attempts;
    record_patrol_order(cop, p, now);

    if (call.visible && suspect_driving) {
        if ((stalled || diverging) && r->mode == PM_CHASE && gap > 24.f * 24.f) {
            PeoVec3 bypass = patrol_bypass_point(r->seen.pos, r->lead);
            r->goal = bypass;
            r->mode = PM_BYPASS;
            r->bypass_ms = now;
            peo_task_veh_drive_to_dest(cop->ref, patrol, bypass, 52.f, PATROL_DRIVE_BYPASS);
            if (cfg->debug_log)
                peo_logf("[Patrol] chase_bypass id=0x%X cop=0x%X slot=0x%X stall=%d div=%d t=%u",
                         p->incident_id, cop->slot, p->slot, stalled, diverging, now);
        } else {
            r->goal = r->seen.pos;
            r->mode = PM_CHASE;
            r->closest_sq = gap;
            r->progress_ms = now;
            peo_task_veh_chase(cop->ref, p->ref);
            tune_patrol_pursuit(cop, patrol, r, p->wanted_level);
            if (cfg->debug_log)
                peo_logf("[Patrol] chase id=0x%X cop=0x%X slot=0x%X recruit=%u t=%u",
                         p->incident_id, cop->slot, p->slot, (unsigned)r->recruited, now);
        }
    } else if (call.visible && !suspect_driving) {
        r->goal = r->seen.pos;
        r->mode = PM_BYPASS;
        r->bypass_ms = now;
        peo_task_veh_drive_to_dest(cop->ref, patrol, r->goal, 42.f, PATROL_DRIVE_BYPASS);
    } else {
        r->goal = r->seen.pos;
        r->mode = PM_SEARCH;
        peo_task_veh_drive_to_dest(cop->ref, patrol, r->goal, 44.f, PATROL_DRIVE_BYPASS);
        if (cfg->debug_log)
            peo_logf("[Patrol] search id=0x%X cop=0x%X slot=0x%X t=%u",
                     p->incident_id, cop->slot, p->slot, now);
    }
    return 1;
}

static void maintain_dismounted_cop(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                    const PeoPedSnap *cop, PatrolResume *r) {
    uint32_t now = ctx->now_ms;
    if (cop->is_dead || cop->is_cuffed || cop->is_being_arrested ||
        peo_is_cop_in_arrest_session(cop->slot) || peo_ref_equal(cop->ref, ctx->duty_buddy)) {
        *r = (PatrolResume){0};
        return;
    }
    const PeoPedSnap *p = NULL;
    for (int j = 0; j < ctx->ped_count; ++j) {
        const PeoPedSnap *cand = &ctx->peds[j];
        if (cand->slot == r->seen.slot && peo_ref_equal(cand->ref, r->seen.driver)) {
            p = cand;
            break;
        }
    }
    PeoLawResponse call;
    if (!p || !p->wanted_level || p->is_dead || p->is_cuffed || p->is_being_arrested ||
        p->incident_id != r->seen.incident || peo_is_suspect_in_arrest_session(p->slot) ||
        !peo_law_case_owned(p->ref, p->incident_id) || !peo_law_response(p, &call) ||
        call.reported_ms != r->report) {
        *r = (PatrolResume){0};
        return;
    }
    r->sampled = now;
    if (!call.visible || !peo_law_police_sight(ctx, p->ref, p->incident_id)) {
        if (now - r->sight > RESUME_SEARCH_MS) *r = (PatrolResume){0};
        return;
    }
    r->sight = now;
    float d2 = peo_dist_sq(cop->pos, p->pos);
    /* 嫌犯重新上车并加速逃离：如原巡逻车在附近且主驾空置，令警员立刻上车续追。 */
    PeoEntityRef suspect_car = {0};
    if (p->in_vehicle && checked_driver(ctx, p, &suspect_car) &&
        d2 > REBOARD_DIST_SQ && peo_ent_speed(suspect_car) >= 4.f) {
        if (peo_ref_valid(r->patrol) && peo_ent_exists(r->patrol) && !peo_ent_is_dead(r->patrol) &&
            peo_dist_sq(cop->pos, peo_ent_coords(r->patrol)) <= 25.f * 25.f &&
            peo_veh_seat_free(r->patrol, -1) && now - r->foot_ms >= FOOT_REISSUE_MS &&
            peo_task_can_issue(cop->ref)) {
            peo_task_enter_vehicle(cop->ref, r->patrol, 8000, -1, 3.0f, 1);
            r->foot_ms = now;
            if (cfg->debug_log)
                peo_logf("[Patrol] reboard id=0x%X cop=0x%X t=%u", p->incident_id, cop->slot, now);
        }
        return;
    }
    if (now - r->foot_ms < FOOT_REISSUE_MS && peo_ent_speed(cop->ref) >= 1.5f) return;
    if (peo_ped_in_combat_with(cop->ref, p->ref) && d2 <= 45.f * 45.f) return;
    if (!peo_task_can_issue(cop->ref)) return;
    int nonlethal = p->wanted_level <= 1 && !peo_ped_is_armed(p->ref, 4) &&
                    !peo_ped_is_armed(p->ref, 1) && (cfg->arrest_nonlethal_force || !cfg->arrest_enabled);
    if (nonlethal) {
        peo_ped_holster(cop->ref);
        peo_task_go_to_entity(cop->ref, p->ref, 10000, cfg->arrest_start_dist, 3.0f);
    } else if (d2 <= 50.f * 50.f) {
        peo_ped_register_target(cop->ref, p->ref);
        peo_task_combat_ped(cop->ref, p->ref);
    } else {
        peo_task_go_to_entity(cop->ref, p->ref, 8000, 14.f, 3.0f);
    }
    r->foot_ms = now;
    record_patrol_order(cop, p, now);
}

static void assisted_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    /* 1) 维护同案巡逻车、已征调巡逻车及下车续追警员。 */
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (!cop->is_cop || cop->wanted_level || cop->is_dead ||
            peo_ref_equal(cop->ref, ctx->duty_buddy)) continue;
        PatrolResume *existing = NULL;
        for (unsigned s = 0; s < PATROL_TRACK_MAX; ++s) {
            if (g_intercept.cars[s].slot == cop->slot &&
                peo_ref_equal(g_intercept.cars[s].officer, cop->ref)) {
                existing = &g_intercept.cars[s];
                break;
            }
        }
        if (!cop->in_vehicle) {
            if (existing && existing->dismounted) maintain_dismounted_cop(ctx, cfg, cop, existing);
            continue;
        }
        PeoEntityRef patrol;
        if (!checked_driver(ctx, cop, &patrol) || peo_ref_equal(patrol, ctx->duty_car)) continue;
        int has_inc = peo_law_has_incident(cop->incident_id);
        if (!has_inc && !(existing && existing->recruited)) continue;
        PatrolResume *r = existing ? existing : resume_slot(cop, ctx->now_ms);
        if (!r) continue;
        for (int j = 0; j < ctx->ped_count; ++j) {
            const PeoPedSnap *p = &ctx->peds[j];
            if (!p->wanted_level || p->wanted_level < cfg->pursuit_min_stars || p->is_cop ||
                p->is_dead || p->is_player || p->is_partner || p->is_cuffed ||
                p->is_being_arrested) continue;
            if (has_inc) {
                if (p->incident_id != cop->incident_id) continue;
            } else if (!peo_ref_equal(p->ref, r->seen.driver) || p->incident_id != r->seen.incident) {
                continue;
            }
            if (resume_patrol(ctx, cfg, cop, p, patrol, r, 0)) break;
        }
    }

    /* 2) 当可见逃逸车辆的同案警车不足时，就近征调空闲巡逻车加入追捕（每轮至多 1 辆）。 */
    if (!cfg->pursuit_idle_recruit) return;
    float minimum = cfg->pursuit_flee_speed_min > .25f ? cfg->pursuit_flee_speed_min : .25f;
    for (int j = 0; j < ctx->ped_count; ++j) {
        const PeoPedSnap *p = &ctx->peds[j];
        PeoEntityRef sus_car;
        PeoLawResponse call;
        if (!p->wanted_level || p->wanted_level < cfg->pursuit_min_stars || p->is_cop ||
            p->is_dead || p->is_player || p->is_partner || p->is_cuffed || p->is_being_arrested ||
            !p->in_vehicle || !peo_law_case_owned(p->ref, p->incident_id) ||
            peo_is_suspect_in_arrest_session(p->slot) || !peo_law_response(p, &call) ||
            !call.visible || !peo_law_police_sight(ctx, p->ref, p->incident_id) ||
            !checked_driver(ctx, p, &sus_car) || !(peo_ent_speed(sus_car) >= minimum)) continue;
        int chasers = 0;
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *c = &ctx->peds[i];
            if (!c->is_cop || c->is_dead || !c->in_vehicle) continue;
            if (c->incident_id == p->incident_id && peo_dist_sq(c->pos, p->pos) <= RECRUIT_RADIUS_SQ)
                ++chasers;
        }
        for (unsigned s = 0; s < PATROL_TRACK_MAX; ++s) {
            const PatrolResume *r = &g_intercept.cars[s];
            if (r->slot && r->recruited && r->seen.incident == p->incident_id &&
                peo_ref_equal(r->seen.driver, p->ref) && ctx->now_ms - r->sampled <= 2500U)
                ++chasers;
        }
        int want = p->wanted_level >= 4 ? 5 : p->wanted_level >= 2 ? 4 : 2;
        if (chasers >= want) continue;
        const PeoPedSnap *best = NULL;
        PeoEntityRef best_car = {0};
        float best_d2 = RECRUIT_RADIUS_SQ;
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *cop = &ctx->peds[i];
            if (!cop->is_cop || !cop->in_vehicle || cop->is_dead || cop->wanted_level ||
                peo_law_has_incident(cop->incident_id) || peo_ref_equal(cop->ref, ctx->duty_buddy))
                continue;
            float d2 = peo_dist_sq(cop->pos, p->pos);
            if (!(d2 < best_d2) || d2 < 10.f * 10.f) continue;
            int already = 0;
            for (unsigned s = 0; s < PATROL_TRACK_MAX; ++s)
                if (g_intercept.cars[s].slot == cop->slot &&
                    peo_ref_equal(g_intercept.cars[s].officer, cop->ref) &&
                    g_intercept.cars[s].recruited &&
                    ctx->now_ms - g_intercept.cars[s].sampled <= 2500U) { already = 1; break; }
            if (already) continue;
            PeoEntityRef cand;
            const PeoPedSnap *partner = NULL;
            if (!available(ctx, cop, &cand, &partner, cfg->ai_reissue_ms, 0U) ||
                peo_ref_equal(cand, sus_car)) continue;
            best = cop;
            best_car = cand;
            best_d2 = d2;
        }
        if (best) {
            PatrolResume *r = resume_slot(best, ctx->now_ms);
            if (r) {
                *r = (PatrolResume){0};
                resume_patrol(ctx, cfg, best, p, best_car, r, 1);
            }
            return;
        }
    }
}

void pursuit_intercept_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    int assist = cfg->pursuit_response_mode == PEO_RESPONSE_ASSISTED;
    int enabled = assist ? cfg->pursuit_stale_reassign && cfg->ai_enabled :
                  cfg->pursuit_response_mode == PEO_RESPONSE_LEGACY &&
                  cfg->pursuit_idle_recruit && cfg->vcpd_max_reinforce;
    if (!enabled || !cfg->pursuit_enabled || !ctx->player_valid ||
        ctx->player_wanted_level || ctx->mission_suspended || ctx->ped_count < 0 ||
        ctx->ped_count > PEO_MAX_SCANNED_PEDS || !mod_pursuit_active_count()) {
        if (g_intercept.assisting && g_intercept.sampled) pursuit_intercept_reset();
        else if (g_intercept.sampled) {
            release_route();
            g_intercept.count = g_intercept.sampled = 0;
        }
        return;
    }
    if (ctx->duty_handoff && peo_ref_valid(g_intercept.owner)) {
        g_intercept.owner = ctx->player_ref;
    }
    if (g_intercept.assisting != assist || !peo_ref_equal(ctx->player_ref, g_intercept.owner)) {
        pursuit_intercept_reset();
        g_intercept.owner = ctx->player_ref;
        g_intercept.assisting = assist;
    }
    uint32_t dt = ctx->now_ms - g_intercept.tick;
    if (g_intercept.sampled && dt < INTERCEPT_INTERVAL) return;
    g_intercept.tick = ctx->now_ms;
    g_intercept.sampled = 1;
    if (assist) {
        assisted_tick(ctx, cfg);
        return;
    }
    if (g_intercept.cooling && ctx->now_ms - g_intercept.sent >= INTERCEPT_COOLDOWN)
        g_intercept.cooling = 0;
    int pending = peo_ref_valid(g_intercept.route.officer);
    if (!pending && g_intercept.cooling) { g_intercept.count = 0; return; }
    DriverSample curr[INTERCEPT_SAMPLES];
    unsigned n = 0;
    for (int i = 0; i < ctx->ped_count && n < INTERCEPT_SAMPLES; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        PeoEntityRef car;
        if (p->is_cop || !p->in_vehicle || p->wanted_level < 2 ||
            !mod_pursuit_tracking(p->ref, p->incident_id) || peo_is_suspect_in_arrest_session(p->slot) ||
            !peo_law_police_sight(ctx, p->ref, p->incident_id) || !checked_driver(ctx, p, &car)) continue;
        curr[n++] = (DriverSample){p->ref, car, p->incident_id, p->slot, p->pos};
    }
    if (pending) {
        int keep = 0;
        for (unsigned i = 0; dt <= 1250U && i < n; ++i) {
            if (same_driver(&curr[i], &g_intercept.route.target)) {
                keep = follow_route(ctx, &curr[i], &g_intercept.route);
                break;
            }
        }
        if (!keep) release_route();
    } else if (dt && dt <= 1250U && ctx->cop_count) {
        /* 同一轮最多查一个路网节点，多案轮换。 */
        for (unsigned i = 0; i < n; ++i) {
            unsigned k = (g_intercept.next + i) % n;
            unsigned j = 0;
            while (j < g_intercept.count && !same_driver(&curr[k], &g_intercept.samples[j])) ++j;
            if (j == g_intercept.count) continue;
            PeoVec3 goal;
            if (predict(&g_intercept.samples[j], &curr[k], dt, &goal))
                request_route(ctx, &curr[k], goal, cfg->ai_reissue_ms);
            g_intercept.next = k + 1;
            break;
        }
    }
    g_intercept.count = n;
    for (unsigned i = 0; i < n; ++i) g_intercept.samples[i] = curr[i];
}
