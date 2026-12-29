/* 旧模式的前方拦截与辅助模式的同案警车恢复互斥。只保留引用和已见位置。 */
#include "pursuit_intercept.h"
#include "mod_pursuit.h"
#include "mod_police_ai.h"
#include "police_assignment.h"
#include "law_events.h"

#define INTERCEPT_SAMPLES 8
#define INTERCEPT_INTERVAL 500U
#define INTERCEPT_COOLDOWN 20000U
#define RESUME_STOP_MS 3000U
#define RESUME_RETRY_MS 6000U
#define RESUME_SEARCH_MS 12000U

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
    uint32_t slot, report, sampled, motion, sight, sent;
    PeoVec3 origin, goal;
    unsigned issued, attempts;
} PatrolResume;

static struct {
    DriverSample samples[INTERCEPT_SAMPLES];
    Intercept route;
    uint32_t tick, sent;
    unsigned count, next;
    int sampled, cooling;
    PeoEntityRef owner;
    PatrolResume cars[INTERCEPT_SAMPLES];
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

/* A stationary patrol is not proof of a failed order. Only bind an actual
 * same-incident driver to a witnessed moving vehicle. Never use a suspect's
 * live position, seat or speed to steer after losing sight. */
static PatrolResume *resume_slot(const PeoPedSnap *cop, uint32_t now) {
    PatrolResume *vacant = NULL;
    for (unsigned i = 0; i < INTERCEPT_SAMPLES; ++i) {
        PatrolResume *r = &g_intercept.cars[i];
        if (r->slot == cop->slot) return r;
        if (!r->slot || now - r->sampled > 1250U) vacant = r;
    }
    return vacant;
}

static int resume_patrol(const PeoFrameCtx *ctx, const PeoConfig *cfg, const PeoPedSnap *cop,
                         const PeoPedSnap *p, PeoEntityRef patrol, PatrolResume *r) {
    PeoLawResponse call;
    uint32_t now = ctx->now_ms;
    float minimum = cfg->pursuit_flee_speed_min > .25f ? cfg->pursuit_flee_speed_min : .25f;
    if (!peo_law_case_owned(p->ref, p->incident_id) ||
        peo_is_suspect_in_arrest_session(p->slot) || !peo_law_response(p, &call)) return 0;
    int same = r->slot == cop->slot && peo_ref_equal(r->officer, cop->ref) &&
               peo_ref_equal(r->patrol, patrol) && now - r->sampled <= 1250U &&
               r->report == call.reported_ms && r->seen.incident == p->incident_id &&
               r->seen.slot == p->slot && peo_ref_equal(r->seen.driver, p->ref);
    if (call.visible) {
        PeoEntityRef car;
        if (!peo_law_police_sight(ctx, p->ref, p->incident_id) ||
            !checked_driver(ctx, p, &car) || peo_ref_equal(car, patrol)) return 0;
        if (!same || !peo_ref_equal(r->seen.car, car)) {
            if (!(peo_ent_speed(car) >= minimum)) return 0;
            *r = (PatrolResume){.officer=cop->ref, .slot=cop->slot, .patrol=patrol,
                .report=call.reported_ms, .motion=now, .origin=cop->pos};
        }
        r->seen = (DriverSample){p->ref, car, p->incident_id, p->slot, call.pos};
        r->sight = now;
    } else {
        if (!same || now - r->sight > RESUME_SEARCH_MS) return 0;
        /* The ledger can have a newer confirmed fix between our samples. */
        r->seen.pos = call.pos;
    }
    r->sampled = now;

    /* Do not retask a healthy native pursuit. Once we have had to restart it,
     * advance the waypoint only near the previous goal, or after a new stall. */
    if (!(peo_ent_speed(patrol) <= 1.f) || peo_dist_sq(cop->pos, r->origin) > 2.f*2.f) {
        r->origin = cop->pos;
        r->motion = now;
        r->attempts = 0;
    }
    float gap = peo_dist_sq(cop->pos, r->seen.pos);
    if (!(gap >= 16.f*16.f && gap <= 200.f*200.f)) return 1;
    int moved = r->issued && peo_dist_sq(r->seen.pos, r->goal) >= 12.f*12.f;
    int advance = moved && peo_dist_sq(cop->pos, r->goal) <= 35.f*35.f;
    if (!advance && now - r->motion < RESUME_STOP_MS) return 1;
    if (r->issued && (now - r->sent < (advance ? 2000U : RESUME_RETRY_MS) ||
        (!call.visible && !moved) || r->attempts >= 3)) return 1;
    if (call.visible && !(peo_ent_speed(r->seen.car) >= minimum)) return 1;

    PeoEntityRef current;
    const PeoPedSnap *partner;
    if (!available(ctx, cop, &current, &partner, cfg->ai_reissue_ms, p->incident_id) ||
        !peo_ref_equal(current, patrol) || !peo_law_response(p, &call) ||
        call.reported_ms != r->report || peo_is_suspect_in_arrest_session(p->slot)) return 1;
    if (call.visible && (!peo_law_police_sight(ctx, p->ref, p->incident_id) ||
        !checked_driver(ctx, p, &current) || !peo_ref_equal(current, r->seen.car))) return 1;
    if (!peo_task_can_issue(cop->ref)) return 1;
    r->sent = now;
    r->goal = r->seen.pos;
    r->issued = 1;
    ++r->attempts;
    *police_assignment_last(cop->ref, now) = (PatrolResponse){.cop=cop->ref, .cop_slot=cop->slot,
        .target=p->ref, .target_slot=p->slot, .incident=p->incident_id, .sent_ms=now, .order=POLICE_RESPOND};
    peo_task_veh_drive_to_dest(cop->ref, patrol, r->goal, 24.f, 0x000C002CU);
    if (cfg->debug_log)
        peo_logf("[Patrol] recover id=0x%X cop=0x%X slot=0x%X search=%u t=%u",
                 p->incident_id, cop->slot, p->slot, !call.visible, now);
    return 1;
}

static void assisted_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        PeoEntityRef patrol;
        if (!cop->is_cop || !cop->in_vehicle || !peo_law_has_incident(cop->incident_id) ||
            cop->wanted_level || peo_ref_equal(cop->ref, ctx->duty_buddy) ||
            !checked_driver(ctx, cop, &patrol) || peo_ref_equal(patrol, ctx->duty_car)) continue;
        PatrolResume *r = resume_slot(cop, ctx->now_ms);
        if (!r) continue;
        for (int j = 0; j < ctx->ped_count; ++j) {
            const PeoPedSnap *p = &ctx->peds[j];
            if (p->incident_id != cop->incident_id || !p->wanted_level ||
                p->wanted_level < cfg->pursuit_min_stars || p->is_cop || p->is_dead ||
                p->is_player || p->is_partner || p->is_cuffed || p->is_being_arrested) continue;
            if (resume_patrol(ctx, cfg, cop, p, patrol, r)) break;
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
