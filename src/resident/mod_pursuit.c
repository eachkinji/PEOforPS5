/* 模块 4：按案件追捕、阶梯升星、增援及测试驾驶员生成。 */
#include "mod_pursuit.h"
#include "law_events.h"
#include "patrol_progress.h"

#define PURSUIT_MAX_TRACKS 8
#define PURSUIT_LOST_MS 15000U
#define PURSUIT_STOP_MS 15000U
#define PURSUIT_WAIT_CASE_MS 4000U
#define PURSUIT_SEAT_GRACE_MS 1500U
#define PURSUIT_DRIVE_MIN_MS 3000U
#define PURSUIT_RAISE_RETRY_MS 1000U
#define PURSUIT_RAISE_ATTEMPTS 3U
#define PURSUIT_PATROL_RADIUS 85.f
#define PURSUIT_UNCOVERED_SEC 10U

enum PursuitPause { PURSUING, SUSPENDED, LOST_CONTACT, STOPPED_IN_SIGHT };

typedef struct PursuitTrack {
    PeoEntityRef ref, escape_vehicle, escape_cop;
    PeoVec3 escape_origin;
    /* 仅测试追捕持有生成的司机和原车。嫌犯换车后不能释放新的路人车。 */
    PeoEntityRef test_vehicle;
    uint32_t test_logged_ms;
    uint32_t slot, incident, elapsed_ms, last_ms, next_dispatch_ms, lost_ms, stopped_ms;
    uint32_t last_raise_ms, step_ms, requests, escape_ms, slow_ms, seat_lost_ms;
    uint8_t paused, tier, raise_attempts, base_stars, slow, seat_pending, confirmed_driver;
} PursuitTrack;

typedef enum PursuitSpawnStage {
    TEST_IDLE, TEST_LOAD_CAR, TEST_REQUEST_DRIVER, TEST_WAIT_DRIVER, TEST_CHECK_SEAT
} PursuitSpawnStage;

typedef struct PursuitTestState {
    PursuitSpawnStage stage;
    uint32_t started_ms, stage_ms, last_seat_ms, driver_slot;
    unsigned retries, model_index, seat_attempts;
    uint64_t ped_model_key;
    PeoAsyncVehLoad veh_load;
    PeoAsyncPedSpawn spawn;
    PeoVec3 pos;
    float heading_rad;
    PeoEntityRef vehicle, driver;
} PursuitTestState;

/* 测试追捕经典逃逸车型（sultan / granger / baller2 / emperor） */
static const uint64_t g_pur_test_vehs[] = {
    0x17E47FD641C94862ULL, /* sultan */
    0x1226EFAFEE3CCE80ULL, /* granger */
    0xAC66DA55BED1EB5FULL, /* baller2 */
    0x8DB3B5E206EACA67ULL, /* emperor */
};
enum { TEST_MODEL_COUNT = sizeof(g_pur_test_vehs) / sizeof(g_pur_test_vehs[0]) };

static PursuitTrack g_tracks[PURSUIT_MAX_TRACKS];
static PursuitTestState g_test;
static PeoEntityRef g_pursuit_player;
static uint32_t g_pursuit_tick_ms;
static uint8_t g_pursuit_scanned, g_response_mode, g_assist_tried;
static uint32_t g_assist_attempt, g_observed_count;
static unsigned g_assist_cursor;

void mod_pursuit_init(void) {
    peo_memset(g_tracks, 0, sizeof(g_tracks));
    peo_memset(&g_test, 0, sizeof(g_test));
    g_pursuit_player = (PeoEntityRef){0};
    g_pursuit_scanned = g_assist_tried = g_response_mode = 0;
    g_assist_cursor = g_observed_count = 0;
    patrol_progress_reset();
}

uint32_t mod_pursuit_active_count(void) {
    /* 读档时留下的引用只等归还，不能算在活动追捕中。 */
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

static void release_test_pair(const PeoFrameCtx *ctx, PeoEntityRef driver,
                              uint32_t slot, PeoEntityRef vehicle) {
    /* SET_*_AS_NO_LONGER_NEEDED 归还脚本所有权，不删车、不清乘员任务。 */
    if (resolve_driver(ctx, driver, slot)) peo_ped_set_no_longer_needed(driver);
    if (peo_ref_valid(vehicle) && peo_ent_exists(vehicle) && peo_resolve_entity_ref(&vehicle))
        peo_veh_set_no_longer_needed(vehicle);
}

static void drop_track(const PeoFrameCtx *ctx, PursuitTrack *t) {
    if (peo_ref_valid(t->test_vehicle)) {
        peo_logf("[PursuitDispatch] 归还测试车和司机 slot=0x%X incident=0x%X elapsed=%ums",
                 t->slot, t->incident, t->elapsed_ms);
        release_test_pair(ctx, t->ref, t->slot, t->test_vehicle);
    }
    peo_memset(t, 0, sizeof(*t));
}

/* 失败时归还未交付的实体，成功时所有权已转给对应的追捕记录。 */
static void finish_test(const PeoFrameCtx *ctx, const char *message) {
    if (g_test.stage == TEST_IDLE) return;
    if (ctx && ctx->player_valid) {
        peo_async_ped_cancel(&g_test.spawn);
        peo_async_veh_release(&g_test.veh_load);
        release_test_pair(ctx, g_test.driver, g_test.driver_slot, g_test.vehicle);
        if (message) peo_hud_show_text(message);
    }
    peo_memset(&g_test, 0, sizeof(g_test));
}

void mod_pursuit_shutdown(const PeoFrameCtx *ctx) {
    /* 读档期间不能调用原生释放函数。保留请求，等有效世界恢复时由 check_player 收回。 */
    if (!ctx || !ctx->player_valid) {
        g_pursuit_player = (PeoEntityRef){0};
        return;
    }
    finish_test(ctx, NULL);
    for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i)
        if (peo_ref_valid(g_tracks[i].ref)) drop_track(ctx, &g_tracks[i]);
    mod_pursuit_init();
}

static void check_player(const PeoFrameCtx *ctx) {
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

static const PeoPedSnap *nearest_pursuer(const PeoFrameCtx *ctx, PeoVec3 pos) {
    const PeoPedSnap *nearest = NULL;
    float best = 250.f * 250.f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *c = &ctx->peds[i];
        if (!c->is_cop || c->is_dead || c->is_player || c->is_partner || c->is_cuffed ||
            c->is_being_arrested || !peo_ref_valid(c->ref) || peo_ref_equal(c->ref, ctx->player_ref) ||
            peo_ref_equal(c->ref, ctx->partner_ref)) continue;
        float d2 = peo_dist_sq(c->pos, pos);
        if (!(d2 < best) || !peo_ent_exists(c->ref) || peo_ent_is_dead(c->ref) ||
            peo_ped_is_fatally_injured(c->ref)) continue;
        nearest = c;
        best = d2;
    }
    return nearest;
}

/* PS5 使用已封装的车辆逃离坐标任务。以警员位置为参照，附近无警员时沿路巡航。
 * 只控制双向核实过的通缉司机，乘客、帮派订单和玩家车辆由各自的任务管理。 */
static void maintain_escape(const PeoFrameCtx *ctx, const PeoConfig *cfg, PursuitTrack *t,
                            PeoEntityRef vehicle) {
    if (!peo_ref_valid(vehicle) || peo_is_gang_member_slot(t->slot)) {
        /* 短暂丢失乘车标志时保留上次真正下达的驾驶命令。 */
        if (ctx->now_ms - t->escape_ms >= PURSUIT_DRIVE_MIN_MS)
            t->escape_vehicle = (PeoEntityRef){0};
        t->slow = 0;
        return;
    }
    int fresh = !peo_ref_equal(t->escape_vehicle, vehicle);
    uint32_t since = ctx->now_ms - t->escape_ms;
    if (!fresh && cfg->pursuit_escape_reissue_ms && peo_ent_speed(vehicle) < cfg->pursuit_flee_speed_min) {
        if (!t->slow) t->slow_ms = ctx->now_ms;
        t->slow = 1;
    } else t->slow = 0;
    if (!fresh && since < PURSUIT_DRIVE_MIN_MS) return;
    const PeoPedSnap *cop = nearest_pursuer(ctx, peo_ent_coords(vehicle));
    if (!fresh) {
        int acquired = cop && !peo_ref_valid(t->escape_cop);
        int moved = cop && since >= 6000U && peo_dist_sq(cop->pos, t->escape_origin) > 40.f * 40.f;
        uint32_t stall = cfg->pursuit_escape_reissue_ms;
        if (stall < 6000U) stall = 6000U;
        if (!acquired && !moved && !(t->slow && ctx->now_ms - t->slow_ms >= stall && since >= 6000U))
            return;
    }
    /* 警方接战、拘捕或订单移交都可能在前面的扫描之后发生。退让时不写入派发记录。 */
    if (!peo_task_can_issue(t->ref) || peo_is_suspect_in_arrest_session(t->slot) ||
        peo_ped_is_cuffed(t->ref) || peo_ped_is_being_arrested(t->ref) ||
        peo_ped_is_in_combat(t->ref) || peo_ped_is_shooting(t->ref) ||
        driver_state(t->ref, vehicle) != DRIVER_CONFIRMED) return;
    float speed = cfg->pursuit_escape_speed;
    if (!(speed > 0.f)) speed = 20.f;
    else if (speed < 5.f) speed = 5.f;
    else if (speed > 200.f) speed = 200.f;
    if (cop) peo_task_veh_flee_coord(t->ref, vehicle, cop->pos, speed);
    else peo_task_veh_drive_wander(t->ref, vehicle, speed, 0x003C003C);
    t->escape_vehicle = vehicle;
    t->escape_cop = cop ? cop->ref : (PeoEntityRef){0};
    if (cop) t->escape_origin = cop->pos;
    t->escape_ms = ctx->now_ms;
    t->slow = 0;
    if (cfg->debug_log)
        peo_logf("[PursuitDispatch] escape slot=0x%X cop=0x%X speed=%.1f new=%d",
                 t->slot, cop ? cop->slot : 0U, speed, fresh);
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
                                   uint32_t slot, uint32_t incident, PeoVec3 pos, PeoEntityRef vehicle,
                                   int test_driver) {
    PursuitTrack *t = find_track((PeoEntityRef){0});
    if (!t) return NULL;
    /* 测试入口会直接生成逃逸司机。搜索期间只保留原始报案和首条驾驶指令。 */
    int pursuing = peo_law_has_incident(incident) && peo_law_police_sight(ctx, ref, incident);
    if (!pursuing && !test_driver) return NULL;
    int sent = pursuing && cfg->pursuit_dispatch_initial &&
               peo_law_pursuit_dispatch(ctx, ref, pos, incident, 1);
    /* 派警可能同步换案或让司机离车。下发驾驶任务前重取状态。 */
    void *actor = resolve_driver(ctx, ref, slot);
    void *law = actor ? peo_get_c4a(slot) : NULL;
    if (!peo_c4a_owned_by(law, actor) ||
        (peo_law_has_incident(incident) && incident != peo_c4a_get_incident_id(law))) return NULL;
    int stars = peo_c4a_get_wanted_level(law);
    if ((!test_driver && (stars < 1 || stars < cfg->pursuit_min_stars)) ||
        peo_is_gang_member_slot(slot) || peo_is_suspect_in_arrest_session(slot) ||
        peo_ent_is_dead(ref) || peo_ped_is_fatally_injured(ref) ||
        peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref) ||
        (peo_ref_valid(vehicle) && driver_state(ref, vehicle) != DRIVER_CONFIRMED)) return NULL;
    *t = (PursuitTrack){.ref = ref, .slot = slot, .incident = incident, .requests = (uint32_t)sent,
                        .base_stars = stars >= 1 && stars <= 5 ? (uint8_t)stars : 0,
                        .paused = pursuing ? PURSUING : SUSPENDED,
                        .confirmed_driver = !test_driver && peo_ref_valid(vehicle),
                        .last_ms = ctx->now_ms, .next_dispatch_ms = next_dispatch_delay_ms(cfg, sent, !sent)};
    if (cfg->pursuit_escape_task) maintain_escape(ctx, cfg, t, vehicle);
    peo_logf("[PursuitDispatch] 开始追捕 slot=0x%X incident=0x%X next=%ums t=%u",
             slot, incident, t->next_dispatch_ms, ctx->now_ms);
    return t;
}

static void request_test_car(uint32_t now) {
    unsigned i = (g_test.model_index + g_test.retries) % TEST_MODEL_COUNT;
    peo_async_veh_start(&g_test.veh_load, g_pur_test_vehs[i], g_test.pos, g_test.heading_rad, now);
}

int mod_pursuit_spawn_test(const PeoFrameCtx *ctx) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ctrl() ||
        !peo_ctrl()->cfg.pursuit_enabled) return 0;
    check_player(ctx);
    if (g_test.stage != TEST_IDLE) return 0;
    uint64_t model = peo_pick_loaded_civilian_model(ctx);
    if (!model || mod_pursuit_active_count() >= PURSUIT_MAX_TRACKS) {
        peo_hud_show_text("测试追捕: 无可用平民模型或追捕已满");
        return 0;
    }
    float heading = peo_ent_heading(ctx->player_ref);
    /* 引擎的玩家朝向、道路节点和创建参数均为弧度，只有本地三角函数接收角度。 */
    if (!(heading >= -6.283186f && heading <= 6.283186f)) return 0;
    float s, c;
    peo_sincosf_deg(heading * 57.2957795f, &s, &c);
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    float dist = cfg->pursuit_test_distance;
    if (!(dist >= 6.f && dist <= 60.f)) dist = 16.f;
    PeoVec3 forward = {ctx->player_pos.x - s * dist, ctx->player_pos.y + c * dist, ctx->player_pos.z};
    PeoVec3 road;
    float road_heading;
    if (!cfg->pursuit_test_snap_road || !peo_path_closest_veh_node(forward, &road, &road_heading) ||
        !(road_heading >= -6.283186f && road_heading <= 6.283186f) ||
        !(peo_dist_sq(road, ctx->player_pos) <= 3600.0f && peo_dist_sq(road, ctx->player_pos) >= 36.0f)) {
        road = forward;
        road_heading = heading;
    }
    g_test.stage = TEST_LOAD_CAR;
    g_test.started_ms = g_test.stage_ms = ctx->now_ms;
    g_test.ped_model_key = model;
    g_test.pos = road;
    g_test.heading_rad = road_heading;
    g_test.model_index = peo_rand_u32() % TEST_MODEL_COUNT;
    request_test_car(ctx->now_ms);
    return 1;
}

static void load_test_car(const PeoFrameCtx *ctx) {
    PeoEntityRef vehicle = {0};
    int rc = peo_async_veh_poll(&g_test.veh_load, ctx->now_ms, &vehicle);
    if (!rc) return;
    /* 已入队的车可能在超时后才出现，不能再派另一辆。 */
    int submitted = g_test.veh_load.submitted || rc == 1;
    if (rc == 1 && peo_ref_valid(vehicle) && peo_ent_exists(vehicle)) {
        if (peo_veh_seat_count(vehicle) > 0 && !peo_ref_valid(peo_veh_ped_in_seat(vehicle, -1))) {
            g_test.vehicle = vehicle;
            peo_ent_set_mission(vehicle, 1);
            peo_veh_set_on_ground(vehicle);
            peo_veh_set_engine_on(vehicle, 1);
            peo_async_veh_release(&g_test.veh_load);
            g_test.stage = TEST_REQUEST_DRIVER;
            g_test.stage_ms = ctx->now_ms;
            return;
        }
        peo_veh_set_no_longer_needed(vehicle);
    }
    peo_async_veh_release(&g_test.veh_load);
    if (submitted) finish_test(ctx, "测试追捕: 未确认可用车辆");
    else if (++g_test.retries < TEST_MODEL_COUNT) request_test_car(ctx->now_ms);
    else finish_test(ctx, "测试追捕: 无法生成车辆，请到马路附近重试");
}

static void step_pursuit_test_spawn(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (g_test.stage == TEST_IDLE) return;
    uint32_t elapsed = ctx->now_ms - g_test.stage_ms;
    /* 最晚到第四款车型才成功时，仍需留出确认车辆、请求司机和入座的时间。 */
    if (ctx->now_ms - g_test.started_ms >= 70000U ||
        (g_test.stage != TEST_LOAD_CAR && elapsed >= 8000U) ||
        (g_test.stage == TEST_CHECK_SEAT && elapsed >= 1500U)) {
        finish_test(ctx, "测试追捕: 生成车辆、司机或入座超时");
        return;
    }
    if (g_test.stage == TEST_LOAD_CAR) {
        load_test_car(ctx);
        return;
    }
    PeoEntityRef vehicle = g_test.vehicle;
    if (!peo_ent_exists(vehicle) || peo_ent_is_dead(vehicle)) {
        finish_test(ctx, "测试追捕: 车辆已失效");
        return;
    }
    if (g_test.stage == TEST_REQUEST_DRIVER) {
        PeoVec3 pos = peo_ent_coords(vehicle);
        pos.x += 2.5f;
        int rc = peo_async_ped_start(&g_test.spawn, ctx, g_test.ped_model_key, pos, g_test.heading_rad, 3U, 2U);
        if (rc < 0) finish_test(ctx, "测试追捕: 无法请求司机");
        else if (rc == 1) {
            g_test.stage = TEST_WAIT_DRIVER;
            g_test.stage_ms = ctx->now_ms;
        }
        return; /* 忙时保留请求状态，下帧重新申请。 */
    }
    if (g_test.stage == TEST_WAIT_DRIVER) {
        void *ptr = NULL;
        PeoEntityRef driver = {0};
        int rc = peo_async_ped_poll(&g_test.spawn, ctx, &driver, &ptr);
        if (!rc) return;
        if (rc < 0 || !ptr || !peo_ref_valid(driver) || !peo_ent_exists(driver) ||
            peo_ref_equal(driver, ctx->player_ref) || peo_ref_equal(driver, ctx->partner_ref) ||
            peo_resolve_entity_ref(&driver) != ptr) {
            finish_test(ctx, "测试追捕: 无法确认司机身份");
            return;
        }
        g_test.driver_slot = peo_entity_slot(ptr);
        if (!g_test.driver_slot || peo_ped_is_cop_fast(ptr, driver)) {
            finish_test(ctx, "测试追捕: 司机槽位无效");
            return;
        }
        g_test.driver = driver;
        peo_ent_set_mission(driver, 1);
        g_test.stage = TEST_CHECK_SEAT;
        g_test.stage_ms = ctx->now_ms;
    }
    PeoEntityRef driver = g_test.driver;
    if (!resolve_driver(ctx, driver, g_test.driver_slot) || peo_ent_is_dead(driver) ||
        peo_ped_is_fatally_injured(driver) || peo_ped_incapacitated(ctx, driver)) {
        finish_test(ctx, "测试追捕: 司机已失效");
        return;
    }
    /* 驾驶位和司机的载具引用可能跨帧更新。单边已确认时只等回执，绝不挤走其他乘员。 */
    PeoEntityRef occupant = peo_veh_ped_in_seat(vehicle, -1);
    int in_vehicle = peo_ped_is_in_any_vehicle(driver);
    PeoEntityRef current = in_vehicle ? peo_ped_get_vehicle(driver) : (PeoEntityRef){0};
    if ((peo_ref_valid(occupant) && !peo_ref_equal(occupant, driver)) ||
        (peo_ref_valid(current) && !peo_ref_equal(current, vehicle))) {
        finish_test(ctx, "测试追捕: 驾驶位已占用");
        return;
    }
    if (!peo_ref_valid(occupant) || !peo_ref_valid(current)) {
        if (!peo_ref_valid(occupant) && !in_vehicle && g_test.seat_attempts < 3 &&
            (!g_test.seat_attempts || ctx->now_ms - g_test.last_seat_ms >= 500U) &&
            peo_veh_seat_free(vehicle, -1)) {
            peo_ped_set_into_vehicle(driver, vehicle, -1);
            g_test.last_seat_ms = ctx->now_ms;
            ++g_test.seat_attempts;
        }
        return;
    }
    PeoVec3 pos = peo_ent_coords(driver);
    int test_stars = cfg->pursuit_test_stars;
    if (test_stars < 1 || test_stars > 5) test_stars = 3;
    if (!find_track((PeoEntityRef){0}) || find_track(driver) ||
        !peo_law_report(ctx, driver, pos, PEO_CRIME_DISCHARGE_GUN, test_stars, 0)) {
        finish_test(ctx, "测试追捕: 未请求派警");
        return;
    }
    uint32_t slot = g_test.driver_slot;
    if (!resolve_driver(ctx, driver, slot)) {
        finish_test(ctx, "测试追捕: 报警后司机已离开");
        return;
    }
    if (cfg->pursuit_response_mode != PEO_RESPONSE_LEGACY) {
        /* 显式测试只让新司机起步一次，立刻将车、人交还游戏。 */
        PursuitTrack test = {.ref = driver, .slot = slot};
        maintain_escape(ctx, cfg, &test, vehicle);
        finish_test(ctx, "测试追捕: 已交给原生调度");
        return;
    }
    PursuitTrack *t = begin_pursuit(ctx, cfg, driver, slot,
                                    peo_c4a_get_incident_id(peo_get_c4a(slot)), pos, vehicle, 1);
    if (!t) {
        finish_test(ctx, "测试追捕: 司机或案件已变更");
        return;
    }
    if (!cfg->pursuit_escape_task) maintain_escape(ctx, cfg, t, vehicle);
    t->test_vehicle = vehicle;
    t->test_logged_ms = ctx->now_ms;
    g_test.vehicle = g_test.driver = (PeoEntityRef){0};
    finish_test(ctx, "测试追捕: 已生成驾车逃逸目标");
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
    if (peo_law_has_incident(t->incident) && t->incident != incident)
        return end_pursuit(ctx, t, peo_law_has_incident(incident) ? "case_changed" : "case_removed", 0);
    /* 测试司机可能先收到出警回执，下一帧才出现案件号。等待时不升星或派车。
     * 曾经绑定过的案件一旦消失，上面的代际检查立即结束追捕。 */
    if (!peo_law_has_incident(incident)) {
        t->paused = SUSPENDED;
        return ctx->now_ms - t->last_ms < PURSUIT_WAIT_CASE_MS;
    }
    t->incident = incident;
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
    if (peo_ref_valid(t->test_vehicle) && ctx->now_ms - t->test_logged_ms >= 10000U) {
        t->test_logged_ms = ctx->now_ms;
        peo_logf("[PursuitDispatch] 测试追捕 slot=0x%X incident=0x%X stars=%d driving=%d elapsed=%ums next=%ums",
                 t->slot, incident, stars, peo_ref_valid(vehicle), t->elapsed_ms, t->next_dispatch_ms);
    }
    /* 由案件模块统一判定本案目击，只有仍可见且正在逃逸才累计追捕时间。 */
    int visible = peo_law_police_sight(ctx, t->ref, incident);
    if (visible && !recovering && cfg->pursuit_escape_task && !peo_ped_is_stunned(t->ref) &&
        !peo_ped_is_ragdoll(t->ref)) {
        maintain_escape(ctx, cfg, t, vehicle);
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
        /* 只累计连续失联的采样间隔。任务保护冻结进度，恢复首帧不补算。 */
        if (t->paused == LOST_CONTACT) {
            if (delta >= PURSUIT_LOST_MS - t->lost_ms)
                return end_pursuit(ctx, t, "lost_contact",
                                   !recovering && !peo_ped_is_in_combat(t->ref) && !peo_ped_is_shooting(t->ref));
            t->lost_ms += delta;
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
        if (!sent && peo_ref_valid(t->test_vehicle))
            peo_logf("[PursuitDispatch] 跳过测试增援 slot=0x%X elapsed=%ums next=%ums",
                     t->slot, t->elapsed_ms, t->next_dispatch_ms);
    }
    return 1;
}

/* 观察所有有效案件。补援仅针对自己已确认为同一原案的目标。
 * 失败不扣轮次，同一秒只尝试一人，轮转避免坏句柄阻塞另一案。 */
static void observe_native_pursuits(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    g_observed_count = 0;
    if (ctx->ped_count <= 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) return;
    unsigned n = (unsigned)ctx->ped_count;
    int assist = cfg->pursuit_response_mode == PEO_RESPONSE_ASSISTED &&
                 cfg->law_dynamic_backup && cfg->vcpd_max_reinforce && !ctx->player_wanted_level &&
                 (!g_assist_tried || ctx->now_ms - g_assist_attempt >= 1000U);
    unsigned start = g_assist_cursor % n;
    for (unsigned i = 0; i < n; ++i) {
        unsigned k = (start + i) % n;
        const PeoPedSnap *p = &ctx->peds[k];
        if (!p->wanted_level || !peo_law_has_incident(p->incident_id) || !peo_law_eligible(p) ||
            peo_law_case_closed(p->ref, p->incident_id)) continue;
        ++g_observed_count;
        if (!assist || p->wanted_level < cfg->pursuit_min_stars ||
            !peo_law_case_owned(p->ref, p->incident_id) || !patrol_progress_allow(ctx, p) ||
            !peo_law_police_sight(ctx, p->ref, p->incident_id) || peo_ped_is_cuffed(p->ref) ||
            peo_ped_is_being_arrested(p->ref) || peo_ped_incapacitated(ctx, p->ref) ||
            peo_ped_down_recovery(ctx, p->ref) || peo_ped_is_stunned(p->ref) ||
            peo_ped_is_ragdoll(p->ref)) continue;
        g_assist_cursor = k + 1;
        g_assist_attempt = ctx->now_ms;
        g_assist_tried = 1;
        assist = 0;
        if (peo_law_pursuit_dispatch(ctx, p->ref, p->pos, p->incident_id, 0))
            peo_logf("[Patrol] supplement slot=0x%X id=0x%X t=%u", p->slot, p->incident_id, ctx->now_ms);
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
        for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i)
            if (peo_ref_valid(g_tracks[i].ref)) drop_track(ctx, &g_tracks[i]);
        g_response_mode = cfg->pursuit_response_mode;
        g_pursuit_scanned = g_assist_tried = 0;
        g_assist_cursor = g_observed_count = 0;
        patrol_progress_reset();
    }
    if (ctx->mission_suspended) {
        if (g_pursuit_scanned) patrol_progress_reset();
        g_observed_count = 0;
        finish_test(ctx, NULL);
        g_pursuit_scanned = 0;
        for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i) {
            if (peo_ref_valid(g_tracks[i].test_vehicle)) drop_track(ctx, &g_tracks[i]);
            else {
                g_tracks[i].paused = SUSPENDED;
                g_tracks[i].slow = 0;
                g_tracks[i].seat_pending = 0;
            }
        }
        return;
    }
    step_pursuit_test_spawn(ctx, cfg);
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
        begin_pursuit(ctx, cfg, p->ref, p->slot, p->incident_id, p->pos, vehicle, 0);
    }
    support_untracked(ctx, cfg);
    for (int i = 0; i < PURSUIT_MAX_TRACKS; ++i)
        if (retired & (1U << i)) drop_track(ctx, &g_tracks[i]);
}
