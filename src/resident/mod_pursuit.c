/* 模块 4：按案件追捕、阶梯升星与增援。 */
#include "mod_pursuit.h"
#include "law_events.h"
#include "patrol_progress.h"

#define PURSUIT_MAX_TRACKS 8
#define PURSUIT_LOST_MS 15000U
#define PURSUIT_STOP_MS 15000U
#define PURSUIT_SEAT_GRACE_MS 1500U
#define PURSUIT_DRIVE_MIN_MS 3000U
#define PURSUIT_RAISE_RETRY_MS 1000U
#define PURSUIT_RAISE_ATTEMPTS 3U
#define PURSUIT_PATROL_RADIUS 85.f
#define PURSUIT_UNCOVERED_SEC 10U
#define PURSUIT_DRIVE_BYPASS 0x00110214U
#define PURSUIT_UNSTUCK_STALL_MS 1800U
#define PURSUIT_UNSTUCK_DUR_MS 1050U
#define PURSUIT_ENGINE_BAIL_HP 180.0f
#define PURSUIT_FOOT_REISSUE_MS 3600U
#define PURSUIT_FOOT_STALL_MS 1900U

enum PursuitPause { PURSUING, SUSPENDED, LOST_CONTACT, STOPPED_IN_SIGHT };

typedef struct EscapeAux {
    PeoVec3  stall_pos;
    uint32_t stall_ms, unstuck_ms, foot_ms, bail_ms, foot_stall_ms;
    uint8_t  stalled, unstuck_active, unstuck_tries, bailed_from_car, foot_stalled, foot_turn;
    uint8_t  tuned_stars;
    PeoEntityRef tuned_veh;
} EscapeAux;

typedef struct PursuitTrack {
    PeoEntityRef ref, escape_vehicle, escape_cop;
    PeoVec3 escape_origin;
    uint32_t slot, incident, elapsed_ms, last_ms, next_dispatch_ms, lost_ms, stopped_ms;
    uint32_t last_raise_ms, step_ms, requests, escape_ms, slow_ms, seat_lost_ms;
    uint8_t paused, tier, raise_attempts, base_stars, slow, seat_pending, confirmed_driver;
    EscapeAux aux;
} PursuitTrack;

typedef struct AssistedEscape {
    PeoEntityRef ref, escape_vehicle, escape_cop;
    PeoVec3 escape_origin;
    uint32_t slot, incident, sampled_ms, escape_ms, slow_ms;
    uint32_t last_esc_ms, step_ms, last_raise_ms;
    uint8_t slow, esc_started, base_stars, tier, raise_attempts;
    EscapeAux aux;
} AssistedEscape;

static PursuitTrack g_tracks[PURSUIT_MAX_TRACKS];
static AssistedEscape g_assisted[PURSUIT_MAX_TRACKS];
static PeoEntityRef g_pursuit_player;
static uint32_t g_pursuit_tick_ms;
static uint8_t g_pursuit_scanned, g_response_mode, g_assist_tried;
static uint32_t g_assist_attempt, g_observed_count;
static unsigned g_assist_cursor;

void mod_pursuit_init(void) {
    peo_memset(g_tracks, 0, sizeof(g_tracks));
    peo_memset(g_assisted, 0, sizeof(g_assisted));
    g_pursuit_player = (PeoEntityRef){0};
    g_pursuit_scanned = g_assist_tried = g_response_mode = 0;
    g_assist_cursor = g_observed_count = 0;
    patrol_progress_reset();
}

uint32_t mod_pursuit_active_count(void) {
    if (!peo_ref_valid(g_pursuit_player)) return 0;
    if (g_response_mode != PEO_RESPONSE_LEGACY) return g_observed_count;
    uint32_t count = 0;
    for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i) count += peo_ref_valid(g_tracks[i].ref);
    return count;
}

static void *resolve_driver(const PeoFrameCtx *ctx, PeoEntityRef driver, uint32_t slot) {
    if (!slot || !peo_ref_valid(driver) || peo_ref_equal(driver, ctx->player_ref) ||
        peo_ref_equal(driver, ctx->partner_ref) || !peo_ent_exists(driver)) return NULL;
    void *ptr = peo_resolve_entity_ref(&driver);
    return ptr && peo_entity_slot(ptr) == slot ? ptr : NULL;
}

static void drop_track(PursuitTrack *t) {
    peo_memset(t, 0, sizeof(*t));
}

void mod_pursuit_shutdown(const PeoFrameCtx *ctx) {
    (void)ctx;
    mod_pursuit_init();
}

static void check_player(const PeoFrameCtx *ctx) {
    if (ctx->duty_handoff && peo_ref_valid(g_pursuit_player)) {
        g_pursuit_player = ctx->player_ref;
        return;
    }
    if (!peo_ref_equal(ctx->player_ref, g_pursuit_player)) {
        mod_pursuit_shutdown(ctx);
        g_pursuit_player = ctx->player_ref;
    }
}

/* 动态追捕接手时，原案往往已首派。首次缺口检查和未派出的复查按
 * 配置下限进行。派出越多，后续间隔越靠近配置上限，留出赶到现场的时间。 */
static uint32_t next_dispatch_delay_ms(const PeoConfig *cfg, uint32_t requests, int check_soon) {
    uint32_t mn = cfg->pursuit_disp_min_sec ? cfg->pursuit_disp_min_sec : 5U;
    uint32_t mx = cfg->pursuit_disp_max_sec >= mn ? cfg->pursuit_disp_max_sec : mn;
    if (cfg->law_dynamic_backup && !cfg->pursuit_manual_dispatch && !cfg->pursuit_legacy_timing) {
        if (check_soon) return mn * 1000U;
        uint32_t cap = cfg->vcpd_max_reinforce;
        if (cap && cap != 255U)
            mn += (mx - mn) * (requests < cap ? requests : cap) / cap;
    }
    return peo_rand_range(mn, mx) * 1000U;
}

/* 请求被受理不代表有车跟上。缺少同案警车时按实际缺口复查，
 * 手动设置轮数则保留预算，不把有限的派车机会提前耗尽。 */
static uint32_t uncovered_delay_ms(const PeoConfig *cfg) {
    uint32_t mn = cfg->pursuit_disp_min_sec ? cfg->pursuit_disp_min_sec : 5U;
    uint32_t mx = cfg->pursuit_disp_max_sec >= mn ? cfg->pursuit_disp_max_sec : mn;
    if (cfg->vcpd_max_reinforce != 255U || cfg->pursuit_max_requests) return mx * 1000U;
    uint32_t sec = PURSUIT_UNCOVERED_SEC < mn ? mn : PURSUIT_UNCOVERED_SEC;
    return (sec < mx ? sec : mx) * 1000U;
}

/* -1 表示本帧不能核实，不能误报零辆。漏采时保留原调度节奏。 */
static int responding_patrols(const PeoFrameCtx *ctx, const PursuitTrack *t, const void *actor) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->slot == t->slot && p->ptr == actor && p->incident_id == t->incident &&
            peo_ref_equal(p->ref, t->ref))
            return peo_law_patrol_count(ctx, p, p->pos, PURSUIT_PATROL_RADIUS);
    }
    return -1;
}

enum DriverState { DRIVER_REPLACED, DRIVER_PENDING, DRIVER_CONFIRMED };

/* 空读不等于换人。只有双向确认的司机才能领任务，已有追捕可短暂等待回执。 */
static enum DriverState driver_state(PeoEntityRef ref, PeoEntityRef vehicle) {
    if (!peo_ref_valid(vehicle)) return DRIVER_PENDING;
    if (!peo_ent_exists(vehicle) || peo_ent_is_dead(vehicle)) return DRIVER_REPLACED;
    PeoEntityRef seat = peo_veh_ped_in_seat(vehicle, -1);
    if (!peo_ref_valid(seat)) return DRIVER_PENDING;
    if (!peo_ref_equal(seat, ref)) return DRIVER_REPLACED;
    if (!peo_ped_is_in_any_vehicle(ref)) return DRIVER_PENDING;
    PeoEntityRef current = peo_ped_get_vehicle(ref);
    if (!peo_ref_valid(current)) return DRIVER_PENDING;
    return peo_ref_equal(current, vehicle) ? DRIVER_CONFIRMED : DRIVER_REPLACED;
}

static int nearest_pursuer(const PeoFrameCtx *ctx, PeoVec3 pos, PeoEntityRef *out_ref,
                           uint32_t *out_slot, PeoVec3 *out_pos) {
    int found = 0;
    float best = 250.f * 250.f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *c = &ctx->peds[i];
        if (!c->is_cop || c->is_dead || c->is_player || c->is_partner || c->is_cuffed ||
            c->is_being_arrested || !peo_ref_valid(c->ref) || peo_ref_equal(c->ref, ctx->player_ref) ||
            peo_ref_equal(c->ref, ctx->partner_ref)) continue;
        float d2 = peo_dist_sq(c->pos, pos);
        if (!(d2 < best) || !peo_ent_exists(c->ref) || peo_ent_is_dead(c->ref) ||
            peo_ped_is_fatally_injured(c->ref)) continue;
        found = 1;
        best = d2;
        *out_ref = c->ref;
        *out_slot = c->slot;
        *out_pos = c->pos;
    }
    if (ctx->player_on_duty && ctx->player_valid && peo_ref_valid(ctx->player_ref) &&
        !peo_ent_is_dead(ctx->player_ref)) {
        float d2 = peo_dist_sq(ctx->player_pos, pos);
        if (d2 < best) {
            found = 1;
            *out_ref = ctx->player_ref;
            *out_slot = 0U;
            *out_pos = ctx->player_pos;
        }
    }
    return found;
}

static float escape_speed_for(const PeoConfig *cfg, int stars) {
    float speed = cfg->pursuit_escape_speed;
    if (speed > 0.f) {
        if (speed < 5.f) speed = 5.f;
        else if (speed > 200.f) speed = 200.f;
        return speed;
    }
    if (stars >= 5) return 62.f;
    if (stars == 4) return 55.f;
    if (stars == 3) return 48.f;
    if (stars == 2) return 40.f;
    return 32.f;
}

/* 按星级强化在逃车辆动力与极速，避免逃犯被巡逻车几秒轻易碾压追平。 */
static void apply_escape_vehicle_tuning(PeoEntityRef ref, PeoEntityRef vehicle,
                                        int stars, float speed, EscapeAux *aux) {
    if (!peo_ref_valid(vehicle)) return;
    int s = stars < 1 ? 1 : stars > 5 ? 5 : stars;
    if (!peo_ref_equal(aux->tuned_veh, vehicle) || aux->tuned_stars != (uint8_t)s) {
        static const float power_tbl[5] = { 1.12f, 1.20f, 1.28f, 1.35f, 1.42f };
        static const float top_tbl[5]   = { 12.0f, 18.0f, 24.0f, 30.0f, 36.0f };
        peo_veh_set_cheat_power(vehicle, power_tbl[s - 1]);
        peo_veh_modify_top_speed(vehicle, top_tbl[s - 1]);
        aux->tuned_veh = vehicle;
        aux->tuned_stars = (uint8_t)s;
    }
    peo_ped_set_driver_ability(ref, 1.0f);
    peo_ped_set_driver_aggr(ref, 1.0f);
    peo_task_set_drive_cruise_speed(ref, speed);
    peo_task_set_drive_style(ref, PURSUIT_DRIVE_BYPASS);
}

static void foot_escape_step(const PeoFrameCtx *ctx, const PeoConfig *cfg, PeoEntityRef ref,
                             uint32_t slot, EscapeAux *aux) {
    uint32_t now = ctx->now_ms;
    float spd = peo_ent_speed(ref);
    int bailed = aux->bailed_from_car && now - aux->bail_ms < 20000U;
    if (!bailed && !peo_ped_is_fleeing(ref) && !(spd >= cfg->pursuit_flee_speed_min)) return;
    if (!peo_task_can_issue(ref) || peo_is_gang_member_slot(slot) ||
        peo_is_suspect_in_arrest_session(slot) || peo_ped_is_cuffed(ref) ||
        peo_ped_is_being_arrested(ref) || peo_ped_is_in_combat(ref) ||
        peo_ped_is_shooting(ref) || peo_ped_is_stunned(ref) || peo_ped_is_ragdoll(ref)) return;
    PeoVec3 pos = peo_ent_coords(ref);
    if (spd < 1.2f) {
        if (!aux->foot_stalled) {
            aux->foot_stalled = 1;
            aux->foot_stall_ms = now;
        }
    } else aux->foot_stalled = 0;
    int stuck = aux->foot_stalled && now - aux->foot_stall_ms >= PURSUIT_FOOT_STALL_MS;
    if (aux->foot_ms && now - aux->foot_ms < (stuck ? PURSUIT_FOOT_STALL_MS : PURSUIT_FOOT_REISSUE_MS))
        return;
    PeoEntityRef p_ref = {0};
    uint32_t p_slot = 0;
    PeoVec3 p_pos = {0};
    int has_pursuer = nearest_pursuer(ctx, pos, &p_ref, &p_slot, &p_pos);
    float dx = has_pursuer ? (pos.x - p_pos.x) : 1.f;
    float dy = has_pursuer ? (pos.y - p_pos.y) : 0.f;
    float len = peo_sqrtf(dx * dx + dy * dy);
    if (len < 0.25f) { dx = 1.f; dy = 0.f; len = 1.f; }
    dx /= len;
    dy /= len;
    if (stuck) {
        /* 徒步卡墙时左右交替偏转约 50°，绕开障碍物继续冲刺。 */
        float c = 0.6428f, s = (aux->foot_turn++ & 1U) ? 0.7660f : -0.7660f;
        float rx = dx * c - dy * s;
        float ry = dx * s + dy * c;
        dx = rx;
        dy = ry;
        aux->foot_stalled = 0;
    }
    if (!stuck && has_pursuer && peo_ref_valid(p_ref)) {
        /* 优先使用原生逃离警员任务，支持自动翻墙、绕巷躲避追击 */
        peo_task_flee_ped(ref, p_ref, 0, 12000);
    } else {
        PeoVec3 dest = {pos.x + dx * 65.f, pos.y + dy * 65.f, pos.z};
        peo_task_gang_run_to(ref, dest);
    }
    aux->foot_ms = now;
    if (cfg->debug_log)
        peo_logf("[PursuitDispatch] foot_escape slot=0x%X stuck=%d", slot, stuck);
}

/* PS5 使用已封装的车辆逃离坐标任务与临时倒车脱困动作。
 * 按星级提升逃逸速度与绕障风格，卡死多次后弃车徒步冲刺，同时保持所有身份与拘捕护栏。 */
static void drive_escape_step(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                              PeoEntityRef ref, uint32_t slot, int stars, int assisted_mode,
                              PeoEntityRef vehicle, PeoEntityRef *escape_vehicle,
                              PeoEntityRef *escape_cop, PeoVec3 *escape_origin,
                              uint32_t *escape_ms, uint32_t *slow_ms, uint8_t *slow,
                              EscapeAux *aux) {
    uint32_t now = ctx->now_ms;
    if (!peo_ref_valid(vehicle) || peo_is_gang_member_slot(slot)) {
        /* 短暂丢失乘车标志时保留上次真正下达的驾驶命令。 */
        if (now - *escape_ms >= PURSUIT_DRIVE_MIN_MS)
            *escape_vehicle = (PeoEntityRef){0};
        *slow = 0;
        aux->stalled = aux->unstuck_active = 0;
        if (!peo_ref_valid(vehicle) && !peo_is_gang_member_slot(slot))
            foot_escape_step(ctx, cfg, ref, slot, aux);
        return;
    }
    if (aux->bailed_from_car) {
        if (now - aux->bail_ms < 4000U) return;
        aux->bailed_from_car = 0;
    }
    aux->foot_ms = 0;
    aux->foot_stalled = 0;
    int fresh = !peo_ref_equal(*escape_vehicle, vehicle);
    uint32_t since = now - *escape_ms;
    float vspd = peo_ent_speed(vehicle);
    PeoVec3 vpos = peo_ent_coords(vehicle);
    if (!fresh && cfg->pursuit_escape_reissue_ms && vspd < cfg->pursuit_flee_speed_min) {
        if (!*slow) *slow_ms = now;
        *slow = 1;
    } else *slow = 0;

    int force_reissue = 0;
    int active_flee = stars >= 2 || peo_ped_is_fleeing(ref);
    /* 发动机重损或着火濒临熄火且车速过慢：果断弃车转入高速徒步冲刺，不坐以待毙 */
    if (!fresh && active_flee && vspd < 4.5f &&
        peo_veh_get_engine_health(vehicle) <= PURSUIT_ENGINE_BAIL_HP &&
        peo_task_can_issue(ref) && !peo_is_suspect_in_arrest_session(slot) &&
        !peo_ped_is_cuffed(ref) && !peo_ped_is_being_arrested(ref) &&
        driver_state(ref, vehicle) == DRIVER_CONFIRMED) {
        peo_task_leave_any_vehicle(ref, 0, 256);
        *escape_vehicle = (PeoEntityRef){0};
        aux->unstuck_tries = 0;
        aux->stalled = 0;
        aux->bailed_from_car = 1;
        aux->bail_ms = now;
        *escape_ms = now;
        if (cfg->debug_log)
            peo_logf("[PursuitDispatch] bail_engine_damaged slot=0x%X t=%u", slot, now);
        return;
    }
    if (!fresh && !cfg->pursuit_escape_reissue_ms && active_flee) {
        if (vspd < 1.8f && peo_dist_sq(vpos, aux->stall_pos) < 2.25f * 2.25f) {
            if (!aux->stalled) {
                aux->stalled = 1;
                aux->stall_ms = now;
                aux->stall_pos = vpos;
            }
        } else {
            aux->stalled = 0;
            aux->unstuck_tries = 0;
            aux->stall_pos = vpos;
        }
        if (aux->unstuck_active) {
            if (now - aux->unstuck_ms < PURSUIT_UNSTUCK_DUR_MS) return;
            aux->unstuck_active = 0;
            force_reissue = 1;
        } else if (aux->stalled && now - aux->stall_ms >= PURSUIT_UNSTUCK_STALL_MS &&
                   since >= PURSUIT_UNSTUCK_STALL_MS) {
            if (!peo_task_can_issue(ref) || peo_is_suspect_in_arrest_session(slot) ||
                peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref) ||
                peo_ped_is_in_combat(ref) || peo_ped_is_shooting(ref) ||
                driver_state(ref, vehicle) != DRIVER_CONFIRMED) return;
            if (aux->unstuck_tries < 2U) {
                int action = (aux->unstuck_tries & 1U) ? 29 : 28; /* 倒车左/右打轮脱困 */
                peo_task_veh_temp_action(ref, vehicle, action, (int)PURSUIT_UNSTUCK_DUR_MS);
                ++aux->unstuck_tries;
                aux->unstuck_active = 1;
                aux->unstuck_ms = now;
                *escape_ms = now;
                aux->stalled = 0;
                if (cfg->debug_log)
                    peo_logf("[PursuitDispatch] unstuck slot=0x%X action=%d try=%u",
                             slot, action, (unsigned)aux->unstuck_tries);
                return;
            }
            /* 连续脱困无效（已被夹死），弃车转徒步冲刺逃跑。 */
            peo_task_leave_any_vehicle(ref, 0, 256);
            *escape_vehicle = (PeoEntityRef){0};
            aux->unstuck_tries = 0;
            aux->stalled = 0;
            aux->bailed_from_car = 1;
            aux->bail_ms = now;
            *escape_ms = now;
            if (cfg->debug_log)
                peo_logf("[PursuitDispatch] bail_to_foot slot=0x%X t=%u", slot, now);
            return;
        }
    } else if (fresh) {
        aux->stall_pos = vpos;
        aux->stalled = aux->unstuck_active = aux->unstuck_tries = 0;
    }

    if (!fresh && !force_reissue && since < PURSUIT_DRIVE_MIN_MS) return;
    PeoEntityRef cop_ref = {0};
    uint32_t cop_slot = 0;
    PeoVec3 cop_pos = {0};
    int has_cop = nearest_pursuer(ctx, vpos, &cop_ref, &cop_slot, &cop_pos);
    if (!fresh && !force_reissue) {
        int acquired = has_cop && !peo_ref_valid(*escape_cop);
        uint32_t move_cd = assisted_mode ? 3500U : 6000U;
        float move_dist = assisted_mode ? 25.f : 40.f;
        int moved = has_cop && since >= move_cd &&
                    peo_dist_sq(cop_pos, *escape_origin) > move_dist * move_dist;
        uint32_t stall = cfg->pursuit_escape_reissue_ms;
        if (stall < 6000U) stall = 6000U;
        if (!acquired && !moved && !(*slow && now - *slow_ms >= stall && since >= 6000U))
            return;
    }
    /* 警方接战、拘捕或订单移交都可能在前面的扫描之后发生。退让时不写入派发记录。 */
    if (!peo_task_can_issue(ref) || peo_is_suspect_in_arrest_session(slot) ||
        peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref) ||
        peo_ped_is_in_combat(ref) || peo_ped_is_shooting(ref) ||
        driver_state(ref, vehicle) != DRIVER_CONFIRMED) return;
    float speed = escape_speed_for(cfg, stars);
    if (has_cop) peo_task_veh_flee_coord(ref, vehicle, cop_pos, speed);
    else peo_task_veh_drive_wander(ref, vehicle, speed, PURSUIT_DRIVE_BYPASS);
    apply_escape_vehicle_tuning(ref, vehicle, stars, speed, aux);
    *escape_vehicle = vehicle;
    *escape_cop = has_cop ? cop_ref : (PeoEntityRef){0};
    if (has_cop) *escape_origin = cop_pos;
    *escape_ms = now;
    *slow = 0;
    aux->stall_pos = vpos;
    if (cfg->debug_log)
        peo_logf("[PursuitDispatch] escape slot=0x%X cop=0x%X speed=%.1f stars=%d new=%d",
                 slot, cop_slot, speed, stars, fresh);
}

static void maintain_escape(const PeoFrameCtx *ctx, const PeoConfig *cfg, PursuitTrack *t,
                            PeoEntityRef vehicle, int stars) {
    drive_escape_step(ctx, cfg, t->ref, t->slot, stars, 0, vehicle,
                      &t->escape_vehicle, &t->escape_cop, &t->escape_origin,
                      &t->escape_ms, &t->slow_ms, &t->slow, &t->aux);
}

static AssistedEscape *assisted_escape_slot(const PeoPedSnap *p, uint32_t now) {
    AssistedEscape *vacant = NULL;
    for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i) {
        AssistedEscape *e = &g_assisted[i];
        if (e->slot == p->slot && e->incident == p->incident_id && peo_ref_equal(e->ref, p->ref))
            return e;
        if (!e->slot || now - e->sampled_ms > 5000U) vacant = e;
    }
    if (!vacant) return NULL;
    *vacant = (AssistedEscape){.ref = p->ref, .slot = p->slot, .incident = p->incident_id,
                               .sampled_ms = now};
    return vacant;
}

static PursuitTrack *find_track(PeoEntityRef ref) {
    for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i)
        if (peo_ref_equal(g_tracks[i].ref, ref)) return &g_tracks[i];
    return NULL;
}

int mod_pursuit_tracking(PeoEntityRef ref, uint32_t incident) {
    if (!peo_ref_valid(g_pursuit_player) || !peo_ref_valid(ref) || !peo_law_has_incident(incident))
        return 0;
    const PursuitTrack *t = find_track(ref);
    return t && t->incident == incident && t->paused == PURSUING && t->confirmed_driver;
}

static PursuitTrack *begin_pursuit(const PeoFrameCtx *ctx, const PeoConfig *cfg, PeoEntityRef ref,
                                   uint32_t slot, uint32_t incident, PeoVec3 pos, PeoEntityRef vehicle) {
    PursuitTrack *t = find_track((PeoEntityRef){0});
    if (!t) return NULL;
    if (!peo_law_has_incident(incident) || !peo_law_police_sight(ctx, ref, incident)) return NULL;
    int sent = cfg->pursuit_dispatch_initial &&
               peo_law_pursuit_dispatch(ctx, ref, pos, incident, 1);
    /* 派警可能同步换案或让司机离车。下发驾驶任务前重取状态。 */
    void *actor = resolve_driver(ctx, ref, slot);
    void *law = actor ? peo_get_c4a(slot) : NULL;
    if (!peo_c4a_owned_by(law, actor) || incident != peo_c4a_get_incident_id(law)) return NULL;
    int stars = peo_c4a_get_wanted_level(law);
    if (stars < 1 || stars < cfg->pursuit_min_stars ||
        peo_is_gang_member_slot(slot) || peo_is_suspect_in_arrest_session(slot) ||
        peo_ent_is_dead(ref) || peo_ped_is_fatally_injured(ref) ||
        peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref) ||
        (peo_ref_valid(vehicle) && driver_state(ref, vehicle) != DRIVER_CONFIRMED)) return NULL;
    *t = (PursuitTrack){.ref = ref, .slot = slot, .incident = incident, .requests = (uint32_t)sent,
                        .base_stars = stars >= 1 && stars <= 5 ? (uint8_t)stars : 0,
                        .paused = PURSUING, .confirmed_driver = peo_ref_valid(vehicle),
                        .last_ms = ctx->now_ms, .next_dispatch_ms = next_dispatch_delay_ms(cfg, sent, !sent)};
    if (cfg->pursuit_escape_task) maintain_escape(ctx, cfg, t, vehicle, stars);
    peo_logf("[PursuitDispatch] 开始追捕 slot=0x%X incident=0x%X next=%ums t=%u",
             slot, incident, t->next_dispatch_ms, ctx->now_ms);
    return t;
}

/* 逃跑标志可能在停下后仍为真。短暂停车或摔倒时暂停计时。 */
static int pursuit_moving(const PeoConfig *cfg, PeoEntityRef ref, PeoEntityRef vehicle) {
    if (peo_ped_is_stunned(ref) || peo_ped_is_ragdoll(ref)) return 0;
    float speed = peo_ent_speed(ref);
    /* 双向确认后，司机在车内的微小速度也不能掩盖真实车速。 */
    if (peo_ref_valid(vehicle) && (!(speed > 0.25f) ||
        (cfg->pursuit_require_fleeing && speed < cfg->pursuit_flee_speed_min))) {
        float vehicle_speed = peo_ent_speed(vehicle);
        if (vehicle_speed > speed || !(speed > 0.25f)) speed = vehicle_speed;
    }
    return speed > 0.25f && (!cfg->pursuit_require_fleeing ||
           speed >= cfg->pursuit_flee_speed_min || peo_ped_is_fleeing(ref));
}

/* 在执行订单的帮派仍由原任务系统驾驶。只为确有目击且现场缺车的
 * PEO 原案补请求，不分配追捕槽、不接管角色、不升星、不延长案期。 */
static void support_untracked(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!cfg->law_dynamic_backup || !cfg->vcpd_max_reinforce ||
        !cfg->pursuit_quota_boost || ctx->player_wanted_level) return;
    uint32_t first_ms = cfg->pursuit_disp_min_sec * 1000U;
    uint32_t repeat_ms = uncovered_delay_ms(cfg);
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->wanted_level || p->wanted_level < cfg->pursuit_min_stars ||
            !peo_law_patrol_quota(ctx, cfg, p->wanted_level) ||
            !peo_law_has_incident(p->incident_id) || !peo_law_eligible(p) || find_track(p->ref)) continue;
        int standby = 0;
        if (!peo_law_support_due(ctx, p, first_ms, repeat_ms, &standby) ||
            peo_ped_incapacitated(ctx, p->ref) ||
            !peo_law_police_sight(ctx, p->ref, p->incident_id)) continue;
        /* 倒地惯性和原生战斗标记不能把待捕者当逃犯。仍可给无人接手的
         * 一星徒步案补一次车，沿用下方武器、驾驶、现场警力及轮数检查。 */
        int down = peo_ped_down_recovery(ctx, p->ref) || peo_ped_is_stunned(p->ref) ||
                   peo_ped_is_ragdoll(p->ref);
        if (down && !standby) continue;
        PeoEntityRef vehicle = {0};
        if (peo_ped_is_in_any_vehicle(p->ref)) {
            vehicle = peo_ped_get_vehicle(p->ref);
            if (driver_state(p->ref, vehicle) != DRIVER_CONFIRMED) continue;
        } else if (p->in_vehicle) continue;
        int active = !down && (pursuit_moving(cfg, p->ref, vehicle) ||
                     peo_ped_is_shooting(p->ref) || peo_ped_is_in_combat(p->ref));
        if (!active && (!standby || peo_ref_valid(vehicle) || peo_ped_is_armed(p->ref, 4) ||
                        peo_ped_is_armed(p->ref, 1))) continue;
        if (peo_law_patrol_count(ctx, p, p->pos, PURSUIT_PATROL_RADIUS) != 0) continue;
        if (peo_law_pursuit_dispatch(ctx, p->ref, p->pos, p->incident_id, 0)) {
            peo_logf("[PursuitDispatch] support_only slot=0x%X id=0x%X reason=%s patrols=0 t=%u",
                     p->slot, p->incident_id, active ? "active" : "await_arrest", ctx->now_ms);
            return; /* 同一更新至多补一案，其他人下次独立检查。 */
        }
    }
}

/* 清案时由共享账本再次核对实体与归属。外部案件、仍在交火的目标交回游戏。 */
static int end_pursuit(const PeoFrameCtx *ctx, const PursuitTrack *t, const char *reason, int clear) {
    int owned = peo_law_case_owned(t->ref, t->incident);
    if (owned && clear) peo_law_clear(ctx, t->ref);
    peo_logf("[PursuitDispatch] 停止追捕 slot=0x%X incident=0x%X reason=%s owned=%d closed=%d elapsed=%ums t=%u",
             t->slot, t->incident, reason, owned, peo_law_case_closed(t->ref, t->incident),
             t->elapsed_ms, ctx->now_ms);
    return 0;
}

/* 显式旧配置才按整段追捕时长结算。新配置中每档独立计时；升星确认前
 * 不进入下一档，游戏自行加减星也从新的实际星级重新起算。 */
static int next_pursuit_tier(const PeoConfig *cfg, PursuitTrack *t, int stars, uint32_t delta) {
    if (cfg->pursuit_legacy_timing)
        return t->elapsed_ms >= cfg->pursuit_star5_ms ? 5 :
               t->elapsed_ms >= cfg->pursuit_star4_ms ? 4 :
               t->elapsed_ms >= cfg->pursuit_star3_ms ? 3 : 0;
    if (stars != t->base_stars) {
        t->base_stars = t->tier = (uint8_t)stars;
        t->raise_attempts = 0;
        t->step_ms = 0;
        return stars;
    }
    if (t->tier > stars) return t->tier;
    if (stars < 1 || stars >= 5) return stars;
    const uint32_t steps[] = {cfg->pursuit_step12_sec, cfg->pursuit_step23_sec,
                              cfg->pursuit_step34_sec, cfg->pursuit_step45_sec};
    uint32_t sec = steps[stars - 1];
    if (!sec) {
        t->step_ms = 0;
        return stars;
    }
    t->step_ms += delta > 2000U ? 2000U : delta;
    return t->step_ms >= sec * 1000U ? stars + 1 : stars;
}

static int update_track(const PeoFrameCtx *ctx, const PeoConfig *cfg, PursuitTrack *t) {
    void *ptr = resolve_driver(ctx, t->ref, t->slot);
    if (!ptr) return end_pursuit(ctx, t, "actor_missing", 0);
    if (peo_is_virtual_anchor_slot(t->slot) ||
        peo_is_gang_member_slot(t->slot) ||
        peo_ped_is_cop_fast(ptr, t->ref)) return end_pursuit(ctx, t, "actor_excluded", 0);
    void *c4a = peo_get_c4a(t->slot);
    if (!peo_c4a_owned_by(c4a, ptr)) return end_pursuit(ctx, t, "component_lost", 0);
    uint32_t incident = peo_c4a_get_incident_id(c4a);
    if (t->incident != incident)
        return end_pursuit(ctx, t, peo_law_has_incident(incident) ? "case_changed" : "case_removed", 0);
    int stars = peo_c4a_get_wanted_level(c4a);
    if (peo_law_case_closed(t->ref, incident)) return end_pursuit(ctx, t, "case_closed", 0);
    if (peo_ent_is_dead(t->ref) || peo_ped_is_fatally_injured(t->ref))
        return end_pursuit(ctx, t, "dead_or_fatal", 1);
    if (stars < 1 || stars < cfg->pursuit_min_stars) return end_pursuit(ctx, t, "low_stars", 0);
    int cuffed = peo_ped_is_cuffed(t->ref);
    int paired = peo_is_suspect_in_arrest_session(t->slot);
    if (cuffed || paired || peo_ped_is_being_arrested(t->ref)) {
        peo_logf("[PursuitDispatch] 拘捕交接 slot=0x%X id=0x%X stars=%d source=%s session=%d t=%u",
                 t->slot, incident, stars, cuffed ? "cuffed" : paired ? "session" : "being_arrested",
                 paired, ctx->now_ms);
        return end_pursuit(ctx, t, "arrest", 0);
    }
    if (peo_ped_incapacitated(ctx, t->ref)) return end_pursuit(ctx, t, "incapacitated", 1);
    int recovering = peo_ped_down_recovery(ctx, t->ref) != PEO_RECOVERY_NONE;

    PeoEntityRef vehicle = {0};
    if (peo_ped_is_in_any_vehicle(t->ref)) {
        vehicle = peo_ped_get_vehicle(t->ref);
        enum DriverState state = driver_state(t->ref, vehicle);
        if (state == DRIVER_REPLACED) return end_pursuit(ctx, t, "driver_changed", 0);
        if (state == DRIVER_PENDING) {
            if (!t->seat_pending) {
                t->seat_lost_ms = ctx->now_ms;
                t->seat_pending = 1;
            } else if (ctx->now_ms - t->seat_lost_ms >= PURSUIT_SEAT_GRACE_MS &&
                       (!peo_ref_valid(t->escape_vehicle) ||
                        ctx->now_ms - t->escape_ms >= PURSUIT_DRIVE_MIN_MS)) {
                return end_pursuit(ctx, t, "seat_unconfirmed", 0);
            }
            /* 不升星、不增援、不改写驾驶命令，也不把等待时间计入追捕。 */
            t->paused = SUSPENDED;
            t->last_ms = ctx->now_ms;
            t->slow = 0;
            return 1;
        }
    }
    t->seat_pending = 0;
    uint32_t delta = ctx->now_ms - t->last_ms;
    t->last_ms = ctx->now_ms;
    /* 由案件模块统一判定本案目击，只有仍可见且正在逃逸才累计追捕时间。 */
    int visible = peo_law_police_sight(ctx, t->ref, incident);
    if (visible && !recovering && cfg->pursuit_escape_task && !peo_ped_is_stunned(t->ref) &&
        !peo_ped_is_ragdoll(t->ref)) {
        maintain_escape(ctx, cfg, t, vehicle, stars);
    } else {
        t->slow = 0;
        if (ctx->now_ms - t->escape_ms >= PURSUIT_DRIVE_MIN_MS &&
            (!cfg->pursuit_escape_task || !peo_ref_equal(t->escape_vehicle, vehicle)))
            t->escape_vehicle = (PeoEntityRef){0};
    }
    if (!visible) {
        t->stopped_ms = 0;
        if (t->paused != LOST_CONTACT)
            peo_logf("[PursuitDispatch] id=0x%X sight=search elapsed=%ums", incident, t->elapsed_ms);
        /* 失联搜索期仍以 0.35 倍速缓慢累计案件持续时间，避免过弯短暂断视阻断渐进升星。 */
        if (t->paused == LOST_CONTACT) {
            if (delta >= PURSUIT_LOST_MS - t->lost_ms)
                return end_pursuit(ctx, t, "lost_contact",
                                   !recovering && !peo_ped_is_in_combat(t->ref) && !peo_ped_is_shooting(t->ref));
            t->lost_ms += delta;
            uint32_t slow_dt = (delta * 35U) / 100U;
            if (slow_dt && !cfg->pursuit_legacy_timing && stars >= 1 && stars < 5 &&
                stars == t->base_stars && t->tier <= stars) {
                t->step_ms += slow_dt > 1000U ? 1000U : slow_dt;
            }
        }
        t->paused = LOST_CONTACT;
        return 1;
    }
    if (t->paused == LOST_CONTACT)
        peo_logf("[PursuitDispatch] id=0x%X sight=resume elapsed=%ums", incident, t->elapsed_ms);
    t->lost_ms = 0;
    /* 可见时停车、停步和短暂倒地单独计时。长期停留只归还追捕槽，
     * 保留本人案件和最后目击点，允许现场警员接手拘捕。 */
    if (recovering || !pursuit_moving(cfg, t->ref, vehicle)) {
        if (t->paused == STOPPED_IN_SIGHT) {
            if (delta >= PURSUIT_STOP_MS - t->stopped_ms)
                return end_pursuit(ctx, t, "stopped_in_sight", 0);
            t->stopped_ms += delta;
        }
        t->paused = STOPPED_IN_SIGHT;
        return 1;
    }
    if (t->paused != PURSUING) delta = 0;
    t->stopped_ms = 0;
    t->paused = PURSUING;
    t->confirmed_driver = peo_ref_valid(vehicle);
    peo_law_pursuit_active(ctx, t->ref, incident);

    /* 只累计实际追捕时间，暂停/倒地前后不跨级追补。下一次增援也使用相同时间轴。 */
    if (UINT32_MAX - t->elapsed_ms >= delta) t->elapsed_ms += delta;
    int tier = next_pursuit_tier(cfg, t, stars, delta);
    /* 仅在新档位首次请求增援。升星未获确认时，按实际追捕时间限次补发，
     * 不能因短暂停顿补发，也不能把已确认后自然降低的星级再次强行拉高。 */
    int first_raise = tier > t->tier && tier > stars;
    if (tier > t->tier) {
        t->tier = (uint8_t)tier;
        t->raise_attempts = 0;
    }
    if (stars >= t->tier) t->raise_attempts = 0;
    uint32_t retry_ms = cfg->pursuit_legacy_timing ? PURSUIT_RAISE_RETRY_MS : 5000U;
    int retry_raise = tier == t->tier && t->raise_attempts &&
                      t->raise_attempts < PURSUIT_RAISE_ATTEMPTS &&
                      t->elapsed_ms - t->last_raise_ms >= retry_ms;
    if (first_raise || retry_raise) {
        ptr = resolve_driver(ctx, t->ref, t->slot);
        if (!ptr) return 0;
        c4a = peo_get_c4a(t->slot);
        if (!peo_c4a_owned_by(c4a, ptr) || incident != peo_c4a_get_incident_id(c4a) ||
            peo_c4a_get_wanted_level(c4a) < 1) return 0;
        if (peo_c4a_get_wanted_level(c4a) < tier) {
            t->last_raise_ms = t->elapsed_ms;
            ++t->raise_attempts;
            peo_raise_wanted(ptr, tier);
            peo_logf("[PursuitDispatch] 请求升星 slot=0x%X %d->%d elapsed=%ums attempt=%u",
                     t->slot, stars, tier, t->elapsed_ms, (unsigned)t->raise_attempts);
        }
    }
    /* 固定周期强派必须显式开启。平时只在相应星级有巡逻配额时检查缺口，
     * 旧版累计计时或关闭动态增援时保留原来的周期。 */
    int refresh = t->elapsed_ms >= t->next_dispatch_ms &&
                  (cfg->pursuit_manual_dispatch || cfg->pursuit_legacy_timing ||
                   !cfg->law_dynamic_backup || peo_law_patrol_quota(ctx, cfg, stars));
    int dispatch_due = (first_raise && cfg->pursuit_dispatch_tier) || refresh;
    if (first_raise || retry_raise || dispatch_due) {
        /* 升星会同步更新法律组件。此时只能为原案请求增援。 */
        ptr = resolve_driver(ctx, t->ref, t->slot);
        if (!ptr) return 0;
        c4a = peo_get_c4a(t->slot);
        if (!peo_c4a_owned_by(c4a, ptr) || incident != peo_c4a_get_incident_id(c4a) ||
            peo_c4a_get_wanted_level(c4a) < 1 ||
            peo_law_case_closed(t->ref, incident)) return 0;
        int confirmed = peo_c4a_get_wanted_level(c4a);
        if (confirmed >= t->tier) t->raise_attempts = 0;
        if (!cfg->pursuit_legacy_timing && confirmed != stars) {
            t->base_stars = t->tier = (uint8_t)confirmed;
            t->raise_attempts = 0;
            t->step_ms = 0;
        }
        if (!dispatch_due) return 1;
        if (cfg->pursuit_max_requests && t->requests >= cfg->pursuit_max_requests) {
            t->next_dispatch_ms = t->elapsed_ms + next_dispatch_delay_ms(cfg, t->requests, 0);
            return 1;
        }
        int patrols = -1;
        if (cfg->law_dynamic_backup && !cfg->pursuit_manual_dispatch && !cfg->pursuit_legacy_timing &&
            peo_law_patrol_quota(ctx, cfg, confirmed))
            patrols = responding_patrols(ctx, t, ptr);
        int sent = peo_law_pursuit_dispatch(ctx, t->ref, peo_ent_coords(t->ref), incident, 0);
        if (sent) ++t->requests;
        uint32_t delay = sent && patrols == 0 && cfg->vcpd_max_reinforce == 255U && !cfg->pursuit_max_requests
                         ? uncovered_delay_ms(cfg) : next_dispatch_delay_ms(cfg, t->requests, !sent);
        t->next_dispatch_ms = t->elapsed_ms + delay;
        if (patrols >= 0 && (sent || cfg->debug_log))
            peo_logf("[PursuitDispatch] coverage id=0x%X patrols=%d quota=%u requested=%d retry_ms=%u t=%u",
                     incident, patrols, peo_law_patrol_quota(ctx, cfg, confirmed), sent, delay, ctx->now_ms);
    }
    return 1;
}

/* 辅助模式随案件时长逐步自动升星：目击/追缉/交火 1.0x 累计，失联搜索 0.35x 缓慢累计，
 * 到达各星级阶梯阈值后自动核实组件归属并升星，同步调度更强警力支援。 */
static void advance_assisted_escalation(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                        const PeoPedSnap *p, AssistedEscape *e, int visible) {
    if (p->wanted_level < 1 || p->wanted_level >= 5 || p->wanted_level < cfg->pursuit_min_stars)
        return;
    if (peo_is_gang_member_slot(p->slot) || peo_is_suspect_in_arrest_session(p->slot) ||
        peo_ent_is_dead(p->ref) || peo_ped_is_fatally_injured(p->ref) ||
        peo_ped_is_cuffed(p->ref) || peo_ped_is_being_arrested(p->ref) ||
        peo_ped_incapacitated(ctx, p->ref)) return;

    uint32_t now = ctx->now_ms;
    int stars = p->wanted_level;
    if (!e->esc_started || stars != e->base_stars) {
        e->esc_started = 1;
        e->base_stars = e->tier = (uint8_t)stars;
        e->step_ms = 0;
        e->raise_attempts = 0;
        e->last_esc_ms = now;
        return;
    }
    uint32_t dt = now - e->last_esc_ms;
    e->last_esc_ms = now;
    if (dt > 2000U) dt = 2000U;
    uint32_t credit = visible ? dt : (dt * 35U) / 100U;
    if (!credit) return;

    const uint32_t steps[4] = {
        cfg->pursuit_step12_sec, cfg->pursuit_step23_sec,
        cfg->pursuit_step34_sec, cfg->pursuit_step45_sec
    };
    uint32_t sec = steps[stars - 1];
    if (!sec) return;
    if (UINT32_MAX - e->step_ms >= credit) e->step_ms += credit;

    int target_stars = (e->step_ms >= sec * 1000U) ? (stars + 1) : stars;
    if (target_stars <= stars) return;

    int first_raise = target_stars > e->tier;
    if (first_raise) {
        e->tier = (uint8_t)target_stars;
        e->raise_attempts = 0;
    }
    int retry = !first_raise && e->raise_attempts > 0 &&
                e->raise_attempts < PURSUIT_RAISE_ATTEMPTS &&
                now - e->last_raise_ms >= 4000U;
    if (!first_raise && !retry) return;

    void *ptr = resolve_driver(ctx, p->ref, p->slot);
    if (!ptr) return;
    void *c4a = peo_get_c4a(p->slot);
    if (!peo_c4a_owned_by(c4a, ptr) || peo_c4a_get_incident_id(c4a) != p->incident_id) return;
    int cur = peo_c4a_get_wanted_level(c4a);
    if (cur < 1 || cur >= target_stars) return;

    e->last_raise_ms = now;
    ++e->raise_attempts;
    peo_raise_wanted(ptr, target_stars);
    peo_logf("[PursuitDispatch] 随案时长自动升星 slot=0x%X id=0x%X %d->%d step=%ums attempt=%u",
             p->slot, p->incident_id, cur, target_stars, e->step_ms, (unsigned)e->raise_attempts);
    if (first_raise && cfg->pursuit_dispatch_tier && cfg->vcpd_max_reinforce &&
        !ctx->player_wanted_level && visible) {
        peo_law_pursuit_dispatch(ctx, p->ref, peo_ent_coords(p->ref), p->incident_id, 0);
    }
}

/* 辅助模式下同步强化逃犯驾车/徒步逃逸、卡车脱困、弃车逃生与案件时长自动升星，不改动模式 1..3。 */
static void maintain_assisted_escape(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                     const PeoPedSnap *p) {
    if (p->wanted_level < cfg->pursuit_min_stars || peo_is_gang_member_slot(p->slot) ||
        peo_is_suspect_in_arrest_session(p->slot) || !peo_ent_exists(p->ref) ||
        peo_ent_is_dead(p->ref) || peo_ped_is_fatally_injured(p->ref) ||
        peo_ped_is_cuffed(p->ref) || peo_ped_is_being_arrested(p->ref) ||
        peo_ped_incapacitated(ctx, p->ref) || peo_ped_down_recovery(ctx, p->ref) ||
        peo_ped_is_stunned(p->ref) || peo_ped_is_ragdoll(p->ref)) return;
    AssistedEscape *e = assisted_escape_slot(p, ctx->now_ms);
    if (!e) return;
    e->sampled_ms = ctx->now_ms;
    int visible = peo_law_police_sight(ctx, p->ref, p->incident_id);
    /* 只要案件仍在推进，即使短暂失联也按衰减权重累计案件时长推进自动升星 */
    advance_assisted_escalation(ctx, cfg, p, e, visible);
    if (!cfg->pursuit_escape_task || !visible) return;
    PeoEntityRef vehicle = {0};
    if (peo_ped_is_in_any_vehicle(p->ref)) {
        vehicle = peo_ped_get_vehicle(p->ref);
        if (driver_state(p->ref, vehicle) != DRIVER_CONFIRMED) return;
    } else if (p->in_vehicle) return;
    if (peo_ref_valid(vehicle)) {
        int active_veh = peo_ref_equal(e->escape_vehicle, vehicle) ||
                         p->wanted_level >= 1 || pursuit_moving(cfg, p->ref, vehicle);
        if (!active_veh) return;
    } else {
        int bailed = e->aux.bailed_from_car && ctx->now_ms - e->aux.bail_ms < 20000U;
        if (!bailed && !peo_ped_is_fleeing(p->ref) &&
            !(peo_ent_speed(p->ref) >= cfg->pursuit_flee_speed_min)) return;
    }
    drive_escape_step(ctx, cfg, p->ref, p->slot, p->wanted_level, 1, vehicle,
                      &e->escape_vehicle, &e->escape_cop, &e->escape_origin,
                      &e->escape_ms, &e->slow_ms, &e->slow, &e->aux);
}

/* 观察所有有效案件。补援仅针对自己已确认为同一原案的目标。
 * 每轮最多尝试一人，只有实际派出才启动全局间隔。失败后轮转给下一案。 */
static void observe_native_pursuits(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    g_observed_count = 0;
    if (ctx->ped_count <= 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) return;
    unsigned n = (unsigned)ctx->ped_count;
    int assist = cfg->pursuit_response_mode == PEO_RESPONSE_ASSISTED &&
                 cfg->law_dynamic_backup && cfg->vcpd_max_reinforce && !ctx->player_wanted_level &&
                 (!g_assist_tried || ctx->now_ms - g_assist_attempt >= 1000U);
    int escape_assist = cfg->pursuit_response_mode == PEO_RESPONSE_ASSISTED;
    unsigned start = g_assist_cursor % n;
    for (unsigned i = 0; i < n; ++i) {
        unsigned k = (start + i) % n;
        const PeoPedSnap *p = &ctx->peds[k];
        if (!p->wanted_level || !peo_law_has_incident(p->incident_id) || !peo_law_eligible(p) ||
            peo_law_case_closed(p->ref, p->incident_id)) continue;
        ++g_observed_count;
        if (escape_assist) maintain_assisted_escape(ctx, cfg, p);
        PeoLawResponse call;
        if (!assist || p->wanted_level < cfg->pursuit_min_stars ||
            !peo_law_case_owned(p->ref, p->incident_id) || !patrol_progress_allow(ctx, p) ||
            !peo_law_response(p, &call) || !call.visible ||
            !peo_law_police_sight(ctx, p->ref, p->incident_id) || peo_ped_is_cuffed(p->ref) ||
            peo_ped_is_being_arrested(p->ref) || peo_ped_incapacitated(ctx, p->ref) ||
            peo_ped_down_recovery(ctx, p->ref) || peo_ped_is_stunned(p->ref) ||
            peo_ped_is_ragdoll(p->ref)) continue;
        g_assist_cursor = k + 1;
        assist = 0;
        if (peo_law_pursuit_dispatch(ctx, p->ref, call.pos, p->incident_id, 0)) {
            g_assist_attempt = ctx->now_ms;
            g_assist_tried = 1;
            peo_logf("[Patrol] supplement slot=0x%X id=0x%X t=%u", p->slot, p->incident_id, ctx->now_ms);
        }
    }
}

void mod_pursuit_tick(const PeoFrameCtx *ctx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctx->player_valid || !ctrl || !ctrl->cfg.pursuit_enabled) {
        mod_pursuit_shutdown(ctx);
        return;
    }
    check_player(ctx);
    const PeoConfig *cfg = &ctrl->cfg;
    if (g_response_mode != cfg->pursuit_response_mode) {
        peo_memset(g_tracks, 0, sizeof(g_tracks));
        peo_memset(g_assisted, 0, sizeof(g_assisted));
        g_response_mode = cfg->pursuit_response_mode;
        g_pursuit_scanned = g_assist_tried = 0;
        g_assist_cursor = g_observed_count = 0;
        patrol_progress_reset();
    }
    if (ctx->mission_suspended) {
        if (g_pursuit_scanned) patrol_progress_reset();
        peo_memset(g_assisted, 0, sizeof(g_assisted));
        g_observed_count = 0;
        g_pursuit_scanned = 0;
        for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i) {
            g_tracks[i].paused = SUSPENDED;
            g_tracks[i].slow = 0;
            g_tracks[i].seat_pending = 0;
        }
        return;
    }
    if (g_response_mode != PEO_RESPONSE_LEGACY) patrol_progress_tick(ctx, cfg);
    uint32_t interval = cfg->pursuit_tick_ms ? cfg->pursuit_tick_ms : 250U;
    if (g_pursuit_scanned && ctx->now_ms - g_pursuit_tick_ms < interval) return;
    g_pursuit_tick_ms = ctx->now_ms;
    g_pursuit_scanned = 1;
    if (g_response_mode != PEO_RESPONSE_LEGACY) {
        observe_native_pursuits(ctx, cfg);
        return;
    }
    /* 旧快照中仍可能包含本帧刚结束的案件。扫描完再归还，避免对刚释放的引用重派任务。 */
    unsigned retired = 0;
    for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i) {
        PursuitTrack *t = &g_tracks[i];
        if (peo_ref_valid(t->ref) && !update_track(ctx, cfg, t)) retired |= 1U << i;
    }
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->wanted_level || p->wanted_level < cfg->pursuit_min_stars ||
            peo_is_gang_member_slot(p->slot) ||
            !peo_law_has_incident(p->incident_id) || !peo_law_eligible(p) || find_track(p->ref) ||
            peo_law_case_closed(p->ref, p->incident_id) || !peo_ent_exists(p->ref) ||
            peo_ent_is_dead(p->ref) || peo_ped_is_fatally_injured(p->ref) ||
            peo_ped_is_cuffed(p->ref) || peo_ped_is_being_arrested(p->ref) ||
            peo_ped_incapacitated(ctx, p->ref) || peo_ped_down_recovery(ctx, p->ref)) continue;
        PeoEntityRef vehicle = {0};
        if (peo_ped_is_in_any_vehicle(p->ref)) {
            vehicle = peo_ped_get_vehicle(p->ref);
            if (driver_state(p->ref, vehicle) != DRIVER_CONFIRMED) continue;
        }
        if (!pursuit_moving(cfg, p->ref, vehicle)) continue;
        void *ptr = peo_resolve_entity_ref(&p->ref);
        if (!ptr || ptr != p->ptr || peo_entity_slot(ptr) != p->slot) continue;
        void *c4a = peo_get_c4a(p->slot);
        if (!peo_c4a_owned_by(c4a, ptr)) continue;
        int stars = peo_c4a_get_wanted_level(c4a);
        if (stars < 1 || stars < cfg->pursuit_min_stars ||
            p->incident_id != peo_c4a_get_incident_id(c4a)) continue;
        begin_pursuit(ctx, cfg, p->ref, p->slot, p->incident_id, p->pos, vehicle);
    }
    support_untracked(ctx, cfg);
    for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i)
        if (retired & (1U << i)) drop_track(&g_tracks[i]);
}
