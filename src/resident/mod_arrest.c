/*
 * 模块 5：ArrestNPC
 *
 * 只有脚本线程可解析实体、调用 Native 或变更会话。两个威胁回调只比较
 * 当次参数与短期许可；扫描不全、状态不明或恰逢更新时，保留游戏原行为。
 */
#include "mod_arrest.h"
#include "arrest_scene.h"
#include "law_events.h"
#include "mod_police_ai.h"
#include "police_assignment.h"
#include "mod_gang_hit.h"
#include "ps5_offsets.h"

#define THREAT_TTL_MS          100U
#define ALIGN_MIN_RADIUS       .88f
#define ALIGN_STEP_RADIUS      1.22f
#define CONTACT_MAX_SPEED      1.5f
#define STOPPED_MAX_SPEED      0.25f
#define STOP_REQUEST_MS        1200U
#define HANDS_UP_MS            1200U
#define FLEE_HANDOFF_MS        1200U
#define ARREST_WEAPON_MASK     (1 | 4) /* 近战武器或枪械 */
#define MAX_OBSERVATION_GAP_MS 250U
#define RETRY_DELAY_MS         3000U
#define NO_ARREST_OFFICER      0x1FFFFU
#define WAKE_DELAY_MS          600U
#define WAKE_RETRY_MS          1900U
#define WAKE_GETUP_ATTEMPTS    3U
#define WAKE_KO_SHORTEN_MS     250U
#define STABLE_UPRIGHT_MS      200U
#define APPROACH_RADIUS_MAX    20.f
#define DISENGAGE_MS           1600U
#define CRUISER_SEARCH_MS      25000U
#define TRANSPORT_WAIT_MS      45000U
#define DEPARTURE_MIN_MS       6000U
#define DEPARTURE_RADIUS       35.f
#define RELEASE_RADIUS         65.f
#define POST_CLEAR_MS          6000U
#define TRANSPORT_LIMIT_MS     90000U
#define REBOARD_LIMIT_MS       9000U
#define TRANSPORT_GAP_MS       1500U
#define SEAT_SETTLE_MS         400U
#define NATIVE_CUFF_SETTLE_MS  600U
#define UNBOUND_CUFF_WAIT_MS   2500U
#define HOLD_CUSTODY_MS        3500U
#define RESELECT_LIMIT         2U

enum ArrestStage {
    ARR_IDLE,
    ARR_APPROACH,
    ARR_CUFFING,
    ARR_FIND_CRUISER,
    ARR_ESCORT_IN_VEH,
    ARR_DRIVE_AWAY,
    ARR_CONFIRM_CLEAR
};

enum StopSignal { SIGNAL_NONE, SIGNAL_STOP, SIGNAL_HANDS_UP };

typedef struct ArrestSession {
    uint8_t active, stage, backup_called, suspect_boarded;
    uint8_t owned_cuffs, native_requested, awaiting_link, backup_owned;
    uint8_t grapple_tried, grapple_sent, grapple_paired, grapple_finished;
    uint8_t standing_seen, holding, brake_sent, getup_seen;
    uint8_t upright_sample, upright_confirmed, cuffs_confirmed, action_logged;
    uint32_t action_ms, awake_ms, ko_ms, getup_ms;
    uint32_t align_ms;
    uint8_t spacing, turned, grapple_open;
    uint32_t transport_driver_slot, transport_partner_slot, pickup_ms, route_ms;
    PeoEntityRef transport_driver, transport_partner;
    PeoVec3 pullover;
    uint8_t pickup_retry;
    uint32_t grapple_ms, holster_ms, backup_ms;
    float separation;
    uint8_t signal, retried_entry, driver_ordered, reported_contact;
    uint8_t recovery, ko_requests, fleeing;
    uint8_t getup_attempts, getup_sent, two_star_stun;
    uint8_t guard_cop, guard_suspect, keep_transport, disengaged;
    uint8_t cleared, seat_missing, reseated, restored_cuffs;
    uint8_t doors_held, halt_sent, seat_assisted, waiting_case, dual_seen;
    uint32_t seat_cmd_ms, case_gap_ms, halt_ms, drive_ms, dual_ms;
    uint8_t cuff_attempts, inherited_crew;
    uint8_t native_escort_stars, waiting_held, replacements;
    uint32_t held_ms, approach_progress_ms;
    float approach_best;
    PeoEntityRef rejected_car;
    uint32_t disengage_ms, seat_ms, clear_ms, cuff_ms;
    uint32_t recovery_ms, flee_since_ms;
    uint32_t contact_ms, link_since_ms, hands_up_ms, walk_ms;
    uint32_t suspect_slot, cop_slot, incident_id;
    PeoEntityRef suspect_ref, cop_ref, cruiser_ref;
    int suspect_seat;
    uint32_t stage_enter_ms, last_cmd_ms, last_seen_ms;
    PeoVec3 departure;
    uint8_t scene_active, scene_tried;
} ArrestSession;

typedef struct RetryDelay {
    PeoEntityRef ref;
    uint32_t since, release_slot, cop_slot, wait_recovery_case;
} RetryDelay;

/* Last verified front seat. Do not rely on GET_VEHICLE_PED_IS_USING after
 * an officer has stepped out and started the arrest. */
typedef struct PatrolCar {
    PeoEntityRef cop, car;
    uint32_t slot, seen_ms;
} PatrolCar;
static PatrolCar g_patrol[32];
static uint32_t g_patrol_ms;
static ArrestSession g_sessions[PEO_MAX_ARREST_SLOTS];
/* 玩家与 AI 共用排他表。保留空的 AI 会话直到真正交接，关闭自动逮捕
 * 只会关闭 AI 会话，玩家本班的释放由 duty_field 负责。 */
static int g_field_slot = -1;
static RetryDelay g_retry[PEO_MAX_ARREST_SLOTS * 2];
static unsigned g_retry_next;

/* 未分派之前没有会话可追踪。只记录阻塞原因，不缓存游戏对象或重复扫现场。 */
typedef struct ArrestWait {
    PeoEntityRef ref;
    uint32_t incident, logged_ms;
    const char *reason;
} ArrestWait;
static ArrestWait g_wait_log[16];

/* 原生手铐可能先于双方松开擒抱发布。连续观察同人同案，未稳定前不抢任务。 */
typedef struct NativeCuffs {
    PeoEntityRef ref;
    uint32_t slot, incident, officer, since, seen, sample;
} NativeCuffs;
static NativeCuffs g_native_cuffs[PEO_MAX_ARREST_SLOTS * 2];
static uint32_t g_native_sample;

static void log_wait(const PeoFrameCtx *ctx, const PeoConfig *cfg, const PeoPedSnap *sus, const char *reason) {
    if (!cfg->debug_log || !reason) return;
    ArrestWait *dst = g_wait_log;
    for (size_t i = 0; i < sizeof(g_wait_log) / sizeof(*g_wait_log); ++i) {
        ArrestWait *w = &g_wait_log[i];
        if (!w->reason) { dst = w; break; }
        if (peo_ref_equal(w->ref, sus->ref) && w->incident == sus->incident_id) {
            if (ctx->now_ms - w->logged_ms < (w->reason == reason ? 15000U : 1000U)) return;
            dst = w;
            break;
        }
        if (ctx->now_ms - w->logged_ms > ctx->now_ms - dst->logged_ms) dst = w;
    }
    /* 活跃案件多于记录槽时，禁止逐帧轮换刷屏。 */
    if (dst->reason && ctx->now_ms - dst->logged_ms < 1000U) return;
    *dst = (ArrestWait){sus->ref, sus->incident_id, ctx->now_ms, reason};
    peo_logf("[ArrestNPC] 等待配对 sus=0x%X case=0x%X reason=%s t=%u stars=%u ref=0x%llX/0x%llX",
             sus->slot, sus->incident_id, reason, ctx->now_ms, (unsigned)sus->wanted_level,
             (unsigned long long)sus->ref.lo, (unsigned long long)sus->ref.hi);
}

/* 单一脚本写者。快照的每个共享字段都用原子读写，序号只用来拒绝混帧。
 * 回调不重试，不访问脚本侧数组，也不通过快照中的地址去追踪游戏对象。 */
typedef struct ThreatPermit {
    uintptr_t owner, law, incident;
    uint32_t target, case_id;
} ThreatPermit;

static ThreatPermit g_permits[PEO_MAX_SCANNED_PEDS];
static uint32_t g_seq, g_count, g_stamp, g_guard;
static uintptr_t g_player;

#define SNAP_LOAD(field) __atomic_load_n(&(field), __ATOMIC_ACQUIRE)
#define SNAP_STORE(field, value) __atomic_store_n(&(field), (value), __ATOMIC_RELEASE)
#define INTEGER_ONLY __attribute__((target("no-sse,no-sse2")))

INTEGER_ONLY
static int threat_ptr_ok(const void *p) {
    uintptr_t v = (uintptr_t)p;
    return v >= 0x10000ULL && v < 0x0000800000000000ULL && !(v & 7U);
}

INTEGER_ONLY
static uintptr_t law_owner(const void *law) {
    return *(const volatile uintptr_t *)((const uint8_t *)law + OFF_C4A_OWNER_PED) & ~(uintptr_t)15;
}

INTEGER_ONLY
static int permitted(const void *object, int is_law) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC || SNAP_LOAD(ctrl->shutdown_req)) return 0;

    uint32_t seq = SNAP_LOAD(g_seq);
    if (seq & 1U) return 0;
    uint32_t count = SNAP_LOAD(g_count);
    if (!count || count > PEO_MAX_SCANNED_PEDS) return 0;
    uint32_t now = *(const volatile uint32_t *)(uintptr_t)PS5_VA(PS5_RVA_GAME_TIME_MS);
    if (now - SNAP_LOAD(g_stamp) > THREAT_TTL_MS) return 0;
    if (SNAP_LOAD(g_guard) && *(const volatile uint8_t *)(uintptr_t)PS5_VA(PS5_RVA_MISSION_FLAG)) return 0;
    uintptr_t player = *(const volatile uintptr_t *)(uintptr_t)PS5_VA(PS5_RVA_LOCAL_PLAYER_PED);
    if (!player || player != SNAP_LOAD(g_player)) return 0;

    const volatile uint8_t *p = object;
    for (uint32_t i = 0; i < count; ++i) {
        const ThreatPermit *t = &g_permits[i];
        if (is_law) {
            if (SNAP_LOAD(t->law) != (uintptr_t)object) continue;
            if (*(const volatile int32_t *)(p + OFF_C4A_WANTED_LEVEL) != 1 ||
                (*(const volatile uint32_t *)(p + OFF_C4A_FLAGS) & 0x20U) ||
                law_owner(object) != SNAP_LOAD(t->owner) ||
                *(const volatile uint32_t *)(p + OFF_C4A_INCIDENT_HANDLE) != SNAP_LOAD(t->case_id))
                return 0;
        } else {
            if (SNAP_LOAD(t->incident) != (uintptr_t)object) continue;
            if ((p[OFF_INCIDENT_FLAGS] & 2U) ||
                *(const volatile uint32_t *)(p + OFF_INCIDENT_TARGET_HANDLE) != SNAP_LOAD(t->target))
                return 0;
        }
        return seq == SNAP_LOAD(g_seq) && !SNAP_LOAD(ctrl->shutdown_req);
    }
    return 0;
}

__attribute__((visibility("default"), target("no-sse,no-sse2")))
int peo_on_raise_threat_state(void *inc, int new_state) {
    return new_state >= 3 && threat_ptr_ok(inc) && permitted(inc, 0) ? 2 : new_state;
}

__attribute__((visibility("default"), target("no-sse,no-sse2")))
int peo_on_c4a_raise_threat(void *law, int new_state) {
    return new_state >= 3 && threat_ptr_ok(law) && permitted(law, 1) ? 2 : new_state;
}

void mod_arrest_invalidate_snapshot(void) {
    __atomic_fetch_add(&g_seq, 1U, __ATOMIC_ACQ_REL);
    SNAP_STORE(g_count, 0U);
    __atomic_fetch_add(&g_seq, 1U, __ATOMIC_RELEASE);
}

static void publish_permits(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                            const ThreatPermit *pending, uint32_t count) {
    __atomic_fetch_add(&g_seq, 1U, __ATOMIC_ACQ_REL);
    for (uint32_t i = 0; i < count; ++i) {
        SNAP_STORE(g_permits[i].owner, pending[i].owner);
        SNAP_STORE(g_permits[i].law, pending[i].law);
        SNAP_STORE(g_permits[i].incident, pending[i].incident);
        SNAP_STORE(g_permits[i].target, pending[i].target);
        SNAP_STORE(g_permits[i].case_id, pending[i].case_id);
    }
    SNAP_STORE(g_player, (uintptr_t)ctx->player_ptr);
    SNAP_STORE(g_guard, cfg->mission_guard_enabled);
    SNAP_STORE(g_stamp, ctx->now_ms);
    SNAP_STORE(g_count, count);
    __atomic_fetch_add(&g_seq, 1U, __ATOMIC_RELEASE);
}

/* 案件句柄和目标实体句柄来自不同的池，必须分别核验代际。
 * 只用已通过当前实体引用解析的地址做相等比较，不解引用计算出来的地址。 */
int peo_incident_targets(uint32_t h, const void *ped) {
    uint32_t idx = h & 0x1FFFFU;
    if (!h || idx == 0x1FFFFU) return 0;
    const void *const *table = (const void *const *)(uintptr_t)PS5_VA(PS5_RVA_ENTITY_POOL_TBL);
    const uint8_t *pool = table[(h >> 17) & 0x1FU];
    if (!threat_ptr_ok(pool)) return 0;
    uint32_t count = *(const uint32_t *)(pool + OFF_POOL_COUNT);
    uint32_t stride = *(const uint32_t *)(pool + OFF_POOL_STRIDE);
    uint32_t mask = *(const uint32_t *)(pool + OFF_POOL_ACTIVE_MASK);
    const uint32_t *flags = *(const uint32_t *const *)(pool + OFF_POOL_FLAGS_ARR);
    const void *data = *(const void *const *)(pool + OFF_POOL_DATA);
    if (idx >= count || count > 8192U || !mask || !threat_ptr_ok(flags) ||
        !threat_ptr_ok(data) || stride < OFF_ENTITY_SLOT + 4U || (stride & 7U) ||
        (uintptr_t)data + (size_t)idx * stride != (uintptr_t)ped) return 0;
    uint32_t f = flags[idx];
    return (f & mask) == mask && ((f >> 17) & 0x3FFU) == (h >> 22);
}

static void *same_ped(PeoEntityRef ref, uint32_t slot) {
    if (!slot || !peo_ref_valid(ref) || !peo_ent_exists(ref)) return NULL;
    void *ptr = peo_resolve_entity_ref(&ref);
    return threat_ptr_ok(ptr) && peo_entity_slot(ptr) == slot ? ptr : NULL;
}

static int eligible_actor(const PeoFrameCtx *ctx, void *ptr, PeoEntityRef ref,
                          uint32_t slot, int cop) {
    return ptr && ptr != ctx->player_ptr && !peo_ref_equal(ref, ctx->player_ref) &&
           !peo_ref_equal(ref, ctx->partner_ref) && !peo_ref_equal(ref, ctx->duty_buddy) &&
           !peo_is_virtual_anchor_slot(slot) &&
           (!peo_is_gang_member_slot(slot) || (!cop && peo_ctrl() && peo_ctrl()->cfg.crime_report_gang_members)) &&
           !peo_ent_is_dead(ref) &&
           !peo_ped_is_fatally_injured(ref) && peo_ped_is_human(ref) &&
           !!peo_ped_is_cop_fast(ptr, ref) == cop && (!cop ||
           (!peo_ped_is_stunned(ref) && !peo_ped_is_ragdoll(ref) && !peo_ped_incapacitated(ctx, ref)));
}

enum ArrestCheck {
    ARREST_VALID, ARREST_ACTOR_INVALID, ARREST_SUSPECT_ARMED, ARREST_OWNER_CHANGED,
    ARREST_STARS_CHANGED, ARREST_CASE_REPLACED, ARREST_CASE_PENDING,
    ARREST_TARGET_CHANGED, ARREST_DISABLED, ARREST_WAKE_ONLY
};

/* 二星只允许接应已铐者，或处理同一原案下确实遭电击的无武器嫌犯。
 * 两条路径均不能发布一星威胁许可。 */
enum ArrestPath { ONE_STAR, TWO_STAR_STUN, TWO_STAR_CUFFED };

static const char *check_reason(enum ArrestCheck check) {
    switch (check) {
        case ARREST_ACTOR_INVALID: return "suspect_invalid";
        case ARREST_SUSPECT_ARMED: return "suspect_armed_or_firing";
        case ARREST_OWNER_CHANGED: return "law_owner_changed";
        case ARREST_STARS_CHANGED: return "stars_changed";
        case ARREST_CASE_REPLACED: return "case_replaced";
        case ARREST_CASE_PENDING: return "case_unavailable";
        case ARREST_TARGET_CHANGED: return "case_target_changed";
        case ARREST_DISABLED: return "arrest_disabled";
        case ARREST_WAKE_ONLY: return "getup_only";
        default: return "case_reopened";
    }
}

static enum ArrestCheck check_case(const PeoFrameCtx *ctx, void *ptr, PeoEntityRef ref,
                                  uint32_t slot, uint32_t id, ThreatPermit *permit, enum ArrestPath path) {
    if (!eligible_actor(ctx, ptr, ref, slot, 0)) return ARREST_ACTOR_INVALID;
    if (peo_ped_is_armed(ref, ARREST_WEAPON_MASK) || peo_ped_is_shooting(ref)) return ARREST_SUSPECT_ARMED;
    void *law = peo_get_c4a(slot);
    if (!threat_ptr_ok(law) || law_owner(law) != (uintptr_t)ptr) return ARREST_OWNER_CHANGED;
    uint32_t current = peo_c4a_get_incident_id(law);
    if (peo_law_has_incident(current) && current != id) return ARREST_CASE_REPLACED;
    if (peo_c4a_get_wanted_level(law) != (path == ONE_STAR ? 1 : 2)) return ARREST_STARS_CHANGED;
    if (!peo_law_has_incident(current)) return ARREST_CASE_PENDING;
    const uint8_t *inc = peo_incident_resolve(id);
    if (!inc) return ARREST_CASE_PENDING;
    uint32_t target = *(const uint32_t *)(inc + OFF_INCIDENT_TARGET_HANDLE);
    if (!peo_incident_targets(target, ptr)) return ARREST_TARGET_CHANGED;
    if (path != ONE_STAR) {
        if (permit || !peo_ctrl()->cfg.arrest_native_escort || !peo_law_case_owned(ref, id) ||
            mod_gang_hit_is_kidnap_target(ref) || peo_is_gang_member_slot(slot)) return ARREST_DISABLED;
        if (path == TWO_STAR_CUFFED) {
            if (!peo_ped_is_cuffed(ref)) return ARREST_DISABLED;
        } else {
            if (!peo_ctrl()->cfg.arrest_nonlethal_force) return ARREST_DISABLED;
            if (!peo_c4a_can_arrest(law) && !peo_ped_is_cuffed(ref)) return ARREST_WAKE_ONLY;
        }
    } else if (!peo_c4a_can_arrest(law)) {
        /* 原案暂时禁止拘捕时，仅允许帮助实际遭电击的本人起身。
         * 此处提前返回，不发布一星威胁许可，也不接管已有原生配对。 */
        if (peo_ctrl()->cfg.arrest_nonlethal_force && peo_law_case_owned(ref, id) &&
            !peo_is_gang_member_slot(slot) && !mod_gang_hit_is_kidnap_target(ref) &&
            !peo_ped_is_cuffed(ref) && !peo_ped_is_being_arrested(ref) &&
            !mod_arrest_has_officer(slot) && !peo_ped_incapacitated(ctx, ref) &&
            peo_ped_down_recovery(ctx, ref) == PEO_RECOVERY_STUN) return ARREST_WAKE_ONLY;
        return ARREST_DISABLED;
    }
    if (permit) {
        permit->owner = (uintptr_t)ptr;
        permit->law = (uintptr_t)law;
        permit->incident = (uintptr_t)inc;
        permit->target = target;
        permit->case_id = id;
    }
    return ARREST_VALID;
}

static void sync_shared_slots(void) {
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        if (i == g_field_slot) continue;
        const ArrestSession *s = &g_sessions[i];
        PeoSharedArrestSlot *out = &g_peo_shared_arrests[i];
        out->active = s->active;
        out->cuffed = s->stage >= ARR_FIND_CRUISER;
        out->in_cruiser = s->stage >= ARR_DRIVE_AWAY;
        out->suspect_slot = s->suspect_slot;
        out->cop_slot = s->cop_slot;
        out->suspect_ref = s->suspect_ref;
        out->cop_ref = s->cop_ref;
        out->transport_driver_slot = s->transport_driver_slot;
        out->transport_partner_slot = s->transport_partner_slot;
        out->escort_incident = s->native_escort_stars ? s->incident_id : 0;
        out->native_escort_stars = s->native_escort_stars;
        police_assignment_custody(i, s->active ? s->suspect_ref : (PeoEntityRef){0},
                                  s->cop_ref, s->transport_driver, s->transport_partner);
    }
}

int mod_arrest_field_claim(const PeoPedSnap *sus) {
    if (g_field_slot >= 0 || !sus || !sus->slot || !peo_ref_valid(sus->ref) ||
        peo_is_suspect_in_arrest_session(sus->slot) || mod_arrest_has_officer(sus->slot)) return 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        if (g_sessions[i].active || g_peo_shared_arrests[i].active) continue;
        g_field_slot = i;
        g_peo_shared_arrests[i] = (PeoSharedArrestSlot){
            .active=1, .suspect_ref=sus->ref, .suspect_slot=sus->slot
        };
        PeoEntityRef empty = {0};
        police_assignment_custody(i, sus->ref, empty, empty, empty);
        return 1;
    }
    return 0;
}

int mod_arrest_field_owns(PeoEntityRef ref, uint32_t slot) {
    if (g_field_slot < 0) return 0;
    const PeoSharedArrestSlot *s = &g_peo_shared_arrests[g_field_slot];
    return s->active && s->suspect_slot == slot && peo_ref_equal(s->suspect_ref, ref);
}

void mod_arrest_field_status(PeoEntityRef ref, uint32_t slot, int cuffed, int aboard) {
    if (!mod_arrest_field_owns(ref, slot)) return;
    g_peo_shared_arrests[g_field_slot].cuffed = !!cuffed;
    g_peo_shared_arrests[g_field_slot].in_cruiser = !!aboard;
}

void mod_arrest_field_release(PeoEntityRef ref, uint32_t slot) {
    if (!mod_arrest_field_owns(ref, slot)) return;
    g_field_slot = -1;
    sync_shared_slots();
}

/* 只接管已配对的警员和停止抵抗的同案嫌犯。外部任务仍可接手，
 * 不改阵营、战斗风格或全局警员属性。 */
static void guard_pair(ArrestSession *s, int include_suspect) {
    if (!s->guard_cop) {
        peo_ped_set_block_events(s->cop_ref, 1);
        s->guard_cop = 1;
    }
    if (include_suspect && !s->guard_suspect) {
        peo_ped_set_block_events(s->suspect_ref, 1);
        s->guard_suspect = 1;
    }
}

static int cleanup_actor(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t slot, int inherited_crew) {
    return (!ctx || (!peo_ref_equal(ref, ctx->player_ref) && !peo_ref_equal(ref, ctx->partner_ref))) &&
           (inherited_crew || !peo_is_gang_member_slot(slot)) && same_ped(ref, slot);
}

/* 本人的案号和警员的实际分配分别复核。警员赶往另一名嫌犯时，
 * 原生战斗标志和案号都可能尚未出现；接近同一人则允许直接接管。 */
static int assigned_elsewhere(const PeoPedSnap *cop, const PeoPedSnap *sus) {
    return (peo_law_has_incident(cop->incident_id) && cop->incident_id != sus->incident_id) ||
           police_assignment_intercepting(cop->ref) ||
           mod_police_ai_busy_elsewhere(cop->ref, sus->ref);
}

/* 仅撤销本会话施加在原车上的门锁和制动。即使另有人上车也必须
 * 放开原车，不能因 valid_cruiser 拒绝继续押送而遗漏清理。 */
static void release_vehicle_controls(ArrestSession *s) {
    if (!s->doors_held && !s->halt_sent) return;
    PeoEntityRef veh = s->cruiser_ref;
    if (peo_ref_valid(veh) && peo_ent_exists(veh) && !peo_ent_is_dead(veh)) {
        void *ptr = peo_resolve_entity_ref(&veh);
        if (ptr && peo_veh_is_police_ptr(ptr, veh)) {
            if (s->doors_held) peo_veh_set_doors_locked(veh, 1);
            if (s->halt_sent) peo_veh_stop_halt(veh);
        }
    }
    s->doors_held = s->halt_sent = 0;
}

static PeoEntityRef transport_driver(const ArrestSession *s) {
    return s->transport_driver_slot ? s->transport_driver : s->cop_ref;
}

static void release_transport_officer(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t slot) {
    if (!slot || !cleanup_actor(ctx, ref, slot, 0) || peo_ent_is_dead(ref)) return;
    peo_ped_set_keep_task(ref, 0);
    peo_ped_set_block_events(ref, 0);
}

static void release_patrol(ArrestSession *s, const PeoFrameCtx *ctx) {
    release_transport_officer(ctx, s->transport_driver, s->transport_driver_slot);
    release_transport_officer(ctx, s->transport_partner, s->transport_partner_slot);
    s->transport_driver = s->transport_partner = (PeoEntityRef){0};
    s->transport_driver_slot = s->transport_partner_slot = 0;
}

static void finish_session(ArrestSession *s, const PeoFrameCtx *ctx, const char *reason) {
    if (!s->active) return;
    arrest_scene_cancel(s->suspect_ref);
    release_vehicle_controls(s);
    release_patrol(s, ctx);
    int release = 0;
    /* 释放本会话设置的标志，不清空车辆任务，不解开其他警员的手铐。 */
    if (cleanup_actor(ctx, s->suspect_ref, s->suspect_slot, s->inherited_crew)) {
        if (s->owned_cuffs && !mod_arrest_other_officer(s->suspect_slot, s->cop_slot) &&
            peo_ped_is_cuffed(s->suspect_ref)) {
            release = peo_ped_set_handcuffs(s->suspect_ref, 0);
            peo_logf("[ArrestNPC] 解铐请求 sus=0x%X sent=%d", s->suspect_slot, release);
        }
        if (s->keep_transport || s->inherited_crew) peo_ped_set_keep_task(s->suspect_ref, 0);
        if (s->guard_suspect) peo_ped_set_block_events(s->suspect_ref, 0);
    }
    if (s->guard_cop && cleanup_actor(ctx, s->cop_ref, s->cop_slot, 0)) {
        if (s->keep_transport) peo_ped_set_keep_task(s->cop_ref, 0);
        peo_ped_set_block_events(s->cop_ref, 0);
    }
    if (ctx) {
        RetryDelay *r = &g_retry[g_retry_next++ % (sizeof(g_retry) / sizeof(*g_retry))];
        r->ref = s->suspect_ref;
        r->since = ctx->now_ms;
        r->release_slot = release ? s->suspect_slot : 0;
        r->cop_slot = s->cop_slot;
        /* 已派发起身且等满整个接近窗口时释放警员，避免三秒后原样重发。 */
        r->wait_recovery_case = s->getup_sent && !s->upright_confirmed && s->stage <= ARR_CUFFING &&
            peo_ctrl() && ctx->now_ms - s->stage_enter_ms >= peo_ctrl()->cfg.arrest_timeout_ms
            ? s->incident_id : 0;
    }
    peo_logf("[ArrestNPC] 会话结束 sus=0x%X cop=0x%X stage=%u reason=%s pair=%u standing=%u cuffs=%u tased=%u upright=%u",
             s->suspect_slot, s->cop_slot, (unsigned)s->stage, reason,
             (unsigned)s->grapple_paired, (unsigned)s->standing_seen, (unsigned)s->cuffs_confirmed,
             (unsigned)(s->recovery == PEO_RECOVERY_STUN), (unsigned)s->upright_confirmed);
    peo_memset(s, 0, sizeof(*s));
    sync_shared_slots();
}

/* 清理后只观察原人，不能为了等解铐回执而重写可能属于其他警员的手铐。 */
static void observe_releases(const PeoFrameCtx *ctx) {
    for (size_t i = 0; i < sizeof(g_retry) / sizeof(*g_retry); ++i) {
        RetryDelay *r = &g_retry[i];
        if (!r->release_slot || r->since == ctx->now_ms) continue;
        uint32_t age = ctx->now_ms - r->since;
        if (age > RETRY_DELAY_MS || !cleanup_actor(ctx, r->ref, r->release_slot, 0) ||
            mod_arrest_other_officer(r->release_slot, r->cop_slot)) {
            peo_logf("[ArrestNPC] 解铐回读不可用 sus=0x%X", r->release_slot);
        } else {
            int cuffed = peo_ped_is_cuffed(r->ref);
            if (cuffed && age < 1200U) continue;
            peo_logf("[ArrestNPC] 解铐回读 sus=0x%X cuffed=%d ms=%u", r->release_slot, cuffed, age);
        }
        r->release_slot = 0;
    }
}

/* 等车、步行登车和接应超时都不能冒充押离。失能仍按原案单独收尾。 */
static void abandon_session(ArrestSession *s, const PeoFrameCtx *ctx, const char *reason) {
    PeoEntityRef ref = s->suspect_ref;
    if ((!s->recovery || s->upright_confirmed) &&
        peo_law_case_owned(ref, s->incident_id) && !peo_law_case_closed(ref, s->incident_id) &&
        !mod_arrest_other_officer(s->suspect_slot, s->cop_slot) &&
        peo_ped_incapacitated(ctx, ref)) {
        peo_law_clear(ctx, ref);
    }
    finish_session(s, ctx, reason);
}

void mod_arrest_init(void) {
    mod_arrest_invalidate_snapshot();
    g_field_slot = -1;
    peo_memset(g_sessions, 0, sizeof(g_sessions));
    peo_memset(g_patrol, 0, sizeof(g_patrol));
    g_patrol_ms = 0;
    peo_memset(g_retry, 0, sizeof(g_retry));
    peo_memset(g_wait_log, 0, sizeof(g_wait_log));
    peo_memset(g_native_cuffs, 0, sizeof(g_native_cuffs));
    g_retry_next = 0;
    sync_shared_slots();
}

uint32_t mod_arrest_active_count(void) {
    uint32_t n = 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) n += g_sessions[i].active;
    return n;
}

void mod_arrest_shutdown(const PeoFrameCtx *ctx) {
    mod_arrest_invalidate_snapshot();
    peo_memset(g_native_cuffs, 0, sizeof(g_native_cuffs));
    if (g_patrol_ms) {
        peo_memset(g_patrol, 0, sizeof(g_patrol));
        g_patrol_ms = 0;
    }
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        finish_session(&g_sessions[i], ctx, "shutdown");
    }
}

static int enabled(const PeoFrameCtx *ctx, const PeoControlPage *ctrl) {
    return ctrl && ctrl->magic == PEO_CTRL_MAGIC && !SNAP_LOAD(ctrl->shutdown_req) &&
           ctrl->cfg.arrest_enabled && ctx && ctx->player_valid && ctx->player_ptr &&
           peo_ref_valid(ctx->player_ref) && !ctx->mission_suspended &&
           !(ctrl->cfg.arrest_ignore_when_wanted && ctx->player_wanted_level);
}

static int in_cruiser(PeoEntityRef ped, PeoEntityRef veh) {
    return peo_ref_valid(ped) && peo_ent_exists(ped) && peo_ped_is_in_any_vehicle(ped) &&
           peo_ref_equal(peo_ped_get_vehicle(ped), veh);
}

static int empty_seat(PeoEntityRef veh, int seat) {
    return peo_veh_seat_free(veh, seat) && !peo_ref_valid(peo_veh_ped_in_seat(veh, seat));
}

static int valid_cruiser(const PeoFrameCtx *ctx, PeoEntityRef veh) {
    if (!peo_ref_valid(veh) || peo_ref_equal(veh, ctx->duty_car) ||
        !peo_ent_exists(veh) || peo_ent_is_dead(veh)) return 0;
    void *ptr = peo_resolve_entity_ref(&veh);
    return ptr && peo_veh_is_police_ptr(ptr, veh) && peo_veh_seat_count(veh) >= 4 &&
           !in_cruiser(ctx->player_ref, veh) && !in_cruiser(ctx->partner_ref, veh);
}

/* 只用独占的警车。驾驶座与指定后座由 seat_state 单独双向核对。 */
static int exclusive_cruiser(const ArrestSession *s, PeoEntityRef veh, int rear) {
    int n = peo_veh_seat_count(veh);
    if (n < 4 || n > 16 || rear < 1 || rear >= n - 1) return 0;
    for (int i = 0; i < n - 1; ++i) {
        if (i == rear) continue;
        PeoEntityRef who = peo_veh_ped_in_seat(veh, i);
        if (!i && s->transport_partner_slot) {
            if (!peo_ref_equal(who, s->transport_partner) || !in_cruiser(who, veh)) return 0;
        } else if (peo_ref_valid(who)) return 0;
    }
    return 1;
}

static int try_cruiser(ArrestSession *s, const PeoFrameCtx *ctx, PeoEntityRef veh,
                       PeoVec3 center, float radius) {
    if (peo_ref_equal(veh, s->rejected_car) || !valid_cruiser(ctx, veh) || !empty_seat(veh, -1) ||
        !(peo_ent_speed(veh) <= 1.0f) || !(peo_dist(center, peo_ent_coords(veh)) <= radius)) return 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        if (g_sessions[i].active && peo_ref_equal(g_sessions[i].cruiser_ref, veh)) return 0;
    }
    int seat = empty_seat(veh, 1) ? 1 : empty_seat(veh, 2) ? 2 : 0;
    if (!seat || !exclusive_cruiser(s, veh, seat)) return 0;
    s->cruiser_ref = veh;
    s->suspect_seat = seat;
    return 1;
}

static int find_cruiser(ArrestSession *s, const PeoFrameCtx *ctx, PeoVec3 center, float radius) {
    for (unsigned i = 0; i < sizeof(g_patrol) / sizeof(*g_patrol); ++i) {
        const PatrolCar *p = &g_patrol[i];
        if (p->slot == s->cop_slot && peo_ref_equal(p->cop, s->cop_ref) &&
            ctx->now_ms - p->seen_ms <= 120000U && try_cruiser(s, ctx, p->car, center, radius)) {
            peo_logf("[ArrestNPC] 返回原警车 cop=0x%X sus=0x%X", s->cop_slot, s->suspect_slot);
            return 1;
        }
    }
    /* 最近一辆车可能是民车，第一辆警车也可能没有空后座。只检查附近的警车。 */
    PeoEntityRef cars[16];
    int n = peo_find_police_vehicles(center, radius, cars, (int)(sizeof(cars) / sizeof(*cars)));
    for (int i = 0; i < n; ++i) {
        if (try_cruiser(s, ctx, cars[i], center, radius)) return 1;
    }
    return 0;
}

/* 同一辆车上，座位和角色引用可能分帧更新。已知是另一辆车或另一个座位
 * 时立即停止；只看到一方时既不判成功也不重复命令。 */
static int seat_state(PeoEntityRef ped, PeoEntityRef veh, int seat) {
    PeoEntityRef occupant = peo_veh_ped_in_seat(veh, seat);
    if (peo_ref_valid(occupant) && !peo_ref_equal(occupant, ped)) return -1;
    if (!peo_ped_is_in_any_vehicle(ped)) return 0;
    PeoEntityRef current = peo_ped_get_vehicle(ped);
    if (!peo_ref_valid(current)) return 0;
    if (!peo_ref_equal(current, veh)) return -1;
    if (peo_ref_equal(occupant, ped)) return 1;
    int n = peo_veh_seat_count(veh);
    for (int i = -1; i < n - 1 && i < 15; ++i) {
        if (i != seat && peo_ref_equal(peo_veh_ped_in_seat(veh, i), ped)) return -1;
    }
    return 0;
}

static void begin_boarding(ArrestSession *s, const PeoFrameCtx *ctx, PeoVec3 pos) {
    float distance = peo_dist(pos, peo_ent_coords(s->cruiser_ref));
    if (!(distance <= 1000.f)) {
        finish_session(s, ctx, "cruiser_position_invalid");
        return;
    }
    /* 默认搜索半径 55 米，固定 12 秒不足以走到较远的后门。 */
    uint32_t walk_ms = 12000U + (uint32_t)(distance * 900.f);
    if (walk_ms > 65000U) walk_ms = 65000U;
    s->stage = ARR_ESCORT_IN_VEH;
    s->stage_enter_ms = s->last_cmd_ms = ctx->now_ms;
    s->walk_ms = walk_ms;
    s->approach_best = distance;
    s->approach_progress_ms = ctx->now_ms;
    guard_pair(s, 1);
    if (!s->inherited_crew) peo_ped_set_keep_task(s->suspect_ref, 1);
    peo_ped_set_keep_task(s->cop_ref, 1);
    s->keep_transport = 1;
    peo_task_enter_vehicle(s->suspect_ref, s->cruiser_ref, (int)walk_ms, s->suspect_seat, 1.5f, 1);
    peo_task_go_to_entity(s->cop_ref, s->suspect_ref, (int)walk_ms, 1.6f, 1.8f);
    peo_logf("[ArrestNPC] 押送到警车 sus=0x%X seat=%d distance=%.1f timeout=%u",
             s->suspect_slot, s->suspect_seat, distance, walk_ms);
}

/* 车在接应途中或嫌犯登车前被游戏回收。只有同案、同人、仍在步行且
 * 尚未确认入座才允许换车。保留已用的派车次数和原有 45 秒截止时间。 */
static void reselect_cruiser(ArrestSession *s, const PeoFrameCtx *ctx, const char *reason) {
    if ((s->stage != ARR_FIND_CRUISER && s->stage != ARR_ESCORT_IN_VEH) ||
        s->cleared || s->suspect_boarded || s->replacements >= RESELECT_LIMIT ||
        !same_ped(s->suspect_ref, s->suspect_slot) || !same_ped(s->cop_ref, s->cop_slot) ||
        !peo_ped_is_cuffed(s->suspect_ref) || peo_ped_is_in_any_vehicle(s->suspect_ref) ||
        peo_ped_is_in_any_vehicle(s->cop_ref) || !peo_law_case_owned(s->suspect_ref, s->incident_id) ||
        peo_law_case_closed(s->suspect_ref, s->incident_id) ||
        mod_arrest_other_officer(s->suspect_slot, s->cop_slot) ||
        (s->backup_called && ctx->now_ms - s->backup_ms >= TRANSPORT_WAIT_MS)) {
        finish_session(s, ctx, reason);
        return;
    }
    release_vehicle_controls(s);
    release_patrol(s, ctx);
    if (s->keep_transport) {
        if (!s->inherited_crew) peo_ped_set_keep_task(s->suspect_ref, 0);
        peo_ped_set_keep_task(s->cop_ref, 0);
        s->keep_transport = 0;
    }
    s->rejected_car = s->cruiser_ref;
    s->cruiser_ref = (PeoEntityRef){0};
    s->suspect_seat = 0;
    s->pickup_retry = s->retried_entry = s->waiting_held = s->dual_seen = 0;
    s->stage = ARR_FIND_CRUISER;
    s->stage_enter_ms = ctx->now_ms;
    s->last_cmd_ms = ctx->now_ms - 1000U;
    ++s->replacements;
    sync_shared_slots();
    peo_logf("[ArrestNPC] 重新找车 sus=0x%X case=0x%X reason=%s retry=%u backup=%u t=%u",
             s->suspect_slot, s->incident_id, reason, (unsigned)s->replacements,
             (unsigned)s->backup_called, ctx->now_ms);
}

#include "arrest_patrol.h"

/* 游戏可能在后座坐稳时自行消星。只为同一嫌犯、原案或空案、已经核实
 * 的后座保留押送。消星后出现任何新案/重新起星都立即交还控制权。 */
enum CustodyClearState { CUSTODY_OPEN, CUSTODY_PENDING, CUSTODY_CLEARED };
static enum CustodyClearState custody_clear_state(ArrestSession *s, const PeoFrameCtx *ctx, void *ped) {
    if (!ped || s->stage < ARR_ESCORT_IN_VEH) return CUSTODY_OPEN;
    void *law = peo_get_c4a(s->suspect_slot);
    if (!threat_ptr_ok(law) || law_owner(law) != (uintptr_t)ped) return CUSTODY_OPEN;
    int stars = peo_c4a_get_wanted_level(law);
    uint32_t current = peo_c4a_get_incident_id(law);
    /* 清案时，原案号可能先于星级消失。两人仍在原车原座时先等回执，
     * 等待期间不发任务、不再清案。新案号和升星不能进入等待分支。 */
    int pending = !s->cleared && s->stage == ARR_CONFIRM_CLEAR &&
                  stars == (s->native_escort_stars ? s->native_escort_stars : 1) &&
                  !peo_law_has_incident(current) && ctx->now_ms - s->clear_ms < 2500U;
    if (stars && !pending) return CUSTODY_OPEN;
    if ((peo_law_has_incident(current) && current != s->incident_id) ||
        !eligible_actor(ctx, ped, s->suspect_ref, s->suspect_slot, 0) ||
        peo_ped_is_armed(s->suspect_ref, ARREST_WEAPON_MASK) || peo_ped_is_shooting(s->suspect_ref))
        return CUSTODY_OPEN;
    if (pending) {
        if ((!s->transport_driver_slot && !eligible_actor(ctx, same_ped(s->cop_ref, s->cop_slot), s->cop_ref, s->cop_slot, 1)) ||
            !valid_cruiser(ctx, s->cruiser_ref) || !exclusive_cruiser(s, s->cruiser_ref, s->suspect_seat) ||
            seat_state(s->suspect_ref, s->cruiser_ref, s->suspect_seat) != 1 ||
            seat_state(transport_driver(s), s->cruiser_ref, -1) != 1) return CUSTODY_OPEN;
        return CUSTODY_PENDING;
    }
    if (!s->cleared) {
        if (!s->suspect_boarded && (!valid_cruiser(ctx, s->cruiser_ref) ||
            seat_state(s->suspect_ref, s->cruiser_ref, s->suspect_seat) != 1)) return CUSTODY_OPEN;
        s->cleared = 1;
        s->clear_ms = ctx->now_ms;
        peo_logf("[ArrestNPC] 消星后继续押送 sus=0x%X stage=%u", s->suspect_slot, (unsigned)s->stage);
    }
    return CUSTODY_CLEARED;
}

/* 消星、解铐和下车可能同帧发生。只有刚从已确认后座离开，且仍在原车门边
 * 停稳、警员能看见、没有第三人控制，才允许恢复本模块刚才施加的手铐。 */
static int at_rear_door(const ArrestSession *s) {
    PeoEntityRef sus = s->suspect_ref, veh = s->cruiser_ref;
    return s->suspect_boarded && !peo_ped_is_in_any_vehicle(sus) && empty_seat(veh, s->suspect_seat) &&
           peo_ent_speed(veh) <= 1.f && peo_ent_speed(sus) <= STOPPED_MAX_SPEED &&
           peo_dist_sq(peo_ent_coords(sus), peo_ent_coords(veh)) <= 12.25f &&
           peo_dist_sq(peo_ent_coords(sus), peo_ent_coords(transport_driver(s))) <= 12.25f &&
           !peo_ped_is_getting_up(sus) && !peo_ped_is_ragdoll(sus) && !peo_ped_is_stunned(sus) &&
           !peo_ped_was_knocked_out(sus) && !peo_ped_is_in_combat(sus) && !peo_ped_is_in_melee(sus) &&
           !peo_ref_valid(peo_ped_grappler(sus)) && peo_ent_has_los(transport_driver(s), sus);
}

/* 座位引用可能在开门/落座动作完成前就已发布。首帧不直接起步。 */
static int seats_settled(ArrestSession *s, const PeoFrameCtx *ctx) {
    if (!s->dual_seen) {
        s->dual_seen = 1;
        s->dual_ms = ctx->now_ms;
        return 0;
    }
    return ctx->now_ms - s->dual_ms >= SEAT_SETTLE_MS;
}

/* 仅在两人都已双向确认、没有第三名乘员时调用。恢复行驶后重新计算
 * 有效押离距离和时间，不能把乘客在车外时车辆的位移算作押送。 */
static void start_drive(ArrestSession *s, const PeoFrameCtx *ctx) {
    if (!s->doors_held) {
        peo_veh_set_doors_locked(s->cruiser_ref, 4);
        s->doors_held = 1;
    }
    if (s->halt_sent) {
        peo_veh_stop_halt(s->cruiser_ref);
        s->halt_sent = 0;
    }
    if (s->transport_driver_slot && s->guard_cop) {
        /* The arrest officer stayed on foot. The reserved patrol takes over. */
        release_transport_officer(ctx, s->cop_ref, s->cop_slot);
        s->guard_cop = 0;
    }
    s->drive_ms = s->last_cmd_ms = ctx->now_ms;
    s->departure = peo_ent_coords(s->cruiser_ref);
    peo_task_veh_drive_wander(transport_driver(s), s->cruiser_ref, peo_ctrl()->cfg.arrest_depart_speed, 0x000C002C);
    peo_logf("[ArrestNPC] 司机已确认，开始押离 sus=0x%X cop=0x%X rear=%d lockRequested=%u",
             s->suspect_slot, s->transport_driver_slot ? s->transport_driver_slot : s->cop_slot,
             s->suspect_seat, (unsigned)s->doors_held);
}

/* 座位数据短暂缺一端不代表真的离座。确认人在车外且座位确实空了
 * 才解锁并制动，避免旧驾驶任务把警车开走。 */
static void hold_for_reboarding(ArrestSession *s, const PeoFrameCtx *ctx, int passenger, int driver) {
    if (s->stage < ARR_DRIVE_AWAY || (passenger && driver)) return;
    PeoEntityRef veh = s->cruiser_ref;
    PeoEntityRef ped = passenger ? transport_driver(s) : s->suspect_ref;
    int seat = passenger ? -1 : s->suspect_seat;
    if (peo_ped_is_in_any_vehicle(ped) || !empty_seat(veh, seat)) return;
    if (s->doors_held) {
        peo_veh_set_doors_locked(veh, 1);
        s->doors_held = 0;
    }
    if (!s->halt_sent || ctx->now_ms - s->halt_ms >= 2500U) {
        if (!s->halt_sent)
            peo_logf("[ArrestNPC] 原座离开，停车等待 sus=0x%X seat=%d speed=%.1f distance=%.1f",
                     s->suspect_slot, seat, peo_ent_speed(veh), peo_dist(peo_ent_coords(ped), peo_ent_coords(veh)));
        s->halt_sent = 1;
        s->halt_ms = ctx->now_ms;
        peo_veh_halt(veh, 4.f, 3);
    }
}

static int recover_seats(ArrestSession *s, const PeoFrameCtx *ctx, int passenger, int driver) {
    if (!s->suspect_boarded || (passenger && (driver || s->stage == ARR_ESCORT_IN_VEH))) {
        s->seat_missing = s->reseated = 0;
        return 0;
    }
    if (!s->seat_missing) {
        s->seat_missing = 1;
        s->seat_ms = ctx->now_ms;
    }
    uint32_t elapsed = ctx->now_ms - s->seat_ms;
    PeoEntityRef veh = s->cruiser_ref;
    if (elapsed >= REBOARD_LIMIT_MS) {
        finish_session(s, ctx, passenger ? "driver_left" : "passenger_left");
    } else if (elapsed >= 500U && peo_ent_speed(veh) <= 1.f) {
        PeoEntityRef ped = passenger ? transport_driver(s) : s->suspect_ref;
        int seat = passenger ? -1 : s->suspect_seat;
        uint8_t bit = passenger ? 2 : 1;
        if (!(s->reseated & bit) && !peo_ped_is_in_any_vehicle(ped) && empty_seat(veh, seat) &&
            peo_dist_sq(peo_ent_coords(ped), peo_ent_coords(veh)) <= 64.f) {
            s->reseated |= bit;
            s->seat_cmd_ms = ctx->now_ms;
            peo_task_enter_vehicle(ped, veh, (int)(REBOARD_LIMIT_MS - elapsed), seat, 1.5f, 1);
            peo_logf("[ArrestNPC] 原车补位 sus=0x%X seat=%d", s->suspect_slot, seat);
        } else if (!passenger && driver && s->halt_sent && s->owned_cuffs && !s->seat_assisted &&
                   (s->reseated & bit) && ctx->now_ms - s->seat_cmd_ms >= 2200U &&
                   peo_ent_speed(veh) <= .4f && at_rear_door(s)) {
            /* 已确认的同一后座、同一司机，常规重新登车失败且人仍停在车门旁。
             * 仅补一次，下一帧仍需座位与车辆引用双向确认才允许开车。 */
            s->seat_assisted = 1;
            peo_ped_set_into_vehicle(ped, veh, seat);
            peo_logf("[ArrestNPC] 门边恢复原座请求 sus=0x%X seat=%d", s->suspect_slot, seat);
        }
    }
    return 1;
}

static void step_vehicle(ArrestSession *s, const PeoFrameCtx *ctx, uint32_t elapsed) {
    PeoEntityRef veh = s->cruiser_ref;
    if (!valid_cruiser(ctx, veh)) {
        reselect_cruiser(s, ctx, "cruiser_lost");
        return;
    }
    int passenger = seat_state(s->suspect_ref, veh, s->suspect_seat);
    int driver = seat_state(transport_driver(s), veh, -1);
    if (!passenger || !driver) s->dual_seen = 0;
    if (passenger < 0 || driver < 0) {
        finish_session(s, ctx, passenger < 0 ? "passenger_conflict" : "driver_conflict");
        return;
    }
    if (!exclusive_cruiser(s, veh, s->suspect_seat)) {
        finish_session(s, ctx, "cruiser_other_occupant");
        return;
    }
    if (s->stage >= ARR_DRIVE_AWAY && elapsed >= TRANSPORT_LIMIT_MS) {
        finish_session(s, ctx, "departure_timeout");
        return;
    }
    if (s->stage == ARR_ESCORT_IN_VEH && s->suspect_boarded &&
        ctx->now_ms - s->last_cmd_ms >= s->walk_ms + 1500U) {
        finish_session(s, ctx, "boarding_unstable");
        return;
    }
    hold_for_reboarding(s, ctx, passenger, driver);
    if (!peo_ped_is_cuffed(s->suspect_ref)) {
        s->dual_seen = 0;
        int just_left = s->cleared && !passenger && ctx->now_ms - s->clear_ms < 2000U;
        if (just_left && s->owned_cuffs && !s->restored_cuffs && !at_rear_door(s)) return;
        if (s->cleared && s->owned_cuffs && (passenger || just_left) && !s->restored_cuffs &&
            peo_ped_set_handcuffs(s->suspect_ref, 1)) {
            s->restored_cuffs = 1;
            s->cuff_ms = ctx->now_ms;
            peo_logf("[ArrestNPC] 消星后恢复后座手铐 sus=0x%X", s->suspect_slot);
        } else if (!s->restored_cuffs || ctx->now_ms - s->cuff_ms >= 1000U) {
            finish_session(s, ctx, "cuffs_lost");
        }
        return;
    }
    int resumed = s->halt_sent || s->reseated;
    if (recover_seats(s, ctx, passenger, driver)) return;
    if (s->stage >= ARR_DRIVE_AWAY) {
        if (resumed) {
            if (!seats_settled(s, ctx)) return;
            peo_logf("[ArrestNPC] 原车双座恢复确认 sus=0x%X", s->suspect_slot);
            start_drive(s, ctx);
            return;
        }
        PeoVec3 pos = peo_ent_coords(veh);
        int away = ctx->now_ms - s->drive_ms >= DEPARTURE_MIN_MS &&
                   peo_dist_sq(s->departure, pos) >= DEPARTURE_RADIUS * DEPARTURE_RADIUS;
        if (s->cleared && away && ctx->now_ms - s->clear_ms >= POST_CLEAR_MS &&
            peo_dist_sq(ctx->player_pos, pos) >= RELEASE_RADIUS * RELEASE_RADIUS) {
            peo_set_status("ArrestNPC: 警车已将嫌犯押离现场");
            finish_session(s, ctx, "completed");
            return;
        }
        if (!s->cleared && s->stage == ARR_DRIVE_AWAY && away) {
            s->stage = ARR_CONFIRM_CLEAR;
            s->clear_ms = ctx->now_ms;
            peo_law_clear(ctx, s->suspect_ref);
            peo_logf("[ArrestNPC] 驶离后请求清案 sus=0x%X ms=%u", s->suspect_slot, elapsed);
            return;
        }
        if (ctx->now_ms - s->last_cmd_ms >= 6000U && peo_ent_speed(veh) < .5f) {
            s->last_cmd_ms = ctx->now_ms;
            peo_task_veh_drive_wander(transport_driver(s), veh, peo_ctrl()->cfg.arrest_depart_speed, 0x000C002C);
        }
        return;
    }

    if (s->transport_driver_slot) {
        if (!driver || peo_ent_speed(veh) > 2.f) {
            reselect_cruiser(s, ctx, "patrol_left");
            return;
        }
        hold_patrol(s, ctx);
    }
    if (!passenger) {
        if (elapsed >= s->walk_ms) {
            reselect_cruiser(s, ctx, "rear_seat_timeout");
            return;
        }
        /* 上铐时两人已在跟随半径内，首次跟随可能直接完成。等嫌犯走开后，
         * 只在警员确实掉队且已停步时续发，避免长距离押送后司机还留在原地。 */
        if ((!driver || s->transport_driver_slot) && ctx->now_ms - s->last_cmd_ms >= 1800U && s->walk_ms - elapsed >= 2000U &&
            !peo_ped_is_in_any_vehicle(s->cop_ref) && peo_ent_speed(s->cop_ref) <= 0.45f &&
            peo_dist_sq(peo_ent_coords(s->cop_ref), peo_ent_coords(s->suspect_ref)) > 9.f) {
            s->last_cmd_ms = ctx->now_ms;
            peo_task_go_to_entity(s->cop_ref, s->suspect_ref, (int)(s->walk_ms - elapsed), 1.6f, 1.8f);
        }
        /* 旧同伴的跟随任务可能让已铐者一直走远。只看靠近警车的有效进展，
         * 正常绕到后门不打断，远处连续 4 秒没有进展时也只补一次。 */
        float left = peo_dist(peo_ent_coords(s->suspect_ref), peo_ent_coords(veh));
        if (left + 0.75f < s->approach_best) {
            s->approach_best = left;
            s->approach_progress_ms = ctx->now_ms;
        }
        if (!s->retried_entry && ctx->now_ms - s->approach_progress_ms >= 4000U &&
            s->walk_ms - elapsed >= 4000U && !peo_ped_is_in_any_vehicle(s->suspect_ref) &&
            (left > 4.f || peo_ent_speed(s->suspect_ref) <= 0.25f) &&
            !peo_ref_valid(peo_ped_grappler(s->suspect_ref)) && peo_task_can_issue(s->suspect_ref) &&
            empty_seat(veh, s->suspect_seat)) {
            s->retried_entry = 1;
            peo_logf("[ArrestNPC] 登车无进展 sus=0x%X distance=%.1f retry=1", s->suspect_slot, left);
            peo_task_enter_vehicle(s->suspect_ref, veh, (int)(s->walk_ms - elapsed),
                                   s->suspect_seat, 1.5f, 1);
        }
        return;
    }
    if (!s->suspect_boarded) {
        s->suspect_boarded = 1;
        s->last_cmd_ms = ctx->now_ms;
        /* 跟随警员可能还在绕路。进入后座后改用司机剩余的步行距离估时。 */
        float distance = peo_dist(peo_ent_coords(s->cop_ref), peo_ent_coords(veh));
        s->walk_ms = 12000U;
        if (distance > 3.f && distance <= 60.f) s->walk_ms += (uint32_t)(distance * 700.f);
        peo_logf("[ArrestNPC] 后座已确认 sus=0x%X seat=%d", s->suspect_slot, s->suspect_seat);
    }
    if (!driver) {
        uint32_t waited = ctx->now_ms - s->last_cmd_ms;
        if (waited >= s->walk_ms) {
            /* 尚未驶离，不能通过超时分支在现场清案。 */
            finish_session(s, ctx, "driver_seat_timeout");
        } else if ((!s->driver_ordered || (s->driver_ordered == 1 &&
                   waited >= 6000U && peo_ent_speed(s->cop_ref) < .25f)) &&
                   !peo_ped_is_in_any_vehicle(s->cop_ref) && empty_seat(veh, -1)) {
            ++s->driver_ordered;
            peo_task_enter_vehicle(s->cop_ref, veh, (int)(s->walk_ms - waited), -1, 1.5f, 1);
        }
        return;
    }
    if (!seats_settled(s, ctx)) return;
    s->stage = ARR_DRIVE_AWAY;
    s->stage_enter_ms = ctx->now_ms;
    sync_shared_slots();
    start_drive(s, ctx);
}

/* C4A 的逮捕警员是 Ped 专用池句柄，没有通用实体槽中的 5 位类型。
 * 0x05FC7E41..0x05FC7E6A 按槽号和代际写入。此版 IS_PED_BEING_ARRESTED
 * 恒返回 0，不能据此判定原生任务的归属。 */
static uint32_t bound_officer(uint32_t suspect_slot) {
    const uint8_t *law = peo_get_c4a(suspect_slot);
    if (!threat_ptr_ok(law) || !(*(const uint32_t *)(law + OFF_C4A_FLAGS) & 8U))
        return NO_ARREST_OFFICER;
    return *(const uint32_t *)(law + OFF_C4A_ARREST_COP);
}

static int matches_officer(uint32_t handle, uint32_t slot) {
    return handle == ((slot & 0x1ffffU) | ((slot >> 22) << 17));
}

int mod_arrest_has_officer(uint32_t suspect_slot) {
    return bound_officer(suspect_slot) != NO_ARREST_OFFICER;
}

int mod_arrest_other_officer(uint32_t suspect_slot, uint32_t cop_slot) {
    uint32_t handle = bound_officer(suspect_slot);
    return handle != NO_ARREST_OFFICER && !matches_officer(handle, cop_slot);
}

static int mobile_for_contact(PeoEntityRef sus) {
    return !peo_ped_is_ragdoll(sus) && !peo_ped_is_stunned(sus) &&
           !peo_ped_was_knocked_out(sus) && !peo_ped_is_in_melee(sus);
}

static void note_recovery(ArrestSession *s, const PeoFrameCtx *ctx) {
    PeoDownRecovery reason = peo_ped_down_recovery(ctx, s->suspect_ref);
    if (!reason || (s->recovery && s->recovery <= reason)) return;
    /* 可能先瘫倒再读到击昏或电击，更新证据但不重置本次接近和唤醒预算。 */
    if (!s->recovery) s->recovery_ms = ctx->now_ms;
    s->recovery = (uint8_t)reason;
    peo_logf("[ArrestNPC] 等待起身 sus=0x%X cop=0x%X case=0x%X reason=%s stars=%u ref=0x%llX/0x%llX",
             s->suspect_slot, s->cop_slot, s->incident_id,
             reason == PEO_RECOVERY_STUN ? "stun" : reason == PEO_RECOVERY_KO ? "knocked" : "fall",
             (unsigned)(s->two_star_stun || s->native_escort_stars ? 2 : 1),
             (unsigned long long)s->suspect_ref.lo, (unsigned long long)s->suspect_ref.hi);
}

/* 唤醒请求、开始起身、稳定站起是三种不同的观测。倒地标志可能分帧
 * 交替，必须连续观察到没有眩晕、瘫倒、击昏、起身任务和失能判定。 */
static void observe_recovery(ArrestSession *s, const PeoFrameCtx *ctx, int down, int gap) {
    PeoEntityRef sus = s->suspect_ref;
    int getting_up = peo_ped_is_getting_up(sus);
    if (getting_up && !s->getup_seen) {
        s->getup_seen = 1;
        peo_logf("[ArrestNPC] 观察到起身任务 sus=0x%X", s->suspect_slot);
    }
    if (down || getting_up || peo_ped_is_stunned(sus) || peo_ped_is_ragdoll(sus) ||
        peo_ped_was_knocked_out(sus)) {
        s->upright_sample = s->upright_confirmed = 0;
    } else if (!s->upright_confirmed) {
        if (!s->upright_sample || gap) {
            s->upright_sample = 1;
            s->awake_ms = ctx->now_ms;
        } else if (ctx->now_ms - s->awake_ms >= STABLE_UPRIGHT_MS) {
            s->upright_confirmed = 1;
            peo_logf("[ArrestNPC] 倒地后恢复确认 sus=0x%X koRequests=%u wakeRequests=%u getup=%u ms=%u",
                     s->suspect_slot, (unsigned)s->ko_requests, (unsigned)s->getup_sent,
                     (unsigned)s->getup_seen, ctx->now_ms - s->recovery_ms);
        }
    }
}

/* KO 时长只作用于击昏任务。电击后仍瘫倒时需要另发原生起身事件。
 * 先留足自然恢复时间，两个请求分帧执行，每次都由近身警员重新核实。
 * 原生函数只表示发出了请求，站稳仍由 observe_recovery 判定。 */
static void request_recovery(ArrestSession *s, const PeoFrameCtx *ctx) {
    uint32_t now = ctx->now_ms;
    PeoEntityRef sus = s->suspect_ref;
    if (s->recovery == PEO_RECOVERY_FALL || now - s->recovery_ms < WAKE_DELAY_MS ||
        s->getup_attempts >= WAKE_GETUP_ATTEMPTS || s->native_requested ||
        !peo_task_can_issue(sus) || !peo_task_can_issue(s->cop_ref) ||
        mod_gang_hit_is_kidnap_target(sus) || peo_ped_is_getting_up(sus) ||
        peo_ref_valid(peo_ped_grappler(sus)) || peo_ref_valid(peo_ped_grappler(s->cop_ref)) ||
        peo_ped_incapacitated(ctx, sus)) return;
    int knocked = peo_ped_was_knocked_out(sus);
    if (!knocked && !peo_ped_is_stunned(sus) && !peo_ped_is_ragdoll(sus)) return;
    /* 不清空任务，仅撤回当前拘捕自己设置的事件屏蔽，允许起身事件进入。 */
    if (s->guard_suspect && !s->inherited_crew) {
        peo_ped_set_block_events(sus, 0);
        s->guard_suspect = 0;
    }
    if (knocked && (!s->ko_requests || (s->ko_requests == 1 && now - s->ko_ms >= WAKE_RETRY_MS))) {
        ++s->ko_requests;
        s->ko_ms = now;
        peo_task_knocked_out_duration(sus, WAKE_KO_SHORTEN_MS);
        peo_logf("[ArrestNPC] 缩短击昏任务 sus=0x%X attempt=%u", s->suspect_slot, (unsigned)s->ko_requests);
        return;
    }
    if ((s->ko_requests && now - s->ko_ms < WAKE_KO_SHORTEN_MS) ||
        (s->getup_attempts && now - s->getup_ms < WAKE_RETRY_MS)) return;
    ++s->getup_attempts;
    s->getup_ms = now;
    int sent = peo_task_request_getup(sus);
    if (sent) ++s->getup_sent;
    peo_logf("[ArrestNPC] 倒地后请求唤醒 sus=0x%X cop=0x%X case=0x%X attempt=%u sent=%d t=%u",
             s->suspect_slot, s->cop_slot, s->incident_id, (unsigned)s->getup_attempts, sent, now);
}

static int officer_busy(PeoEntityRef cop, PeoEntityRef suspect) {
    if (peo_ped_is_in_melee(cop)) {
        PeoEntityRef target = peo_ped_get_melee_target(cop);
        if (peo_ref_valid(target)) return !peo_ref_equal(target, suspect);
    }
    return peo_ped_is_in_combat(cop) && !peo_ped_in_combat_with(cop, suspect);
}

/* 区分逮捕警员与同一嫌犯的互殴和涉及第三人的交战。仅凭处于战斗状态
 * 不能把旁人的战斗任务当作本次抓捕，目标不明确时也不得接管。 */
static int pair_fighting(PeoEntityRef cop, PeoEntityRef sus, int our_attempt) {
    PeoEntityRef officer_target = peo_ped_get_melee_target(cop);
    PeoEntityRef suspect_target = peo_ped_get_melee_target(sus);
    if ((peo_ref_valid(officer_target) && !peo_ref_equal(officer_target, sus)) ||
        (peo_ref_valid(suspect_target) && !peo_ref_equal(suspect_target, cop))) return 0;
    int punching = peo_ref_equal(officer_target, sus);
    if (peo_ped_is_in_combat(sus) && !peo_ped_in_combat_with(sus, cop) &&
        !peo_ref_equal(suspect_target, cop)) return 0;
    return punching || peo_ped_in_combat_with(cop, sus) ||
           (our_attempt && peo_ped_in_combat_with(sus, cop));
}

static void disengage_pair(ArrestSession *s, const PeoFrameCtx *ctx) {
    s->stage = ARR_APPROACH;
    s->disengaged = 1;
    s->disengage_ms = ctx->now_ms;
    guard_pair(s, 1);
    peo_task_stand_still(s->cop_ref, STOP_REQUEST_MS);
    PeoEntityRef sus = s->suspect_ref;
    if (!peo_ped_is_ragdoll(sus) && !peo_ped_is_stunned(sus) &&
        !peo_ped_was_knocked_out(sus) && !peo_ped_is_getting_up(sus))
        peo_task_stand_still(sus, STOP_REQUEST_MS);
    peo_logf("[ArrestNPC] 同案停止互殴，重新观察近身 sus=0x%X cop=0x%X", s->suspect_slot, s->cop_slot);
}

/* 与追捕模块使用相同的移动门槛。停止后残留的逃跑标志不能阻止投降。 */
static int fleeing_now(const PeoConfig *cfg, PeoEntityRef sus, float speed) {
    return speed > STOPPED_MAX_SPEED && (!cfg->pursuit_require_fleeing ||
           speed >= cfg->pursuit_flee_speed_min || peo_ped_is_fleeing(sus));
}

/* 只在未交战、可见、能行动且尚未配对的情况下调用。慢行者只尝试一次
 * 停步，停稳后才允许一次短暂举手。任务没有成功回执，不代表已经受控。 */
static void signal_suspect(ArrestSession *s, const PeoFrameCtx *ctx, const PeoConfig *cfg,
                           float d, float speed) {
    if (!(d <= cfg->arrest_cop_detect_radius) || s->signal == SIGNAL_HANDS_UP ||
        s->grapple_tried || s->native_requested || peo_ped_is_in_combat(s->cop_ref) ||
        peo_ped_is_in_melee(s->cop_ref) || peo_ref_valid(peo_ped_grappler(s->suspect_ref)) ||
        peo_ref_valid(peo_ped_grappler(s->cop_ref))) return;
    if (d > cfg->arrest_start_dist && speed <= STOPPED_MAX_SPEED) {
        s->signal = SIGNAL_HANDS_UP;
        s->hands_up_ms = ctx->now_ms;
        peo_task_hands_up(s->suspect_ref, HANDS_UP_MS, s->cop_ref);
        peo_logf("[ArrestNPC] 请求举手 sus=0x%X cop=0x%X", s->suspect_slot, s->cop_slot);
    } else if (s->signal == SIGNAL_NONE && speed > STOPPED_MAX_SPEED) {
        s->signal = SIGNAL_STOP;
        peo_task_stand_still(s->suspect_ref, STOP_REQUEST_MS);
    }
}

static void approach_suspect(ArrestSession *s, const PeoFrameCtx *ctx, const PeoConfig *cfg, float d) {
    if (d > cfg->arrest_start_dist)
        peo_task_go_to_entity(s->cop_ref, s->suspect_ref, 4500,
                              cfg->arrest_start_dist > 1.1f ? 1.05f : cfg->arrest_start_dist * .9f,
                              d > 2.5f ? 3.0f : 2.5f);
    s->last_cmd_ms = ctx->now_ms;
}

/* TASK_GRAPPLE 的返回值无法证明两人实际配对。跨帧回读抓握对象和动作。
 * 正在播放的同人配对不受转身、近战标志或一时超速干扰，不重发移动任务。 */
static int wait_grapple(ArrestSession *s, const PeoFrameCtx *ctx, const PeoConfig *cfg,
                        int cuffed, int deadline) {
    uint32_t now = ctx->now_ms;
    PeoEntityRef partner = peo_ped_grappler(s->suspect_ref);
    PeoEntityRef reverse = peo_ped_grappler(s->cop_ref);
    int ours = peo_ref_equal(partner, s->cop_ref);
    if ((peo_ref_valid(partner) && !ours) ||
        (peo_ref_valid(reverse) && (!ours || !peo_ref_equal(reverse, s->suspect_ref)))) {
        finish_session(s, ctx, "other_grappler");
        return 1;
    }
    if (ours) {
        if (!s->holding) {
            s->holding = 1;
            s->grapple_paired = 1;
            s->grapple_finished = 0;
            s->action_ms = now - 200U;
            peo_logf("[ArrestNPC] 抓握对象确认 sus=0x%X cop=0x%X", s->suspect_slot, s->cop_slot);
        }
        /* 抓握对象和动作编号不一定同帧发布。其他动作不能冒充本次站立擒抱。 */
        if (!s->standing_seen && now - s->action_ms >= 200U) {
            uint32_t action = peo_ped_grapple_action(s->cop_ref);
            uint32_t other = action == PEO_ARREST_STANDING_ACTION ? 0 : peo_ped_grapple_action(s->suspect_ref);
            s->action_ms = now;
            if (action == PEO_ARREST_STANDING_ACTION || other == PEO_ARREST_STANDING_ACTION) {
                s->standing_seen = 1;
                peo_logf("[ArrestNPC] 站立擒抱动作确认 sus=0x%X cop=0x%X action=0x%X",
                         s->suspect_slot, s->cop_slot, PEO_ARREST_STANDING_ACTION);
            } else if (!s->action_logged) {
                s->action_logged = 1;
                peo_logf("[ArrestNPC] 抓握动作待核实 sus=0x%X copAction=0x%X susAction=0x%X",
                         s->suspect_slot, action, other);
            }
        }
        /* 就算已经读到手铐，也不能用登车任务打断仍在进行的双人动作。 */
        if (deadline) finish_session(s, ctx, "grapple_still_active");
        return 1;
    }
    if (s->holding) {
        s->holding = 0;
        if (!s->standing_seen) s->stage = ARR_APPROACH;
    }
    if (s->grapple_finished || (!s->grapple_tried && !s->grapple_paired)) return 0;
    if (!deadline && (!s->recovery || s->upright_confirmed) &&
        s->grapple_sent && !cuffed && !s->grapple_paired && now - s->grapple_ms < cfg->arrest_pair_wait_ms &&
               !(now - s->grapple_ms >= 400U &&
                 (peo_ped_is_in_melee(s->cop_ref) || peo_ped_is_in_melee(s->suspect_ref)))) {
        /* 只有请求、尚未配对时仍要检查连续接触，不能把跑远的时间算入补铐。 */
        if (!mobile_for_contact(s->suspect_ref) || peo_ped_is_getting_up(s->suspect_ref) ||
            peo_ped_is_in_combat(s->suspect_ref) ||
            !peo_ent_has_los(s->cop_ref, s->suspect_ref) ||
            !(peo_ent_speed(s->suspect_ref) <= STOPPED_MAX_SPEED) ||
            !(peo_ent_speed(s->cop_ref) <= CONTACT_MAX_SPEED))
            s->stage = ARR_APPROACH;
        return 1;
    }
    if (!s->grapple_finished) {
        s->grapple_finished = 1;
        peo_logf("[ArrestNPC] 配对观察结束 sus=0x%X paired=%u standing=%u cuffed=%d",
                 s->suspect_slot, (unsigned)s->grapple_paired, (unsigned)s->standing_seen, cuffed);
    }
    return 0;
}

static void close_grapple_window(ArrestSession *s) {
    if (s->grapple_open) {
        s->grapple_open = 0;
        guard_pair(s, 1);
    }
}

static void request_grapple(ArrestSession *s, const PeoConfig *cfg, uint32_t now) {
    ++s->grapple_tried;
    s->grapple_ms = now;
    s->grapple_finished = 0;
    /* The pairing event must reach the subject. Only lift our own guard;
     * the gang's inherited keep-task/block pair is released together. */
    if (cfg->arrest_unblock_grapple && s->guard_suspect && !s->inherited_crew) {
        peo_ped_set_block_events(s->suspect_ref, 0);
        s->guard_suspect = 0;
        s->grapple_open = 1;
    }
    s->grapple_sent = (uint8_t)!!peo_task_standing_arrest(s->cop_ref, s->suspect_ref);
    if (!s->grapple_sent) close_grapple_window(s);
    peo_logf("[ArrestNPC] 请求站立抓捕 sus=0x%X cop=0x%X action=0x%X sent=%u attempt=%u",
             s->suspect_slot, s->cop_slot, PEO_ARREST_STANDING_ACTION, (unsigned)s->grapple_sent,
             (unsigned)s->grapple_tried);
}

/* Standing arrests need front/side contact. A rear approach or a cop stuck
 * chest-to-chest can choose a shove instead. Reposition only before the first
 * request. Never teleport either actor or disturb a recognized native pair. */
static int align_contact(ArrestSession *s, const PeoConfig *cfg, uint32_t now) {
    PeoVec3 sus = peo_ent_coords(s->suspect_ref), cop = peo_ent_coords(s->cop_ref);
    float dx = cop.x - sus.x, dy = cop.y - sus.y;
    float d = peo_sqrtf(dx * dx + dy * dy);
    float min = cfg->arrest_start_dist < 1.f ? .85f * cfg->arrest_start_dist : ALIGN_MIN_RADIUS;
    if (!(d >= 0.f) || cop.z - sus.z > .7f || sus.z - cop.z > .7f) return 0;
    float yaw = peo_ent_heading(s->suspect_ref);
    if (!(yaw >= -6.284f && yaw <= 6.284f)) return 0;
    float sn, cs;
    peo_sincosf_rad(yaw, &sn, &cs);
    if (d < min) {
        if (!s->spacing) {
            float radius = cfg->arrest_start_dist > 1.23f ? ALIGN_STEP_RADIUS : cfg->arrest_start_dist * .94f;
            PeoVec3 to = {sus.x + radius * (d > .1f ? dx / d : -sn),
                          sus.y + radius * (d > .1f ? dy / d : cs), cop.z};
            peo_task_gang_run_to(s->cop_ref, to);
            s->spacing = 1;
            s->align_ms = now;
            peo_logf("[ArrestNPC] 抓捕调整间距 sus=0x%X cop=0x%X dist=%.2f", s->suspect_slot, s->cop_slot, d);
            return 0;
        }
        if (now - s->align_ms < 750U) return 0;
        /* Still too close. Skip the shove-prone action, not the verified
         * contact interval and cuff readback. */
        return -1;
    }
    float forward = (-sn * dx + cs * dy) / d;
    if (!s->turned && forward < -.15f) {
        s->turned = 1;
        s->align_ms = now;
        peo_task_gang_face(s->cop_ref, s->suspect_ref);
        peo_task_gang_face(s->suspect_ref, s->cop_ref);
        peo_logf("[ArrestNPC] 抓捕转身 sus=0x%X cop=0x%X", s->suspect_slot, s->cop_slot);
        return 0;
    }
    if (s->turned && forward < .25f && now - s->align_ms < 650U) return 0;
    return forward < -.15f ? -1 : 1;
}

static void step_contact(ArrestSession *s, const PeoFrameCtx *ctx, const PeoConfig *cfg,
                         float distance, int cuffed, int gap, int wake_only) {
    PeoEntityRef sus = s->suspect_ref, cop = s->cop_ref;
    uint32_t now = ctx->now_ms;
    uint32_t handle = bound_officer(s->suspect_slot);
    int linked = matches_officer(handle, s->cop_slot);
    if (handle != NO_ARREST_OFFICER && !linked) {
        finish_session(s, ctx, "other_arresting_officer");
        return;
    }
    if (s->scene_active) {
        ArrestSceneState sc = arrest_scene_state(sus);
        if (sc == ARREST_SCENE_ACTIVE) {
            if (arrest_scene_cuffs_applied(sus)) s->owned_cuffs = 1;
            if (now - s->stage_enter_ms >= cfg->arrest_timeout_ms + 14000U) {
                arrest_scene_cancel(sus);
                s->scene_active = 0;
                abandon_session(s, ctx, "scene_timeout");
            }
            return;
        }
        int applied = arrest_scene_cuffs_applied(sus);
        arrest_scene_consume(sus);
        s->scene_active = 0;
        if (sc == ARREST_SCENE_DONE && (applied || cuffed)) {
            s->owned_cuffs = 1;
            s->standing_seen = 1;
            if (!s->cuff_attempts) s->cuff_attempts = 1;
            s->cuff_ms = now;
        }
    }
    int native = peo_ped_is_arresting_any(cop) || peo_ped_is_being_arrested(sus);
    if ((native || linked) && !cfg->arrest_native_escort && !s->owned_cuffs) {
        finish_session(s, ctx, "native_escort");
        return;
    }
    if (native && !linked) {
        /* 允许任务和关联句柄在相邻帧发布，等待期间不对任何一方下指令。 */
        s->stage = ARR_APPROACH;
        if (!s->awaiting_link) {
            s->awaiting_link = 1;
            s->link_since_ms = now;
        } else if (now - s->link_since_ms >= 500U) {
            finish_session(s, ctx, "unrelated_arrest");
        }
        return;
    }
    s->awaiting_link = 0;
    if (linked && !s->native_requested) {
        s->native_requested = 1;
        peo_logf("[ArrestNPC] 原生警员已接手 sus=0x%X cop=0x%X", s->suspect_slot, s->cop_slot);
    }
    if (!linked && officer_busy(cop, sus) && !peo_ref_equal(peo_ped_grappler(sus), cop)) {
        finish_session(s, ctx, "officer_other_combat");
        return;
    }
    if (!linked && !s->grapple_tried && !s->owned_cuffs &&
        (mod_police_ai_busy_elsewhere(cop, sus) || peo_ref_valid(peo_ped_grappler(cop)) ||
         peo_ref_valid(peo_ped_grappler(sus)))) {
        finish_session(s, ctx, "contact_taken_over");
        return;
    }
    if (s->grapple_open && (linked || native || cuffed ||
        now - s->grapple_ms >= cfg->arrest_pair_wait_ms ||
        peo_ref_equal(peo_ped_grappler(sus), cop))) close_grapple_window(s);
    if (s->grapple_tried || s->holding || linked) {
        if (gap || !(distance <= cfg->arrest_start_dist)) s->stage = ARR_APPROACH;
        if (wait_grapple(s, ctx, cfg, cuffed, now - s->stage_enter_ms >= cfg->arrest_timeout_ms)) return;
    }
    if (cuffed) {
        if (!cfg->arrest_native_escort && s->native_requested && !s->owned_cuffs) {
            finish_session(s, ctx, "native_escort");
            return;
        }
        if (!s->owned_cuffs && !s->native_requested && !s->grapple_paired) {
            finish_session(s, ctx, "external_cuffs");
            return;
        }
        s->stage = ARR_FIND_CRUISER;
        s->cuffs_confirmed = 1;
        if (s->two_star_stun) {
            s->two_star_stun = 0;
            s->native_escort_stars = 2;
        }
        guard_pair(s, 1);
        s->stage_enter_ms = now;
        s->last_cmd_ms = now - 1000U;
        sync_shared_slots();
        peo_logf("[ArrestNPC] 手铐已确认 sus=0x%X source=%s", s->suspect_slot,
                 s->owned_cuffs ? "assisted" : s->standing_seen ? "grapple" :
                 s->native_requested ? "native" : "paired_unknown_action");
        return;
    }
    /* 只让参与抓捕的这名警员收枪。不移除装备，不更改战斗风格。 */
    int drawn = !native && !linked && peo_ped_is_armed(cop, 7);
    if (drawn && now - s->holster_ms >= 400U) {
        peo_ped_holster(cop);
        s->holster_ms = now;
    }

    float sus_speed = peo_ent_speed(sus), cop_speed = peo_ent_speed(cop);
    int visible = peo_ent_has_los(cop, sus);
    if (now - s->stage_enter_ms >= cfg->arrest_timeout_ms) {
        peo_logf("[ArrestNPC] 接近超时 d=%.1f susSpeed=%.1f copSpeed=%.1f los=%d native=%d link=%d",
                 distance, sus_speed, cop_speed, visible, native, linked);
        abandon_session(s, ctx, s->owned_cuffs ? "cuffs_unconfirmed" :
                       native ? "native_timeout" : "approach_timeout");
        return;
    }
    int officer_ready = visible && !peo_ped_is_ragdoll(cop) && !peo_ped_is_stunned(cop);
    int mobile = mobile_for_contact(sus) && !peo_ped_is_getting_up(sus) &&
                 (!s->recovery || s->upright_confirmed);
    /* 已确认的原生配对由游戏继续处理。未配对的逃跑者交回追捕，不清案，
     * 也不在下一次扫描中抢回仍在跑动的嫌犯。 */
    int recovering = s->recovery && !s->upright_confirmed && !peo_ref_valid(peo_ped_get_melee_target(sus));
    int resisting = (!recovering && peo_ped_is_in_combat(sus)) ||
                    peo_ped_is_in_melee(sus) || peo_ped_is_in_melee(cop);
    if (!native && !linked && !s->owned_cuffs) {
        if (resisting) {
            if (cfg->arrest_nonlethal_force && !ctx->player_wanted_level && officer_ready &&
                sus_speed <= CONTACT_MAX_SPEED && !fleeing_now(cfg, sus, sus_speed) &&
                pair_fighting(cop, sus, s->grapple_sent) &&
                !peo_ref_valid(peo_ped_grappler(cop)) && !peo_ref_valid(peo_ped_grappler(sus))) {
                /* 同案徒手冲突允许先收枪接近。近身前不给嫌犯停步、举手或
                 * 上铐指令，已经在逃的嫌犯仍交由追捕模块处理。 */
                if (distance > cfg->arrest_cop_detect_radius && !s->grapple_tried &&
                    !s->disengaged && !peo_ped_is_in_melee(cop)) {
                    s->stage = ARR_APPROACH;
                    if (now - s->last_cmd_ms >= 1500U) approach_suspect(s, ctx, cfg, distance);
                    return;
                }
                if (distance <= cfg->arrest_cop_detect_radius) {
                    if (!s->disengaged) disengage_pair(s, ctx);
                    if (now - s->disengage_ms < DISENGAGE_MS) return;
                    /* 残留同案战斗标志可以等候补铐，挥拳或仍有近战对象不能通过。 */
                    if (mobile && !peo_ped_is_in_melee(cop) && !peo_ped_is_in_melee(sus) &&
                        !peo_ref_valid(peo_ped_get_melee_target(sus)) && sus_speed <= STOPPED_MAX_SPEED)
                        resisting = 0;
                }
            }
            if (resisting) {
                finish_session(s, ctx, "suspect_resisting");
                return;
            }
        }
        /* 即使战斗标志提前清除，也先等原来的停步任务结束。 */
        if (s->disengaged && now - s->disengage_ms < DISENGAGE_MS) return;
        if (mobile && fleeing_now(cfg, sus, sus_speed)) {
            s->stage = ARR_APPROACH;
            if (!s->fleeing || gap) {
                s->fleeing = 1;
                s->flee_since_ms = now;
            } else if (now - s->flee_since_ms >= FLEE_HANDOFF_MS) {
                finish_session(s, ctx, "suspect_fleeing");
            }
            return;
        }
        if (officer_ready && mobile && !s->disengaged) signal_suspect(s, ctx, cfg, distance, sus_speed);
    }
    s->fleeing = 0;
    /* 对游戏已经接手的拘捕、正在进行的配对和普通摔倒只观察。 */
    if (recovering && !mobile && officer_ready && !native && !linked && !s->owned_cuffs &&
        !peo_ped_is_in_melee(sus)) {
        if (!wake_only && !s->scene_tried && cfg->arrest_anim_cap_ms &&
            s->getup_attempts >= 1 && now - s->recovery_ms >= 1500U &&
            distance <= 2.2f && sus_speed <= 0.45f &&
            !peo_ped_is_getting_up(sus) && !peo_ref_valid(peo_ped_grappler(sus)) &&
            !peo_ref_valid(peo_ped_grappler(cop))) {
            s->scene_tried = 1;
            if (arrest_scene_start(cop, sus, 0, 1, now)) {
                s->scene_active = 1;
                s->stage = ARR_CUFFING;
                guard_pair(s, 1);
                peo_logf("[ArrestNPC] 启动倒地跪压上铐 sus=0x%X cop=0x%X d=%.2f",
                         s->suspect_slot, s->cop_slot, distance);
                return;
            }
        }
        if (distance <= cfg->arrest_cop_detect_radius && sus_speed <= 0.6f)
            request_recovery(s, ctx);
        if (distance > cfg->arrest_start_dist && now - s->last_cmd_ms >= 1500U) {
            peo_task_go_to_entity(cop, sus, 2200, 1.05f, 2.f);
            s->last_cmd_ms = now;
        }
    }
    int hands_up = !linked && !native && s->signal == SIGNAL_HANDS_UP &&
                   now - s->hands_up_ms < HANDS_UP_MS;
    int contact = officer_ready && mobile && !drawn && !resisting && !hands_up && distance <= cfg->arrest_start_dist &&
                  sus_speed <= STOPPED_MAX_SPEED && cop_speed <= CONTACT_MAX_SPEED;
    /* 一星逃跑者允许在接近过程中跑动。中断连续接触只重置近身计时，
     * 不延长整个接近期限，也不重发已受理的原生逮捕任务。 */
    if (gap || !contact) s->stage = ARR_APPROACH;
    if (s->owned_cuffs) {
        /* 已请求但未回读，只允许在原地持续接触中重试一次。不能在脱离、
         * 原生接手或已有第三人配对后重复写入。 */
        if (s->cuff_attempts == 1 && now - s->cuff_ms >= 1200U && s->stage == ARR_CUFFING &&
            !native && !linked && !peo_ref_valid(peo_ped_grappler(sus)) &&
            !peo_ref_valid(peo_ped_grappler(cop))) {
            ++s->cuff_attempts;
            int sent = peo_ped_set_handcuffs(sus, 1);
            peo_logf("[ArrestNPC] 手铐未确认，原地重试 sus=0x%X sent=%d", s->suspect_slot, sent);
        }
        return;
    }
    if ((native || linked) && !contact) return;
    if (!contact) {
        if (!officer_ready || !mobile || now - s->last_cmd_ms < 1500U) return;
        approach_suspect(s, ctx, cfg, distance);
        return;
    }
    /* 止拳后第一次有机会正常擒抱。已经尝试过的动作转成互殴时禁止再发。 */
    int can_grapple = !s->native_requested && !native && !linked && !s->grapple_paired &&
                      (!s->disengaged || (!s->grapple_sent && !peo_ped_is_in_combat(sus) &&
                       !peo_ped_is_in_combat(cop) && !peo_ref_valid(peo_ped_get_melee_target(sus)) &&
                       !peo_ref_valid(peo_ped_get_melee_target(cop))));
    if (s->stage == ARR_APPROACH) {
        /* 收枪回读和双方减速都完成后才发近身动作。避免警员还在冲向嫌犯时
         * 把站立抓捕发给处于移动或攻击任务中的角色。 */
        if (can_grapple && !s->grapple_tried &&
            (cop_speed > .5f || (!s->brake_sent && peo_ped_is_in_combat(cop)))) {
            if (!s->brake_sent) {
                peo_task_stand_still(cop, 450);
                s->brake_sent = 1;
            }
            return;
        }
        if (can_grapple && !s->grapple_tried) {
            int alignment = align_contact(s, cfg, now);
            if (!alignment) return;
            if (alignment < 0) can_grapple = 0;
        }
        s->stage = ARR_CUFFING;
        s->contact_ms = now;
        if (!native && !linked) guard_pair(s, 1);
        if (can_grapple && (!s->grapple_tried ||
            (s->grapple_tried == 1 && s->grapple_finished && now - s->grapple_ms >= cfg->arrest_pair_wait_ms &&
             now - s->stage_enter_ms + cfg->arrest_pair_wait_ms < cfg->arrest_timeout_ms && cop_speed <= .5f))) {
            if (peo_ref_valid(peo_ped_grappler(sus)) || peo_ref_valid(peo_ped_grappler(cop))) {
                finish_session(s, ctx, "existing_grapple");
                return;
            }
            request_grapple(s, cfg, now);
        }
        if (!s->reported_contact) {
            s->reported_contact = 1;
            peo_logf("[ArrestNPC] 近身确认 sus=0x%X cop=0x%X d=%.1f native=%u",
                     s->suspect_slot, s->cop_slot, distance, (unsigned)s->native_requested);
        }
        return;
    }
    /* 首次请求被拒绝且双方一直停稳时只重试一次，不延长整体时限。 */
    if (can_grapple && s->grapple_tried == 1 && !s->grapple_sent &&
        now - s->grapple_ms >= 500U && cop_speed <= .5f &&
        now - s->stage_enter_ms + cfg->arrest_pair_wait_ms < cfg->arrest_timeout_ms) {
        request_grapple(s, cfg, now);
        return;
    }
    /* 动画已结束的同人配对可以直接补铐。无配对时必须完整通过近身观察。 */
    uint32_t min_contact = (native || linked) ? cfg->arrest_anim_cap_ms : 500U;
    uint32_t wait = s->standing_seen ? 500U : cfg->arrest_standoff_ms;
    if (now - s->contact_ms >= wait && now - s->contact_ms >= min_contact) {
        PeoEntityRef partner = peo_ped_grappler(sus);
        if ((peo_ref_valid(partner) && !peo_ref_equal(partner, cop)) ||
            peo_ref_valid(peo_ped_grappler(cop))) {
            finish_session(s, ctx, "other_grappler");
            return;
        }
        if (!s->scene_tried && !s->standing_seen && !native && !linked &&
            cfg->arrest_anim_cap_ms) {
            s->scene_tried = 1;
            if (arrest_scene_start(cop, sus, 0, 0, now)) {
                s->scene_active = 1;
                guard_pair(s, 1);
                peo_logf("[ArrestNPC] 启动站立双人上铐 sus=0x%X cop=0x%X d=%.2f",
                         s->suspect_slot, s->cop_slot, distance);
                return;
            }
        }
        if (!peo_ped_set_handcuffs(sus, 1)) {
            finish_session(s, ctx, "cuff_component_unavailable");
            return;
        }
        s->owned_cuffs = 1;
        s->cuff_attempts = 1;
        s->cuff_ms = now;
        peo_logf("[ArrestNPC] 已请求补铐 sus=0x%X 等待游戏确认", s->suspect_slot);
    }
}

/* 在途回读短暂缺案号、案件对象或可逮捕标志时，仅保留原有约束。
 * 新星级、外案、第三人、实体代际或警员变化不进入等待，不发补位或清案指令。 */
static int wait_transport_case(ArrestSession *s, const PeoFrameCtx *ctx, enum ArrestCheck check) {
    if (s->cleared || s->stage != ARR_DRIVE_AWAY ||
        (check != ARREST_CASE_PENDING && check != ARREST_DISABLED) ||
        (!s->transport_driver_slot &&
         (!eligible_actor(ctx, same_ped(s->cop_ref, s->cop_slot), s->cop_ref, s->cop_slot, 1) ||
          officer_busy(s->cop_ref, s->suspect_ref))) || !peo_ped_is_cuffed(s->suspect_ref) ||
        !valid_cruiser(ctx, s->cruiser_ref) || !exclusive_cruiser(s, s->cruiser_ref, s->suspect_seat) ||
        seat_state(transport_driver(s), s->cruiser_ref, -1) != 1 ||
        seat_state(s->suspect_ref, s->cruiser_ref, s->suspect_seat) < 0 ||
        ctx->now_ms - s->stage_enter_ms >= TRANSPORT_LIMIT_MS) return 0;
    if (!s->waiting_case) {
        s->waiting_case = 1;
        s->case_gap_ms = ctx->now_ms;
        peo_logf("[ArrestNPC] 押送等待原案 sus=0x%X reason=%s", s->suspect_slot, check_reason(check));
    }
    return ctx->now_ms - s->case_gap_ms < TRANSPORT_GAP_MS;
}

#include "arrest_custody.h"

static void step_session(ArrestSession *s, const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    PeoEntityRef sus = s->suspect_ref, cop = s->cop_ref;
    void *sus_ptr = same_ped(sus, s->suspect_slot);
    /* 交接可以发生在上铐之后，甚至在等清案回执时。先交还手铐所有权，
     * 避免继续派发上车任务、清案或在结束会话时解除接手警员的手铐。 */
    if (sus_ptr && mod_arrest_other_officer(s->suspect_slot, s->cop_slot)) {
        s->owned_cuffs = 0;
        finish_session(s, ctx, "other_arresting_officer");
        return;
    }
    enum CustodyClearState cleared = custody_clear_state(s, ctx, sus_ptr);
    if (cleared == CUSTODY_PENDING) return;
    if (!cleared && s->stage != ARR_CONFIRM_CLEAR && peo_law_case_closed(sus, s->incident_id)) {
        finish_session(s, ctx, "case_closed");
        return;
    }
    int wake_only = 0;
    if (!cleared) {
        enum ArrestPath path = s->native_escort_stars ? TWO_STAR_CUFFED :
                               s->two_star_stun ? TWO_STAR_STUN : ONE_STAR;
        enum ArrestCheck check = check_case(ctx, sus_ptr, sus, s->suspect_slot, s->incident_id,
                                            NULL, path);
        wake_only = check == ARREST_WAKE_ONLY;
        if (s->cleared || (check != ARREST_VALID && !wake_only)) {
            if (!wait_transport_case(s, ctx, check)) finish_session(s, ctx, check_reason(check));
            return;
        }
    }
    s->waiting_case = 0;
    if (s->transport_driver_slot && !patrol_available(s, ctx)) {
        reselect_cruiser(s, ctx, "patrol_handoff");
        return;
    }
    int down = peo_ped_incapacitated(ctx, sus);
    if (s->stage <= ARR_FIND_CRUISER) note_recovery(s, ctx);
    int gap = ctx->now_ms - s->last_seen_ms > MAX_OBSERVATION_GAP_MS;
    if (s->recovery && s->stage <= ARR_FIND_CRUISER) observe_recovery(s, ctx, down, gap);
    if (wake_only && (!s->recovery || s->upright_confirmed || s->owned_cuffs || s->grapple_tried)) {
        finish_session(s, ctx, "arrest_disabled");
        return;
    }
    /* 仍在恢复的原人沿用接近总时限，超时归还控制权，不能按秒数结案。
     * 死亡、致命伤、换人或换案在前面的身份核验中已经排除。 */
    if (down && (!s->recovery || s->stage > ARR_CUFFING)) {
        abandon_session(s, ctx, "incapacitated");
        return;
    }
    int on_foot_handoff = s->transport_driver_slot && s->stage >= ARR_DRIVE_AWAY;
    if (!on_foot_handoff && !eligible_actor(ctx, same_ped(cop, s->cop_slot), cop, s->cop_slot, 1)) {
        finish_session(s, ctx, "officer_invalid");
        return;
    }
    if (!on_foot_handoff && s->stage >= ARR_FIND_CRUISER && officer_busy(cop, sus)) {
        finish_session(s, ctx, "officer_other_combat");
        return;
    }
    if ((s->two_star_stun || wake_only) && !custody_officer_current(ctx, s)) {
        finish_session(s, ctx, "officer_reassigned");
        return;
    }
    if (s->native_escort_stars && s->stage < ARR_DRIVE_AWAY &&
        (peo_ref_valid(peo_ped_grappler(sus)) || peo_ref_valid(peo_ped_grappler(cop)) ||
         !custody_officer_current(ctx, s))) {
        finish_session(s, ctx, "native_control_changed");
        return;
    }
    uint32_t elapsed = ctx->now_ms - s->stage_enter_ms;
    s->last_seen_ms = ctx->now_ms;
    if (s->stage >= ARR_ESCORT_IN_VEH) {
        if (gap) s->dual_seen = 0;
        step_vehicle(s, ctx, elapsed);
        return;
    }
    int cuffed = peo_ped_is_cuffed(sus);
    if (s->stage == ARR_FIND_CRUISER && !cuffed) {
        finish_session(s, ctx, "cuffs_lost");
        return;
    }
    PeoVec3 sus_pos = peo_ent_coords(sus);
    float distance = peo_dist(sus_pos, peo_ent_coords(cop));
    /* 配对后给追上、减速和转身留少量余地，不能用搜索半径逐帧撤单。 */
    if (!(distance <= s->separation)) {
        peo_logf("[ArrestNPC] 脱离近身范围 d=%.1f radius=%.1f", distance, s->separation);
        abandon_session(s, ctx, "separated");
        return;
    }
    if (peo_ped_is_in_any_vehicle(sus) || peo_ped_is_in_any_vehicle(cop)) {
        finish_session(s, ctx, "vehicle_before_cuffs");
        return;
    }
    if (peo_ped_is_shooting(cop)) {
        finish_session(s, ctx, "officer_firing");
        return;
    }

    if (s->stage != ARR_FIND_CRUISER) {
        if (down && mobile_for_contact(sus)) {
            s->stage = ARR_APPROACH;
            return;
        }
        step_contact(s, ctx, cfg, distance, cuffed, gap, wake_only);
        return;
    }
    /* 派车只表示已提交请求。只给一次已受理的请求单独计时，未受理的重试
     * 不能延长原找车时限。仍须在现场找到可用车辆，才允许开始登车。 */
    int waiting = cfg->law_dynamic_backup && s->backup_called;
    if (waiting && s->backup_owned != peo_law_case_owned(sus, s->incident_id)) {
        finish_session(s, ctx, "transport_case_handoff");
    } else if (waiting ? ctx->now_ms - s->backup_ms >= TRANSPORT_WAIT_MS
                       : elapsed >= CRUISER_SEARCH_MS) {
        abandon_session(s, ctx, waiting ? "transport_timeout" : "no_cruiser");
    } else if ((s->recovery && !s->upright_confirmed) || peo_ped_is_stunned(sus) || peo_ped_is_ragdoll(sus) ||
               peo_ped_was_knocked_out(sus) || peo_ped_is_getting_up(sus)) {
        if (elapsed >= 8000U) abandon_session(s, ctx, "recovery_timeout");
    } else if (s->transport_driver_slot) {
        pickup_patrol(s, ctx, cfg, sus_pos);
    } else if (ctx->now_ms - s->last_cmd_ms >= 1000U) {
        s->last_cmd_ms = ctx->now_ms;
        if (find_cruiser(s, ctx, sus_pos, cfg->arrest_search_cruiser_r)) {
            begin_boarding(s, ctx, sus_pos);
        } else if (claim_patrol(s, ctx, cfg, sus_pos)) {
            pickup_patrol(s, ctx, cfg, sus_pos);
        } else if (cfg->arrest_call_backup_veh && !s->backup_called &&
                   peo_law_request_transport(ctx, sus, sus_pos, s->incident_id)) {
            s->backup_called = 1;
            s->backup_ms = ctx->now_ms;
            s->backup_owned = (uint8_t)peo_law_case_owned(sus, s->incident_id);
        }
    }
    /* 先选车。只在等车时拦住仍在走动的已铐嫌犯，避免同帧覆盖登车任务。 */
    if (s->active && s->stage == ARR_FIND_CRUISER &&
        (!s->waiting_held || ctx->now_ms - s->held_ms >= HOLD_CUSTODY_MS) &&
        peo_ent_speed(sus) > STOPPED_MAX_SPEED && !peo_ped_is_in_any_vehicle(sus) &&
        !peo_ped_is_getting_up(sus) && !peo_ped_is_ragdoll(sus) && !peo_ped_is_stunned(sus) &&
        !peo_ped_was_knocked_out(sus) && !peo_ref_valid(peo_ped_grappler(sus)) &&
        !peo_ped_is_in_melee(sus) && !peo_ped_is_in_combat(sus) && peo_task_can_issue(sus)) {
        s->held_ms = ctx->now_ms;
        s->waiting_held = 1;
        peo_task_stand_still(sus, HOLD_CUSTODY_MS);
        peo_logf("[ArrestNPC] 已铐等车停步 sus=0x%X case=0x%X t=%u",
                 s->suspect_slot, s->incident_id, ctx->now_ms);
    }
}

/* 返回等待分派的原因。已有归属或正在冷却的会话由会话日志负责。 */
static const char *try_pair(const PeoFrameCtx *ctx, const PeoConfig *cfg, const PeoPedSnap *sus,
                            enum ArrestPath path, int from_player) {
    if (!from_player && peo_is_suspect_in_arrest_session(sus->slot)) return NULL;
    if (sus->in_vehicle) return "suspect_vehicle";
    uint32_t handle = bound_officer(sus->slot);
    int escort_only = from_player || path == TWO_STAR_CUFFED;
    if (path == TWO_STAR_STUN && handle != NO_ARREST_OFFICER) return "native_arrest_pending";
    int recovering = !escort_only && peo_ped_down_recovery(ctx, sus->ref) != PEO_RECOVERY_NONE;
    for (size_t i = 0; i < sizeof(g_retry) / sizeof(*g_retry); ++i) {
        RetryDelay *r = &g_retry[i];
        if (!peo_ref_equal(r->ref, sus->ref)) continue;
        if (!recovering || r->wait_recovery_case != sus->incident_id) r->wait_recovery_case = 0;
        if (ctx->now_ms - r->since < RETRY_DELAY_MS) return NULL;
        if (r->wait_recovery_case && handle == NO_ARREST_OFFICER) return "await_recovery";
    }
    if (handle != NO_ARREST_OFFICER && !cfg->arrest_native_escort) return "native_escort";
    /* Native cuffs may be observed for the first time after the animation.
     * They never authorize adopting an unknown or recycled officer. */
    if (from_player) {
        if (handle != NO_ARREST_OFFICER || !peo_ped_is_cuffed(sus->ref) ||
            peo_ped_is_being_arrested(sus->ref) || peo_ref_valid(peo_ped_grappler(sus->ref)) ||
            peo_ped_is_getting_up(sus->ref) || !mobile_for_contact(sus->ref) ||
            !peo_task_can_issue(sus->ref)) return "custody_changed";
    } else if (escort_only) {
        const char *wait = native_custody_wait(ctx, sus, handle);
        if (wait) return wait;
    } else if ((sus->is_cuffed || peo_ped_is_cuffed(sus->ref)) &&
        (!cfg->arrest_native_escort || handle == NO_ARREST_OFFICER || !peo_ped_is_cuffed(sus->ref)))
        return "external_cuffs";
    if (peo_ped_is_in_any_vehicle(sus->ref)) return "suspect_vehicle";
    float speed = peo_ent_speed(sus->ref);
    if (!escort_only && handle == NO_ARREST_OFFICER) {
        if (sus->is_being_arrested || peo_ped_is_being_arrested(sus->ref)) return "native_arrest_pending";
        if ((!recovering || speed > .6f) && fleeing_now(cfg, sus->ref, speed)) return "suspect_fleeing";
        if (peo_ref_valid(peo_ped_grappler(sus->ref))) return "existing_grapple";
        if (!peo_task_can_issue(sus->ref)) return "suspect_task_busy";
    }

    const PeoPedSnap *best = NULL;
    int best_fighting = 0;
    const char *blocked = handle == NO_ARREST_OFFICER ? "no_officer_in_range" : "native_officer_missing";
    float limit = cfg->arrest_cop_detect_radius;
    /* 3.5 米是近身停步范围。只在非致命模式提早选择一名能看见嫌犯的徒步警员。 */
    float approach = cfg->arrest_nonlethal_radius;
    if (approach > APPROACH_RADIUS_MAX) approach = APPROACH_RADIUS_MAX;
    if (cfg->arrest_nonlethal_force && limit < approach) limit = approach;
    if (escort_only) limit = handle == NO_ARREST_OFFICER ? 12.f : APPROACH_RADIUS_MAX;
    PeoVec3 center = peo_ent_coords(sus->ref);
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (!cop->is_cop || cop->is_player || cop->is_partner || cop->is_dead || cop->in_vehicle ||
            peo_ref_equal(cop->ref, ctx->duty_buddy) ||
            cop->is_cuffed || cop->is_being_arrested || peo_is_cop_in_arrest_session(cop->slot) ||
            !(peo_dist(center, cop->pos) <= limit)) continue;
        if (handle == NO_ARREST_OFFICER) {
            if (cop->wanted_level || assigned_elsewhere(cop, sus) || !peo_task_can_issue(cop->ref)) {
                blocked = "officer_busy";
                continue;
            }
        } else if (!matches_officer(handle, cop->slot)) continue;
        if (escort_only && (cop->wanted_level || assigned_elsewhere(cop, sus) ||
            !peo_task_can_issue(cop->ref))) continue;
        void *ptr = same_ped(cop->ref, cop->slot);
        if (ptr != cop->ptr || !eligible_actor(ctx, ptr, cop->ref, cop->slot, 1) ||
            peo_ped_is_in_any_vehicle(cop->ref) ||
            (handle == NO_ARREST_OFFICER && peo_ped_is_arresting_any(cop->ref)) ||
            peo_ped_is_shooting(cop->ref) ||
            (handle == NO_ARREST_OFFICER && (peo_ref_valid(peo_ped_grappler(cop->ref)) ||
             officer_busy(cop->ref, sus->ref)))) {
            blocked = "officer_unavailable";
            continue;
        }
        if (escort_only && (peo_ref_valid(peo_ped_grappler(cop->ref)) ||
            officer_busy(cop->ref, sus->ref))) continue;
        if (!peo_ent_has_los(cop->ref, sus->ref)) {
            blocked = "officer_no_los";
            continue;
        }
        float d = peo_dist(center, peo_ent_coords(cop->ref));
        int fighting = !escort_only && handle == NO_ARREST_OFFICER &&
                       ((!recovering && peo_ped_is_in_combat(sus->ref)) ||
                       peo_ped_is_in_melee(sus->ref) || peo_ped_is_in_melee(cop->ref));
        if (fighting && (ctx->player_wanted_level || !cfg->arrest_nonlethal_force ||
            (d > cfg->arrest_cop_detect_radius && peo_ped_is_in_melee(cop->ref)) ||
            !pair_fighting(cop->ref, sus->ref, 0))) {
            blocked = "combat_not_isolated";
            continue;
        }
        if (d <= limit) {
            limit = d;
            best = cop;
            best_fighting = fighting && d <= cfg->arrest_cop_detect_radius;
        }
    }
    if (!best) return blocked;
    for (int k = 0; k < PEO_MAX_ARREST_SLOTS; ++k) {
        ArrestSession *s = &g_sessions[k];
        if (s->active || (k == g_field_slot) != from_player) continue;
        if (from_player) {
            if (same_ped(sus->ref, sus->slot) != sus->ptr ||
                !peo_ped_is_cuffed(sus->ref) || mod_arrest_has_officer(sus->slot) ||
                same_ped(best->ref, best->slot) != best->ptr) return "handoff_changed";
            g_field_slot = -1;
            /* 接收玩家已经施加的手铐和事件屏蔽，失败退场仍可安全释放。 */
            s->owned_cuffs = 1;
        }
        s->active = 1;
        s->stage = ARR_APPROACH;
        s->suspect_slot = sus->slot;
        s->cop_slot = best->slot;
        s->suspect_ref = sus->ref;
        s->cop_ref = best->ref;
        s->incident_id = sus->incident_id;
        s->two_star_stun = path == TWO_STAR_STUN;
        if (handle != NO_ARREST_OFFICER) s->native_requested = 1;
        /* GangHit 移交时保留原有的事件屏蔽和任务保持。即使交接后未能
         * 上铐或找到警车，本会话也负责在同一引用上释放这两个标志。 */
        s->inherited_crew = (uint8_t)!!peo_is_gang_member_slot(sus->slot);
        s->guard_suspect = from_player || s->inherited_crew;
        s->stage_enter_ms = s->last_seen_ms = ctx->now_ms;
        s->last_cmd_ms = ctx->now_ms - 1500U;
        s->separation = (limit > cfg->arrest_cop_detect_radius ? limit : cfg->arrest_cop_detect_radius) + 4.f;
        if (escort_only) {
            /* 仅接应已铐者。原生手铐不归本会话，玩家明确移交的除外。 */
            s->native_escort_stars = path == TWO_STAR_CUFFED ? 2 : 0;
            s->stage = ARR_FIND_CRUISER;
            s->cuffs_confirmed = 1;
            guard_pair(s, 1);
            sync_shared_slots();
            peo_logf("[ArrestNPC] 移交押送 sus=0x%X cop=0x%X case=0x%X player=%d bound=%u t=%u",
                     s->suspect_slot, s->cop_slot, s->incident_id, from_player, handle != NO_ARREST_OFFICER, ctx->now_ms);
            return NULL;
        }
        note_recovery(s, ctx);
        int continuing = handle == NO_ARREST_OFFICER && !best_fighting &&
                         police_assignment_continue_approach(best, sus, ctx->now_ms, &s->last_cmd_ms);
        sync_shared_slots();
        /* 在配对帧立即收枪并接近。保留已属于该警员的原生配对任务。 */
        if (handle == NO_ARREST_OFFICER) {
            guard_pair(s, !s->recovery && limit <= cfg->arrest_cop_detect_radius && speed <= STOPPED_MAX_SPEED);
            if (!continuing) peo_ped_holster(s->cop_ref);
            s->holster_ms = continuing ? s->last_cmd_ms : ctx->now_ms;
            if (best_fighting) {
                disengage_pair(s, ctx);
            } else if (!s->recovery && mobile_for_contact(s->suspect_ref) && !peo_ped_is_getting_up(sus->ref)) {
                signal_suspect(s, ctx, cfg, limit, speed);
                if (!continuing && limit > cfg->arrest_start_dist) approach_suspect(s, ctx, cfg, limit);
            }
        }
        peo_logf("[ArrestNPC] 已分派警员 sus=0x%X cop=0x%X case=0x%X d=%.1f",
                 s->suspect_slot, s->cop_slot, s->incident_id, limit);
        return NULL;
    }
    return "session_limit";
}

int mod_arrest_field_transfer(const PeoFrameCtx *ctx, const PeoPedSnap *sus) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!enabled(ctx, ctrl) || !ctx->player_on_duty || !sus ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS ||
        mod_arrest_active_count() >= ctrl->cfg.arrest_max_concurrent ||
        !mod_arrest_field_owns(sus->ref, sus->slot) || !g_peo_shared_arrests[g_field_slot].cuffed ||
        (sus->wanted_level != 1 && sus->wanted_level != 2) ||
        !peo_law_case_owned(sus->ref, sus->incident_id) || peo_law_case_closed(sus->ref, sus->incident_id) ||
        same_ped(sus->ref, sus->slot) != sus->ptr) return 0;
    enum ArrestPath path = sus->wanted_level == 1 ? ONE_STAR : TWO_STAR_CUFFED;
    if (check_case(ctx, sus->ptr, sus->ref, sus->slot, sus->incident_id, NULL, path) != ARREST_VALID)
        return 0;
    police_assignment_begin(ctx);
    return !try_pair(ctx, &ctrl->cfg, sus, path, 1) && g_field_slot < 0;
}

void mod_arrest_tick(const PeoFrameCtx *ctx) {
    police_assignment_begin(ctx);
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctx->player_valid || !ctx->player_ptr) {
        mod_arrest_invalidate_snapshot();
        return;
    }
    if (!enabled(ctx, ctrl) || ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        mod_arrest_shutdown(ctx);
        return;
    }
    const PeoConfig *cfg = &ctrl->cfg;
    ++g_native_sample;
    observe_releases(ctx);
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        if (g_sessions[i].active) step_session(&g_sessions[i], ctx, cfg);
    }

    static ThreatPermit pending[PEO_MAX_SCANNED_PEDS];
    uint32_t count = 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        ThreatPermit *permit = count < PEO_MAX_SCANNED_PEDS ? &pending[count] : NULL;
        int two = p->wanted_level == 2 && cfg->arrest_native_escort;
        if ((!two && p->wanted_level != 1) || p->is_player || p->is_partner || p->is_cop || p->is_dead ||
            !p->ptr || same_ped(p->ref, p->slot) != p->ptr ||
            peo_law_case_closed(p->ref, p->incident_id)) continue;
        if (two && peo_is_suspect_in_arrest_session(p->slot)) continue;
        enum ArrestPath path = two ? TWO_STAR_CUFFED : ONE_STAR;
        /* 二星通常只接已上铐的押送。仅同案、真实电击的目标可进入恢复，
         * 不降星、不发威胁许可，且每帧复查原生逮捕权限。 */
        if (two && !p->is_cuffed) {
            if (!cfg->arrest_nonlethal_force || p->in_vehicle || p->is_being_arrested ||
                !peo_law_case_owned(p->ref, p->incident_id) || peo_ped_incapacitated(ctx, p->ref) ||
                peo_ped_down_recovery(ctx, p->ref) != PEO_RECOVERY_STUN) continue;
            path = TWO_STAR_STUN;
        }
        enum ArrestCheck check = check_case(ctx, p->ptr, p->ref, p->slot, p->incident_id,
                                           two ? NULL : permit, path);
        if (check != ARREST_VALID && check != ARREST_WAKE_ONLY) {
            log_wait(ctx, cfg, p, check_reason(check));
            continue;
        }
        if (peo_ped_incapacitated(ctx, p->ref) && !peo_is_suspect_in_arrest_session(p->slot)) {
            log_wait(ctx, cfg, p, "incapacitated");
            continue;
        }
        /* 非致命模式只降低本案威胁。未配对的警员不写战斗档，避免触发电击。 */
        if (!two && check == ARREST_VALID && cfg->arrest_nonlethal_force) {
            if (permit) ++count;
            peo_clamp_incident_threat_nonlethal(p->slot);
        }
        remember_cruisers(ctx);
        if (mod_arrest_active_count() < cfg->arrest_max_concurrent) {
            const char *wait = try_pair(ctx, cfg, p, path, 0);
            if (wait) log_wait(ctx, cfg, p, wait);
        } else if (!peo_is_suspect_in_arrest_session(p->slot))
            log_wait(ctx, cfg, p, "session_limit");
    }
    /* 无条件通过 seqlock 原子切换整帧许可表（含 count==0 清空），消除帧中段零保护窗口 */
    publish_permits(ctx, cfg, pending, count);
}
