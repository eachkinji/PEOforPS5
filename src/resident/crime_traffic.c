/* 只记录上一轮确认未受该车伤害的近距离组合。 */
#include "crime_traffic.h"
#include "law_events.h"

enum { TRAFFIC_DRIVERS = CRIME_TRAFFIC_MAX_IMPACTS, TRAFFIC_WALKERS = 4, TRAFFIC_GAP_MS = 350,
       TRAFFIC_PATROLS = 6, TRAFFIC_PATROLS_PER_DRIVER = 2 };
#define TRAFFIC_RADIUS_SQ (12.f * 12.f)

typedef struct TrafficSample {
    PeoEntityRef driver, vehicle, victim;
    uint32_t driver_slot, victim_slot;
    PeoVec3 source_pos, target_pos;
} TrafficSample;

typedef struct TrafficNear {
    int index;
    float distance_sq;
} TrafficNear;

typedef struct TrafficPatrol {
    PeoEntityRef ref;
    PeoVec3 pos;
    const PeoPedSnap *officer;
} TrafficPatrol;

static TrafficSample g_traffic[2][TRAFFIC_DRIVERS * (TRAFFIC_WALKERS + TRAFFIC_PATROLS_PER_DRIVER)];
static uint32_t g_traffic_ms;
static unsigned g_traffic_bank, g_traffic_count;
static PeoEntityRef g_parked[TRAFFIC_PATROLS];
static int g_parked_count, g_parked_sampled;
static uint32_t g_parked_ms;

void crime_traffic_reset(void) {
    peo_memset(g_traffic, 0, sizeof(g_traffic));
    g_traffic_bank = g_traffic_count = g_traffic_ms = 0;
    g_parked_count = g_parked_sampled = 0;
}

/* 取证和后续确认逃逸共用驾驶席核验。乘客、旧槽位、换车中的不一致读数均跳过。 */
int crime_traffic_driver(const PeoPedSnap *p, PeoEntityRef *vehicle_out) {
    if (!p || !vehicle_out || !p->in_vehicle || p->is_dead || !peo_ref_valid(p->ref) ||
        !peo_law_same_target(p->ref, p->ptr, p->slot) || peo_ent_is_dead(p->ref) ||
        !peo_ped_is_in_any_vehicle(p->ref)) return 0;
    PeoEntityRef vehicle = peo_ped_get_vehicle(p->ref);
    if (!peo_ref_valid(vehicle) || !peo_ent_exists(vehicle) || peo_ent_is_dead(vehicle) ||
        !peo_ref_equal(peo_veh_ped_in_seat(vehicle, -1), p->ref) ||
        !peo_ref_equal(peo_ped_get_vehicle(p->ref), vehicle)) return 0;
    *vehicle_out = vehicle;
    return 1;
}

/* 只用本轮快照筛选候选，避免繁华区对每个车上人员和每个行人组合调用原生函数。 */
static unsigned traffic_nearest(TrafficNear *list, unsigned count, unsigned cap,
                                int index, float d2) {
    if (!(d2 <= TRAFFIC_RADIUS_SQ) || (count == cap && d2 >= list[count - 1].distance_sq))
        return count;
    unsigned i = count;
    if (count < cap) ++count;
    else --i;
    while (i && list[i - 1].distance_sq > d2) {
        list[i] = list[i - 1];
        --i;
    }
    list[i] = (TrafficNear){index, d2};
    return count;
}

static const TrafficSample *traffic_clear_sample(const PeoPedSnap *driver, PeoEntityRef vehicle,
                                                  PeoEntityRef victim, uint32_t victim_slot) {
    for (unsigned i = 0; i < g_traffic_count; ++i) {
        const TrafficSample *s = &g_traffic[g_traffic_bank][i];
        if (s->driver_slot == driver->slot && s->victim_slot == victim_slot &&
            peo_ref_equal(s->driver, driver->ref) && peo_ref_equal(s->victim, victim) &&
            peo_ref_equal(s->vehicle, vehicle)) return s;
    }
    return NULL;
}

static int traffic_driver_candidate(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return p->in_vehicle && peo_law_eligible(p) && p->ptr != ctx->player_ptr &&
           !peo_ref_equal(p->ref, ctx->player_ref) && !peo_ref_equal(p->ref, ctx->partner_ref);
}

static int traffic_patrol_valid(PeoEntityRef car) {
    return peo_ref_valid(car) && peo_ent_exists(car) && !peo_ent_is_dead(car) &&
           peo_veh_is_police_ptr(peo_resolve_entity_ref(&car), car);
}

static int traffic_near_driver(const PeoFrameCtx *ctx, PeoVec3 pos) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->in_vehicle && !p->is_cop && peo_dist_sq(pos, p->pos) <= 30.f * 30.f &&
            traffic_driver_candidate(ctx, p)) return 1;
    }
    return 0;
}

static int traffic_patrol_known(const TrafficPatrol *cars, int count, PeoEntityRef ref) {
    for (int i = 0; i < count; ++i)
        if (peo_ref_equal(cars[i].ref, ref)) return 1;
    return 0;
}

/* 执法车辆不能按紧急车辆大类认定。车内警员能自报，空车留给现场警员目击。
 * 仅步行警员或在勤玩家靠近交通时查询停放车辆，全场至多每秒一次，缓存只存完整引用。 */
static int traffic_patrols(const PeoFrameCtx *ctx, TrafficPatrol cars[TRAFFIC_PATROLS]) {
    int count = 0;
    const PeoVec3 *nearby = NULL;
    for (int i = 0; i < ctx->ped_count && count < TRAFFIC_PATROLS; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (!cop->is_cop || cop->is_player || cop->is_partner || cop->is_dead ||
            cop->is_cuffed || cop->is_being_arrested || !cop->slot || !peo_ref_valid(cop->ref)) continue;
        if ((!cop->in_vehicle && nearby) || !traffic_near_driver(ctx, cop->pos) ||
            !peo_law_same_target(cop->ref, cop->ptr, cop->slot)) continue;
        if (!cop->in_vehicle) {
            nearby = &cop->pos;
            continue;
        }
        PeoEntityRef ref = peo_ped_get_vehicle(cop->ref);
        if (traffic_patrol_known(cars, count, ref) || !traffic_patrol_valid(ref) ||
            !peo_ref_equal(peo_ped_get_vehicle(cop->ref), ref)) continue;
        cars[count++] = (TrafficPatrol){ref, peo_ent_coords(ref), cop};
    }
    if (!nearby && ctx->player_on_duty && traffic_near_driver(ctx, ctx->player_pos))
        nearby = &ctx->player_pos;
    /* 执勤玩家正在驾驶警车时，必须将玩家警车纳入实时防冲撞监控 */
    if (ctx->player_on_duty && count < TRAFFIC_PATROLS && peo_ref_valid(ctx->player_ref) &&
        peo_ped_is_in_any_vehicle(ctx->player_ref)) {
        PeoEntityRef pcar = peo_ped_get_vehicle(ctx->player_ref);
        if (!traffic_patrol_known(cars, count, pcar) && traffic_patrol_valid(pcar)) {
            const PeoPedSnap *psnap = NULL;
            for (int i = 0; i < ctx->ped_count; ++i) {
                if (ctx->peds[i].is_player || peo_ref_equal(ctx->peds[i].ref, ctx->player_ref)) {
                    psnap = &ctx->peds[i];
                    break;
                }
            }
            cars[count++] = (TrafficPatrol){pcar, peo_ent_coords(pcar), psnap};
        }
    }
    if (!nearby || count == TRAFFIC_PATROLS) return count;
    if (!g_parked_sampled || ctx->now_ms - g_parked_ms >= 1000U) {
        g_parked_count = peo_find_police_vehicles(*nearby, 32.f, g_parked, TRAFFIC_PATROLS);
        g_parked_ms = ctx->now_ms;
        g_parked_sampled = 1;
    }
    for (int i = 0; i < g_parked_count && count < TRAFFIC_PATROLS; ++i) {
        PeoEntityRef ref = g_parked[i];
        if (traffic_patrol_known(cars, count, ref) || !traffic_patrol_valid(ref) ||
            peo_ref_valid(peo_veh_ped_in_seat(ref, -1))) continue;
        cars[count++] = (TrafficPatrol){ref, peo_ent_coords(ref), NULL};
    }
    return count;
}

/* 车辆互撞可能双方都留下伤害。要求民车主动驶向原警车位置、相对收近，
 * 且逼近量大于警车的反向逼近量。撞后完全停住也能取证，警车追尾不罚前车。 */
static int traffic_rammed(const TrafficSample *s, PeoVec3 source, PeoVec3 target, uint32_t gap) {
    float dx = s->target_pos.x - s->source_pos.x, dy = s->target_pos.y - s->source_pos.y;
    float d2 = dx * dx + dy * dy;
    float advance = (source.x - s->source_pos.x) * dx + (source.y - s->source_pos.y) * dy;
    float other = (target.x - s->target_pos.x) * dx + (target.y - s->target_pos.y) * dy;
    float closing = advance - other;
    float min_step = (float)gap * 0.001f;
    return d2 >= 1.f && advance > 0.f && advance + other > 0.f && closing > 0.f &&
           advance * advance >= min_step * min_step * d2 &&
           closing * closing >= 4.f * min_step * min_step * d2;
}

unsigned crime_traffic_scan(const PeoFrameCtx *ctx, int watch_patrols,
                            CrimeImpact out[CRIME_TRAFFIC_MAX_IMPACTS]) {
    if (!ctx || !out || !ctx->player_valid || ctx->mission_suspended) {
        crime_traffic_reset();
        return 0;
    }
    uint32_t gap = ctx->now_ms - g_traffic_ms;
    if (!gap || gap > TRAFFIC_GAP_MS) g_traffic_count = 0;
    g_traffic_ms = ctx->now_ms;
    TrafficNear drivers[TRAFFIC_DRIVERS], walkers[TRAFFIC_WALKERS];
    TrafficPatrol cars[TRAFFIC_PATROLS];
    int car_count = watch_patrols ? traffic_patrols(ctx, cars) : 0;
    unsigned candidates = 0, next_count = 0, impacts = 0;
    TrafficSample *next = g_traffic[g_traffic_bank ^ 1U];
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!traffic_driver_candidate(ctx, p)) continue;
        int active = p->wanted_level || peo_law_has_incident(p->incident_id) || peo_law_report_pending(p->ref);
        float closest = TRAFFIC_RADIUS_SQ + 1.f;
        for (int j = 0; j < ctx->ped_count; ++j) {
            const PeoPedSnap *v = &ctx->peds[j];
            if (v->in_vehicle || !v->slot || !peo_ref_valid(v->ref) || (active && !v->is_cop)) continue;
            float d2 = peo_dist_sq(p->pos, v->pos);
            if (v->is_cop && d2 <= TRAFFIC_RADIUS_SQ) d2 -= TRAFFIC_RADIUS_SQ;
            if (d2 < closest && !peo_is_virtual_anchor_slot(v->slot)) closest = d2;
        }
        for (int j = 0; j < car_count; ++j) {
            float d2 = peo_dist_sq(p->pos, cars[j].pos);
            if (d2 <= TRAFFIC_RADIUS_SQ && d2 - TRAFFIC_RADIUS_SQ < closest)
                closest = d2 - TRAFFIC_RADIUS_SQ;
        }
        candidates = traffic_nearest(drivers, candidates, TRAFFIC_DRIVERS, i, closest);
    }
    for (unsigned i = 0; i < candidates; ++i) {
        const PeoPedSnap *p = &ctx->peds[drivers[i].index];
        PeoEntityRef vehicle;
        if (!crime_traffic_driver(p, &vehicle) || !peo_ped_is_human(p->ref)) continue;
        float speed = peo_ent_speed(vehicle);
        if (!(speed >= 0.f && speed <= 150.f) || (speed < 2.f && !g_traffic_count)) continue;
        unsigned nearby = 0;
        for (int j = 0; j < ctx->ped_count; ++j) {
            const PeoPedSnap *v = &ctx->peds[j];
            if (v->in_vehicle || !v->slot || !peo_ref_valid(v->ref)) continue;
            float d2 = peo_dist_sq(p->pos, v->pos);
            if (d2 <= TRAFFIC_RADIUS_SQ && !peo_is_virtual_anchor_slot(v->slot))
                nearby = traffic_nearest(walkers, nearby, TRAFFIC_WALKERS, j,
                                         v->is_cop ? d2 - TRAFFIC_RADIUS_SQ : d2);
        }
        unsigned before = impacts;
        for (unsigned j = 0; j < nearby; ++j) {
            const PeoPedSnap *v = &ctx->peds[walkers[j].index];
            if (speed < 2.f && !v->is_cop) continue;
            if (!peo_law_same_target(v->ref, v->ptr, v->slot) ||
                peo_ped_is_in_any_vehicle(v->ref) || !peo_ped_is_human(v->ref)) continue;
            if (!peo_ent_damaged_by(v->ref, vehicle)) {
                if (!v->is_dead && speed >= 2.f)
                    next[next_count++] = (TrafficSample){.driver=p->ref, .vehicle=vehicle, .victim=v->ref,
                                                         .driver_slot=p->slot, .victim_slot=v->slot};
                continue;
            }
            /* 原生伤害可能长时间保留。只接受同司机、同车、同一行人的新变化，不清原生标记。 */
            PeoEntityRef current;
            if (traffic_clear_sample(p, vehicle, v->ref, v->slot) && crime_traffic_driver(p, &current) &&
                peo_ref_equal(current, vehicle) && peo_law_same_target(v->ref, v->ptr, v->slot)) {
                /* 每名候选司机本轮最多产生一条撞击记录。 */
                out[impacts++] = (CrimeImpact){.driver = p, .victim = v, .vehicle = vehicle};
                break;
            }
        }
        if (!car_count || before != impacts) continue;
        TrafficNear patrols[TRAFFIC_PATROLS_PER_DRIVER];
        unsigned patrol_count = 0;
        PeoVec3 source = peo_ent_coords(vehicle);
        for (int j = 0; j < car_count; ++j) {
            if (peo_ref_equal(vehicle, cars[j].ref)) continue;
            patrol_count = traffic_nearest(patrols, patrol_count, TRAFFIC_PATROLS_PER_DRIVER, j,
                                           peo_dist_sq(source, cars[j].pos));
        }
        for (unsigned j = 0; j < patrol_count; ++j) {
            const TrafficPatrol *target = &cars[patrols[j].index];
            if (!peo_ent_damaged_by(target->ref, vehicle)) {
                if (speed >= 3.f)
                    next[next_count++] = (TrafficSample){.driver=p->ref, .vehicle=vehicle, .victim=target->ref,
                        .driver_slot=p->slot, .source_pos=source, .target_pos=target->pos};
                continue;
            }
            const TrafficSample *s = traffic_clear_sample(p, vehicle, target->ref, 0);
            PeoEntityRef current;
            if (!s || !traffic_rammed(s, source, target->pos, gap) ||
                !crime_traffic_driver(p, &current) || !peo_ref_equal(current, vehicle) ||
                !traffic_patrol_valid(target->ref)) continue;
            out[impacts++] = (CrimeImpact){p, target->officer, vehicle, target->ref};
            break;
        }
    }
    g_traffic_bank ^= 1U;
    g_traffic_count = next_count;
    return impacts;
}
