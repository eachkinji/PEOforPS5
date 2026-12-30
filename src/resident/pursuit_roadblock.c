/* 动态战术路障：针对 2 星及以上高速逃逸的 NPC 车辆，在逃逸方向前方路网节点异步布设
 * 警车与武装拦截警员。严格走 PS5 异步生成队列，支持安全排空与释放，绝不阻塞主线程。 */
#include "pursuit_roadblock.h"
#include "law_events.h"
#include "mod_duty.h"

#define RB_STANIER_G2     0xBF0A70C52349C98FULL
#define RB_RIOT           0x0BB9FDEFC4BDE3DBULL
#define RB_VC_PATROL      0x905A787467808668ULL
#define RB_VC_TACTICAL    0x805B0BB8D215893FULL
#define RB_WEAPON_PISTOL  0x5875B5DCU
#define RB_WEAPON_RIFLE   0x298D4E30U

#define RB_SAMPLES        8
#define RB_MAX_VEHS       2
#define RB_MAX_COPS       3
#define RB_SCAN_MS        500U
#define RB_POLL_MS        100U
#define RB_COOLDOWN_MS    35000U
#define RB_SPAWN_CAP_MS   18000U
#define RB_ACTIVE_CAP_MS  48000U
#define RB_ENGAGE_MS      2500U
#define RB_PI             3.14159265f
#define RB_TWO_PI         6.28318530f

enum RbState { RB_IDLE = 0, RB_SPAWN_VEH, RB_SPAWN_PED, RB_ACTIVE, RB_DRAIN };

typedef struct RbSample {
    PeoEntityRef driver, car;
    uint32_t slot, incident, ms;
    PeoVec3 pos;
} RbSample;

typedef struct RbUnit {
    PeoEntityRef ref;
    uint64_t model;
    uint32_t slot;
    PeoVec3 pos;
    float heading;
    uint8_t ready, halted, siren, engaged;
} RbUnit;

static struct {
    enum RbState state;
    PeoEntityRef owner, target, target_car;
    uint32_t target_slot, incident, report, started_ms, active_ms, last_poll_ms, engage_ms;
    uint32_t last_deploy_ms;
    uint8_t cooling, stars, approached, noticed;
    uint8_t want_vehs, veh_idx, want_cops, cop_idx;
    PeoVec3 center, away_dir;
    RbUnit vehs[RB_MAX_VEHS];
    RbUnit cops[RB_MAX_COPS];
    PeoAsyncVehLoad veh_req;
    PeoAsyncPedSpawn ped_req;
    RbSample samples[RB_SAMPLES];
    unsigned sample_count;
} g_rb;

static float wrap_rad(float a) {
    while (a > RB_PI) a -= RB_TWO_PI;
    while (a < -RB_PI) a += RB_TWO_PI;
    return a;
}

static int rb_unit_alive(const RbUnit *u) {
    if (!u->ready || !peo_ref_valid(u->ref) || !peo_ent_exists(u->ref) ||
        peo_ent_model(u->ref) != u->model) return 0;
    void *ptr = peo_resolve_entity_ref(&u->ref);
    return ptr && peo_entity_slot(ptr) == u->slot;
}

static int rb_claim(RbUnit *u, PeoEntityRef ref) {
    if (!peo_ref_valid(ref) || !peo_ent_exists(ref) || peo_ent_model(ref) != u->model) return 0;
    void *ptr = peo_resolve_entity_ref(&ref);
    if (!ptr) return 0;
    u->ref = ref;
    u->slot = peo_entity_slot(ptr);
    u->ready = 1;
    return 1;
}

static int rb_vacant(PeoEntityRef car) {
    for (int s = -1; s <= 2; ++s)
        if (!peo_veh_seat_free(car, s) || peo_ref_valid(peo_veh_ped_in_seat(car, s))) return 0;
    return 1;
}

static int rb_site_clear(const PeoFrameCtx *ctx, PeoVec3 pos, float r) {
    float r2 = r * r;
    for (int i = 0; i < ctx->ped_count; ++i)
        if (peo_dist_sq(ctx->peds[i].pos, pos) < r2) return 0;
    return 1;
}

static int rb_checked_driver(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef *car) {
    if (!p->in_vehicle || p->is_dead || p->is_player || p->is_partner || p->is_cop ||
        p->is_cuffed || p->is_being_arrested || !peo_ref_valid(p->ref) ||
        peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref) ||
        peo_is_gang_member_slot(p->slot) || peo_is_suspect_in_arrest_session(p->slot) ||
        !peo_law_same_target(p->ref, p->ptr, p->slot) || peo_ent_is_dead(p->ref) ||
        peo_ped_is_fatally_injured(p->ref) || peo_ped_incapacitated(ctx, p->ref) ||
        !peo_ped_is_in_any_vehicle(p->ref)) return 0;
    *car = peo_ped_get_vehicle(p->ref);
    return peo_ref_valid(*car) && peo_ent_exists(*car) && !peo_ent_is_dead(*car) &&
           peo_ref_equal(peo_veh_ped_in_seat(*car, -1), p->ref);
}

void pursuit_roadblock_init(void) {
    peo_memset(&g_rb, 0, sizeof(g_rb));
}

int pursuit_roadblock_active(void) {
    return g_rb.state != RB_IDLE;
}

static void rb_clear_state(uint32_t now_ms, int arm_cooldown) {
    uint8_t cooling = g_rb.cooling;
    uint32_t last_deploy = g_rb.last_deploy_ms;
    PeoEntityRef owner = g_rb.owner;
    if (arm_cooldown) {
        cooling = 1;
        last_deploy = now_ms;
    }
    peo_memset(&g_rb, 0, sizeof(g_rb));
    g_rb.owner = owner;
    g_rb.cooling = cooling;
    g_rb.last_deploy_ms = last_deploy;
}

/* 必须完整排空已入队的异步载具与警员请求，防止遗留未回收的任务实体。 */
static void rb_drain(const PeoFrameCtx *ctx) {
    g_rb.state = RB_DRAIN;
    if (!ctx || !ctx->player_valid || !peo_ref_valid(ctx->player_ref)) return;
    const PeoControlPage *ctrl = peo_ctrl();
    int same = peo_ref_equal(ctx->player_ref, g_rb.owner);
    int drain = same && !ctx->mission_suspended && !(ctrl && ctrl->shutdown_req);
    PeoEntityRef ref = {0};
    if (drain && g_rb.veh_req.model_key && g_rb.veh_req.submitted) {
        int rc = peo_async_veh_poll(&g_rb.veh_req, ctx->now_ms, &ref);
        if (!rc) return;
        if (rc > 0 && g_rb.veh_idx < RB_MAX_VEHS) rb_claim(&g_rb.vehs[g_rb.veh_idx], ref);
    }
    if (g_rb.veh_req.model_key) peo_async_veh_release(&g_rb.veh_req);
    if (drain && g_rb.ped_req.active && g_rb.ped_req.spawn_sent) {
        void *ptr = NULL;
        int rc = peo_async_ped_poll(&g_rb.ped_req, ctx, &ref, &ptr);
        if (!rc) return;
        if (rc > 0 && ptr && peo_resolve_entity_ref(&ref) == ptr && g_rb.cop_idx < RB_MAX_COPS)
            rb_claim(&g_rb.cops[g_rb.cop_idx], ref);
    }
    if (g_rb.ped_req.active) peo_async_ped_cancel(&g_rb.ped_req);
    for (int i = 0; i < RB_MAX_COPS; ++i) {
        RbUnit *c = &g_rb.cops[i];
        if (!same || !rb_unit_alive(c) || peo_ref_equal(c->ref, ctx->player_ref) ||
            peo_ref_equal(c->ref, ctx->partner_ref)) continue;
        peo_ped_set_no_longer_needed(c->ref);
    }
    for (int i = 0; i < RB_MAX_VEHS; ++i) {
        RbUnit *v = &g_rb.vehs[i];
        if (!same || !rb_unit_alive(v)) continue;
        if (!peo_ent_is_dead(v->ref)) {
            if (v->halted) peo_veh_stop_halt(v->ref);
            if (v->siren) peo_veh_set_siren_ai(v->ref, 0);
        }
        peo_veh_set_no_longer_needed(v->ref);
    }
    rb_clear_state(ctx->now_ms, g_rb.started_ms != 0);
}

void pursuit_roadblock_reset(const PeoFrameCtx *ctx) {
    if (g_rb.state != RB_IDLE) rb_drain(ctx);
    else if (!ctx) pursuit_roadblock_init();
    else g_rb.sample_count = 0;
}

static int rb_plan(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef car,
                   const RbSample *prev, uint32_t dt, uint32_t report_ms) {
    float dx = p->pos.x - prev->pos.x, dy = p->pos.y - prev->pos.y;
    float dist = peo_sqrtf(dx * dx + dy * dy);
    float speed = dist * 1000.f / (float)dt;
    float dz_move = p->pos.z - prev->pos.z;
    if (!(speed >= 10.f && speed <= 65.f && dz_move * dz_move <= 16.f)) return 0;
    float ux = dx / dist, uy = dy / dist;
    float lead = speed * 6.5f;
    if (lead < 120.f) lead = 120.f;
    if (lead > 200.f) lead = 200.f;
    PeoVec3 probe = {p->pos.x + ux * lead, p->pos.y + uy * lead, p->pos.z};
    PeoVec3 center;
    float heading = 0.f;
    if (!peo_path_closest_veh_node(probe, &center, &heading)) return 0;
    if (!(heading >= -RB_TWO_PI && heading <= RB_TWO_PI)) return 0;
    float dz = center.z - probe.z;
    if (dz * dz > 25.f || peo_dist_sq(center, probe) > 25.f * 25.f) return 0;
    if (peo_dist_sq(center, ctx->player_pos) < 45.f * 45.f ||
        peo_dist_sq(center, p->pos) < 75.f * 75.f) return 0;
    PeoEntityRef nearby;
    if (peo_find_police_vehicles(center, 10.f, &nearby, 1) || !rb_site_clear(ctx, center, 6.f))
        return 0;

    int heavy = p->wanted_level >= 3;
    uint64_t cop_model = heavy ? RB_VC_TACTICAL : RB_VC_PATROL;
    if (!peo_model_is_ped(cop_model)) return 0;

    float s, c;
    peo_sincosf_rad(heading, &s, &c);
    /* RAGE 坐标系前向 (-sin, cos)，右向 (cos, sin)。确保掩体后方远离来车方向。 */
    float fx = -s, fy = c;
    float to_x = center.x - p->pos.x, to_y = center.y - p->pos.y;
    if (fx * to_x + fy * to_y < 0.f) { fx = -fx; fy = -fy; }
    float rx = c, ry = s;
    float face_oncoming = wrap_rad(heading + ((fx * (-s) + fy * c > 0.f) ? RB_PI : 0.f));

    g_rb.owner = ctx->player_ref;
    g_rb.target = p->ref;
    g_rb.target_car = car;
    g_rb.target_slot = p->slot;
    g_rb.incident = p->incident_id;
    g_rb.report = report_ms;
    g_rb.stars = p->wanted_level;
    g_rb.started_ms = ctx->now_ms;
    g_rb.active_ms = 0;
    g_rb.engage_ms = 0;
    g_rb.approached = 0;
    g_rb.noticed = 0;
    g_rb.center = center;
    g_rb.away_dir = (PeoVec3){fx, fy, 0.f};
    g_rb.veh_idx = g_rb.cop_idx = 0;
    peo_memset(g_rb.vehs, 0, sizeof(g_rb.vehs));
    peo_memset(g_rb.cops, 0, sizeof(g_rb.cops));

    if (heavy) {
        g_rb.want_vehs = 2;
        g_rb.vehs[0] = (RbUnit){.model = RB_STANIER_G2,
            .pos = {center.x + rx * 2.8f, center.y + ry * 2.8f, center.z},
            .heading = wrap_rad(heading + 1.25f)};
        g_rb.vehs[1] = (RbUnit){.model = RB_RIOT,
            .pos = {center.x - rx * 2.8f, center.y - ry * 2.8f, center.z},
            .heading = wrap_rad(heading - 1.25f)};
        g_rb.want_cops = 3;
        static const float lat3[3] = {-3.2f, 3.2f, 0.f};
        for (int i = 0; i < 3; ++i) {
            g_rb.cops[i] = (RbUnit){.model = cop_model,
                .pos = {center.x + fx * 4.2f + rx * lat3[i],
                        center.y + fy * 4.2f + ry * lat3[i], center.z},
                .heading = face_oncoming};
        }
    } else {
        g_rb.want_vehs = 1;
        g_rb.vehs[0] = (RbUnit){.model = RB_STANIER_G2, .pos = center,
            .heading = wrap_rad(heading + 1.35f)};
        g_rb.want_cops = 2;
        static const float lat2[2] = {-2.6f, 2.6f};
        for (int i = 0; i < 2; ++i) {
            g_rb.cops[i] = (RbUnit){.model = cop_model,
                .pos = {center.x + fx * 4.0f + rx * lat2[i],
                        center.y + fy * 4.0f + ry * lat2[i], center.z},
                .heading = face_oncoming};
        }
    }

    peo_async_veh_start(&g_rb.veh_req, g_rb.vehs[0].model, g_rb.vehs[0].pos,
                        g_rb.vehs[0].heading, ctx->now_ms);
    if (!g_rb.veh_req.model_key) {
        rb_clear_state(ctx->now_ms, 0);
        return 0;
    }
    g_rb.state = RB_SPAWN_VEH;
    peo_logf("[Roadblock] start id=0x%X slot=0x%X stars=%u vehs=%u cops=%u pos=(%.1f,%.1f,%.1f) t=%u",
             p->incident_id, p->slot, (unsigned)p->wanted_level,
             (unsigned)g_rb.want_vehs, (unsigned)g_rb.want_cops,
             (double)center.x, (double)center.y, (double)center.z, ctx->now_ms);
    return 1;
}

static int rb_step_veh(const PeoFrameCtx *ctx) {
    if (ctx->now_ms - g_rb.started_ms >= RB_SPAWN_CAP_MS) return 0;
    RbUnit *v = &g_rb.vehs[g_rb.veh_idx];
    PeoEntityRef ref = {0};
    int rc = peo_async_veh_poll(&g_rb.veh_req, ctx->now_ms, &ref);
    if (!rc) return 1;
    peo_async_veh_release(&g_rb.veh_req);
    if (rc < 0 || !rb_claim(v, ref) || peo_ent_is_dead(ref) || !rb_vacant(ref)) return 0;
    void *ptr = peo_resolve_entity_ref(&ref);
    if (!ptr) return 0;
    if (!peo_veh_is_police_ptr(ptr, ref)) {
        if (v->model != RB_STANIER_G2) return 0;
        peo_veh_delete(ref);
        v->ref = (PeoEntityRef){0};
        v->slot = 0;
        v->ready = 0;
        v->model = RB_RIOT;
        peo_async_veh_start(&g_rb.veh_req, RB_RIOT, v->pos, v->heading, ctx->now_ms);
        return !!g_rb.veh_req.model_key;
    }
    peo_ent_set_mission(ref, 1);
    peo_veh_set_on_ground(ref);
    peo_veh_set_doors_locked(ref, 1);
    peo_veh_set_siren_ai(ref, 1);
    peo_veh_halt(ref, 1.f, 35);
    v->siren = 1;
    v->halted = 1;
    ++g_rb.veh_idx;
    if (g_rb.veh_idx < g_rb.want_vehs) {
        RbUnit *next = &g_rb.vehs[g_rb.veh_idx];
        peo_async_veh_start(&g_rb.veh_req, next->model, next->pos, next->heading, ctx->now_ms);
        return !!g_rb.veh_req.model_key;
    }
    g_rb.state = RB_SPAWN_PED;
    return 1;
}

static int rb_step_ped(const PeoFrameCtx *ctx) {
    if (ctx->now_ms - g_rb.started_ms >= RB_SPAWN_CAP_MS) return 0;
    RbUnit *c = &g_rb.cops[g_rb.cop_idx];
    if (!g_rb.ped_req.active) {
        if (!rb_site_clear(ctx, c->pos, 1.0f)) {
            /* 位置被临时占用则跳过此人进入活跃阶段，不强行重叠生成。 */
            ++g_rb.cop_idx;
            if (g_rb.cop_idx >= g_rb.want_cops) {
                g_rb.state = RB_ACTIVE;
                g_rb.active_ms = ctx->now_ms;
            }
            return 1;
        }
        int rc = peo_async_ped_start(&g_rb.ped_req, ctx, c->model, c->pos, c->heading,
                                     PEO_DUTY_BUDDY_TAG, 0);
        return rc >= 0;
    }
    PeoEntityRef ref = {0};
    void *ptr = NULL;
    int rc = peo_async_ped_poll(&g_rb.ped_req, ctx, &ref, &ptr);
    if (!rc) return 1;
    if (rc < 0 || !ptr || !peo_ref_valid(ref) || peo_resolve_entity_ref(&ref) != ptr ||
        peo_ref_equal(ref, ctx->player_ref) || peo_ref_equal(ref, ctx->partner_ref) ||
        !rb_claim(c, ref) || peo_ent_is_dead(ref) || !peo_ped_is_cop_fast(ptr, ref)) {
        /* 单名路障警员失败不影响已落地的警车与队友。 */
        ++g_rb.cop_idx;
    } else {
        peo_ent_set_mission(ref, 1);
        int heavy = g_rb.stars >= 3;
        uint32_t wep = heavy ? RB_WEAPON_RIFLE : RB_WEAPON_PISTOL;
        peo_ped_set_armour(ref, heavy ? 100 : 50);
        if (!peo_ped_has_weapon(ref, wep)) peo_weapon_give_finite(ref, wep, heavy ? 120 : 48);
        peo_ped_set_flee_attr(ref, 0x7FF, 0);
        peo_ped_set_combat_ability(ref, 2);
        peo_ped_set_accuracy(ref, 65);
        if (peo_task_can_issue(ref)) peo_task_stand_still(ref, 15000);
        ++g_rb.cop_idx;
    }
    if (g_rb.cop_idx >= g_rb.want_cops) {
        g_rb.state = RB_ACTIVE;
        g_rb.active_ms = ctx->now_ms;
        if (ctx->player_on_duty && !g_rb.noticed) {
            g_rb.noticed = 1;
            peo_hud_try_notice(peo_language_chinese() ?
                               "前方道路已部署警用路障" : "Police roadblock deployed ahead");
        }
        peo_logf("[Roadblock] active id=0x%X slot=0x%X t=%u", g_rb.incident, g_rb.target_slot, ctx->now_ms);
    }
    return 1;
}

static int rb_step_active(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    uint32_t now = ctx->now_ms;
    if (now - g_rb.active_ms >= RB_ACTIVE_CAP_MS) return 0;
    const PeoPedSnap *p = NULL;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cand = &ctx->peds[i];
        if (cand->slot == g_rb.target_slot && peo_ref_equal(cand->ref, g_rb.target)) {
            p = cand;
            break;
        }
    }
    PeoLawResponse call;
    if (!p || !p->wanted_level || p->is_dead || p->is_cuffed || p->is_being_arrested ||
        p->incident_id != g_rb.incident || peo_is_suspect_in_arrest_session(p->slot) ||
        !peo_law_case_owned(p->ref, p->incident_id) || peo_law_case_closed(p->ref, p->incident_id) ||
        !peo_law_response(p, &call) || call.reported_ms != g_rb.report) return 0;

    int visible = call.visible && peo_law_police_sight(ctx, p->ref, p->incident_id);
    PeoVec3 ref_pos = visible ? p->pos : call.pos;
    float d2 = peo_dist_sq(ref_pos, g_rb.center);
    if (d2 <= 45.f * 45.f) g_rb.approached = 1;
    if (d2 > 250.f * 250.f) return 0;
    if (g_rb.approached && d2 > 90.f * 90.f) {
        float dot = (ref_pos.x - g_rb.center.x) * g_rb.away_dir.x +
                    (ref_pos.y - g_rb.center.y) * g_rb.away_dir.y;
        if (dot > 35.f) return 0; /* 嫌犯已冲过路障远去，安全撤除并准备下一道防线 */
    }
    if (!visible || d2 > 75.f * 75.f || now - g_rb.engage_ms < RB_ENGAGE_MS) return 1;
    g_rb.engage_ms = now;
    int alive_cops = 0;
    for (int i = 0; i < g_rb.want_cops; ++i) {
        RbUnit *c = &g_rb.cops[i];
        if (!rb_unit_alive(c) || peo_ent_is_dead(c->ref) ||
            peo_is_cop_in_arrest_session(c->slot)) continue;
        ++alive_cops;
        if (peo_ped_in_combat_with(c->ref, p->ref)) continue;
        if (!peo_task_can_issue(c->ref)) continue;
        if (!p->in_vehicle && d2 > 45.f * 45.f) {
            peo_task_go_to_entity(c->ref, p->ref, 8000, 15.f, 3.0f);
        } else {
            peo_ped_register_target(c->ref, p->ref);
            peo_task_combat_ped(c->ref, p->ref);
        }
        c->engaged = 1;
    }
    if (!alive_cops && cfg->debug_log)
        peo_logf("[Roadblock] officers_down id=0x%X t=%u", g_rb.incident, now);
    return alive_cops > 0 || !g_rb.approached;
}

void pursuit_roadblock_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!ctx || !cfg || !ctx->player_valid || !peo_ref_valid(ctx->player_ref) ||
        ctx->mission_suspended || ctx->player_wanted_level || !cfg->pursuit_enabled ||
        !cfg->pursuit_roadblock_enabled || !cfg->vcpd_max_reinforce ||
        (cfg->pursuit_response_mode != PEO_RESPONSE_ASSISTED &&
         cfg->pursuit_response_mode != PEO_RESPONSE_LEGACY) ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        if (g_rb.state != RB_IDLE) rb_drain(ctx);
        else g_rb.sample_count = 0;
        return;
    }
    if (ctx->duty_handoff && peo_ref_valid(g_rb.owner)) {
        g_rb.owner = ctx->player_ref;
    }
    if (peo_ref_valid(g_rb.owner) && !peo_ref_equal(g_rb.owner, ctx->player_ref)) {
        rb_drain(ctx);
        g_rb.owner = ctx->player_ref;
        g_rb.cooling = 0;
    }
    if (g_rb.state == RB_DRAIN) {
        rb_drain(ctx);
        return;
    }
    if (g_rb.state != RB_IDLE) {
        if (ctx->now_ms - g_rb.last_poll_ms < RB_POLL_MS) return;
        g_rb.last_poll_ms = ctx->now_ms;
        int ok = g_rb.state == RB_SPAWN_VEH ? rb_step_veh(ctx) :
                 g_rb.state == RB_SPAWN_PED ? rb_step_ped(ctx) :
                 rb_step_active(ctx, cfg);
        if (!ok) rb_drain(ctx);
        return;
    }
    if (g_rb.cooling && ctx->now_ms - g_rb.last_deploy_ms >= RB_COOLDOWN_MS) g_rb.cooling = 0;
    if (g_rb.cooling) { g_rb.sample_count = 0; return; }
    if (ctx->now_ms - g_rb.last_poll_ms < RB_SCAN_MS) return;
    g_rb.last_poll_ms = ctx->now_ms;

    RbSample curr[RB_SAMPLES];
    unsigned n = 0;
    PeoEntityRef duty_primary = ctx->player_on_duty ? mod_duty_subject() : (PeoEntityRef){0};
    int best_idx = -1, best_prev = -1, best_score = -1;
    uint32_t best_report = 0;
    const PeoPedSnap *best_ped = NULL;

    for (int i = 0; i < ctx->ped_count && n < RB_SAMPLES; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        PeoEntityRef car;
        PeoLawResponse call;
        if (p->wanted_level < 2 || !p->in_vehicle || !peo_law_has_incident(p->incident_id) ||
            !peo_law_case_owned(p->ref, p->incident_id) || peo_law_case_closed(p->ref, p->incident_id) ||
            !peo_law_response(p, &call) || !call.visible ||
            !peo_law_police_sight(ctx, p->ref, p->incident_id) ||
            !rb_checked_driver(ctx, p, &car)) continue;
        unsigned idx = n++;
        curr[idx] = (RbSample){p->ref, car, p->slot, p->incident_id, ctx->now_ms, p->pos};
        for (unsigned j = 0; j < g_rb.sample_count; ++j) {
            const RbSample *prev = &g_rb.samples[j];
            if (prev->slot != p->slot || prev->incident != p->incident_id ||
                !peo_ref_equal(prev->driver, p->ref) || !peo_ref_equal(prev->car, car)) continue;
            uint32_t dt = ctx->now_ms - prev->ms;
            if (dt < 400U || dt > 1500U) break;
            int score = (int)p->wanted_level * 10 + (peo_ref_equal(p->ref, duty_primary) ? 100 : 0);
            if (score > best_score) {
                best_score = score;
                best_idx = (int)idx;
                best_prev = (int)j;
                best_report = call.reported_ms;
                best_ped = p;
            }
            break;
        }
    }
    if (best_idx >= 0 && best_ped) {
        uint32_t dt = ctx->now_ms - g_rb.samples[best_prev].ms;
        if (rb_plan(ctx, best_ped, curr[best_idx].car, &g_rb.samples[best_prev], dt, best_report)) {
            g_rb.sample_count = 0;
            return;
        }
    }
    g_rb.sample_count = n;
    for (unsigned i = 0; i < n; ++i) g_rb.samples[i] = curr[i];
}
