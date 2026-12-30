/* 只接收异步队列核实的新实体。搭档有自己的命令冷却，原生交战、拦截和拘捕优先。 */
#include "duty_fleet.h"
#include "duty_shift_types.h"
#include "mod_duty.h"
#include "peo_duty_account.h"
#include "peo_duty_text.h"
#include "crime_evidence.h"
#include "duty_dispatch.h"
#include "duty_field.h"
#include "law_events.h"
#include "police_assignment.h"

/* 与 camera_pool.h、bodycam_badges.h 使用同一版模型键。车型本身不保证警用涂装。 */
#define STANIER_G2  0xBF0A70C52349C98FULL
#define RIOT        0x0BB9FDEFC4BDE3DBULL
#define VC_PATROL   0x905A787467808668ULL
#define VC_TACTICAL 0x805B0BB8D215893FULL

static const uint64_t officers[3][2] = {
    {VC_PATROL, VC_TACTICAL},
    {0xb626fc185e068812ULL, 0x228c23c0ed1ed974ULL},
    {0x291d791ac94a7815ULL, 0x47f2958a688e9b31ULL}
};

typedef struct DutyUnit {
    PeoEntityRef ref;
    uint64_t model;
    uint32_t slot;
    int state;
    uint8_t adopted;
} DutyUnit;

typedef struct GarageSearch {
    PeoVec3 origin;
    uint32_t started_ms, checked_ms;
    unsigned batch, no_road, invalid, occupied;
} GarageSearch;

enum BuddyOrder { WALK, BOARD, LEAVE, COVER };
static struct {
    PeoEntityRef player;
    int role, deferred;
    DutyUnit car, buddy;
    GarageSearch garage;
    PeoAsyncVehLoad vehicle;
    PeoAsyncPedSpawn recruit;
    uint32_t requested_ms, checked_ms, recruit_try_ms;
    PeoEntityRef ride, last_target;
    enum BuddyOrder last_order;
    uint32_t ordered_ms, retry_ms;
    uint8_t auto_partner_pending;
} fleet;

/* A late return can belong to the previous shift. Its queue owns the model
 * requested at the time. Keep this shift's preference outside that queue. */
static struct {
    PeoEntityRef player;
    int car;
} fleet_plan;

void duty_fleet_plan(const PeoFrameCtx *ctx, int car) {
    if (!ctx || !ctx->player_valid || !ctx->player_on_duty || ctx->mission_suspended ||
        !peo_ref_valid(ctx->player_ref) || (unsigned)car >= DUTY_CAR_PLANS) return;
    fleet_plan.player = ctx->player_ref;
    fleet_plan.car = car;
}

/* Weapon delivery is asynchronous and independent of car/buddy requests.
 * A receipt belongs to the exact actor who confirmed the purchase. */
typedef struct {
    PeoEntityRef player;
    const void *owner;
    const PeoDutySupply *item;
    uint32_t slot, started_ms, checked_ms;
} SupplyOrder;
static SupplyOrder purchase;

int duty_fleet_car(void) { return fleet.car.state; }
int duty_fleet_buddy(void) { return fleet.buddy.state; }

static int available(const PeoFrameCtx *ctx, int role) {
    return ctx && ctx->player_valid && peo_ref_valid(ctx->player_ref) && !ctx->mission_suspended &&
           !ctx->player_wanted_level && (role == DUTY_ROLE_PATROL || role == DUTY_ROLE_SWAT);
}

/* Explicit station issue only. Never replace existing items, set infinite
 * ammo, or try to delete personal inventory at the end of a shift. */
int duty_fleet_equip(const PeoFrameCtx *ctx, int role) {
    if (!available(ctx, role) || !ctx->player_on_duty || purchase.item ||
        peo_ped_is_in_any_vehicle(ctx->player_ref) || peo_ent_is_dead(ctx->player_ref)) return 0;
    uint32_t item = role == DUTY_ROLE_SWAT ? 0x298D4E30U : 0x5875B5DCU;
    if (peo_ped_has_weapon(ctx->player_ref, item)) {
        peo_hud_try_notice(peo_language_chinese() ? "已持有本警种配枪" : "Service weapon already owned");
        return 0;
    }
    return peo_weapon_give_finite(ctx->player_ref, item, role == DUTY_ROLE_SWAT ? 120 : 48);
}

int duty_fleet_buy(const PeoFrameCtx *ctx, int role) {
    const PeoDutySupply *item = peo_duty_supply(role);
    PeoControlPage *ctrl = peo_ctrl();
    if (!item || !ctrl || ctrl->shutdown_req || !available(ctx, role) ||
        !ctx->player_on_duty || !ctx->player_ptr || purchase.item ||
        !peo_ent_exists(ctx->player_ref) || peo_ped_is_in_any_vehicle(ctx->player_ref) ||
        peo_ent_is_dead(ctx->player_ref) ||
        peo_resolve_entity_ref(&ctx->player_ref) != ctx->player_ptr) return 0;
    uint32_t slot = peo_entity_slot(ctx->player_ptr);
    if (!slot) return 0;
    if (ctrl->career.pay < item->price) {
        peo_hud_try_notice(peo_language_chinese() ? "执勤余额不足" : "Insufficient duty funds");
        return 0;
    }
    if (peo_ped_has_weapon(ctx->player_ref, item->weapon)) {
        peo_hud_try_notice(peo_language_chinese() ? "已有此装备，未扣款" : "Already owned. No charge.");
        return 0;
    }
    if (!peo_weapon_give_finite(ctx->player_ref, item->weapon, item->rounds)) return 0;
    purchase = (SupplyOrder){ctx->player_ref, ctx->player_ptr, item, slot, ctx->now_ms, ctx->now_ms};
    peo_hud_try_notice(peo_language_chinese() ? "等待装备入包，暂未扣款" : "Awaiting delivery. No charge yet.");
    return 1;
}

static void verify_delivery(const PeoFrameCtx *ctx) {
    const PeoDutySupply *item = purchase.item;
    if (!item) return;
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctrl || ctrl->shutdown_req || !ctx->player_valid || ctx->mission_suspended ||
        ctx->player_ptr != purchase.owner || !peo_ref_equal(purchase.player, ctx->player_ref)) {
        purchase = (SupplyOrder){0};
        return;
    }
    if (ctx->now_ms - purchase.checked_ms < 200U) return;
    purchase.checked_ms = ctx->now_ms;
    if (ctx->now_ms - purchase.started_ms > 5000U || !peo_ent_exists(purchase.player) ||
        peo_resolve_entity_ref(&purchase.player) != purchase.owner || peo_entity_slot(ctx->player_ptr) != purchase.slot ||
        peo_ent_is_dead(purchase.player) ||
        ctrl->career.pay < item->price) {
        purchase = (SupplyOrder){0};
        peo_hud_try_notice(peo_language_chinese() ? "装备未确认，未扣款" : "Delivery unconfirmed. No charge.");
        return;
    }
    if (!peo_ped_has_weapon(purchase.player, item->weapon)) return;
    purchase = (SupplyOrder){0};
    ctrl->career.pay -= item->price;
    static char notice[96];
    peo_snprintf(notice, sizeof(notice), peo_language_chinese() ? "%s 已入包  -$%d  余额 $%d" :
                 "%s received  -$%d  Balance $%d", item->name, item->price, ctrl->career.pay);
    peo_hud_try_notice(notice);
}

void duty_fleet_refs(PeoFrameCtx *ctx) {
    if (!ctx) return;
    int same = !fleet.deferred && available(ctx, fleet.role) && peo_ref_equal(ctx->player_ref, fleet.player);
    ctx->duty_car = same ? fleet.car.ref : (PeoEntityRef){0};
    ctx->duty_buddy = same ? fleet.buddy.ref : (PeoEntityRef){0};
}

static int current(const DutyUnit *unit) {
    if (!unit->slot || !peo_ref_valid(unit->ref) || !peo_ent_exists(unit->ref) ||
        peo_ent_model(unit->ref) != unit->model) return 0;
    void *ptr = peo_resolve_entity_ref(&unit->ref);
    return ptr && peo_entity_slot(ptr) == unit->slot;
}

/* 不清任务、不赶乘客、不删已交付的车。交回原生管理允许正在进行的追捕或押送继续。 */
static void release_unit(DutyUnit *unit, const PeoFrameCtx *ctx) {
    if (peo_ref_equal(fleet.player, ctx->player_ref) && current(unit) &&
        !peo_ref_equal(unit->ref, ctx->player_ref) && !peo_ref_equal(unit->ref, ctx->partner_ref)) {
        if (unit == &fleet.car) peo_veh_set_no_longer_needed(unit->ref);
        else if (!unit->adopted) peo_ped_set_no_longer_needed(unit->ref);
    }
    *unit = (DutyUnit){0};
}

static void collect_car(const PeoFrameCtx *ctx);
static void collect_buddy(const PeoFrameCtx *ctx);

static void drain_fleet(const PeoFrameCtx *ctx) {
    verify_delivery(ctx);
    if (!peo_ref_valid(fleet.player)) return;
    if (!ctx || !ctx->player_valid || !peo_ref_valid(ctx->player_ref)) {
        /* 读档时不触碰引擎。不能丢弃被异步队列引用的加载对象。 */
        fleet.deferred = 1;
        if (fleet.car.state) fleet.car.state = DUTY_UNIT_RETURNING;
        if (fleet.buddy.state) fleet.buddy.state = DUTY_UNIT_RETURNING;
        return;
    }
    /* 正常下班也要接收已提交的结果。只收尾，不触发新请求或给迟到的搭档配枪。
     * 任务保护、换人或卸载时不跨世界继续轮询。 */
    const PeoControlPage *ctrl = peo_ctrl();
    int drain = peo_ref_equal(fleet.player, ctx->player_ref) && !ctx->mission_suspended &&
                !(ctrl && ctrl->shutdown_req);
    if (drain && fleet.vehicle.submitted) {
        fleet.car.state = DUTY_UNIT_RETURNING;
        collect_car(ctx);
    } else {
        peo_async_veh_release(&fleet.vehicle);
        release_unit(&fleet.car, ctx);
    }
    if (drain && fleet.recruit.active && fleet.recruit.spawn_sent) {
        fleet.buddy.state = DUTY_UNIT_RETURNING;
        collect_buddy(ctx);
    } else {
        peo_async_ped_cancel(&fleet.recruit);
        release_unit(&fleet.buddy, ctx);
    }
    if (fleet.vehicle.model_key || fleet.recruit.active) fleet.deferred = 1;
    else peo_memset(&fleet, 0, sizeof(fleet));
}

void duty_fleet_reset(const PeoFrameCtx *ctx) {
    peo_memset(&fleet_plan, 0, sizeof(fleet_plan));
    drain_fleet(ctx);
}

static int site_clear(const PeoFrameCtx *ctx, PeoVec3 pos, float radius) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->ptr && peo_dist_sq(pos, p->pos) < radius * radius) return 0;
    }
    return 1;
}

/* 警局门口可能只有侧街。每批最多四次道路查询，查不到时从近到远换方向。
 * 只允许重新选址，不在提交车辆后重发。申请点固定，避免跟着离开的玩家追车。 */
static void find_parking(const PeoFrameCtx *ctx) {
    static const int8_t offsets[][2] = {
        {0,12},{0,-12},{12,0},{-12,0},
        {16,16},{-16,16},{16,-16},{-16,-16},
        {0,32},{0,-32},{32,0},{-32,0},
        {30,30},{-30,30},{30,-30},{-30,-30},
        {0,52},{0,-52},{52,0},{-52,0}
    };
    GarageSearch *g = &fleet.garage;
    if (ctx->now_ms - g->started_ms >= 3000U || peo_dist_sq(g->origin,ctx->player_pos) > 30.f*30.f) {
        peo_logf("[Garage] no site batches=%u noRoad=%u invalid=%u occupied=%u moved=%.1f",
                 g->batch, g->no_road, g->invalid, g->occupied, peo_dist(g->origin,ctx->player_pos));
        fleet.car = (DutyUnit){0};
        peo_hud_try_notice(peo_language_chinese() ? "未找到空车位，请靠近路边重新领车" :
                           "No parking spot. Try again near a road.");
        return;
    }
    if (g->batch && ctx->now_ms - g->checked_ms < 250U) return;
    g->checked_ms = ctx->now_ms;
    unsigned first = (4U * g->batch++) % (sizeof(offsets)/sizeof(offsets[0]));
    float best = 65.f * 65.f, heading = 0.f;
    PeoVec3 selected = {0};
    for (unsigned i = first; i < first + 4; ++i) {
        PeoVec3 probe = g->origin, node;
        probe.x += offsets[i][0];
        probe.y += offsets[i][1];
        float angle;
        PeoEntityRef parked;
        if (!peo_path_closest_veh_node(probe, &node, &angle)) {
            ++g->no_road;
            continue;
        }
        float d = peo_dist_sq(ctx->player_pos,node);
        if (!(angle >= -6.283186f && angle <= 6.283186f &&
              node.z >= probe.z - 4.f && node.z <= probe.z + 4.f &&
              d >= 64.f && d < 65.f * 65.f && peo_dist_sq(probe,node) <= 24.f * 24.f)) {
            ++g->invalid;
            continue;
        }
        if (d >= best) continue;
        if (!site_clear(ctx, node, 4.f) || peo_find_police_vehicles(node, 5.f, &parked, 1)) {
            ++g->occupied;
            continue;
        }
        selected = node;
        best = d;
        heading = angle;
    }
    if (best >= 65.f * 65.f) return;
    peo_async_veh_start(&fleet.vehicle, fleet.car.model, selected, heading, ctx->now_ms);
    if (!fleet.vehicle.model_key) {
        peo_logf("[Garage] start failed model=0x%llx", (unsigned long long)fleet.car.model);
        fleet.car = (DutyUnit){0};
        peo_hud_try_notice(peo_language_chinese() ? "警车加载失败" : "Vehicle load failed");
        return;
    }
    peo_logf("[Garage] loading model=0x%llx batch=%u pos=(%.1f,%.1f,%.1f)",
             (unsigned long long)fleet.car.model, g->batch, selected.x, selected.y, selected.z);
}

static void request_car(const PeoFrameCtx *ctx, uint64_t model) {
    fleet.car = (DutyUnit){.model = model, .state = DUTY_UNIT_PENDING};
    fleet.garage = (GarageSearch){.origin=ctx->player_pos, .started_ms=ctx->now_ms};
    find_parking(ctx);
}

static void car_ready(const PeoFrameCtx *ctx, const DutyUnit *u) {
    static char notice[96];
    PeoVec3 pos = peo_ent_coords(u->ref);
    int en = !peo_language_chinese();
    int direction = duty_direction(ctx->player_pos,pos);
    float distance = peo_dist(ctx->player_pos,pos);
    peo_logf("[Garage] ready slot=0x%X model=0x%llx distance=%.1f", u->slot,
             (unsigned long long)u->model, distance);
    peo_snprintf(notice, sizeof(notice), en ? "Patrol car ready  %s %.0f m" : "警车已就绪  %s方 %.0f 米",
                 duty_bearing_text[direction][en], distance);
    peo_hud_try_notice(notice);
}

static int vacant(PeoEntityRef car) {
    int n = peo_veh_seat_count(car);
    if (n < 2 || n > 16) return 0;
    for (int seat = -1; seat < n - 1; ++seat)
        if (!peo_veh_seat_free(car, seat) || peo_ref_valid(peo_veh_ped_in_seat(car, seat))) return 0;
    return 1;
}

static void collect_car(const PeoFrameCtx *ctx) {
    DutyUnit *u = &fleet.car;
    /* 模型加载时行人可能走进车位。仅在尚未提交时让出位置，不碰在途车辆。 */
    if (!fleet.vehicle.submitted && u->state == DUTY_UNIT_PENDING &&
        (peo_dist_sq(fleet.vehicle.pos, ctx->player_pos) < 64.f || !site_clear(ctx, fleet.vehicle.pos, 4.f))) {
        ++fleet.garage.occupied;
        peo_async_veh_release(&fleet.vehicle);
        find_parking(ctx);
        return;
    }
    PeoEntityRef ref = {0};
    int rc = peo_async_veh_poll(&fleet.vehicle, ctx->now_ms, &ref);
    if (!rc) return;
    int submitted = fleet.vehicle.submitted;
    peo_async_veh_release(&fleet.vehicle);
    int cancel = u->state == DUTY_UNIT_RETURNING;
    if (rc > 0 && peo_ref_valid(ref) && peo_ent_exists(ref) && peo_ent_model(ref) == u->model) {
        void *ptr = peo_resolve_entity_ref(&ref);
        u->ref = ref;
        u->slot = ptr ? peo_entity_slot(ptr) : 0;
        if (!cancel && current(u) && !peo_ent_is_dead(ref) && vacant(ref)) {
            int police = peo_veh_is_police_ptr(ptr, ref);
            if (police && current(u) && vacant(ref)) {
                peo_ent_set_mission(ref, 1);
                peo_veh_set_on_ground(ref);
                peo_veh_set_doors_locked(ref, 1);
                u->state = DUTY_UNIT_READY;
                car_ready(ctx, u);
                return;
            }
            /* 只处理刚确认、未交付、仍空置的民用变体。拒绝或超时的请求禁止补发。 */
            if (!police && current(u) && vacant(ref)) {
                int fallback = u->model == STANIER_G2;
                peo_logf("[Garage] civilian model=0x%llx fallback=%d", (unsigned long long)u->model, fallback);
                peo_veh_delete(ref);
                *u = (DutyUnit){0};
                if (fallback) {
                    request_car(ctx, RIOT);
                    return;
                }
            }
        }
    }
    peo_logf("[Garage] %s rc=%d submitted=%d slot=0x%X", cancel ? "returned" : "failed", rc, submitted, u->slot);
    release_unit(u, ctx);
    if (!cancel) peo_hud_try_notice(!submitted ?
        (peo_language_chinese() ? "警车未入队，请稍后重试" : "Vehicle queue unavailable. Try again later.") :
        (peo_language_chinese() ? "未确认空置警车，请稍后重试" : "No empty police vehicle confirmed. Try again later."));
}

static int start_recruit(const PeoFrameCtx *ctx) {
    fleet.recruit_try_ms = ctx->now_ms;
    float heading = peo_ent_heading(ctx->player_ref), s, c;
    if (!(heading >= -6.283186f && heading <= 6.283186f) || peo_ent_speed(ctx->player_ref) > 1.5f)
        return -1;
    peo_sincosf_rad(heading, &s, &c);
    float offset = peo_ped_is_in_any_vehicle(ctx->player_ref) ? 3.5f : 2.f;
    for (int side = 1; side >= -1; side -= 2) {
        PeoVec3 pos = ctx->player_pos;
        pos.x += side * c * offset;
        pos.y += side * s * offset;
        if (site_clear(ctx, pos, 1.2f))
            return peo_async_ped_start(&fleet.recruit, ctx, fleet.buddy.model, pos, heading,
                                       PEO_DUTY_BUDDY_TAG, 0);
    }
    return -1;
}

static void collect_buddy(const PeoFrameCtx *ctx) {
    DutyUnit *u = &fleet.buddy;
    int cancel = u->state == DUTY_UNIT_RETURNING;
    if (!fleet.recruit.active) {
        if (!cancel && ctx->now_ms - fleet.requested_ms < 2500U &&
            (ctx->now_ms - fleet.recruit_try_ms < 250U || start_recruit(ctx) >= 0)) return;
    } else {
        PeoEntityRef ref = {0};
        void *ptr = NULL;
        int rc = peo_async_ped_poll(&fleet.recruit, ctx, &ref, &ptr);
        if (!rc) return;
        if (rc > 0 && ptr && peo_ref_valid(ref) && !peo_ref_equal(ref, ctx->player_ref) &&
            !peo_ref_equal(ref, ctx->partner_ref) && peo_resolve_entity_ref(&ref) == ptr) {
            u->ref = ref;
            u->slot = peo_entity_slot(ptr);
            if (!cancel && current(u) && !peo_ent_is_dead(ref) && peo_ped_is_cop_fast(ptr, ref)) {
                int tactical = fleet.role == DUTY_ROLE_SWAT;
                uint32_t weapon = tactical ? 0x298D4E30U : 0x5875B5DCU; /* Duke 556 / K17 */
                peo_ent_set_mission(ref, 1);
                peo_ped_set_armour(ref, tactical ? 100 : 50);
                if (!peo_ped_has_weapon(ref, weapon))
                    peo_weapon_give_finite(ref, weapon, tactical ? 120 : 48);
                fleet.ride = fleet.last_target = (PeoEntityRef){0};
                u->state = DUTY_UNIT_READY;
                return;
            }
        }
    }
    release_unit(u, ctx);
    if (!cancel) peo_hud_try_notice(peo_language_chinese() ? "暂时无法派出搭档" : "Partner unavailable");
}

static const PeoPedSnap *sample(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (peo_ref_equal(p->ref, ref) && p->ptr && p->slot && !p->is_dead &&
            !p->is_player && !p->is_partner && !p->is_cuffed && !p->is_being_arrested &&
            peo_ped_snapshot_current(p)) return p;
    }
    return NULL;
}

#include "duty_backup.h"

static int may_order(uint32_t now, enum BuddyOrder order, PeoEntityRef target, uint32_t retry) {
    if (peo_ref_valid(fleet.last_target)) {
        int same = fleet.last_order == order && peo_ref_equal(fleet.last_target, target);
        if (now - fleet.ordered_ms < (same ? fleet.retry_ms : 500U)) return 0;
    }
    if (!peo_task_can_issue(fleet.buddy.ref)) return 0;
    fleet.ordered_ms = now;
    fleet.retry_ms = retry;
    fleet.last_target = target;
    fleet.last_order = order;
    return 1;
}

static void accompany(const PeoFrameCtx *ctx, PeoEntityRef suspect) {
    PeoEntityRef cop = fleet.buddy.ref, player = ctx->player_ref;
    const PeoPedSnap *b = sample(ctx, cop);
    if (!b || b->slot != fleet.buddy.slot || b->wanted_level ||
        peo_law_has_incident(b->incident_id) || peo_ref_valid(police_assignment_target(cop)) ||
        !crime_evidence_officer(ctx, b) || peo_ped_is_in_combat(cop) ||
        peo_ped_is_shooting(cop) || peo_ped_is_in_melee(cop)) return;

    PeoEntityRef vehicle = peo_ped_is_in_any_vehicle(player) ? peo_ped_get_vehicle(player) : (PeoEntityRef){0};
    if (b->in_vehicle) {
        PeoEntityRef ride = peo_ped_get_vehicle(cop);
        if (!peo_ref_valid(ride) || !peo_ent_exists(ride)) return;
        if (peo_ref_equal(ride, vehicle)) fleet.ride = ride;
        else if (peo_ref_equal(ride, fleet.ride) && peo_ent_speed(ride) <= 1.f &&
                 may_order(ctx->now_ms, LEAVE, ride, 4000U))
            peo_task_leave_any_vehicle(cop, 0, 0);
        return;
    }
    float distance = peo_dist_sq(b->pos, ctx->player_pos);
    if (peo_ref_valid(vehicle)) {
        if (!peo_ent_exists(vehicle) || peo_ent_is_dead(vehicle) || peo_ent_speed(vehicle) > 1.5f ||
            distance > 30.f * 30.f || !peo_ref_equal(peo_veh_ped_in_seat(vehicle, -1), player)) return;
        int count = peo_veh_seat_count(vehicle);
        for (int seat = 0; count <= 16 && seat < count - 1; ++seat) {
            /* 押送也会在同一帧检查车座。原生上车动画开始前 rear 仍会显示空座。 */
            if ((seat == 1 || seat == 2) && duty_field_stage() >= DUTY_F_CUFFED) continue;
            if (!peo_veh_seat_free(vehicle, seat) || peo_ref_valid(peo_veh_ped_in_seat(vehicle, seat))) continue;
            if (may_order(ctx->now_ms, BOARD, vehicle, 6500U)) {
                fleet.ride = vehicle;
                peo_task_enter_vehicle(cop, vehicle, 6000, seat, 2.f, 1);
            }
            return;
        }
        return;
    }
    /* 只掩护当前可见威胁。限时跟随瞄准，射击与拘捕决策仍由原生警员负责。 */
    const PeoPedSnap *p = peo_ref_valid(suspect) ? sample(ctx, suspect) : NULL;
    if (p && !p->is_cop && p->wanted_level && !peo_is_suspect_in_arrest_session(p->slot) &&
        peo_dist_sq(b->pos, p->pos) <= 40.f * 40.f && distance <= 25.f * 25.f &&
        !peo_ped_incapacitated(ctx, suspect) && peo_ent_has_los(cop, suspect)) {
        if (may_order(ctx->now_ms, COVER, suspect, 2500U))
            peo_task_follow_entity_aiming(cop, player, suspect, 2200, 3.f, 2.f);
    } else if (distance > 4.f * 4.f && may_order(ctx->now_ms, WALK, player, 4500U)) {
        peo_task_go_to_entity(cop, player, 4000, 2.f, 2.5f);
    }
}

int duty_fleet_command(const PeoFrameCtx *ctx, int field, int role) {
    int car = field == PH_DUTY_GARAGE;
    if (!available(ctx, role) || (!car && field != PH_DUTY_PARTNER)) {
        if (car) peo_logf("[Garage] unavailable role=%d valid=%d mission=%d wanted=%d", role,
                          ctx && ctx->player_valid, ctx && ctx->mission_suspended, ctx ? ctx->player_wanted_level : 0);
        return 0;
    }
    if (fleet.deferred || fleet.role != role || !peo_ref_equal(fleet.player, ctx->player_ref))
        drain_fleet(ctx);
    if (fleet.deferred) {
        if (car) peo_logf("[Garage] previous shift draining");
        return 0;
    }
    fleet.player = ctx->player_ref;
    fleet.role = role;
    DutyUnit *unit = car ? &fleet.car : &fleet.buddy;
    if (unit->state == DUTY_UNIT_RETURNING) {
        if (car) peo_logf("[Garage] return in progress");
        return 0;
    }
    if (unit->state) {
        if (car) peo_logf("[Garage] cancel/return state=%d submitted=%d", unit->state, fleet.vehicle.submitted);
        /* 已入队的实体须继续核验并归还，不能在取消时遗失队列所有权。 */
        if (unit->state == DUTY_UNIT_PENDING && !(car ? fleet.vehicle.submitted : fleet.recruit.spawn_sent)) {
            if (car) peo_async_veh_release(&fleet.vehicle);
            else peo_async_ped_cancel(&fleet.recruit);
            *unit = (DutyUnit){0};
        } else unit->state = DUTY_UNIT_RETURNING;
        return 1;
    }
    if (car) {
        int interior = peo_ent_interior(ctx->player_ref);
        int station = duty_station_near(ctx->player_pos);
        float speed = peo_ent_speed(ctx->player_ref);
        peo_logf("[Garage] request role=%d station=%d interior=%d speed=%.1f pos=(%.1f,%.1f,%.1f)",
                 role, station, interior, speed, ctx->player_pos.x, ctx->player_pos.y, ctx->player_pos.z);
        if (interior > 0 && !station) {
            peo_logf("[Garage] rejected interior");
            peo_hud_try_notice(peo_language_chinese() ? "请到室外或警局领车" : "Request a car outdoors or at a station");
            return 0;
        }
        if (!(speed >= 0.f && speed <= 3.f)) {
            peo_logf("[Garage] rejected speed");
            peo_hud_try_notice(peo_language_chinese() ? "请减速后再领车" : "Slow down to request a car");
            return 0;
        }
        int plan = peo_ref_equal(fleet_plan.player, ctx->player_ref) ? fleet_plan.car : DUTY_CAR_AUTO;
        request_car(ctx, duty_car_riot(plan, role == DUTY_ROLE_SWAT) ? RIOT : STANIER_G2);
        if (unit->state && !fleet.vehicle.model_key)
            peo_hud_try_notice(peo_language_chinese() ? "正在附近寻找空车位" : "Looking for nearby parking");
        return unit->state == DUTY_UNIT_PENDING;
    }
    if (peo_ent_interior(ctx->player_ref) || peo_ent_speed(ctx->player_ref) > 1.5f) return 0;
    if (ctx->duty_agency >= 3) return 0;
    unit->model = officers[ctx->duty_agency][role == DUTY_ROLE_SWAT];
    if (!peo_model_is_ped(unit->model) || start_recruit(ctx) < 0) {
        *unit = (DutyUnit){0};
        return 0;
    }
    fleet.requested_ms = ctx->now_ms;
    unit->state = DUTY_UNIT_PENDING;
    return 1;
}

void duty_fleet_adopt_or_request_partner(const PeoFrameCtx *ctx, int role) {
    if (!available(ctx, role) || fleet.deferred) return;
    if (fleet.player.lo && !peo_ref_equal(fleet.player, ctx->player_ref)) {
        drain_fleet(ctx);
        if (fleet.deferred) return;
    }
    fleet.player = ctx->player_ref;
    fleet.role = role;
    if (fleet.buddy.state == DUTY_UNIT_READY && current(&fleet.buddy) && !peo_ent_is_dead(fleet.buddy.ref)) {
        fleet.auto_partner_pending = 0;
        return;
    }
    if (fleet.buddy.state == DUTY_UNIT_PENDING) return;

    /* 1. 优先收编玩家当前警车内同乘的存活真实警员 */
    if (peo_ped_is_in_any_vehicle(ctx->player_ref)) {
        PeoEntityRef car = peo_ped_get_vehicle(ctx->player_ref);
        if (peo_ref_valid(car) && peo_ent_exists(car)) {
            int seats = peo_veh_seat_count(car);
            if (seats < 2 || seats > 16) seats = 4;
            for (int seat = 0; seat < seats - 1; ++seat) {
                PeoEntityRef rider = peo_veh_ped_in_seat(car, seat);
                if (!peo_ref_valid(rider) || peo_ref_equal(rider, ctx->player_ref) ||
                    peo_ref_equal(rider, ctx->partner_ref) || !peo_ent_exists(rider) ||
                    peo_ent_is_dead(rider)) continue;
                void *rptr = peo_resolve_entity_ref(&rider);
                if (!rptr || !peo_ped_is_cop_fast(rptr, rider)) continue;
                uint64_t rmodel = peo_ent_model(rider);
                uint32_t rslot = peo_entity_slot(rptr);
                fleet.buddy = (DutyUnit){ .ref = rider, .model = rmodel, .slot = rslot,
                                          .state = DUTY_UNIT_READY, .adopted = 1 };
                fleet.ride = car;
                fleet.auto_partner_pending = 0;
                peo_logf("[Fleet] 自动收编同车真实警员为搭档 slot=0x%X seat=%d", rslot, seat);
                return;
            }
        }
    }

    /* 2. 其次收编 25 米内空闲存活的真实警员 */
    const PeoPedSnap *best = NULL;
    float best_d2 = 25.0f * 25.0f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop || p->is_dead || p->is_player || p->is_partner ||
            p->is_cuffed || p->is_being_arrested || !p->slot || !peo_ref_valid(p->ref)) continue;
        if (peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref)) continue;
        if (peo_is_cop_in_arrest_session(p->slot)) continue;
        float d2 = peo_dist_sq(p->pos, ctx->player_pos);
        if (d2 < best_d2 && peo_ent_exists(p->ref) && !peo_ent_is_dead(p->ref)) {
            best_d2 = d2;
            best = p;
        }
    }
    if (best) {
        uint64_t bmodel = peo_ent_model(best->ref);
        fleet.buddy = (DutyUnit){ .ref = best->ref, .model = bmodel, .slot = best->slot,
                                  .state = DUTY_UNIT_READY, .adopted = 1 };
        fleet.ride = best->in_vehicle ? peo_ped_get_vehicle(best->ref) : (PeoEntityRef){0};
        fleet.auto_partner_pending = 0;
        peo_logf("[Fleet] 自动收编附近真实警员为搭档 slot=0x%X dist=%.1f", best->slot, (double)peo_dist(best->pos, ctx->player_pos));
        return;
    }

    /* 3. 周边无现成真实警员时，记为待自动配队（低速或下车后立即自动生成同机构搭档） */
    if (ctx->duty_agency < 3 && !peo_ent_interior(ctx->player_ref) &&
        peo_ent_speed(ctx->player_ref) <= 5.0f) {
        uint64_t model = officers[ctx->duty_agency][role == DUTY_ROLE_SWAT];
        if (peo_model_is_ped(model)) {
            fleet.buddy.model = model;
            if (start_recruit(ctx) >= 0) {
                fleet.requested_ms = ctx->now_ms;
                fleet.buddy.state = DUTY_UNIT_PENDING;
                fleet.buddy.adopted = 0;
                fleet.auto_partner_pending = 0;
                peo_logf("[Fleet] 周边无现成同事，已自动申请同机构搭档");
                return;
            }
        }
    }
    fleet.auto_partner_pending = 1;
}

void duty_fleet_update(const PeoFrameCtx *ctx, int role, PeoEntityRef suspect) {
    /* Finishing a shift may precede receipt of a confirmed order. */
    verify_delivery(ctx);
    if (!peo_ref_valid(fleet.player)) return;
    if (!available(ctx, role) || fleet.deferred || fleet.role != role ||
        !peo_ref_equal(fleet.player, ctx->player_ref)) {
        drain_fleet(ctx);
        return;
    }
    if (fleet.auto_partner_pending && !fleet.buddy.state &&
        peo_ent_speed(ctx->player_ref) <= 5.0f && !peo_ent_interior(ctx->player_ref)) {
        duty_fleet_adopt_or_request_partner(ctx, role);
    }
    if (fleet.vehicle.model_key) collect_car(ctx);
    else if (fleet.car.state == DUTY_UNIT_PENDING) find_parking(ctx);
    if (fleet.recruit.active || fleet.buddy.state == DUTY_UNIT_PENDING) collect_buddy(ctx);
    if (ctx->now_ms - fleet.checked_ms < 300U) return;
    fleet.checked_ms = ctx->now_ms;
    if (fleet.car.state == DUTY_UNIT_RETURNING && !fleet.vehicle.model_key) {
        if (!current(&fleet.car) || peo_ent_is_dead(fleet.car.ref) ||
            (duty_field_stage() != DUTY_F_IN_CAR && (!peo_ped_is_in_any_vehicle(ctx->player_ref) ||
             !peo_ref_equal(peo_ped_get_vehicle(ctx->player_ref), fleet.car.ref))))
            release_unit(&fleet.car, ctx);
    } else if (fleet.car.state == DUTY_UNIT_READY &&
               (!current(&fleet.car) || peo_ent_is_dead(fleet.car.ref))) release_unit(&fleet.car, ctx);
    if (fleet.buddy.state == DUTY_UNIT_RETURNING && !fleet.recruit.active)
        release_unit(&fleet.buddy, ctx);
    else if (fleet.buddy.state == DUTY_UNIT_READY) {
        if (!current(&fleet.buddy) || peo_ent_is_dead(fleet.buddy.ref) ||
            peo_ref_equal(fleet.buddy.ref, ctx->partner_ref)) release_unit(&fleet.buddy, ctx);
        else accompany(ctx, suspect);
    }
}
