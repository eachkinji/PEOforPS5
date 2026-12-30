/*
 * PS5 GTA VI 底层引擎数据访问、ECS 法律组件操作与 Native 封装实现
 */
#include "game_api.h"
#include "bodycam_badges.h"
#include "gang_models.h"
#include "task_policy.h"
#include "ps5_offsets.h"
#include "ps5_natives.h"

static uint8_t g_takeover_switch_guard = 0U;

PeoSharedArrestSlot g_peo_shared_arrests[PEO_MAX_ARREST_SLOTS];

static uint32_t g_virtual_anchor_slots[PEO_MAX_ANCHORS];
static uint32_t g_gang_member_slots[PEO_MAX_GANG_SLOTS];
static uint64_t g_last_good_civ_model = 0ULL;
static uint32_t g_last_spawn_req_ms   = 0U;
static PeoFrameCtx *g_current_frame;
static PeoTaskPolicy g_task_policy;
/* 同一个人可能同时被警务、地图、订单观察。单次摔跤或电击不能立即结案。 */
typedef struct DownSample {
    PeoEntityRef ref;
    uint32_t since, knocked_since, sampled;
    uint8_t down, knocked, confirmed, recovery;
} DownSample;
static DownSample down_samples[32];
static PeoEntityRef down_owner;

static void reset_down_samples(void) {
    peo_memset(down_samples, 0, sizeof(down_samples));
    down_owner = (PeoEntityRef){0};
}
static int g_spawn_clock_set;
static uint8_t  g_mission_was_active  = 0;
static uint32_t g_mission_ended_ms    = 0;
static int      g_last_scanner_state  = -1;
static inline int peo_ptr_ok(const void *p);
static inline void native_lock_take(void) {
    typedef void (*LockFn)(void *);
    ((LockFn)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_LOCK_FN))(
        (void *)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_LOCK));
}
static inline void native_lock_drop(void) {
    typedef void (*LockFn)(void *);
    ((LockFn)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_UNLOCK_FN))(
        (void *)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_LOCK));
}

/* ==================== 共享协调辅助 ==================== */
int peo_is_suspect_in_arrest_session(uint32_t suspect_slot) {
    if (!suspect_slot) return 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        if (g_peo_shared_arrests[i].active && g_peo_shared_arrests[i].suspect_slot == suspect_slot)
            return 1;
    }
    return 0;
}

int peo_is_cop_in_arrest_session(uint32_t cop_slot) {
    if (!cop_slot) return 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
        if (s->active && (s->cop_slot == cop_slot || s->transport_driver_slot == cop_slot ||
                          s->transport_partner_slot == cop_slot)) return 1;
    }
    return 0;
}

__attribute__((target("no-sse,no-sse2")))
int peo_is_virtual_anchor_slot(uint32_t slot) {
    if (!slot) return 0;
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        if (g_virtual_anchor_slots[i] == slot) return 1;
    }
    return 0;
}

void peo_register_virtual_anchor_slot(uint32_t slot) {
    if (!slot) return;
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        if (g_virtual_anchor_slots[i] == slot) return;
    }
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        if (g_virtual_anchor_slots[i] == 0) {
            g_virtual_anchor_slots[i] = slot;
            return;
        }
    }
    g_virtual_anchor_slots[0] = slot;
}

void peo_unregister_virtual_anchor_slot(uint32_t slot) {
    if (!slot) return;
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        if (g_virtual_anchor_slots[i] == slot) g_virtual_anchor_slots[i] = 0;
    }
}

__attribute__((target("no-sse,no-sse2")))
int peo_is_gang_member_slot(uint32_t slot) {
    if (!slot) return 0;
    for (int i = 0; i < PEO_MAX_GANG_SLOTS; ++i) {
        if (g_gang_member_slots[i] == slot) return 1;
    }
    return 0;
}

void peo_register_gang_member_slot(uint32_t slot) {
    if (!slot) return;
    for (int i = 0; i < PEO_MAX_GANG_SLOTS; ++i) {
        if (g_gang_member_slots[i] == slot) return;
    }
    for (int i = 0; i < PEO_MAX_GANG_SLOTS; ++i) {
        if (g_gang_member_slots[i] == 0) {
            g_gang_member_slots[i] = slot;
            return;
        }
    }
}

void peo_unregister_gang_member_slot(uint32_t slot) {
    if (!slot) return;
    for (int i = 0; i < PEO_MAX_GANG_SLOTS; ++i) {
        if (g_gang_member_slots[i] == slot) g_gang_member_slots[i] = 0;
    }
}

void peo_clear_all_gang_member_slots(void) {
    peo_memset(g_gang_member_slots, 0, sizeof(g_gang_member_slots));
}

/* ==================== 基础全局读取与任务保护 ==================== */
uint32_t peo_game_time_ms(void) {
    return *(volatile uint32_t *)(uintptr_t)PS5_VA(PS5_RVA_GAME_TIME_MS);
}

int peo_world_clock(PeoWorldClock *out) {
    if (!out) return 0;
    *out = (PeoWorldClock){0};
    /* A changing second can split the sample across midnight. Retry once,
     * then wait for the next sample rather than spinning in the script tick. */
    for (int pass = 0; pass < 2; ++pass) {
        unsigned second = peo_nat_u32(NAT_CLOCK_GET_CLOCK_SECONDS, NULL, 0);
        unsigned year = peo_nat_u32(NAT_CLOCK_GET_CLOCK_YEAR, NULL, 0);
        unsigned month = peo_nat_u32(NAT_CLOCK_GET_CLOCK_MONTH, NULL, 0);
        unsigned day = peo_nat_u32(NAT_CLOCK_GET_CLOCK_DAY_OF_MONTH, NULL, 0);
        unsigned hour = peo_nat_u32(NAT_CLOCK_GET_CLOCK_HOURS, NULL, 0);
        unsigned minute = peo_nat_u32(NAT_CLOCK_GET_CLOCK_MINUTES, NULL, 0);
        if (second != peo_nat_u32(NAT_CLOCK_GET_CLOCK_SECONDS, NULL, 0)) continue;
        if (!year || year > 9999U || month >= 12U || !day ||
            hour >= 24U || minute >= 60U || second >= 60U) return 0;
        static const uint8_t days[] = {31,28,31,30,31,30,31,31,30,31,30,31};
        int leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
        if (day > (unsigned)days[month] + (month == 1 && leap)) return 0;
        *out = (PeoWorldClock){year, month + 1U, day, hour, minute, second};
        return 1;
    }
    return 0;
}

void *peo_get_local_player_ptr(void) {
    return *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_LOCAL_PLAYER_PED);
}

void *peo_resolve_entity_ref(const PeoEntityRef *ref) {
    if (!ref || (!ref->lo && !ref->hi)) return NULL;
    typedef void *(*ResolveFn)(const PeoEntityRef *);
    ResolveFn fn = (ResolveFn)(uintptr_t)PS5_VA(PS5_RVA_FN_RESOLVE);
    return fn(ref);
}

int peo_build_entity_ref(void *entity, PeoEntityRef *out) {
    if (!entity || !out) return 0;
    out->lo = 0;
    out->hi = 0;
    /* 经 PLAYER::PLAYER_PED_ID (0x06C7C210) 实测：type 参数恒为 2 */
    typedef void (*BuildRefFn)(void *, PeoEntityRef *, int);
    BuildRefFn fn = (BuildRefFn)(uintptr_t)PS5_VA(PS5_RVA_FN_BUILD_REF);
    fn(entity, out, 2);
    return peo_ref_valid(*out);
}

uint32_t peo_entity_slot(void *entity) {
    if (!entity) return 0;
    /* 经反汇编 FN_GET_C4A / FN_HAS_C4A / FN_GET_LAW_COMP / FN_IS_LOCAL_PLAYER 实测：
     * 所有 ECS 组件查询函数都会先校验 (slot & 0x3E0000) == 0x60000，绝不可截断高位类型位！ */
    return *(const uint32_t *)((const uint8_t *)entity + OFF_ENTITY_SLOT);
}

int peo_is_local_player_slot(uint32_t slot) {
    if (!slot) return 0;
    typedef uint8_t (*IsLocalFn)(uint32_t);
    IsLocalFn fn = (IsLocalFn)(uintptr_t)PS5_VA(PS5_RVA_FN_IS_LOCAL_PLAYER);
    return fn(slot) != 0 ? 1 : 0;
}

/* GET_CURRENT_LANGUAGE returns a JOAAT tag or a legacy language index.
 * Query from the script tick only, never from the graphics thread. */
static int language_is_chinese(uint32_t key) {
    static const char *const tags[] = {
        "zh", "zh-cn", "zh-tw", "zh-hans", "zh-hant", "zh-hk", "zh-mo", "zh-sg",
        "zh_cn", "zh_tw", "zh_hans", "zh_hant", "zh_hk", "zhs", "zht",
        "chs", "cht", "sc", "tc", "cn", "tw", "chinese", "chinesesimp", "chinesetrad",
        "chinese_simplified", "chinese_traditional", "simplified_chinese", "traditional_chinese"
    };
    if (key == 9 || key == 12) return 1;
    if (!key) return 0;
    for (unsigned i = 0; i < sizeof(tags) / sizeof(*tags); ++i)
        if (key == peo_joaat(tags[i])) return 1;
    return 0;
}

static int g_language_zh = 1;
int peo_language_chinese(void) { return g_language_zh; }

static void update_language(uint32_t now) {
    static uint32_t checked;
    static int known;
    if (known && now - checked < 3000U) return;
    g_language_zh = language_is_chinese(peo_nat_u32(NAT_LOCALIZATION_GET_CURRENT_LANGUAGE, NULL, 0));
    checked = now;
    known = 1;
}

/* PEO's async creations are mission peds too. Require the full generation-aware
 * ref and owner. Never exempt a new entity that merely reused a slot. */
#define PEO_OWN_PED_CACHE 64U
typedef struct OwnedPed { PeoEntityRef ref, owner; } OwnedPed;
static OwnedPed own_peds[PEO_OWN_PED_CACHE];
static PeoEntityRef wardrobe_source;
static void invalidate_ped_samples(PeoEntityRef ref, int keep_arrest);
static unsigned own_next;

static void remember_owned_ped(PeoEntityRef ref, PeoEntityRef owner) {
    own_peds[own_next++ % PEO_OWN_PED_CACHE] = (OwnedPed){ref, owner};
}

static void forget_owned_ped(PeoEntityRef ref) {
    if (peo_ref_equal(wardrobe_source, ref)) wardrobe_source = (PeoEntityRef){0};
    for (unsigned i = 0; i < PEO_OWN_PED_CACHE; ++i) {
        if (peo_ref_equal(own_peds[i].ref, ref)) own_peds[i] = (OwnedPed){0};
    }
}

enum ScriptProtection { PED_AVAILABLE, PED_OTHER_SCRIPT, PED_SCRIPTED_SCENE };
static int protected_by_script(PeoEntityRef ref, PeoEntityRef player) {
    uint64_t args[2] = { ref.lo, ref.hi };
    if (peo_nat_bool(NAT_ENTITY__ENTITY_IS_IN_ANY_SCRIPTED_SCENE, args, 2)) return PED_SCRIPTED_SCENE;
    int pop = peo_nat_i32(NAT_ENTITY_GET_ENTITY_POPULATION_TYPE, args, 2);
    if (pop != 6 && pop != 7) return PED_AVAILABLE;
    for (unsigned i = 0; i < PEO_OWN_PED_CACHE; ++i)
        if (peo_ref_equal(ref, own_peds[i].ref) && peo_ref_equal(player, own_peds[i].owner))
            return PED_AVAILABLE;
    return PED_OTHER_SCRIPT;
}

int peo_ped_is_ambient(PeoEntityRef ref) {
    if (!peo_ent_exists(ref)) return 0;
    uint64_t args[2] = { ref.lo, ref.hi };
    int pop = peo_nat_i32(NAT_ENTITY_GET_ENTITY_POPULATION_TYPE, args, 2);
    return pop >= 1 && pop <= 5 &&
           !peo_nat_bool(NAT_ENTITY__ENTITY_IS_IN_ANY_SCRIPTED_SCENE, args, 2);
}

int peo_mission_active(void) {
    uint8_t flag = *(volatile uint8_t *)(uintptr_t)PS5_VA(PS5_RVA_MISSION_FLAG);
    return flag != 0 || (g_current_frame && g_current_frame->player_valid &&
        ((!g_takeover_switch_guard && peo_nat_bool(NAT_STREAMING_IS_PLAYER_SWITCH_IN_PROGRESS, NULL, 0)) ||
         peo_nat_bool(NAT_ANIMSCENE__IS_CUTSCENE_PLAYING, NULL, 0)));
}

int peo_mission_guard_update(uint32_t now_ms) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctrl->cfg.mission_guard_enabled) return 0;
    if (peo_mission_active()) {
        g_mission_was_active = 1;
        g_mission_ended_ms   = now_ms;
        return 1;
    }
    if (g_mission_was_active) {
        uint32_t elapsed = now_ms - g_mission_ended_ms;
        if (elapsed < ctrl->cfg.mission_resume_delay_ms) {
            return 1;
        }
        g_mission_was_active = 0;
    }
    return 0;
}

/* ==================== ECS 法律组件 ==================== */
void *peo_get_law_comp(uint32_t slot) {
    if (!slot) return NULL;
    typedef void *(*GetCompFn)(uint32_t);
    void *p = ((GetCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GET_LAW_COMP))(slot);
    return peo_ptr_ok(p) ? p : NULL;
}

void *peo_get_c4a(uint32_t slot) {
    if (!slot) return NULL;
    typedef void *(*GetCompFn)(uint32_t);
    void *p = ((GetCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GET_C4A))(slot);
    return peo_ptr_ok(p) ? p : NULL;
}

int peo_has_c4a(uint32_t slot) {
    if (!slot) return 0;
    typedef uint8_t (*HasCompFn)(uint32_t);
    return ((HasCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_HAS_C4A))(slot) != 0 ? 1 : 0;
}

void *peo_get_c40(uint32_t slot) {
    if (!slot) return NULL;
    typedef void *(*GetCompFn)(uint32_t);
    void *p = ((GetCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GET_C40))(slot);
    return peo_ptr_ok(p) ? p : NULL;
}

int peo_has_c40(uint32_t slot) {
    if (!slot) return 0;
    typedef uint8_t (*HasCompFn)(uint32_t);
    return ((HasCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_HAS_C40))(slot) != 0 ? 1 : 0;
}

int peo_ped_is_cop_fast(void *ped, PeoEntityRef ref) {
    if (ped) {
        uint32_t slot = peo_entity_slot(ped);
        void *law = peo_get_law_comp(slot);
        if (law) {
            uint32_t flags = *(const uint32_t *)((const uint8_t *)law + OFF_LAWCOMP_FLAGS);
            if (flags & 1U) return 1;
        }
    }
    if (peo_ref_valid(ref)) {
        uint64_t args[2] = { ref.lo, ref.hi };
        return peo_nat_bool(NAT_PED__IS_PED_A_COP, args, 2);
    }
    return 0;
}

int peo_ensure_npc_law_components(void *ped) {
    if (!peo_ptr_ok(ped)) return 0;
    native_lock_take();
    uint32_t slot = peo_entity_slot(ped);
    if (!slot) {
        native_lock_drop();
        return 0;
    }

    void *ecs_mgr = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_ECS_MANAGER);
    if (!peo_ptr_ok(ecs_mgr)) {
        native_lock_drop();
        return 0;
    }

    if (!peo_has_c4a(slot)) {
        typedef void *(*AttachC4AFn)(void *, void *);
        ((AttachC4AFn)(uintptr_t)PS5_VA(PS5_RVA_FN_ATTACH_C4A))(ecs_mgr, ped);
    }
    if (!peo_has_c40(slot)) {
        /* 经反汇编 FN_ATTACH_C4A (0x02B62DC2..0x02B62DED) 实测的 9 参数签名：
         * (ecs_mgr, ped_ptr, attach_key, comp_id=0x20040, 1, 1, 1, 1, 5) */
        uint16_t attach_key = *(const uint16_t *)((const uint8_t *)ped + OFF_ENTITY_ATTACH_KEY);
        typedef void *(*AttachCompFn)(void *, void *, uint32_t, uint32_t,
                                      uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
        ((AttachCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_ATTACH_COMP))(
            ecs_mgr, ped, (uint32_t)attach_key, 0x20040U, 1U, 1U, 1U, 1U, 5U);
    }

    void *c4a = peo_get_c4a(slot);
    int ok = 0;
    if (peo_ptr_ok(c4a) && peo_has_c40(slot) && peo_ptr_ok(peo_get_c40(slot))) {
        /* 挂载身份与逮捕权限分开，保留游戏设置的禁捕位。 */
        *((uint8_t *)c4a + OFF_C4A_NPC_ATTACH_FLAG) |= 0x02U;
        ok = 1;
    }
    native_lock_drop();
    return ok;
}

int peo_c4a_can_arrest(void *c4a) {
    if (!peo_ptr_ok(c4a)) return 0;
    return (*(const uint32_t *)((const uint8_t *)c4a + OFF_C4A_FLAGS) & 0x20U) == 0;
}

int32_t peo_c4a_get_wanted_score(void *c4a) {
    if (!c4a) return 0;
    return *(const int32_t *)((const uint8_t *)c4a + OFF_C4A_WANTED_SCORE);
}

int32_t peo_c4a_get_wanted_level(void *c4a) {
    if (!c4a) return 0;
    return *(const int32_t *)((const uint8_t *)c4a + OFF_C4A_WANTED_LEVEL);
}

uint32_t peo_c4a_get_incident_id(void *c4a) {
    if (!c4a) return PEO_INCIDENT_NONE;
    return *(const uint32_t *)((const uint8_t *)c4a + OFF_C4A_INCIDENT_HANDLE);
}

uint32_t peo_c4a_get_jurisdiction(void *c4a) {
    if (!c4a) return 0;
    return *(const uint32_t *)((const uint8_t *)c4a + OFF_C4A_JURISDICTION);
}

void peo_c4a_set_can_arrest(void *c4a, int can_arrest) {
    if (!c4a) return;
    uint32_t *flags = (uint32_t *)((uint8_t *)c4a + OFF_C4A_FLAGS);
    if (can_arrest) *flags &= ~0x20U;
    else *flags |= 0x20U;
}

void peo_c4a_set_wanted_score(void *c4a, int32_t score) {
    if (!c4a) return;
    *(int32_t *)((uint8_t *)c4a + OFF_C4A_WANTED_SCORE) = score;
}

int peo_wanted_threshold(int stars) {
    if (stars <= 0) return 0;
    if (stars > 5) stars = 5;
    typedef int (*ThresholdFn)(int);
    return ((ThresholdFn)(uintptr_t)PS5_VA(PS5_RVA_FN_THRESHOLD))(stars);
}

void peo_raise_wanted(void *ped, int stars) {
    peo_raise_wanted_report(ped, stars, 1);
}

/* 01.002.001 uses arg 4 for police sight (0x48 vs search 0x08), arg 5 for
 * ped and vehicle descriptions. A bystander report grants no police sight. */
void peo_raise_wanted_report(void *ped, int stars, int police_witness) {
    if (!ped || stars <= 0) return;
    if (stars > 5) stars = 5;
    int desc = !peo_ctrl() || peo_ctrl()->cfg.crime_attach_description;
    typedef void (*RaiseWantedFn)(void *, int, int, int, int);
    native_lock_take();
    ((RaiseWantedFn)(uintptr_t)PS5_VA(PS5_RVA_FN_RAISE_WANTED))(
        ped, stars, 1, !!police_witness, desc);
    native_lock_drop();
}

void peo_clear_wanted(void *ped, PeoEntityRef ref) {
    (void)ped;
    if (!peo_ref_valid(ref)) return;
    /* 通过引擎的原生接口清案。
     * 1. 避免在 Ped 死亡时无锁直接调用清除函数。
     * 2. CLEAR_CRIME_RECORD_FOR_PED 固定读取第 3 槽 args[2]（1=清空犯罪记录与事件句柄）；
     * 3. PLAYER::CLEAR_PLAYER_WANTED_LEVEL 不限制必须为玩家，只要 HasC4A 为真即安全清通缉。 */
    uint64_t a2[2] = { ref.lo, ref.hi };
    uint64_t a3[3] = { ref.lo, ref.hi, 1ULL };
    peo_nat_void(NAT_LAW__END_LAW_RESPONSE_FOR_PED, a2, 2);
    peo_nat_void(NAT_LAW__CLEAR_CRIME_RECORD_FOR_PED, a3, 3);
    peo_nat_void(NAT_PLAYER_CLEAR_PLAYER_WANTED_LEVEL, a2, 2);
}

static inline int peo_ptr_ok(const void *p) {
    uint64_t v = (uint64_t)(uintptr_t)p;
    return (v >= 0x10000ULL && v < 0x0000800000000000ULL && (v & 7ULL) == 0ULL) ? 1 : 0;
}

void *peo_incident_resolve(uint32_t h) {
    if (h == PEO_INCIDENT_NONE || h == 0U) return NULL;

    void *pool = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_LAW_INCIDENT_POOL);
    if (!peo_ptr_ok(pool)) return NULL;

    uint8_t  *data   = *(uint8_t *const *)((const uint8_t *)pool + OFF_POOL_DATA);
    uint32_t  stride = *(const uint32_t *)((const uint8_t *)pool + OFF_POOL_STRIDE);
    uint32_t  count  = *(const uint32_t *)((const uint8_t *)pool + OFF_POOL_COUNT);
    uint32_t *flags  = *(uint32_t *const *)((const uint8_t *)pool + OFF_POOL_FLAGS_ARR);
    uint32_t  mask   = *(const uint32_t *)((const uint8_t *)pool + OFF_POOL_ACTIVE_MASK);
    if (!peo_ptr_ok(data) || !peo_ptr_ok(flags) || !mask || !count || count > 2048U || stride < OFF_INCIDENT_THREAT_STATE + 4U || stride > 0x100000U || (stride & 7U)) return NULL;

    uint32_t idx = h & 0x1FFFFU;
    if (idx >= count) return NULL;

    uint32_t f = flags[idx];
    if ((f & mask) != mask) return NULL;
    if ((h ^ f) > 0x1FFFFU) return NULL;

    uint8_t *inc = data + (size_t)idx * stride;
    if ((*(const uint8_t *)(inc + OFF_INCIDENT_FLAGS) & 0x02U) != 0U) return NULL;

    return inc;
}

/* 钳制 1 星/无枪通缉 NPC 的 C4A + 0x5F54 与 CIncident 威胁状态 <= 2，并清除致命开火标志位 */
int peo_clamp_incident_threat_nonlethal(uint32_t ped_slot) {
    if (!ped_slot) return 0;
    native_lock_take();
    void *c4a = peo_get_c4a(ped_slot);
    if (!peo_c4a_can_arrest(c4a) || peo_c4a_get_wanted_level(c4a) != 1) {
        native_lock_drop();
        return 0;
    }
    uint32_t h = peo_c4a_get_incident_id(c4a);
    uint8_t *inc = peo_incident_resolve(h);
    if (!inc) {
        native_lock_drop();
        return 0;
    }

    int clamped = 0;
    int32_t *c4a_threat = (int32_t *)((uint8_t *)c4a + OFF_C4A_THREAT_STATE);
    int32_t cur = __atomic_load_n(c4a_threat, __ATOMIC_RELAXED);
    while (cur >= 3) {
        if (__atomic_compare_exchange_n(c4a_threat, &cur, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            clamped = 1;
            break;
        }
    }
    uint8_t *c4a_lethal = (uint8_t *)c4a + OFF_C4A_LETHAL_SENT;
    if (__atomic_exchange_n(c4a_lethal, 0U, __ATOMIC_ACQ_REL) != 0U) {
        clamped = 1;
    }

    int32_t *threat = (int32_t *)(inc + OFF_INCIDENT_THREAT_STATE);
    cur = __atomic_load_n(threat, __ATOMIC_RELAXED);
    while (cur >= 3) {
        if (__atomic_compare_exchange_n(threat, &cur, 2, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {
            clamped = 1;
            break;
        }
    }
    uint64_t *inc_qflags = (uint64_t *)(inc + OFF_INCIDENT_FLAGS_QWORD);
    if ((__atomic_fetch_and(inc_qflags, ~0x200000ULL, __ATOMIC_ACQ_REL) & 0x200000ULL) != 0ULL) {
        clamped = 1;
    }
    native_lock_drop();
    return clamped;
}

/* ==================== 世界对象池扫描与车辆空间查询 ==================== */
uint32_t peo_count_active_law_incidents(void) {
    native_lock_take();
    void *pool = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_LAW_INCIDENT_POOL);
    if (!peo_ptr_ok(pool)) {
        native_lock_drop();
        return 0;
    }

    uint8_t  *data   = *(uint8_t **)((uint8_t *)pool + OFF_POOL_DATA);
    uint32_t  stride = *(uint32_t *)((uint8_t *)pool + OFF_POOL_STRIDE);
    uint32_t  count  = *(uint32_t *)((uint8_t *)pool + OFF_POOL_COUNT);
    uint32_t *flags  = *(uint32_t **)((uint8_t *)pool + OFF_POOL_FLAGS_ARR);
    uint32_t  mask   = *(uint32_t *)((uint8_t *)pool + OFF_POOL_ACTIVE_MASK);
    if (!peo_ptr_ok(data) || !peo_ptr_ok(flags) || stride <= OFF_INCIDENT_FLAGS ||
        stride > 0x100000U || (stride & 7U) || !count || !mask || count > 2048U) {
        native_lock_drop();
        return 0;
    }

    uint32_t active = 0;
    for (uint32_t i = 0; i < count; ++i) {
        /* 经 LeonidaLoader 0x00d9a7 反汇编实测：已分配槽位满足 (flags[i] & mask) == mask */
        if ((flags[i] & mask) != mask) continue;
        const uint8_t *inc = data + (size_t)i * stride;
        if (!(inc[OFF_INCIDENT_FLAGS] & 0x02U)) ++active;
    }
    native_lock_drop();
    return active;
}

typedef struct EntityPool {
    uint8_t *data;
    uint32_t *flags;
    uint32_t stride, count, mask;
} EntityPool;

static int read_entity_pool(uint32_t rva, uint32_t limit, EntityPool *out) {
    void *pool = *(void *volatile *)(uintptr_t)PS5_VA(rva);
    if (!peo_ptr_ok(pool)) return 0;

    uint8_t  *data   = *(uint8_t **)((uint8_t *)pool + OFF_POOL_DATA);
    uint32_t  stride = *(uint32_t *)((uint8_t *)pool + OFF_POOL_STRIDE);
    uint32_t  count  = *(uint32_t *)((uint8_t *)pool + OFF_POOL_COUNT);
    uint32_t *flags  = *(uint32_t **)((uint8_t *)pool + OFF_POOL_FLAGS_ARR);
    uint32_t  mask   = *(uint32_t *)((uint8_t *)pool + OFF_POOL_ACTIVE_MASK);
    if (!peo_ptr_ok(data) || !peo_ptr_ok(flags) || stride < OFF_ENTITY_ATTACH_KEY + 2U || stride > 0x100000U || (stride & 7U) || !count || !mask || count > limit) return 0;
    *out = (EntityPool){data, flags, stride, count, mask};
    return 1;
}

static int read_ped_pool(EntityPool *out) {
    return read_entity_pool(PS5_RVA_PED_POOL, PEO_PED_POOL_LIMIT, out);
}

static void *ped_at(const EntityPool *pool, uint32_t i) {
    if (i >= pool->count || (pool->flags[i] & pool->mask) != pool->mask) return NULL;
    uint8_t *ped = pool->data + (size_t)i * pool->stride;
    if (ped[OFF_ENTITY_TYPE_BYTE] != 3U || !peo_ptr_ok(*(void **)(ped + OFF_ENTITY_MODEL_INFO))) return NULL;
    return ped;
}

typedef struct PedCandidate {
    void *ped;
    float key;
} PedCandidate;
typedef struct PedSelection {
    PedCandidate items[PEO_MAX_SCANNED_PEDS];
    int count, worst;
} PedSelection;

static void select_nearby(PedSelection *sel, void *ped, float key) {
    if (sel->count < PEO_MAX_SCANNED_PEDS) {
        int i = sel->count++;
        sel->items[i] = (PedCandidate){ped, key};
        if (!i || key > sel->items[sel->worst].key) sel->worst = i;
    } else if (key < sel->items[sel->worst].key) {
        sel->items[sel->worst] = (PedCandidate){ped, key};
        sel->worst = 0;
        for (int i = 1; i < sel->count; ++i)
            if (sel->items[i].key > sel->items[sel->worst].key) sel->worst = i;
    }
}

static PedSelection s_frame_cands, s_camera_cands;
static PeoEntityRef s_frame_refs[PEO_MAX_SCANNED_PEDS];
static PeoEntityRef s_camera_refs[PEO_MAX_SCANNED_PEDS];
static PeoPedSnap s_camera_extra[PEO_MAX_SCANNED_PEDS];
static PeoPedSnap s_witness_cops[PEO_MAX_SCANNED_PEDS];
static struct {
    uint32_t idx;
    PeoEntityRef ref;
} s_ped_new[64];

/* 主快照、相机、定向复查与生成确认共用同一身份校验。原生查询可能跨过
 * 角色离车、归还或回收，前后的地址、类型与完整槽号必须同时一致。 */
/* PPSA38500 01.002.001, component 7. A page contains three item records.
 * Keep all transient component and page accesses under the snapshot lock.
 * See PedSwitcher core.c, pieces(), for this game's wardrobe field layout. */
int peo_worn_items(PeoEntityRef ref, PeoWearable *items, unsigned capacity) {
    if (!peo_ref_valid(ref) || !items || !capacity) return 0;
    int result = 0;
    native_lock_take();
    void *ped = peo_resolve_entity_ref(&ref);
    if (!peo_ptr_ok(ped) || ((const uint8_t *)ped)[OFF_ENTITY_TYPE_BYTE] != 3U) goto done;
    uint32_t slot = peo_entity_slot(ped);
    if ((slot & 0x3e0000U) != 0x60000U) goto done;
    const uint32_t width = *(const uint32_t *)(uintptr_t)PS5_VA(PS5_RVA_ECS_COMP_STRIDE);
    const uint16_t *indices = *(const uint16_t **)(uintptr_t)PS5_VA(PS5_RVA_ECS_INDEX_TABLE);
    typedef struct { const uint8_t *data; uint64_t size; } ComponentPool;
    const ComponentPool *pools = *(const ComponentPool **)(uintptr_t)PS5_VA(PS5_RVA_ECS_POOL_TABLE);
    if (width <= 7 || width > 4096 || !peo_ptr_ok(indices) || !peo_ptr_ok(pools)) goto done;
    uint16_t index = indices[(slot & 0x1ffffU) * width + 7U];
    const ComponentPool pool = pools[7];
    if (index == UINT16_MAX || !peo_ptr_ok(pool.data) || pool.size < 0x170 || pool.size > 0x100000) goto done;
    const uint8_t *look = pool.data + index * pool.size;
    const unsigned count = *(const uint32_t *)(look + 0x160);
    if (!count || count > capacity || count > 128 || 0x168 + ((count + 2)/3)*8 > pool.size) goto done;
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t *page = ((const uint8_t *const *)(look + 0x168))[i/3];
        if (!peo_ptr_ok(page)) goto done;
        const uint8_t *row = page + 0x28 * (i % 3);
        const uint8_t *meta = *(const uint8_t *const *)row;
        const uint64_t *key = *(const uint64_t *const *)(row + 8);
        if (!peo_ptr_ok(meta) || !peo_ptr_ok(key)) goto done;
        items[i] = (PeoWearable){*key, *(const uint32_t *)(meta + 0x54)};
    }
    if (peo_resolve_entity_ref(&ref) == ped && slot == peo_entity_slot(ped)) result = (int)count;
done:
    native_lock_drop();
    return result;
}

enum SnapshotSource { SNAP_FRAME, SNAP_CAMERA, SNAP_REPORTED, SNAP_SPAWN };
enum SnapshotResult { SNAP_EXCLUDED, SNAP_INCLUDED, SNAP_WITNESS_ONLY };
static int same_ped_locked(PeoEntityRef ref, void *ped, uint32_t slot) {
    return peo_ptr_ok(ped) && slot && peo_resolve_entity_ref(&ref) == ped &&
           ((const uint8_t *)ped)[OFF_ENTITY_TYPE_BYTE] == 3U && peo_entity_slot(ped) == slot;
}

int peo_ped_snapshot_current(const PeoPedSnap *p) {
    if (!p || !p->slot || !peo_ref_valid(p->ref) || !peo_ent_exists(p->ref)) return 0;
    /* 与采集快照的尾部复核共用同一临界区。锁内不执行游戏行为查询。 */
    native_lock_take();
    int match = same_ped_locked(p->ref, p->ptr, p->slot);
    native_lock_drop();
    return match;
}

static int read_ped_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoPedSnap *out,
                             enum SnapshotSource source, const void *expected, uint32_t expected_slot) {
    *out = (PeoPedSnap){.incident_id = PEO_INCIDENT_NONE};
    if (!peo_ref_valid(ref) || peo_ref_equal(ref, wardrobe_source)) return 0;
    native_lock_take();
    void *ped = peo_resolve_entity_ref(&ref);
    uint32_t slot = peo_ptr_ok(ped) && ((const uint8_t *)ped)[OFF_ENTITY_TYPE_BYTE] == 3U
                    ? peo_entity_slot(ped) : 0U;
    if (!slot || (expected && ped != expected) || (expected_slot && slot != expected_slot)) {
        native_lock_drop();
        return 0;
    }
    void *law = peo_get_law_comp(slot);
    int cop_hit = law && (*(const uint32_t *)((const uint8_t *)law + OFF_LAWCOMP_FLAGS) & 1U);
    native_lock_drop();

    PeoPedSnap s = {.ptr=ped, .ref=ref, .slot=slot, .incident_id=PEO_INCIDENT_NONE};
    s.is_player = (uint8_t)(ped == ctx->player_ptr || peo_ref_equal(ref, ctx->player_ref));
    s.is_partner = (uint8_t)(peo_ref_valid(ctx->partner_ref) && peo_ref_equal(ref, ctx->partner_ref));
    int witness_only = 0;
    if (source == SNAP_FRAME && !s.is_player && !s.is_partner &&
        peo_ctrl() && peo_ctrl()->cfg.mission_guard_enabled &&
        !peo_is_suspect_in_arrest_session(slot) && !peo_is_cop_in_arrest_session(slot)) {
        int guard = protected_by_script(ref, ctx->player_ref);
        if (guard == PED_SCRIPTED_SCENE) return SNAP_EXCLUDED;
        if (guard == PED_OTHER_SCRIPT) {
            /* 原生出警单位也可能归脚本管理。始终隔离任务权，演出和任务保护期间不采样。 */
            if (ctx->mission_suspended || !peo_ctrl()->cfg.ai_enabled ||
                !peo_ctrl()->cfg.ai_fix_cop_direct_witness) return SNAP_EXCLUDED;
            uint64_t probe[2] = {ref.lo, ref.hi};
            if (!cop_hit && !peo_nat_bool(NAT_PED__IS_PED_A_COP, probe, 2)) return SNAP_EXCLUDED;
            cop_hit = witness_only = 1;
        }
    }
    if (source == SNAP_REPORTED) {
        uint64_t args[2] = { ref.lo, ref.hi };
        if (peo_nat_bool(NAT_ENTITY__ENTITY_IS_IN_ANY_SCRIPTED_SCENE, args, 2)) return 0;
    }
    s.pos = peo_ent_coords(ref);
    if (source == SNAP_CAMERA) {
        float dx = s.pos.x - ctx->player_pos.x, dy = s.pos.y - ctx->player_pos.y;
        if (!(dx*dx + dy*dy <= PEO_CAMERA_RANGE * PEO_CAMERA_RANGE)) return 0;
    }
    s.is_dead = (uint8_t)peo_ent_is_dead(ref);
    s.in_vehicle = (uint8_t)peo_ped_is_in_any_vehicle(ref);
    s.is_cuffed = (uint8_t)peo_ped_is_cuffed(ref);
    s.is_being_arrested = (uint8_t)peo_ped_is_being_arrested(ref);
    uint64_t args[2] = { ref.lo, ref.hi };
    s.is_cop = (uint8_t)(cop_hit || peo_nat_bool(NAT_PED__IS_PED_A_COP, args, 2));

    native_lock_take();
    if (!same_ped_locked(ref, ped, slot)) {
        native_lock_drop();
        return 0;
    }
    void *c4a = peo_get_c4a(slot);
    if (c4a) {
        /* 归还中仍能查到旧组件时整条样本作废，避免把原案误判成已清案。 */
        if (!peo_c4a_owned_by(c4a, ped)) {
            native_lock_drop();
            return 0;
        }
        int32_t wl = peo_c4a_get_wanted_level(c4a);
        s.wanted_level = (uint8_t)(wl > 0 ? (wl > 5 ? 5 : wl) : 0);
        s.wanted_score = peo_c4a_get_wanted_score(c4a);
        s.incident_id = peo_c4a_get_incident_id(c4a);
    }
    native_lock_drop();
    *out = s;
    return witness_only ? SNAP_WITNESS_ONLY : SNAP_INCLUDED;
}

/* 只读警员单独保存，不参加常规派警、主动选敌和拘捕。被其直接攻击的队员可以自卫。 */
static void frame_append_ped(PeoFrameCtx *ctx, PeoEntityRef ref) {
    if (ctx->ped_count + ctx->witness_cop_count + ctx->fallen_cop_count >= PEO_MAX_SCANNED_PEDS) return;
    PeoPedSnap s;
    int result = read_ped_snapshot(ctx, ref, &s, SNAP_FRAME, NULL, 0);
    if (result == SNAP_WITNESS_ONLY) {
        if (!s.is_cop || s.is_player || s.is_partner) return;
        if (s.is_dead) {
            /* 两份互斥名单共用原缓冲区，从两端填入，容量仍由上方的总数约束。 */
            int tail = PEO_MAX_SCANNED_PEDS - ++ctx->fallen_cop_count;
            s_witness_cops[tail] = s;
            ctx->fallen_cops = &s_witness_cops[tail];
            return;
        }
        ctx->witness_cops = s_witness_cops;
        s_witness_cops[ctx->witness_cop_count++] = s;
    } else if (result == SNAP_INCLUDED) {
        if (s.is_cop && !s.is_dead) ctx->cop_count++;
        ctx->peds[ctx->ped_count++] = s;
    }
}

/* 相机关掉后不再有补充快照。只复查已经指名上报的原人，不能沿用旧指针。 */
int peo_read_reported_ped(const PeoFrameCtx *ctx, PeoEntityRef ref, const void *expected_ped,
                          uint32_t slot, PeoPedSnap *out) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !out || !slot ||
        !peo_ref_valid(ref) || peo_ref_equal(ref, ctx->player_ref) || !peo_ent_exists(ref)) return 0;
    return expected_ped && read_ped_snapshot(ctx, ref, out, SNAP_REPORTED, expected_ped, slot) &&
           !out->is_player && !out->is_cop &&
           !out->is_partner && !peo_is_virtual_anchor_slot(slot);
}

/* 只有打开相机才做补充筛选。普通人、警员、乘客、队员等使用相同的距离排序。 */
static void camera_extras(PeoFrameCtx *ctx, int refs) {
    ctx->camera_extra = s_camera_extra;
    for (int i = 0; i < refs; ++i) {
        PeoEntityRef ref = s_camera_refs[i];
        int known = 0;
        for (int j = 0; j < ctx->ped_count; ++j)
            if (peo_ref_equal(ref, ctx->peds[j].ref)) { known = 1; break; }
        if (known || peo_ref_equal(ref, ctx->player_ref) || !peo_ent_exists(ref) ||
            !peo_ent_on_screen(ref) || peo_ent_is_dead(ref)) continue;
        PeoPedSnap *s = &s_camera_extra[ctx->camera_extra_count];
        if (read_ped_snapshot(ctx, ref, s, SNAP_CAMERA, NULL, 0) &&
            !s->is_player && !s->is_dead && !peo_is_virtual_anchor_slot(s->slot))
            ++ctx->camera_extra_count;
    }
}

void peo_frame_refresh(PeoFrameCtx *ctx) {
    g_current_frame = ctx;
    peo_memset(ctx, 0, sizeof(*ctx));
    ctx->now_ms            = peo_game_time_ms();
    ctx->player_ptr        = peo_get_local_player_ptr();

    /* 读档/黑屏阶段前端 HUD 或本地主角未就绪时，跳过对象池扫描与 Native 查询 */
    if (!peo_hud_is_ready() || !peo_ptr_ok(ctx->player_ptr)) {
        task_policy_begin(&g_task_policy, (PeoEntityRef){0}, ctx->now_ms);
        reset_down_samples();
        return;
    }

    ctx->player_ref        = peo_player_ped_id();
    ctx->partner_ref       = peo_player_partner_ped();

    if (peo_ref_valid(ctx->player_ref) && peo_ent_exists(ctx->player_ref) &&
        peo_resolve_entity_ref(&ctx->player_ref) == ctx->player_ptr) {
        ctx->player_valid        = 1;
        ctx->player_pos          = peo_ent_coords(ctx->player_ref);
        ctx->player_wanted_level = (uint8_t)peo_player_get_wanted(ctx->player_ref);
    } else {
        task_policy_begin(&g_task_policy, (PeoEntityRef){0}, ctx->now_ms);
        reset_down_samples();
        return;
    }
    ctx->mission_suspended = (uint8_t)peo_mission_guard_update(ctx->now_ms);
    task_policy_begin(&g_task_policy, ctx->mission_suspended ? (PeoEntityRef){0} : ctx->player_ref,
                      ctx->now_ms);
    if (!ctx->mission_suspended) update_language(ctx->now_ms);
    if (ctx->mission_suspended || !peo_ref_equal(ctx->player_ref, down_owner)) {
        reset_down_samples();
        down_owner = ctx->player_ref;
    }

    if (ctx->mission_suspended) return;
    ctx->active_incidents = peo_count_active_law_incidents();

    /* 全池持锁完成筛选，并立即把裸指针转为带代际校验的引用，防止后续跨调用悬垂解引用。 */
    int camera = peo_uiapp_is_running(PS5_UIAPP_HASH_CELL_CAMERA);
    s_frame_cands.count = s_camera_cands.count = 0;
    int ref_count = 0, camera_count = 0;

    native_lock_take();
    EntityPool pool;
    if (!read_ped_pool(&pool)) {
        native_lock_drop();
        return;
    }

    for (uint32_t i = 0; i < pool.count; ++i) {
        void *ped = ped_at(&pool, i);
        if (!ped) continue;
        float key;
        uint32_t slot = peo_entity_slot(ped);
        int priority = (ped == ctx->player_ptr);
        if (!priority && slot) {
            if (peo_is_gang_member_slot(slot) || peo_is_suspect_in_arrest_session(slot) ||
                peo_is_virtual_anchor_slot(slot)) {
                priority = 1;
            } else {
                void *law = peo_get_law_comp(slot);
                if (law && (*(const uint32_t *)((const uint8_t *)law + OFF_LAWCOMP_FLAGS) & 1U)) {
                    priority = 1;
                } else {
                    void *c4a = peo_get_c4a(slot);
                    if (peo_c4a_owned_by(c4a, ped) && peo_c4a_get_wanted_level(c4a) > 0) priority = 1;
                }
            }
        }
        key = -1.0f;
        if (!priority || camera) {
            /* 只用持锁的行人自身坐标做粗排，不解引用离车时可能失效的父车。
             * 乘员的实际位置和相机距离在锁外由 GET_ENTITY_COORDS 确定。 */
            const uint8_t *coord_ent = (const uint8_t *)ped;
            float px = *(const float *)(coord_ent + 0x70U) + (float)(*(const int16_t *)(coord_ent + 0x7CU)) * 32.0f;
            float py = *(const float *)(coord_ent + 0x74U) + (float)(*(const int16_t *)(coord_ent + 0x7EU)) * 32.0f;
            float dx = px - ctx->player_pos.x;
            float dy = py - ctx->player_pos.y;
            key = (__builtin_isfinite(dx) && __builtin_isfinite(dy)) ? (dx * dx + dy * dy) : 1e30f;
        }

        select_nearby(&s_frame_cands, ped, priority ? -1.f : key);
        if (camera && ped != ctx->player_ptr)
            select_nearby(&s_camera_cands, ped, key);
    }

    for (int i = 0; i < s_frame_cands.count; ++i) {
        void *ped = s_frame_cands.items[i].ped;
        PeoEntityRef ref;
        if (peo_build_entity_ref(ped, &ref) && peo_resolve_entity_ref(&ref) == ped) {
            s_frame_refs[ref_count++] = ref;
        }
    }
    for (int i = 0; i < s_camera_cands.count; ++i) {
        void *ped = s_camera_cands.items[i].ped;
        PeoEntityRef ref;
        if (peo_build_entity_ref(ped, &ref) && peo_resolve_entity_ref(&ref) == ped)
            s_camera_refs[camera_count++] = ref;
    }
    native_lock_drop();

    for (int i = 0; i < ref_count && ctx->ped_count < PEO_MAX_SCANNED_PEDS; ++i) {
        PeoEntityRef ref = s_frame_refs[i];
        if (!peo_ent_exists(ref)) continue;

        frame_append_ped(ctx, ref);
    }
    if (camera_count) camera_extras(ctx, camera_count);
}

int peo_veh_seat_count(PeoEntityRef veh) {
    if (!peo_ref_valid(veh) || !peo_ent_exists(veh)) return 0;
    uint64_t model = peo_ent_model(veh);
    if (!model) return 0;
    uint64_t args[2] = { model, 0ULL };
    int n = peo_nat_i32(NAT_VEHICLE_GET_VEHICLE_MODEL_NUMBER_OF_SEATS, args, 2);
    return (n > 0 && n <= 64) ? n : 0;
}

int peo_veh_is_police_ptr(void *veh, PeoEntityRef ref) {
    const uint8_t *v = (const uint8_t *)veh;
    if (!peo_ptr_ok(veh) || !peo_ref_valid(ref) || peo_resolve_entity_ref(&ref) != veh ||
        v[OFF_ENTITY_TYPE_BYTE] != 2U || !peo_ptr_ok(*(void *const *)(v + OFF_ENTITY_MODEL_INFO))) return 0;
    /* Class 18 还包括救护车和消防车。只让执法车辆押送。 */
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_VEHICLE__IS_LAW_ENFORCEMENT_VEHICLE, args, 2);
}

/* 标准平民默认关系组哈希已移至 game_api.h 统一定义 */

static int peo_model_is_loaded_u64(uint64_t model_key) {
    if (!model_key) return 0;
    uint64_t load_args[2] = { model_key, 0ULL };
    return peo_nat_bool(NAT_STREAMING_HAS_MODEL_LOADED, load_args, 2);
}

uint64_t peo_pick_loaded_civilian_model(const PeoFrameCtx *ctx) {
    if (!ctx) return 0ULL;

    /* 1. 优先复用本局已实测安全生成过且仍驻留内存的标准平民模型 */
    if (g_last_good_civ_model &&
        g_last_good_civ_model != 0xfbf1dae41545b75dULL &&
        g_last_good_civ_model != 0x6b13b6b43f959856ULL &&
        !gang_model_faction(g_last_good_civ_model) &&
        peo_model_is_loaded_u64(g_last_good_civ_model)) {
        return g_last_good_civ_model;
    }

    /* 2. 严格只接受默认关系组为 CIVMALE/CIVFEMALE 且非主角非帮派的已加载普通平民模型 */
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->is_player || p->is_partner || p->is_cop || p->is_dead) continue;
        if (p->wanted_level > 0 || p->is_cuffed) continue;
        if (peo_is_virtual_anchor_slot(p->slot) || peo_is_gang_member_slot(p->slot) || peo_is_suspect_in_arrest_session(p->slot)) continue;
        if (!peo_ped_is_human(p->ref)) continue;

        uint64_t model_key = peo_ent_model(p->ref);
        if (!model_key ||
            model_key == 0xfbf1dae41545b75dULL ||
            model_key == 0x6b13b6b43f959856ULL ||
            gang_model_faction(model_key) ||
            !peo_model_is_loaded_u64(model_key)) continue;

        uint32_t def_rel = peo_ped_get_default_rel_group(p->ref);
        if (def_rel == PEO_REL_CIVMALE || def_rel == PEO_REL_CIVFEMALE) {
            return model_key;
        }
    }
    return 0ULL;
}

static int finish_ped_request(PeoAsyncPedSpawn *req, int result) {
    if (req->active) {
        req->active = 0;
        peo_streaming_release_model_u64(req->model_key);
    }
    return result;
}

void peo_async_ped_cancel(PeoAsyncPedSpawn *req) {
    if (!req) return;
    finish_ped_request(req, -1);
    peo_memset(req, 0, sizeof(*req));
}

int peo_model_is_ped(uint64_t key) {
    return key && peo_nat_bool(NAT_STREAMING_IS_MODEL_A_PED, &key, 1);
}

int peo_async_ped_start(PeoAsyncPedSpawn *req, const PeoFrameCtx *ctx,
                        uint64_t model_key, PeoVec3 pos, float heading,
                        uint8_t tag, uint8_t extra_u8) {
    if (!req || !ctx || !ctx->player_valid || ctx->mission_suspended ||
        !peo_ref_valid(ctx->player_ref) || !model_key ||
        !(pos.x > -32768.f && pos.x < 32768.f && pos.y > -32768.f && pos.y < 32768.f &&
          pos.z > -100.f && pos.z < 2700.f && heading >= -6.283186f && heading <= 6.283186f))
        return -1;
    if (req->active || (g_spawn_clock_set && ctx->now_ms - g_last_spawn_req_ms < 400U)) return 0;
    g_spawn_clock_set = 1;
    g_last_spawn_req_ms = ctx->now_ms;
    peo_memset(req, 0, sizeof(*req));
    req->active    = 1;
    req->tag       = tag;
    req->extra_u8  = extra_u8;
    req->start_ms  = ctx->now_ms;
    req->model_key = model_key;
    req->pos       = pos;
    req->heading   = heading;

    req->owner = ctx->player_ref;
    /* 经反汇编 STREAMING::REQUEST_MODEL (0x070D1E10) 实测：传 64 位 model_key */
    uint64_t req_args[2] = { model_key, 0ULL };
    peo_nat_void(NAT_STREAMING_REQUEST_MODEL, req_args, 2);
    return 1;
}

/* 01.002.001 的 0x07078C90 使用独立队列和请求号，不分配脚本 Task<Ped>。
 * 0x070E40FC、0x070E4113 初始化未指定外观、区域和空列表的默认值。 */
typedef struct {
    uint64_t model, reserved08;
    float position[4], heading;
    uint8_t mission_entity, script_host, reserved26[6];
    uint32_t outfit[3], reserved38[3], script, region;
    uint32_t capacity, count, items[16], reserved94[3];
} PedRequest;
_Static_assert(sizeof(PedRequest) == 0xa0 && __builtin_offsetof(PedRequest, position) == 0x10 &&
               __builtin_offsetof(PedRequest, mission_entity) == 0x24 &&
               __builtin_offsetof(PedRequest, outfit) == 0x2c &&
               __builtin_offsetof(PedRequest, items) == 0x54, "ped queue ABI");

enum { PED_QUEUE_BUSY = 1, PED_QUEUE_NO_SCRIPT = 2, PED_QUEUE_ACCEPTED = 5 };

static int32_t submit_ped_request(const PeoAsyncPedSpawn *req, uint32_t *status) {
    typedef int32_t (*QueueFn)(PedRequest *, void *, uint32_t *);
    _Alignas(16) PedRequest block;
    _Alignas(32) uint8_t callbacks[0x60];
    peo_memset(&block, 0, sizeof(block));
    peo_memset(callbacks, 0, sizeof(callbacks));
    block.model = req->model_key;
    block.position[0] = req->pos.x;
    block.position[1] = req->pos.y;
    block.position[2] = req->pos.z;
    block.heading = req->heading;
    block.mission_entity = block.script_host = 1;
    block.outfit[2] = 0xff030025U;
    block.region = UINT32_MAX;
    block.capacity = 16;
    return ((QueueFn)(uintptr_t)PS5_VA(PS5_RVA_FN_PED_QUEUE))(&block, callbacks, status);
}

static int spawned_ped_matches(const PeoAsyncPedSpawn *req, const PeoPedSnap *ped) {
    if (peo_ref_equal(req->owner, ped->ref) || ped->is_being_arrested || ped->wanted_score > 0 ||
        (ped->incident_id && ped->incident_id != PEO_INCIDENT_NONE) ||
        !ped->slot || !ped->ptr || ped->is_player || ped->is_partner || ped->is_dead ||
        (!!ped->is_cop != (req->tag == PEO_DUTY_BUDDY_TAG || req->tag == PEO_UNIFORM_TAG)) ||
        ped->is_cuffed || ped->in_vehicle || ped->wanted_level ||
        peo_is_virtual_anchor_slot(ped->slot) || peo_is_gang_member_slot(ped->slot) ||
        peo_is_suspect_in_arrest_session(ped->slot)) return 0;
    /* 地面编队独立集合点相隔至少 2.9 米。保留全池、唯一新角色、模型和身份核对。 */
    float dx = ped->pos.x - req->pos.x, dy = ped->pos.y - req->pos.y;
    float dz = ped->pos.z - req->pos.z;
    float tolerance_sq = req->tag == 4U && req->separated_seats ? 1.0f : 0.25f;
    return dx * dx + dy * dy <= tolerance_sq && dz >= -1.25f && dz <= 1.25f;
}

int peo_async_ped_poll(PeoAsyncPedSpawn *req, const PeoFrameCtx *ctx,
                       PeoEntityRef *out_ref, void **out_ptr) {
    if (out_ref) *out_ref = (PeoEntityRef){0};
    if (out_ptr) *out_ptr = NULL;
    if (!req || !req->active || !ctx) return -1;
    if (!ctx->player_valid) return 0; /* 不在读档期间调用释放接口，恢复时由入口统一取消 */
    if (ctx->mission_suspended ||
        !peo_ref_equal(req->owner, ctx->player_ref) ||
        ctx->now_ms - req->start_ms > (req->spawn_sent ? 4000U : 2500U))
        return finish_ped_request(req, -1);

    if (!req->spawn_sent) {
        if (req->queue_status && ctx->now_ms - req->last_submit_ms < 250U) return 0;
        if (peo_model_is_loaded_u64(req->model_key)) {
            native_lock_take();
            EntityPool pool;
            if (!read_ped_pool(&pool)) {
                native_lock_drop();
                return finish_ped_request(req, -1);
            }
            req->pool_base = (uintptr_t)pool.data;
            req->pool_flags = (uintptr_t)pool.flags;
            req->pool_mask = pool.mask;
            req->pool_count = pool.count;
            req->pool_stride = pool.stride;
            peo_memset(req->occupied, 0, sizeof(req->occupied));
            uint32_t available = 0;
            for (uint32_t i = 0; i < pool.count; ++i) {
                if ((pool.flags[i] & pool.mask) == pool.mask)
                    req->occupied[i >> 3] |= (uint8_t)(1U << (i & 7U));
                else ++available;
            }
            if (!available) {
                native_lock_drop();
                return finish_ped_request(req, -1);
            }
            uint32_t status = 0;
            int32_t id = submit_ped_request(req, &status);
            native_lock_drop();
            if (status != req->queue_status)
                peo_logf("[Spawn] 行人队列 status=%u id=%d", status, id);
            req->queue_status = status;
            req->last_submit_ms = ctx->now_ms;
            if (status == PED_QUEUE_BUSY || status == PED_QUEUE_NO_SCRIPT) {
                return 0;
            }
            if (status != PED_QUEUE_ACCEPTED || id == -1) return finish_ped_request(req, -1);
            req->raw_handle = (uint32_t)id;
            req->spawn_sent = 1;
            req->start_ms = ctx->now_ms;
            peo_logf("[Spawn] 已提交行人生成 model=0x%llx id=%u pos=(%.1f,%.1f,%.1f)",
                     (unsigned long long)req->model_key, req->raw_handle,
                     req->pos.x, req->pos.y, req->pos.z);
        }
        return 0;
    }

    int new_count = 0;
    native_lock_take();
    EntityPool pool;
    if (!read_ped_pool(&pool) || req->pool_base != (uintptr_t)pool.data ||
        req->pool_flags != (uintptr_t)pool.flags || req->pool_mask != pool.mask ||
        req->pool_count != pool.count || req->pool_stride != pool.stride) {
        native_lock_drop();
        return finish_ped_request(req, -1);
    }
    for (uint32_t i = 0; i < pool.count && new_count < 64; ++i) {
        uint8_t bit = (uint8_t)(1U << (i & 7U));
        if (req->occupied[i >> 3] & bit) continue;
        void *candidate = ped_at(&pool, i);
        PeoEntityRef ref;
        if (!candidate || !peo_build_entity_ref(candidate, &ref) ||
            peo_resolve_entity_ref(&ref) != candidate) continue;
        s_ped_new[new_count].idx = i;
        s_ped_new[new_count].ref = ref;
        ++new_count;
    }
    native_lock_drop();

    /* 遍历候选，拒绝歧义。已出现的路人后续即使走进生成点也不认领。 */
    PeoPedSnap match = {0};
    uint32_t match_index = 0;
    for (int k = 0; k < new_count; ++k) {
        uint32_t i = s_ped_new[k].idx;
        PeoEntityRef ref = s_ped_new[k].ref;
        uint8_t bit = (uint8_t)(1U << (i & 7U));
        uint64_t model = peo_ent_model(ref);
        if (!model) continue;
        req->occupied[i >> 3] |= bit;
        if (model != req->model_key) continue;
        PeoPedSnap snap = {0};
        if (!read_ped_snapshot(ctx, ref, &snap, SNAP_SPAWN, NULL, 0)) continue;
        if (!spawned_ped_matches(req, &snap)) continue;
        if (match.ptr) {
            peo_logf("[Spawn] 同一生成点出现多个匹配行人，放弃认领");
            return finish_ped_request(req, -1);
        }
        match = snap;
        match_index = i;
    }
    if (!match.ptr) return 0;

    int still_valid = 0;
    native_lock_take();
    if (read_ped_pool(&pool) && req->pool_base == (uintptr_t)pool.data &&
        ped_at(&pool, match_index) == match.ptr &&
        peo_resolve_entity_ref(&match.ref) == match.ptr &&
        peo_entity_slot(match.ptr) == match.slot) {
        still_valid = 1;
    }
    native_lock_drop();
    if (!still_valid || peo_ent_model(match.ref) != req->model_key)
        return finish_ped_request(req, -1);
    uint32_t group = peo_ped_get_default_rel_group(match.ref);
    if (group == PEO_REL_CIVMALE || group == PEO_REL_CIVFEMALE)
        g_last_good_civ_model = req->model_key;
    if (req->tag == PEO_UNIFORM_TAG) {
        /* A wardrobe model must never be a witness, backup or camera candidate. */
        invalidate_ped_samples(match.ref, 0);
        wardrobe_source = match.ref;
    } else remember_owned_ped(match.ref, ctx->player_ref);
    if (out_ref) *out_ref = match.ref;
    if (out_ptr) *out_ptr = match.ptr;
    return finish_ped_request(req, 1);
}

/* ==================== 犯罪上报、派警、电台、HUD 与按键 ==================== */
/* 01.002.001 的 LAW::REPORT_CRIME 从报告的 +8 开始解析事件。 */
void peo_submit_report_crime(PeoEntityRef suspect, PeoVec3 pos, uint32_t crime_hash) {
    if (!peo_ref_valid(suspect)) return;
    _Alignas(16) uint8_t buf[0x110];
    const uint32_t flag8c = 2U;
    peo_memset(buf, 0, sizeof(buf));
    peo_memcpy(buf + 0x18, &pos.x, sizeof(float));
    peo_memcpy(buf + 0x1C, &pos.y, sizeof(float));
    peo_memcpy(buf + 0x20, &pos.z, sizeof(float));
    peo_memcpy(buf + 0x28, &crime_hash, sizeof(uint32_t));
    peo_memcpy(buf + 0x2C, &suspect.lo, sizeof(uint64_t));
    peo_memcpy(buf + 0x34, &suspect.hi, sizeof(uint64_t));
    peo_memcpy(buf + 0x8C, &flag8c, sizeof(uint32_t));
    buf[0x92] = 1;
    buf[0x97] = 1;
    buf[0x9A] = 1;
    buf[0x9D] = 1;

    uint64_t args[1] = { (uint64_t)(uintptr_t)buf };
    peo_nat_void(NAT_LAW_REPORT_CRIME, args, 1);
}

void peo_create_dispatch_response(PeoEntityRef target, PeoVec3 pos, uint32_t jurisdiction) {
    if (!peo_ref_valid(target)) return;
    /* 经反汇编 0x06FBD1AD..0x06FBD1E8 实测的 9 槽参数布局：+0x38 (args[7]) 为 jurisdiction */
    uint64_t args[9];
    args[0] = target.lo;
    args[1] = target.hi;
    args[2] = peo_pack_xy(pos.x, pos.y);
    args[3] = peo_pack_z(pos.z);
    args[4] = 0;
    args[5] = 0;
    args[6] = 0;
    args[7] = (uint64_t)jurisdiction;
    args[8] = 0;
    peo_nat_void(NAT_LAW__CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS, args, 9);
}

void peo_scanner_audio_apply(int active) {
    int want = active ? 1 : 0;
    if (want == g_last_scanner_state) return;
    g_last_scanner_state = want;

    /* 经 PS5 eboot.bin 0x06ACFB70 实测：AUDIO::_SET_SCRIPT_AUDIO_MODE 写入 RVA 0x0C58431C：
     * mode=2 -> 开启全局 2D 警察调度无线电（非玩家通缉蓝圈也会播送给玩家）；
     * mode=0 -> 恢复默认模式（仅玩家自身被通缉时走原版无线电，非玩家通缉不播送）。 */
    uint64_t a_mode[1] = { want ? 2ULL : 0ULL };
    peo_nat_void(NAT_AUDIO__SET_SCRIPT_AUDIO_MODE, a_mode, 1);

    if (want) {
        uint64_t a_en[1] = { 1ULL };
        peo_nat_void(NAT_AUDIO__SET_IS_POLICE_REPORTING_ENABLED, a_en, 1);
    }

    PeoControlPage *ctrl = peo_ctrl();
    if (ctrl && ctrl->magic == PEO_CTRL_MAGIC) {
        ctrl->tel.scanner_active = (uint8_t)want;
    }
}

int peo_hud_is_ready(void) {
    uint8_t ready = *(volatile uint8_t *)(uintptr_t)PS5_VA(PS5_RVA_HUD_UI_READY_FLAG);
    if (!ready) return 0;
    void *mgr = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_HUD_FRONTEND_MGR);
    return mgr != NULL ? 1 : 0;
}

/* 仅启动提示使用原生左上角帮助队列。交给游戏控制时长和排队，不清除已有提示。 */
int peo_hud_show_welcome(void) {
    if (!g_current_frame || !g_current_frame->player_valid ||
        g_current_frame->mission_suspended || !peo_hud_is_ready()) return 0;
    void *mgr = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_HUD_FRONTEND_MGR);
    if (!peo_ptr_ok(mgr)) return 0;
    typedef void (*HudHelpFn)(void *, const char *);
    ((HudHelpFn)(uintptr_t)PS5_VA(PS5_RVA_HUD_SHOW_HELP_TEXT))(mgr, "PEO " PEO_VERSION_STR " 已加载");
    return 1;
}

/* 日常操作只显示短时反馈，不向左上角帮助队列追加操作提示。 */
static uint32_t hud_last_text_ms;
static int hud_text_shown;
static int display_hud_text(const char *text, int notice) {
    if (!text || !*text || !g_current_frame || !g_current_frame->player_valid ||
        g_current_frame->mission_suspended || !peo_hud_is_ready()) return 0;
    uint32_t now = g_current_frame->now_ms;
    if (notice && hud_text_shown && now - hud_last_text_ms < 1500U) return 0;
    void *mgr = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_HUD_TEXT_MGR);
    if (!peo_ptr_ok(mgr)) return 0;
    typedef void (*HudSetTextFn)(void *, const char *);
    ((HudSetTextFn)(uintptr_t)PS5_VA(PS5_RVA_HUD_OBJ_TEXT_SET))(mgr, text);
    uint64_t args[1] = { 1500U };
    peo_nat_void(PS5_RVA_HUD_OBJ_NATIVE, args, 1);
    hud_last_text_ms = now;
    hud_text_shown = 1;
    return 1;
}

void peo_hud_show_text(const char *text) { (void)display_hud_text(text, 0); }
int peo_hud_try_notice(const char *text) { return display_hud_text(text, 1); }

float peo_pad_axis(uint32_t input_hash) {
    uint64_t args[2] = { 0ULL, (uint64_t)input_hash };
    return peo_nat_f32(NAT_PAD_GET_CONTROL_NORMAL, args, 2);
}

int peo_pad_pressed(uint32_t input_hash) {
    uint64_t args[2] = { 0ULL, (uint64_t)input_hash };
    return peo_nat_bool(NAT_PAD_IS_CONTROL_PRESSED, args, 2);
}

int peo_pad_just_pressed(uint32_t input_hash) {
    uint64_t args[2] = { 0ULL, (uint64_t)input_hash };
    return peo_nat_bool(NAT_PAD_IS_CONTROL_JUST_PRESSED, args, 2);
}

void peo_pad_disable_action(uint32_t input_hash) {
    uint64_t args[3] = { 0ULL, (uint64_t)input_hash, 1ULL };
    peo_nat_void(NAT_PAD_DISABLE_CONTROL_ACTION, args, 3);
}

int peo_ped_is_phone_active(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0;
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_MOBILE__IS_PED_MOBILE_PHONE_ACTIVE, args, 2);
}

/* ==================== 高频 Native 强类型封装 ==================== */
int peo_ent_exists(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0;
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_ENTITY_DOES_ENTITY_EXIST, args, 2);
}

int peo_ent_is_dead(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 1;
    uint64_t args[3] = { ref.lo, ref.hi, 0 };
    return peo_nat_bool(NAT_ENTITY_IS_ENTITY_DEAD, args, 3);
}

PeoVec3 peo_ent_coords(PeoEntityRef ref) {
    PeoVec3 zero = {0.0f, 0.0f, 0.0f};
    if (!peo_ref_valid(ref)) return zero;
    uint64_t args[3] = { ref.lo, ref.hi, 1 };
    return peo_nat_vec3(NAT_ENTITY_GET_ENTITY_COORDS, args, 3);
}

float peo_ent_heading(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0.0f;
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_f32(NAT_ENTITY_GET_ENTITY_HEADING, args, 2);
}

float peo_ent_speed(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0.0f;
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_f32(NAT_ENTITY_GET_ENTITY_SPEED, args, 2);
}

uint64_t peo_ent_model(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0ULL;
    uint64_t args[2] = { ref.lo, ref.hi };
    /* 经反汇编 GET_ENTITY_MODEL (0x06F5C21F) 实测：返回完整 64 位模型哈希 */
    return peo_nat_u64(NAT_ENTITY_GET_ENTITY_MODEL, args, 2);
}

int32_t peo_ent_interior(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return -1;
    uint64_t args[2] = {ref.lo, ref.hi};
    return peo_nat_i32(NAT_INTERIOR_GET_INTERIOR_FROM_ENTITY, args, 2);
}

int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) {
    if (!peo_ref_valid(a) || !peo_ref_valid(b)) return 0;
    uint64_t args[6] = { a.lo, a.hi, b.lo, b.hi, 17, 0 };
    return peo_nat_bool(NAT_ENTITY_HAS_ENTITY_CLEAR_LOS_TO_ENTITY, args, 6);
}

int peo_ent_damaged_by(PeoEntityRef victim, PeoEntityRef attacker) {
    if (!peo_ref_valid(victim) || !peo_ref_valid(attacker)) return 0;
    /* 经 NpcCrimeReport.asi 0x3BCB92BC0 实测：6 槽参数末尾两项均为 1 */
    uint64_t args[6] = { victim.lo, victim.hi, attacker.lo, attacker.hi, 1, 1 };
    return peo_nat_bool(NAT_ENTITY_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY, args, 6);
}

void peo_ent_clear_last_damage(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[2] = { ref.lo, ref.hi };
    peo_nat_void(NAT_ENTITY_CLEAR_ENTITY_LAST_DAMAGE_ENTITY, args, 2);
}

void peo_ent_set_coords(PeoEntityRef ref, PeoVec3 pos) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[9] = { ref.lo, ref.hi, peo_pack_xy(pos.x, pos.y), peo_pack_z(pos.z), 0, 0, 0, 1, 0 };
    peo_nat_void(NAT_ENTITY_SET_ENTITY_COORDS, args, 9);
}

void peo_ent_set_visible(PeoEntityRef ref, int visible) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)(visible ? 1 : 0), 0 };
    peo_nat_void(NAT_ENTITY_SET_ENTITY_VISIBLE, args, 4);
}

void peo_ent_set_invincible(PeoEntityRef ref, int inv) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)(inv ? 1 : 0) };
    peo_nat_void(NAT_ENTITY_SET_ENTITY_INVINCIBLE, args, 3);
}

void peo_ent_set_collision(PeoEntityRef ref, int enable) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[5] = { ref.lo, ref.hi, (uint64_t)(enable ? 1 : 0), 0, 0 };
    peo_nat_void(NAT_ENTITY_SET_ENTITY_COLLISION, args, 5);
}

void peo_ent_freeze(PeoEntityRef ref, int freeze) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)(freeze ? 1 : 0) };
    peo_nat_void(NAT_ENTITY_FREEZE_ENTITY_POSITION, args, 3);
}

void peo_ent_set_mission(PeoEntityRef ref, int mission) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)(mission ? 1 : 0), (uint64_t)(mission ? 1 : 0) };
    peo_nat_void(NAT_ENTITY_SET_ENTITY_AS_MISSION_ENTITY, args, 4);
}

void peo_ent_set_alpha(PeoEntityRef ref, int alpha) {
    if (!peo_ref_valid(ref)) return;
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)(uint32_t)alpha, 0 };
    peo_nat_void(NAT_ENTITY_SET_ENTITY_ALPHA, args, 4);
}

static int arrest_retains_ped(const PeoPedSnap *ped) {
    if (!ped->slot || !ped->ptr || ped->is_dead) return 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
        if (!s->active) continue;
        if ((s->suspect_slot == ped->slot && peo_ref_equal(s->suspect_ref, ped->ref)) ||
            (s->cop_slot == ped->slot && peo_ref_equal(s->cop_ref, ped->ref))) return 1;
    }
    return 0;
}

/* 归还或删除后，后续模块不能再沿用这次扫描的指针。原位失效以保留其他
 * 样本的地址。仅归还时允许正在接管同一人的拘捕会话继续使用主快照。 */
static void invalidate_ped_samples(PeoEntityRef ref, int keep_arrest) {
    forget_owned_ped(ref);
    PeoFrameCtx *ctx = g_current_frame;
    if (!ctx) return;
    const PeoPedSnap removed = {.is_dead = 1, .incident_id = PEO_INCIDENT_NONE};
    for (int i = 0; i < ctx->ped_count; ++i) {
        PeoPedSnap *ped = &ctx->peds[i];
        if (!peo_ref_equal(ped->ref, ref) || (keep_arrest && arrest_retains_ped(ped))) continue;
        if (ped->is_cop && !ped->is_dead && ctx->cop_count > 0) --ctx->cop_count;
        *ped = removed;
    }
    if (ctx->camera_extra == s_camera_extra) {
        for (int i = 0; i < ctx->camera_extra_count; ++i) {
            if (peo_ref_equal(s_camera_extra[i].ref, ref)) s_camera_extra[i] = removed;
        }
    }
    if (ctx->witness_cops == s_witness_cops)
        for (int i = 0; i < ctx->witness_cop_count; ++i)
            if (peo_ref_equal(s_witness_cops[i].ref, ref)) s_witness_cops[i] = removed;
}

void peo_ent_delete(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return;
    PeoEntityRef tmp = ref;
    uint64_t args[1] = { (uint64_t)(uintptr_t)&tmp };
    invalidate_ped_samples(ref, 0);
    peo_nat_void(NAT_ENTITY_DELETE_ENTITY, args, 1);
}

PeoEntityRef peo_player_ped_id(void) {
    return peo_nat_ref(NAT_PLAYER_PLAYER_PED_ID, NULL, 0);
}

PeoEntityRef peo_player_partner_ped(void) {
    return peo_nat_ref(NAT_PLAYER__GET_PARTNER_PED, NULL, 0);
}

int peo_player_get_wanted(PeoEntityRef player_ref) {
    if (!peo_ref_valid(player_ref)) return 0;
    /* 经反汇编 0x06BB9B40 实测：GTA VI 中直接传 16 字节玩家 EntityRef */
    uint64_t args[2] = { player_ref.lo, player_ref.hi };
    return peo_nat_i32(NAT_PLAYER_GET_PLAYER_WANTED_LEVEL, args, 2);
}

void peo_player_set_wanted(PeoEntityRef player_ref, int stars) {
    if (!peo_ref_valid(player_ref)) return;
    if (stars < 0) stars = 0;
    if (stars > 5) stars = 5;
    uint64_t args[4] = { player_ref.lo, player_ref.hi, (uint64_t)stars, 0 };
    peo_nat_void(NAT_PLAYER_SET_PLAYER_WANTED_LEVEL, args, 4);
}

void peo_player_clear_wanted(PeoEntityRef player_ref) {
    if (!peo_ref_valid(player_ref)) return;
    uint64_t a3[3] = { player_ref.lo, player_ref.hi, 1ULL };
    uint64_t args[2] = { player_ref.lo, player_ref.hi };
    peo_nat_void(NAT_LAW__CLEAR_CRIME_RECORD_FOR_PED, a3, 3);
    peo_nat_void(NAT_PLAYER_CLEAR_PLAYER_WANTED_LEVEL, args, 2);
}

int peo_ped_is_human(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_IS_PED_HUMAN, args, 2);
}

int peo_ped_is_shooting(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_IS_PED_SHOOTING, args, 2);
}

int peo_ped_is_jacking(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0;
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_IS_PED_JACKING, args, 2);
}

int peo_ped_is_in_melee(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_IS_PED_IN_MELEE_COMBAT, args, 2);
}

int peo_ped_is_in_combat(PeoEntityRef ref) {
    uint64_t args[4] = { ref.lo, ref.hi, 0, 0 };
    return peo_nat_bool(NAT_PED_IS_PED_IN_COMBAT, args, 4);
}

int peo_ped_in_combat_with(PeoEntityRef ped, PeoEntityRef target) {
    uint64_t args[4] = { ped.lo, ped.hi, target.lo, target.hi };
    return peo_ref_valid(ped) && peo_ref_valid(target) &&
           peo_nat_bool(NAT_PED_IS_PED_IN_COMBAT, args, 4);
}

/* 一星嫌犯短暂倒地时需给警员留出接管时间。
 * 只对实际倒地的人查同代快照。这里保留恢复机会，配对仍由拘捕模块核验原案、
 * 无武器和拘捕许可，不能凭倒地直接发任务。 */
static int one_star_on_foot(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctrl->cfg.arrest_enabled || (unsigned)ctx->ped_count > PEO_MAX_SCANNED_PEDS)
        return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (peo_ref_equal(ref, p->ref))
            return p->wanted_level == 1 && !p->is_dead && !p->is_cop &&
                   !p->is_player && !p->is_partner && !p->in_vehicle;
    }
    return 0;
}

/* 电击标志可能先于倒地结束。恢复状态只沿用至本次倒地结束，不能按首次
 * 电击后经过的秒数认定永久失能。致命伤始终优先，普通 KO 仍用原判定。 */
enum DownEvidence { DOWN_NONE, DOWN_FATAL, DOWN_KNOCKED, DOWN_PRONE };
static enum DownEvidence observe_down(const PeoFrameCtx *ctx, PeoEntityRef ped, DownSample *s) {
    int after_stun = s->recovery == PEO_RECOVERY_STUN;
    s->recovery = PEO_RECOVERY_NONE;
    if (!peo_ent_exists(ped) || !peo_ped_is_human(ped)) return DOWN_NONE;
    if (peo_ped_is_fatally_injured(ped)) return DOWN_FATAL;
    int stunned = peo_ped_is_stunned(ped);
    int knocked = peo_ped_was_knocked_out(ped);
    if (!knocked && !stunned && !peo_ped_is_ragdoll(ped)) return DOWN_NONE;
    if (stunned || after_stun) s->recovery = PEO_RECOVERY_STUN;
    else if (one_star_on_foot(ctx, ped)) s->recovery = knocked ? PEO_RECOVERY_KO : PEO_RECOVERY_FALL;
    if (peo_ped_is_in_any_vehicle(ped) || !(peo_ent_speed(ped) < 0.6f)) return DOWN_NONE;
    if (peo_ped_is_getting_up(ped) ||
        peo_ped_is_shooting(ped) || peo_ped_is_in_melee(ped)) return DOWN_NONE;
    return knocked ? DOWN_KNOCKED : DOWN_PRONE;
}

int peo_ped_is_getting_up(PeoEntityRef ped) {
    uint64_t args[2] = {ped.lo, ped.hi};
    return peo_ref_valid(ped) && peo_nat_bool(NAT_TASK_IS_PED_GETTING_UP, args, 2);
}

PeoDownRecovery peo_ped_down_recovery(const PeoFrameCtx *ctx, PeoEntityRef ped) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ref_valid(ped)) return PEO_RECOVERY_NONE;
    for (unsigned i = 0; i < sizeof down_samples / sizeof down_samples[0]; ++i) {
        const DownSample *s = &down_samples[i];
        if (peo_ref_equal(s->ref, ped) && s->sampled == ctx->now_ms && !s->confirmed)
            return (PeoDownRecovery)s->recovery;
    }
    return PEO_RECOVERY_NONE;
}

int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef ped) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ref_valid(ped) ||
        peo_ref_equal(ped, ctx->player_ref) || peo_ref_equal(ped, ctx->partner_ref)) return 0;
    uint32_t now = ctx->now_ms;
    DownSample *sample = NULL, *oldest = &down_samples[0];
    for (unsigned i = 0; i < sizeof down_samples / sizeof down_samples[0]; ++i) {
        DownSample *s = &down_samples[i];
        if (peo_ref_equal(s->ref, ped)) { sample = s; break; }
        if (!peo_ref_valid(s->ref) || (peo_ref_valid(oldest->ref) &&
            (s->down < oldest->down || (s->down == oldest->down &&
             now - s->sampled > now - oldest->sampled)))) oldest = s;
    }
    if (sample && sample->sampled == now) return sample->confirmed;
    if (!sample || now - sample->sampled > 1500U) {
        if (!sample) sample = oldest;
        *sample = (DownSample){.ref = ped};
    }
    static int first_probe = 1;
    if (first_probe) peo_logf("[Down] 首次目标检查开始 t=%u", now);
    uint8_t prior_recovery = sample->recovery;
    enum DownEvidence observed = observe_down(ctx, ped, sample);
    if (sample->recovery && !prior_recovery)
        peo_logf("[Down] 等待恢复 ref=0x%llX/0x%llX reason=%s t=%u",
                 (unsigned long long)ped.lo, (unsigned long long)ped.hi,
                 sample->recovery == PEO_RECOVERY_STUN ? "stun" :
                 sample->recovery == PEO_RECOVERY_KO ? "knocked" : "fall", now);
    if (first_probe) {
        peo_logf("[Down] 首次目标检查返回 t=%u", now);
        first_probe = 0;
    }
    int down = observed == DOWN_KNOCKED || observed == DOWN_PRONE;
    int knocked = observed == DOWN_KNOCKED;
    if (!sample->down || prior_recovery) sample->since = now;
    if (!sample->knocked || prior_recovery) sample->knocked_since = now;
    int confirmed = observed == DOWN_FATAL || (down && !sample->recovery &&
        ((sample->down && sample->confirmed) || (knocked && now - sample->knocked_since >= 1500U) ||
         now - sample->since >= 4000U));
    sample->sampled = now;
    sample->down = (uint8_t)down;
    sample->knocked = (uint8_t)knocked;
    if (confirmed && !sample->confirmed)
        peo_logf("[Down] 确认失能 ref=0x%llX/0x%llX reason=%s ms=%u",
                 (unsigned long long)ped.lo, (unsigned long long)ped.hi,
                 !sample->down ? "fatal" : sample->knocked ? "knocked" : "down",
                 sample->down ? now - sample->since : 0U);
    sample->confirmed = (uint8_t)confirmed;
    return sample->confirmed;
}

int peo_ped_is_fleeing(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_IS_PED_FLEEING, args, 2);
}

int peo_ped_is_ragdoll(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_IS_PED_RAGDOLL, args, 2);
}

int peo_ped_is_stunned(PeoEntityRef ref) {
    uint64_t args[3] = { ref.lo, ref.hi, 0 };
    return peo_nat_bool(NAT_PED_IS_PED_BEING_STUNNED, args, 3);
}

int peo_ped_was_knocked_out(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_WAS_PED_KNOCKED_OUT, args, 2);
}

int peo_ped_is_fatally_injured(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_PED_IS_PED_FATALLY_INJURED, args, 2);
}

int peo_ped_is_in_any_vehicle(PeoEntityRef ref) {
    uint64_t args[5] = { ref.lo, ref.hi, 0, 0, 0 };
    return peo_nat_bool(NAT_PED_IS_PED_IN_ANY_VEHICLE, args, 5);
}

PeoEntityRef peo_ped_get_vehicle(PeoEntityRef ref) {
    uint64_t args[3] = { ref.lo, ref.hi, 0 };
    return peo_nat_ref(NAT_PED_GET_VEHICLE_PED_IS_USING, args, 3);
}

/* Read the player's current vehicle only. Do not infer a station from a
 * nearby car or from the station previously selected in the radio wheel. */
PeoRadioTuning peo_car_radio(PeoEntityRef player) {
    PeoRadioTuning t = {0};
    if (!peo_ref_valid(player) || !peo_ped_is_in_any_vehicle(player)) return t;
    PeoEntityRef car = peo_ped_get_vehicle(player);
    if (!peo_ref_valid(car) || !peo_ent_exists(car) ||
        (peo_nat_u32(NAT_AUDIO_IS_RADIO_RETUNING, NULL, 0) & 255u)) return t;
    uint64_t on[] = {car.lo, car.hi, 0};
    if (!(peo_nat_u32(NAT_AUDIO__IS_ENTITY_RADIO_ON, on, 3) & 255u)) return t;
    uint64_t a[] = {car.lo, car.hi};
    uint32_t station = peo_nat_u32(NAT_AUDIO__GET_ENTITY_RADIO_STATION, a, 2);
    if (!station || station == 0x077E9145u || station == UINT32_MAX) return t;
    t.station = station;
    uint64_t song[] = {car.lo, car.hi}, artist[] = {car.lo, car.hi};
    t.title = peo_nat_u32(NAT_AUDIO__FIND_ENTITY_RADIO_SONG_TEXT, song, 2);
    t.artist = peo_nat_u32(NAT_AUDIO__FIND_ENTITY_RADIO_ARTIST_TEXT, artist, 2);
    uint64_t time_arg[] = {station}, duration_arg[] = {station};
    float pos = peo_nat_f32(NAT_AUDIO__GET_CURRENT_TRACK_TIME, time_arg, 1);
    float len = peo_nat_f32(NAT_AUDIO__GET_CURRENT_TRACK_DURATION, duration_arg, 1);
    /* Reject NaN, negative and oversized values before conversion. */
    if (pos >= 0.f && pos < 86400.f) t.position_ms = (uint32_t)(pos * 1000.f + .5f);
    if (len > 0.f && len < 86400.f) t.duration_ms = (uint32_t)(len * 1000.f + .5f);
    return t;
}

PeoEntityRef peo_ped_get_melee_target(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_ref(NAT_PED_GET_MELEE_TARGET_FOR_PED, args, 2);
}

int peo_ped_is_armed(PeoEntityRef ref, int flags) {
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)flags };
    return peo_nat_bool(NAT_WEAPON_IS_PED_ARMED, args, 3);
}

int peo_ped_is_cuffed(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_TASK_IS_PED_CUFFED, args, 2);
}

int peo_ped_is_being_arrested(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_TASK_IS_PED_BEING_ARRESTED, args, 2);
}

int peo_ped_is_arresting_any(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_TASK__IS_PED_ARRESTING_ANY_PED, args, 2);
}

int peo_ped_is_spotted_by_law(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_LAW__GET_IS_PED_SPOTTED_BY_LAW, args, 2);
}

void peo_ped_set_can_law_arrest(PeoEntityRef ref, int allow) {
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)(allow ? 1 : 0) };
    peo_nat_void(NAT_LAW__SET_CAN_LAW_ARREST_PED, args, 3);
}

/* 在持锁状态下为角色启用 ECS 0x2002a 擒抱允许标志，对齐 CTaskArrestPed 0x079E43F4 逻辑。 */
static void allow_grapple_locked(PeoEntityRef ref) {
    uint8_t *ped = (uint8_t *)peo_resolve_entity_ref(&ref);
    if (!peo_ptr_ok(ped) || ped[OFF_ENTITY_TYPE_BYTE] != 3U) return;
    uint32_t slot = peo_entity_slot(ped);
    if (!slot) return;
    typedef uint8_t *(*GetGrappleFn)(uint32_t);
    GetGrappleFn get_fn = (GetGrappleFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GET_GRAPPLE_COMP);
    uint8_t *comp = get_fn(slot);
    if (!peo_ptr_ok(comp)) {
        void *ecs_mgr = *(void *const *)(uintptr_t)PS5_VA(PS5_RVA_ECS_MANAGER);
        if (peo_ptr_ok(ecs_mgr)) {
            uint16_t attach_key = *(const uint16_t *)(ped + OFF_ENTITY_ATTACH_KEY);
            typedef void *(*AttachCompFn)(void *, void *, uint32_t, uint32_t,
                                          uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
            ((AttachCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_ATTACH_COMP))(
                ecs_mgr, ped, (uint32_t)attach_key, PEO_ECS_COMP_GRAPPLE_ID, 1U, 1U, 1U, 1U, 5U);
            comp = get_fn(slot);
        }
    }
    if (peo_ptr_ok(comp)) comp[OFF_GRAPPLE_COMP_FLAGS] |= 4U;
}

static void clear_hands_up_bb_locked(uint32_t slot) {
    if (!slot) return;
    typedef uint8_t *(*GetBbFn)(uint32_t);
    typedef void (*ClearKeyFn)(void *, uint64_t);
    uint8_t *bb_comp = ((GetBbFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GET_BB_COMP))(slot);
    if (!peo_ptr_ok(bb_comp)) return;
    ClearKeyFn clr = (ClearKeyFn)(uintptr_t)PS5_VA(PS5_RVA_FN_BB_CLEAR_KEY);
    clr(bb_comp + OFF_BB_COMP_BLACKBOARD, PEO_BB_KEY_HANDS_UP_1);
    clr(bb_comp + OFF_BB_COMP_BLACKBOARD, PEO_BB_KEY_HANDS_UP_2);
}

int peo_ped_set_handcuffs(PeoEntityRef ref, int enable) {
    /* 此版 SET_ENABLE_HANDCUFFS 的 flag=0 路径会解引用组件 +8，
     * 没有组件或槽被回收时不能调用。成功与否由后续 IS_PED_CUFFED 确认。 */
    int ok = 0;
    native_lock_take();
    uint8_t *ped = (uint8_t *)peo_resolve_entity_ref(&ref);
    if (peo_ptr_ok(ped) && ped[OFF_ENTITY_TYPE_BYTE] == 3U) {
        uint32_t slot = peo_entity_slot(ped);
        if (slot) {
            typedef uint8_t *(*CuffFn)(uint32_t);
            uint8_t *comp = ((CuffFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GET_CUFF_COMP))(slot);
            if (peo_ptr_ok(comp) && (*(uintptr_t *)(comp + 8) & ~(uintptr_t)15) == (uintptr_t)ped) {
                if (enable) clear_hands_up_bb_locked(slot);
                ok = 1;
            }
        }
    }
    native_lock_drop();
    if (!ok) return 0;
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)!!enable, 0 };
    peo_nat_void(NAT_PED_SET_ENABLE_HANDCUFFS, args, 4);
    return 1;
}

void peo_ped_set_block_events(PeoEntityRef ref, int block) {
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)(block ? 1 : 0) };
    peo_nat_void(NAT_PED_SET_BLOCKING_OF_NON_TEMPORARY_EVENTS, args, 3);
}

void peo_ped_set_keep_task(PeoEntityRef ref, int keep) {
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)(keep ? 1 : 0) };
    peo_nat_void(NAT_PED_SET_PED_KEEP_TASK, args, 3);
}

void peo_ped_set_combat_attr(PeoEntityRef ref, int attr, int enable) {
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)attr, (uint64_t)(enable ? 1 : 0) };
    peo_nat_void(NAT_PED_SET_PED_COMBAT_ATTRIBUTES, args, 4);
}

void peo_ped_set_config_flag(PeoEntityRef ref, int flag, int enable) {
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)flag, (uint64_t)(enable ? 1 : 0) };
    peo_nat_void(NAT_PED_SET_PED_CONFIG_FLAG, args, 4);
}

void peo_ped_set_flee_attr(PeoEntityRef ref, int attr, int enable) {
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)attr, (uint64_t)(enable ? 1 : 0) };
    peo_nat_void(NAT_PED_SET_PED_FLEE_ATTRIBUTES, args, 4);
}

void peo_ped_set_combat_info(PeoEntityRef ref, uint32_t info_hash) {
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)info_hash };
    peo_nat_void(NAT_PED__SET_PED_COMBAT_INFO, args, 3);
}

void peo_ped_set_combat_style(PeoEntityRef ref, uint32_t style_hash, int priority, float duration) {
    if (!peo_ref_valid(ref)) return;
    /* 经 eboot.bin 0x06B2E340 与 ArrestNPC.asi 0x3BE644296 实测：5 槽 (ped, styleHash, priority=2, duration=-1.0f) */
    uint64_t args[5] = {
        ref.lo, ref.hi, (uint64_t)style_hash,
        (uint64_t)(int64_t)priority, (uint64_t)peo_f2u(duration)
    };
    peo_nat_void(NAT_PED__SET_PED_COMBAT_STYLE, args, 5);
}

void peo_ped_clear_combat_style(PeoEntityRef ref, int priority) {
    if (!peo_ref_valid(ref)) return;
    /* 经 eboot.bin 0x06B2E824 实测：3 槽 (ped, priority=2) */
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)(int64_t)priority };
    peo_nat_void(NAT_PED__CLEAR_PED_COMBAT_STYLE, args, 3);
}

void peo_ped_set_combat_style_mod(PeoEntityRef ref, uint32_t mod_hash, float duration) {
    if (!peo_ref_valid(ref)) return;
    /* 经 eboot.bin 0x06B2F2F0 与 ArrestNPC.asi 0x3BE644312 实测：4 槽 (ped, modHash, duration=-1.0f) */
    uint64_t args[4] = { ref.lo, ref.hi, (uint64_t)mod_hash, (uint64_t)peo_f2u(duration) };
    peo_nat_void(NAT_PED__SET_PED_COMBAT_STYLE_MOD, args, 4);
}

void peo_ped_clear_combat_style_mod(PeoEntityRef ref, uint32_t mod_hash) {
    if (!peo_ref_valid(ref)) return;
    /* 经 eboot.bin 0x06B2FA10 实测：3 槽 (ped, modHash) */
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)mod_hash };
    peo_nat_void(NAT_PED__CLEAR_PED_COMBAT_STYLE_MOD, args, 3);
}

int32_t peo_law_get_wanted_incident(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return -1;
    /* 经 eboot.bin 0x06BBDF40 实测：4 槽 (ped, jurisdiction=0, includeInactive=0)，返回 CIncident+0x2C2C 的 int32 ID */
    uint64_t args[4] = { ref.lo, ref.hi, 0ULL, 0ULL };
    return peo_nat_i32(NAT_LAW__GET_WANTED_INCIDENT_FOR_PED, args, 4);
}

/* NPC 已经有指定嫌犯。只调整原案的调度许可和延时，不另建坐标警情。
 * 三个接口均取 LAW 案号和一个标量。零号有效，不可传 C4A 的池句柄。 */
int peo_law_request_case_dispatch(PeoEntityRef ref, int32_t expected, int32_t *used_id) {
    if (!used_id) return 0;
    *used_id = -1;
    int32_t id = peo_law_get_wanted_incident(ref);
    if (id < 0 || (expected >= 0 && id != expected)) return 0;
    uint64_t enabled[2] = {(uint32_t)id, 1};
    uint64_t immediate[2] = {(uint32_t)id, 0}; /* 0.0f */
    peo_nat_void(NAT_LAW__SET_CRIME_INCIDENT_DISPATCH_ALLOWED, enabled, 2);
    peo_nat_void(NAT_LAW__SET_CRIME_INCIDENT_DISPATCH_DELAY, immediate, 2);
    peo_nat_void(NAT_LAW__SET_INCIDENT_DISPATCH_ENABLED, enabled, 2);
    *used_id = id;
    return 1;
}

int peo_law_update_position(PeoEntityRef ref, PeoVec3 pos, int32_t expected) {
    if (!(pos.x > -32768.f && pos.x < 32768.f && pos.y > -32768.f && pos.y < 32768.f &&
          pos.z > -100.f && pos.z < 2700.f)) return 0;
    /* LAW 的案件编号与 C4A 保存的池句柄是两个值，不能直接互用。 */
    int32_t id = peo_law_get_wanted_incident(ref);
    if (id < 0 || (expected >= 0 && id != expected)) return 0;
    uint64_t args[3] = {(uint32_t)id, peo_pack_xy(pos.x, pos.y), peo_pack_z(pos.z)};
    peo_nat_void(NAT_LAW__SET_INCIDENT_LAST_SEEN_COORDS, args, 3);
    return 1;
}

void peo_ped_set_wanted_ai_combat_info(PeoEntityRef ref, uint32_t info_hash) {
    if (!peo_ref_valid(ref) || !info_hash) return;
    int32_t inc_id = peo_law_get_wanted_incident(ref);
    if (inc_id < 0) return;
    /* 经 eboot.bin 0x06BC05A0 与 ArrestNPC/PoliceAiFix 实测：2 槽 (incident_id, info_hash) */
    uint64_t args[2] = { (uint64_t)(uint32_t)inc_id, (uint64_t)info_hash };
    peo_nat_void(NAT_LAW__SET_WANTED_AI_COMBAT_INFO, args, 2);
}

void peo_law_set_all_police_ignore_ped(PeoEntityRef ped, int ignore) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, ignore ? 1ULL : 0ULL };
    peo_nat_void(NAT_LAW__SET_ALL_POLICE_IGNORE_PED, args, 3);
}

void peo_law_suppress_reactions_to_ped(PeoEntityRef ped, int suppress) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, suppress ? 1ULL : 0ULL };
    peo_nat_void(NAT_LAW__SUPPRESS_LAW_REACTIONS_TO_PED, args, 3);
}

void peo_law_set_wanted_action_ignored(PeoEntityRef ped, int ignore) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, ignore ? 1ULL : 0ULL };
    peo_nat_void(NAT_LAW__SET_WANTED_ACTION_IGNORED_FOR_PED, args, 3);
}

void peo_ped_set_rel_group_affects_wanted(uint32_t group_hash, int affects) {
    if (!group_hash) return;
    uint64_t args[2] = { (uint64_t)group_hash, affects ? 1ULL : 0ULL };
    peo_nat_void(NAT_PED_SET_RELATIONSHIP_GROUP_AFFECTS_WANTED_LEVEL, args, 2);
}

uint32_t peo_ped_add_rel_group(const char *name) {
    uint32_t h = peo_joaat(name);
    uint32_t out_hash = 0;
    /* 经反汇编 NAT_PED_ADD_RELATIONSHIP_GROUP (0x070591CB) 实测：args[0] 为 uint32 哈希 */
    uint64_t args[2] = { (uint64_t)h, (uint64_t)(uintptr_t)&out_hash };
    peo_nat_void(NAT_PED_ADD_RELATIONSHIP_GROUP, args, 2);
    return out_hash ? out_hash : h;
}

void peo_ped_set_rel_between(int rel, uint32_t g1, uint32_t g2) {
    uint64_t args[3] = { (uint64_t)rel, (uint64_t)g1, (uint64_t)g2 };
    peo_nat_void(NAT_PED_SET_RELATIONSHIP_BETWEEN_GROUPS, args, 3);
}

int peo_ped_get_rel_between_peds(PeoEntityRef a, PeoEntityRef b) {
    if (!peo_ref_valid(a) || !peo_ref_valid(b)) return 3;
    uint64_t args[4] = { a.lo, a.hi, b.lo, b.hi };
    return peo_nat_i32(NAT_PED_GET_RELATIONSHIP_BETWEEN_PEDS, args, 4);
}

uint32_t peo_ped_get_rel_group(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_u32(NAT_PED_GET_PED_RELATIONSHIP_GROUP_HASH, args, 2);
}

uint32_t peo_ped_get_default_rel_group(PeoEntityRef ref) {
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_u32(NAT_PED_GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH, args, 2);
}

void peo_ped_set_rel_group(PeoEntityRef ref, uint32_t group_hash) {
    uint64_t args[3] = { ref.lo, ref.hi, (uint64_t)group_hash };
    peo_nat_void(NAT_PED_SET_PED_RELATIONSHIP_GROUP_HASH, args, 3);
}

void peo_ped_set_into_vehicle(PeoEntityRef ped, PeoEntityRef veh, int seat) {
    uint64_t args[5] = { ped.lo, ped.hi, veh.lo, veh.hi, (uint64_t)(int64_t)seat };
    peo_nat_void(NAT_PED_SET_PED_INTO_VEHICLE, args, 5);
}

void peo_ped_set_driver_ability(PeoEntityRef ped, float v) {
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)peo_f2u(v) };
    peo_nat_void(NAT_PED_SET_DRIVER_ABILITY, args, 3);
}

void peo_ped_set_driver_aggr(PeoEntityRef ped, float v) {
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)peo_f2u(v) };
    peo_nat_void(NAT_PED_SET_DRIVER_AGGRESSIVENESS, args, 3);
}

void peo_ped_set_no_longer_needed(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return;
    PeoEntityRef tmp = ref;
    uint64_t args[1] = { (uint64_t)(uintptr_t)&tmp };
    invalidate_ped_samples(ref, 1);
    peo_nat_void(NAT_ENTITY_SET_PED_AS_NO_LONGER_NEEDED, args, 1);
}

/* 所有主动 TASK 请求共用这一入口。观察、取证、地图和原生派警均不占用角色。
 * 这里只看快照和已登记会话，不因诊断重新进入引擎。 */
static const PeoPedSnap *task_sample(PeoEntityRef ped) {
    if (g_current_frame)
        for (int i = 0; i < g_current_frame->ped_count; ++i) {
            const PeoPedSnap *s = &g_current_frame->peds[i];
            if (peo_ref_equal(s->ref, ped)) return s;
        }
    return NULL;
}

static uint8_t task_stage(void) {
    PeoControlPage *ctrl = peo_ctrl();
    return ctrl ? ctrl->tel.script_stage : PEO_STAGE_IDLE;
}

static int task_authorize(PeoEntityRef ped, uint8_t stage, int commit) {
    if (!peo_ref_valid(ped)) return 0;
    if (g_current_frame && peo_ref_equal(ped, g_current_frame->duty_buddy) &&
        stage != PEO_STAGE_DUTY && stage != PEO_STAGE_SHUTDOWN) return 0;
    if (stage != PEO_STAGE_ARREST && stage != PEO_STAGE_SHUTDOWN) {
        for (unsigned i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
            const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
            if (s->active && (peo_ref_equal(ped, s->cop_ref) || peo_ref_equal(ped, s->suspect_ref)))
                return 0;
        }
        const PeoPedSnap *s = task_sample(ped);
        if (s && (peo_is_cop_in_arrest_session(s->slot) ||
                  (stage != PEO_STAGE_GANG && peo_is_gang_member_slot(s->slot)))) return 0;
    }
    return task_policy_allow(&g_task_policy, ped, stage, commit);
}

int peo_task_can_issue(PeoEntityRef ped) {
    return task_authorize(ped, task_stage(), 0);
}

void peo_task_release_crew(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    task_policy_release(&g_task_policy, ped);
    peo_logf("[Task] handoff ref=%llX/%llX t=%u hold=%u", (unsigned long long)ped.lo,
             (unsigned long long)ped.hi, g_task_policy.now, (unsigned)PEO_HANDOFF_MS);
}

/* 调用前后共用序号。密集场景按游戏秒限流，避免淹没报案日志。 */
static int task_dispatch(PeoEntityRef ped, PeoEntityRef other, const char *op,
                         uint32_t native, uint64_t *args, int n, int boolean_result) {
    static uint32_t serial, bucket, traces, omitted;
    const PeoControlPage *ctrl = peo_ctrl();
    uint8_t stage = task_stage();
    int allowed = task_authorize(ped, stage, 1);
    uint32_t seq = 0;
    if (ctrl && ctrl->cfg.debug_log) {
        if (g_task_policy.now - bucket >= 1000U) {
            if (omitted) peo_logf("[Task] skipped_logs=%u t=%u", omitted, g_task_policy.now);
            bucket = g_task_policy.now;
            traces = omitted = 0;
        }
        if (traces < 16U) {
            ++traces;
            const PeoPedSnap *s = task_sample(ped);
            seq = ++serial;
            peo_logf("[Task] %s n=%u t=%u stage=%u op=%s slot=%X id=%X ref=%llX/%llX other=%llX/%llX",
                     allowed ? "begin" : "denied", seq, g_task_policy.now, (unsigned)stage, op,
                     s ? s->slot : 0U, s ? s->incident_id : PEO_INCIDENT_NONE,
                     (unsigned long long)ped.lo, (unsigned long long)ped.hi,
                     (unsigned long long)other.lo, (unsigned long long)other.hi);
        } else ++omitted;
    }
    if (!allowed) return 0;
    int rc = 1;
    if (boolean_result) rc = peo_nat_bool(native, args, n);
    else peo_nat_void(native, args, n);
    if (seq) peo_logf("[Task] returned n=%u", seq);
    return rc;
}

void peo_ped_register_target(PeoEntityRef ped, PeoEntityRef target) {
    if (!peo_ref_valid(target) || peo_ref_equal(ped, target)) return;
    uint64_t args[5] = { ped.lo, ped.hi, target.lo, target.hi, 0 };
    task_dispatch(ped, target, __func__, NAT_PED_REGISTER_TARGET, args, 5, 0);
}

void peo_task_clear(PeoEntityRef ped) {
    uint64_t args[3] = { ped.lo, ped.hi, 0 };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK_CLEAR_PED_TASKS, args, 3, 0);
}

void peo_task_clear_immediately(PeoEntityRef ped) {
    uint64_t args[2] = { ped.lo, ped.hi };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK_CLEAR_PED_TASKS_IMMEDIATELY, args, 2, 0);
}

void peo_task_combat_ped(PeoEntityRef ped, PeoEntityRef target) {
    if (!peo_ref_valid(target) || peo_ref_equal(ped, target)) return;
    uint64_t args[8] = { ped.lo, ped.hi, target.lo, target.hi, 0, 16, 0, 0 };
    task_dispatch(ped, target, __func__, NAT_TASK_TASK_COMBAT_PED, args, 8, 0);
}

void peo_task_combat_hated(PeoEntityRef ped, float radius) {
    uint64_t args[4] = { ped.lo, ped.hi, (uint64_t)peo_f2u(radius), 0 };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK_TASK_COMBAT_HATED_TARGETS, args, 4, 0);
}

void peo_ped_holster(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[] = {ped.lo, ped.hi};
    uint32_t unarmed = peo_nat_u32(NAT_WEAPON__GET_DEFAULT_UNARMED_WEAPON_HASH, args, 2);
    peo_weapon_select(ped, unarmed ? unarmed : 0xA2719263U);
}

/* 01.002.001 的 TASK_GRAPPLE 接受一槽，指向包含两份完整引用的请求。
 * +0x20 选择直接配对，+0x24 为近身动作，+0x2c 为速度。游戏构建 Task 0x89。
 * 下发前为双方准备 ECS 0x2002a 允许抓握位，否则引擎常直接拒绝配对。 */
int peo_task_standing_arrest(PeoEntityRef cop, PeoEntityRef suspect) {
    if (!peo_ref_valid(cop) || !peo_ref_valid(suspect) || peo_ref_equal(cop, suspect)) return 0;
    native_lock_take();
    allow_grapple_locked(cop);
    allow_grapple_locked(suspect);
    native_lock_drop();
    _Alignas(16) uint64_t request[14] = {
        cop.lo, cop.hi, suspect.lo, suspect.hi,
        1ULL | ((uint64_t)PEO_ARREST_STANDING_ACTION << 32),
        (uint64_t)peo_f2u(1.f) << 32
    };
    uint64_t args[] = {(uintptr_t)request};
    return task_dispatch(cop, suspect, __func__, NAT_TASK_TASK_GRAPPLE, args, 1, 1);
}

PeoEntityRef peo_ped_grappler(PeoEntityRef ped) {
    uint64_t args[] = {ped.lo, ped.hi};
    return peo_ref_valid(ped) ? peo_nat_ref(NAT_PED__GET_PED_GRAPPLER, args, 2) : (PeoEntityRef){0};
}

uint32_t peo_ped_grapple_action(PeoEntityRef ped) {
    uint64_t args[] = {ped.lo, ped.hi};
    return peo_ref_valid(ped) ? peo_nat_u32(NAT_PED__GET_PED_GRAPPLE_ACTION, args, 2) : 0U;
}

void peo_task_stand_still(PeoEntityRef ped, int duration_ms) {
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(int64_t)duration_ms };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK_TASK_STAND_STILL, args, 3, 0);
}

void peo_task_gang_face(PeoEntityRef ped, PeoEntityRef other) {
    uint64_t args[] = { ped.lo, ped.hi, other.lo, other.hi, 1200U, 0, 0 };
    task_dispatch(ped, other, __func__, NAT_TASK_TASK_TURN_PED_TO_FACE_ENTITY, args, 7, 0);
}

static void task_run_to_point(PeoEntityRef ped, PeoVec3 dest) {
    /* 此任务的结构从 +0x20 开始按 4 字节紧排，+0x24 是超时，0 会直接拒绝任务。 */
    uint64_t args[12] = {
        ped.lo, ped.hi, peo_pack_xy(dest.x, dest.y), peo_pack_z(dest.z),
        peo_f2u(3.0f) | (10000ULL << 32), 0, peo_f2u(1.0f)
    };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK_TASK_GO_STRAIGHT_TO_COORD, args, 12, 0);
}

void peo_task_gang_run_to(PeoEntityRef ped, PeoVec3 dest) {
    task_run_to_point(ped, dest);
}

void peo_task_respond_to(PeoEntityRef cop, PeoVec3 dest) {
    task_run_to_point(cop, dest);
}

void peo_task_go_to_entity(PeoEntityRef ped, PeoEntityRef target, int duration_ms, float dist, float speed) {
    if (!peo_ref_valid(target) || peo_ref_equal(ped, target)) return;
    uint64_t args[7] = {
        ped.lo, ped.hi, target.lo, target.hi,
        (uint64_t)(int64_t)duration_ms, (uint64_t)peo_f2u(dist),
        (uint64_t)peo_f2u(speed)
    };
    task_dispatch(ped, target, __func__, NAT_TASK_TASK_GO_TO_ENTITY, args, 7, 0);
}

void peo_task_enter_vehicle(PeoEntityRef ped, PeoEntityRef veh, int timeout_ms, int seat, float speed, int flag) {
    uint64_t args[8] = {
        ped.lo, ped.hi, veh.lo, veh.hi,
        (uint64_t)(int64_t)timeout_ms, (uint64_t)(int64_t)seat,
        (uint64_t)peo_f2u(speed), (uint64_t)flag
    };
    task_dispatch(ped, veh, __func__, NAT_TASK_TASK_ENTER_VEHICLE, args, 8, 0);
}

void peo_task_veh_drive_wander(PeoEntityRef ped, PeoEntityRef veh, float speed, int style) {
    uint64_t args[7] = { ped.lo, ped.hi, veh.lo, veh.hi, (uint64_t)peo_f2u(speed), (uint64_t)style, 0 };
    task_dispatch(ped, veh, __func__, NAT_TASK_TASK_VEHICLE_DRIVE_WANDER, args, 7, 0);
}

void peo_task_veh_flee_coord(PeoEntityRef ped, PeoEntityRef veh, PeoVec3 from_pos, float speed) {
    /* TASK_VEHICLE_MISSION_COORS_TARGET(ped, veh, x, y, z, mission=8(Flee), speed, drivingStyle, radius, straightLineDist)
     * 采用 0x00110214U（高速绕障/闯灯逃逸风格，已于帮派追车与随机警情实测验证）。 */
    uint64_t args[12] = {
        ped.lo, ped.hi, veh.lo, veh.hi,
        peo_pack_xy(from_pos.x, from_pos.y), peo_pack_z(from_pos.z),
        8ULL, (uint64_t)peo_f2u(speed), 0x00110214U,
        (uint64_t)peo_f2u(15.0f), (uint64_t)peo_f2u(5.0f), 0
    };
    if (task_dispatch(ped, veh, __func__, NAT_TASK_TASK_VEHICLE_MISSION_COORS_TARGET, args, 12, 0)) {
        peo_ped_set_driver_ability(ped, 1.0f);
        peo_ped_set_driver_aggr(ped, 0.95f);
    }
}

void peo_task_veh_temp_action(PeoEntityRef ped, PeoEntityRef veh, int action, int time_ms) {
    if (!peo_ref_valid(ped) || !peo_ref_valid(veh) || time_ms <= 0) return;
    uint64_t args[6] = {
        ped.lo, ped.hi, veh.lo, veh.hi,
        (uint64_t)(int64_t)action, (uint64_t)(int64_t)time_ms
    };
    task_dispatch(ped, veh, __func__, NAT_TASK_TASK_VEHICLE_TEMP_ACTION, args, 6, 0);
}

void peo_task_knocked_out_duration(PeoEntityRef ped, int ms) {
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)ms };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK__TASK_KNOCKED_OUT_SET_DURATION, args, 3, 0);
}

void peo_task_wake_knocked_out(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint64_t tuning_args[3] = { ped.lo, ped.hi, (uint64_t)peo_f2u(0.f) };
    peo_nat_void(PS5_RVA_NAT_TASK_KO_SET_TUNING, tuning_args, 3);
    uint64_t ko_args[4] = { ped.lo, ped.hi, 0ULL, 0ULL };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, PS5_RVA_NAT_TASK_KNOCKED_OUT, ko_args, 4, 0);
    uint64_t dur_args[3] = { ped.lo, ped.hi, 0ULL };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK__TASK_KNOCKED_OUT_SET_DURATION, dur_args, 3, 0);
}

/* RequestPedGetUp 是一次起身请求。参数为实体引用、三个整型默认值和过渡秒数。
 * 返回值仅表示已派发，实际起身仍由拘捕状态机确认。 */
int peo_task_request_getup(PeoEntityRef ped) {
    uint64_t args[6] = {ped.lo, ped.hi, 0, 0, 0, peo_f2u(0.125f)};
    return task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK__GIVE_PED_GETUP_OVERRIDE, args, 6, 0);
}

int peo_anim_dict_ready(uint32_t dict_hash) {
    if (!dict_hash) return 0;
    uint64_t args[1] = { (uint64_t)dict_hash };
    if (peo_nat_bool(PS5_RVA_NAT_HAS_ANIM_DICT_LOADED, args, 1)) return 1;
    peo_nat_void(PS5_RVA_NAT_REQUEST_ANIM_DICT, args, 1);
    return peo_nat_bool(PS5_RVA_NAT_HAS_ANIM_DICT_LOADED, args, 1);
}

void peo_anim_dict_remove(uint32_t dict_hash) {
    if (!dict_hash) return;
    uint64_t args[1] = { (uint64_t)dict_hash };
    peo_nat_void(PS5_RVA_NAT_REMOVE_ANIM_DICT, args, 1);
}

int peo_anim_play(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash,
                  float from_phase, float rate, float blend_in, float blend_out,
                  uint32_t flags, int under) {
    if (!peo_ref_valid(ent) || !dict_hash || !clip_hash) return 0;
    _Alignas(16) uint8_t params[0x90];
    peo_memset(params, 0, sizeof(params));
    uint32_t u_one = peo_f2u(1.0f);
    uint32_t u_from = peo_f2u(from_phase);
    uint32_t u_rate = peo_f2u(rate);
    uint32_t u_in = peo_f2u(blend_in);
    uint32_t u_out = peo_f2u(blend_out);
    uint32_t u_ms = (uint32_t)-1;
    uint32_t u_slot = under ? 0U : 1U;
    uint32_t u_neg1 = peo_f2u(-1.0f);
    peo_memcpy(params + 0x08, &dict_hash, 4);
    peo_memcpy(params + 0x0C, &clip_hash, 4);
    peo_memcpy(params + 0x10, &u_from, 4);
    peo_memcpy(params + 0x14, &u_rate, 4);
    peo_memcpy(params + 0x18, &u_one, 4);
    peo_memcpy(params + 0x20, &u_in, 4);
    peo_memcpy(params + 0x24, &u_out, 4);
    peo_memcpy(params + 0x28, &u_ms, 4);
    peo_memcpy(params + 0x38, &flags, 4);
    peo_memcpy(params + 0x40, &u_slot, 4);
    peo_memcpy(params + 0x50, &u_neg1, 4);
    uint64_t args[3] = { ent.lo, ent.hi, (uint64_t)(uintptr_t)params };
    return task_dispatch(ent, (PeoEntityRef){0}, __func__, PS5_RVA_NAT_PLAY_SCRIPTED_ANIM, args, 3, 0);
}

int peo_anim_is_playing(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash) {
    if (!peo_ref_valid(ent) || !dict_hash || !clip_hash) return 0;
    uint64_t args[5] = { ent.lo, ent.hi, (uint64_t)dict_hash, (uint64_t)clip_hash, 3ULL };
    return peo_nat_bool(PS5_RVA_NAT_IS_PLAYING_ANIM, args, 5);
}

float peo_anim_current_time(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash) {
    if (!peo_ref_valid(ent) || !dict_hash || !clip_hash) return -1.0f;
    uint64_t args[4] = { ent.lo, ent.hi, (uint64_t)dict_hash, (uint64_t)clip_hash };
    return peo_nat_f32(PS5_RVA_NAT_GET_ANIM_TIME, args, 4);
}

void peo_anim_stop(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash) {
    if (!peo_ref_valid(ent) || !dict_hash || !clip_hash) return;
    if (!peo_anim_is_playing(ent, dict_hash, clip_hash)) return;
    uint64_t args[5] = { ent.lo, ent.hi, (uint64_t)dict_hash, (uint64_t)clip_hash, (uint64_t)peo_f2u(-4.0f) };
    peo_nat_void(PS5_RVA_NAT_STOP_ANIM_TASK, args, 5);
}

void peo_ent_attach_to_entity(PeoEntityRef child, PeoEntityRef parent, int bone,
                              PeoVec3 offset, PeoVec3 rot_rad) {
    if (!peo_ref_valid(child) || !peo_ref_valid(parent) || peo_ref_equal(child, parent)) return;
    uint64_t args[14] = {
        child.lo, child.hi,
        parent.lo, parent.hi,
        (uint64_t)(int64_t)bone,
        peo_pack_xy(offset.x, offset.y), peo_pack_z(offset.z),
        peo_pack_xy(rot_rad.x, rot_rad.y), peo_pack_z(rot_rad.z),
        0ULL, 0ULL, 0ULL, 0ULL, 2ULL
    };
    peo_nat_void(PS5_RVA_NAT_ATTACH_ENTITY, args, 14);
}

void peo_ent_detach(PeoEntityRef ent) {
    if (!peo_ref_valid(ent)) return;
    if (!peo_ent_is_attached(ent)) return;
    uint64_t args[4] = { ent.lo, ent.hi, 1ULL, 1ULL };
    peo_nat_void(PS5_RVA_NAT_DETACH_ENTITY, args, 4);
}

int peo_ent_is_attached(PeoEntityRef ent) {
    if (!peo_ref_valid(ent)) return 0;
    uint64_t args[2] = { ent.lo, ent.hi };
    return peo_nat_bool(PS5_RVA_NAT_IS_ENTITY_ATTACHED, args, 2);
}

void peo_ent_set_no_collision(PeoEntityRef a, PeoEntityRef b, int this_frame_only) {
    if (!peo_ref_valid(a) || !peo_ref_valid(b) || peo_ref_equal(a, b)) return;
    uint64_t args[5] = { a.lo, a.hi, b.lo, b.hi, this_frame_only ? 1ULL : 0ULL };
    peo_nat_void(PS5_RVA_NAT_SET_NO_COLLISION, args, 5);
}

void peo_ped_set_can_ragdoll(PeoEntityRef ped, int enable) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, enable ? 1ULL : 0ULL };
    peo_nat_void(PS5_RVA_NAT_SET_PED_CAN_RAGDOLL, args, 3);
}

int peo_veh_seat_free(PeoEntityRef veh, int seat) {
    uint64_t args[3] = { veh.lo, veh.hi, (uint64_t)(int64_t)seat };
    return peo_nat_bool(NAT_VEHICLE_IS_VEHICLE_SEAT_FREE, args, 3);
}

PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef veh, int seat) {
    uint64_t args[3] = { veh.lo, veh.hi, (uint64_t)(int64_t)seat };
    return peo_nat_ref(NAT_VEHICLE_GET_PED_IN_VEHICLE_SEAT, args, 3);
}

void peo_veh_set_doors_locked(PeoEntityRef veh, int state) {
    uint64_t args[3] = { veh.lo, veh.hi, (uint64_t)state };
    peo_nat_void(NAT_VEHICLE_SET_VEHICLE_DOORS_LOCKED, args, 3);
}

void peo_veh_set_engine_on(PeoEntityRef veh, int on) {
    uint64_t args[5] = { veh.lo, veh.hi, (uint64_t)(on ? 1 : 0), 1, 0 };
    peo_nat_void(NAT_VEHICLE_SET_VEHICLE_ENGINE_ON, args, 5);
}

void peo_veh_set_siren_ai(PeoEntityRef veh, int on) {
    uint64_t args[3] = { veh.lo, veh.hi, (uint64_t)(on ? 1 : 0) };
    peo_nat_void(NAT_VEHICLE__SET_VEHICLE_AI_CAN_USE_SIREN, args, 3);
}

void peo_veh_halt(PeoEntityRef veh, float dist, int duration_sec) {
    uint64_t args[6] = { veh.lo, veh.hi, (uint64_t)peo_f2u(dist), (uint64_t)duration_sec, 0, 0 };
    peo_nat_void(NAT_VEHICLE_BRING_VEHICLE_TO_HALT, args, 6);
}

void peo_veh_stop_halt(PeoEntityRef veh) {
    uint64_t args[2] = { veh.lo, veh.hi };
    peo_nat_void(NAT_VEHICLE_STOP_BRINGING_VEHICLE_TO_HALT, args, 2);
}

int32_t peo_blip_add_radius(uint32_t style_hash, PeoVec3 pos, float radius) {
    if (!__builtin_isfinite(pos.x) || !__builtin_isfinite(pos.y) ||
        !__builtin_isfinite(pos.z) || !__builtin_isfinite(radius) || radius <= 0.f) return 0;
    /* 经反汇编 0x06D14060 实测：slot0=styleHash, slot1..2=pos, slot3=radius, slot4=flag */
    uint64_t args[5] = {
        (uint64_t)style_hash,
        peo_pack_xy(pos.x, pos.y),
        peo_pack_z(pos.z),
        (uint64_t)peo_f2u(radius),
        0
    };
    return peo_nat_i32(NAT_MAP_BLIP_ADD_FOR_RADIUS, args, 5);
}

static uint8_t *blip_pool_resolve(int32_t blip) {
    if (blip <= 0) return NULL;
    void *pool = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_BLIP_POOL);
    if (!peo_ptr_ok(pool)) return NULL;

    uint32_t h     = (uint32_t)blip;
    uint32_t idx   = h >> 8;
    uint32_t count = *(const uint32_t *)((const uint8_t *)pool + OFF_POOL_COUNT);
    if (idx >= count || count > 8192U) return NULL;

    uint32_t *flags = *(uint32_t *const *)((const uint8_t *)pool + OFF_POOL_FLAGS_ARR);
    uint32_t  mask  = *(const uint32_t *)((const uint8_t *)pool + OFF_POOL_ACTIVE_MASK);
    if (!peo_ptr_ok(flags) || !mask) return NULL;

    uint32_t f = flags[idx];
    if ((f >> 24) != (h & 0x7FU)) return NULL;
    if (((~f) & mask) != 0U) return NULL;

    uint8_t *data   = *(uint8_t *const *)((const uint8_t *)pool + OFF_POOL_DATA);
    uint32_t stride = *(const uint32_t *)((const uint8_t *)pool + OFF_POOL_STRIDE);
    if (!peo_ptr_ok(data) || stride <= 0x14AU) return NULL;

    uint8_t *obj = data + (size_t)idx * stride;
    if (*(const uint8_t *)(obj + 0x14AU) != 0U) return NULL;
    if (*(const int32_t *)(obj + 0x140U) != blip) return NULL;
    return obj;
}

int peo_blip_exists(int32_t blip) {
    native_lock_take();
    int exists = blip_pool_resolve(blip) != NULL;
    native_lock_drop();
    return exists;
}

int peo_ent_on_screen(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0;
    uint64_t args[2] = { ref.lo, ref.hi };
    return peo_nat_bool(NAT_ENTITY_IS_ENTITY_ON_SCREEN, args, 2);
}

void peo_blip_set_coords(int32_t blip, PeoVec3 pos) {
    if (blip <= 0 || !__builtin_isfinite(pos.x) || !__builtin_isfinite(pos.y) ||
        !__builtin_isfinite(pos.z)) return;
    uint64_t args[3] = { (uint64_t)(uint32_t)blip, peo_pack_xy(pos.x, pos.y), peo_pack_z(pos.z) };
    peo_nat_void(NAT_MAP_SET_BLIP_COORDS, args, 3);
}

void peo_blip_add_modifier(int32_t blip, uint32_t mod_hash) {
    if (!blip) return;
    uint64_t args[2] = { (uint64_t)(uint32_t)blip, (uint64_t)mod_hash };
    peo_nat_void(NAT_MAP_BLIP_ADD_MODIFIER, args, 2);
}

void peo_blip_remove_modifier(int32_t blip, uint32_t mod_hash) {
    if (!blip) return;
    uint64_t args[2] = { (uint64_t)(uint32_t)blip, (uint64_t)mod_hash };
    peo_nat_void(NAT_MAP_BLIP_REMOVE_MODIFIER, args, 2);
}

/* 仅请求游戏移除已核对的标记，不遍历其他脚本线程的资源管理器。 */
void peo_blip_remove(int32_t blip) {
    if (blip <= 0) return;
    int32_t tmp = blip;
    uint64_t args[1] = { (uint64_t)(uintptr_t)&tmp };
    peo_nat_void(NAT_MAP_REMOVE_BLIP, args, 1);
}

/* 手机状态、AI爽窥 运行态检测、免钩子物理手柄与实体轮廓高亮封装。 */
/* CELL_CAM 另有第二角色要求，仅用于排查外部镜头占用。 */
int peo_cell_cam_active(PeoEntityRef ped) {
    uint64_t args[] = {ped.lo, ped.hi};
    return peo_ref_valid(ped) && peo_nat_bool(NAT_MOBILE__IS_CELL_CAM_ACTIVE_FOR_PED, args, 2);
}

int peo_ui_close_all(void) {
    /* 经 0x06D523D0 反汇编实测：0 参，向 UIAppMgr 投递 0x11 关闭全部 UIApp */
    return peo_nat_bool(NAT_UIAPPS__CLOSE_ALL_UIAPPS, NULL, 0);
}

int peo_uiapp_is_running(uint32_t app_hash) {
    if (!app_hash) return 0;
    void *mgr = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_UI_APP_MGR);
    if (!peo_ptr_ok(mgr)) return 0;
    uint8_t *arr = *(uint8_t *const *)((const uint8_t *)mgr + 0x20U);
    uint16_t cnt = *(const uint16_t *)((const uint8_t *)mgr + 0x28U);
    if (!peo_ptr_ok(arr) || cnt == 0U || cnt > 0x400U) return 0;

    typedef void *(*GetStateObjFn)(void *);
    for (uint16_t i = 0; i < cnt; ++i) {
        const uint8_t *ent = arr + (size_t)i * 16U;
        if (*(const uint32_t *)ent != app_hash) continue;
        void *app = *(void *const *)(ent + 8U);
        if (!peo_ptr_ok(app)) return 0;
        void *const *vt = *(void *const *const *)app;
        if (!peo_ptr_ok(vt)) return 0;
        uint64_t fn_va = (uint64_t)(uintptr_t)vt[0x38U / 8U];
        if (fn_va < PS5_EBOOT_BASE || fn_va >= 0x0000800000000000ULL) return 0;
        void *st_obj = ((GetStateObjFn)(uintptr_t)fn_va)(app);
        if (!peo_ptr_ok(st_obj)) return 0;
        return *(const uint8_t *)((const uint8_t *)st_obj + 0x22U) == 2U ? 1 : 0;
    }
    return 0;
}

/* 只取首个已连接的手柄。序号从 1 开始，断连时镜头应退出。 */
int peo_hw_pad_primary(uint32_t *buttons) {
    if (!buttons) return 0;
    *buttons = 0;
    const uint8_t *pads = (const uint8_t *)(uintptr_t)PS5_VA(PS5_RVA_IO_PADS);
    for (uint32_t i = 0; i < PS5_IO_PAD_COUNT; ++i) {
        const uint8_t *pad = pads + (size_t)i * PS5_IO_PAD_STRIDE;
        if (*(const volatile uint8_t *)(pad + PS5_IO_PAD_OFF_CONNECTED) != 1U) continue;
        *buttons = *(const volatile uint32_t *)(pad + PS5_IO_PAD_OFF_BUTTONS);
        return (int)i + 1;
    }
    return 0;
}

uint32_t peo_hw_pad_buttons(void) {
    const uint8_t *pads = (const uint8_t *)(uintptr_t)PS5_VA(PS5_RVA_IO_PADS);
    uint32_t buttons = 0U;
    for (uint32_t i = 0; i < PS5_IO_PAD_COUNT; ++i) {
        const uint8_t *pad = pads + (size_t)i * PS5_IO_PAD_STRIDE;
        if (*(const volatile uint8_t *)(pad + PS5_IO_PAD_OFF_CONNECTED) == 1U) {
            buttons |= *(const volatile uint32_t *)(pad + PS5_IO_PAD_OFF_BUTTONS);
        }
    }
    return buttons;
}

int peo_photo_project(PeoEntityRef ref, PeoVec3 point, float *x, float *y) {
    if (!x || !y || !peo_ent_on_screen(ref)) return 0;
    /* PS5 原生向量占两槽，后两槽分别是 float 输出指针。 */
    float u = -1.f, v = -1.f;
    uint64_t args[] = {peo_pack_xy(point.x, point.y), peo_pack_z(point.z), (uintptr_t)&u, (uintptr_t)&v};
    if (!peo_nat_bool(NAT_GRAPHICS_GET_SCREEN_COORD_FROM_WORLD_COORD, args, 4) ||
        !(u >= 0.f && u <= 1.f && v >= 0.f && v <= 1.f)) return 0;
    *x = u;
    *y = v;
    return 1;
}

void peo_ent_set_highlight(PeoEntityRef ref, int enable, float r, float g, float b, float a) {
    if (!peo_ref_valid(ref)) return;
    /* 实体高亮使用 5 个参数槽（entityRef[2], enable, pack(r,g), pack(b,a)）。 */
    uint64_t args[5] = {
        ref.lo, ref.hi,
        enable ? 1ULL : 0ULL,
        peo_pack_xy(r, g),
        peo_pack_xy(b, a)
    };
    peo_nat_void(NAT_GRAPHICS__SET_HIGHLIGHT_FOR_ENTITY, args, 5);
}

void peo_gfx_set_draw_order(int order) {
    uint64_t args[1] = { (uint64_t)(uint32_t)order };
    peo_nat_void(NAT_GRAPHICS_SET_SCRIPT_GFX_DRAW_ORDER, args, 1);
}

void peo_gfx_draw_sprite_uv(uint64_t dict_key, uint32_t tex_hash,
                            float x, float y, float w, float h, float rot,
                            int r, int g, int b, int a,
                            float u1, float v1, float u2, float v2) {
    if (!dict_key || !tex_hash || a <= 0) return;
    /* 经 PS5 01.002.001 0x06B7F60E 反汇编实测 15 槽布局 */
    uint64_t args[15] = {
        dict_key,
        (uint64_t)tex_hash,
        (uint64_t)peo_f2u(x),
        (uint64_t)peo_f2u(y),
        (uint64_t)peo_f2u(w),
        (uint64_t)peo_f2u(h),
        (uint64_t)peo_f2u(rot),
        (uint64_t)(uint32_t)r,
        (uint64_t)(uint32_t)g,
        (uint64_t)(uint32_t)b,
        (uint64_t)(uint32_t)a,
        (uint64_t)peo_f2u(u1),
        (uint64_t)peo_f2u(v1),
        (uint64_t)peo_f2u(u2),
        (uint64_t)peo_f2u(v2)
    };
    peo_nat_void(NAT_GRAPHICS__DRAW_SCRIPT_SPRITE_WITH_UV, args, 15);
}

/* ==================== 原厂 SoundBank 音效封装 ==================== */
int32_t peo_audio_sb_create(uint32_t bank_hash, int flags) {
    if (!bank_hash) return -1;
    uint64_t args[2] = { (uint64_t)bank_hash, (uint64_t)(uint32_t)flags };
    return peo_nat_i32(NAT_AUDIO__AUDIO_SOUNDBANK_CREATE, args, 2);
}

int peo_audio_sb_check_sound(int32_t bank_id, uint32_t sound_hash) {
    if (bank_id < 0 || !sound_hash) return 0;
    uint64_t args[2] = { (uint64_t)(uint32_t)bank_id, (uint64_t)sound_hash };
    return peo_nat_bool(NAT_AUDIO__AUDIO_SOUNDBANK_CHECK_SOUND_EXISTS, args, 2);
}

void peo_audio_sb_cleanup(int32_t bank_id) {
    if (bank_id < 0) return;
    uint64_t args[1] = { (uint64_t)(uint32_t)bank_id };
    peo_nat_void(NAT_AUDIO__AUDIO_SOUNDBANK_CLEANUP, args, 1);
}

int32_t peo_audio_sb_sound_create(int32_t bank_id, uint32_t sound_hash) {
    if (bank_id < 0 || !sound_hash) return -1;
    _Alignas(16) uint64_t opts[10];
    peo_memset(opts, 0, sizeof(opts));
    uint64_t args[3] = { (uint64_t)(uint32_t)bank_id, (uint64_t)sound_hash, (uint64_t)(uintptr_t)opts };
    return peo_nat_i32(NAT_AUDIO__AUDIO_SOUNDBANK_SOUND_CREATE, args, 3);
}

void peo_audio_sb_sound_prepare(int32_t sound_id) {
    if (sound_id < 0) return;
    uint64_t args[1] = { (uint64_t)(uint32_t)sound_id };
    peo_nat_void(NAT_AUDIO__AUDIO_SOUNDBANK_SOUND_PREPARE, args, 1);
}

void peo_audio_sb_sound_play(int32_t sound_id) {
    if (sound_id < 0) return;
    _Alignas(16) uint64_t opts[10];
    peo_memset(opts, 0, sizeof(opts));
    uint64_t args[2] = { (uint64_t)(uint32_t)sound_id, (uint64_t)(uintptr_t)opts };
    peo_nat_void(NAT_AUDIO__AUDIO_SOUNDBANK_SOUND_PLAY, args, 2);
}

int peo_audio_sb_sound_is_playing(int32_t sound_id) {
    if (sound_id < 0) return 0;
    uint64_t args[1] = { (uint64_t)(uint32_t)sound_id };
    return peo_nat_bool(NAT_AUDIO__AUDIO_SOUNDBANK_SOUND_IS_PLAYING, args, 1);
}

void peo_audio_sb_sound_stop(int32_t sound_id) {
    if (sound_id < 0) return;
    uint64_t args[2] = { (uint64_t)(uint32_t)sound_id, 0ULL };
    peo_nat_void(NAT_AUDIO__AUDIO_SOUNDBANK_SOUND_STOP, args, 2);
}

void peo_audio_sb_sound_cleanup(int32_t sound_id) {
    if (sound_id < 0) return;
    uint64_t args[1] = { (uint64_t)(uint32_t)sound_id };
    peo_nat_void(NAT_AUDIO__AUDIO_SOUNDBANK_SOUND_CLEANUP, args, 1);
}

/* ==================== 游戏原版动态通缉音乐引擎封装 ==================== */
static void *g_last_wanted_score = NULL;

void peo_audio_wanted_music_invalidate(void) {
    g_last_wanted_score = NULL;
}

int peo_audio_music_is_playing(void) {
    return peo_nat_bool(PS5_RVA_NAT_AUDIO_IS_MUSIC, NULL, 0);
}

static uint32_t resolve_wanted_score_ref(const void *score, uint32_t offset) {
    if (!peo_ptr_ok(score)) return 0xFFFFFFFFU;
    typedef uint32_t (*ResolveAudioRefFn)(uint32_t);
    uint32_t packed = *(const uint32_t *)((const uint8_t *)score + offset);
    uint32_t resolved = ((ResolveAudioRefFn)(uintptr_t)PS5_VA(PS5_RVA_FN_AUDIO_RESOLVE_REF))(packed);
    return (resolved + 2U >= 3U) ? resolved : 0xFFFFFFFFU;
}

static int trigger_music_evt_ref(void *mgr, uint32_t meta_ref) {
    if (!peo_ptr_ok(mgr) || meta_ref + 2U < 3U) return 0;
    typedef void (*MusicCtxInitFn)(uint32_t *);
    typedef uint8_t (*TriggerMusicEvtFn)(void *, const uint32_t *, const void *);
    _Alignas(16) struct {
        uint64_t cb;
        uint32_t script_id;
        uint32_t pad;
    } ctx;
    ctx.cb = 0ULL;
    ctx.script_id = 0U;
    ctx.pad = 0U;
    uint32_t ref_local = meta_ref;
    native_lock_take();
    ((MusicCtxInitFn)(uintptr_t)PS5_VA(PS5_RVA_FN_MUSIC_CTX_INIT))(&ctx.script_id);
    uint8_t ok = ((TriggerMusicEvtFn)(uintptr_t)PS5_VA(PS5_RVA_FN_MUSIC_TRIGGER_EVT))(
        (uint8_t *)mgr + OFF_MUSIC_MGR_EVENTS, &ref_local, &ctx);
    native_lock_drop();
    return ok != 0U ? 1 : 0;
}

static void *read_music_mgr_idle_wanted(void **out_score) {
    if (out_score) *out_score = NULL;
    void *mgr = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_MUSIC_MGR);
    if (!peo_ptr_ok(mgr)) return NULL;
    uint32_t native_state = *(const volatile uint32_t *)((const uint8_t *)mgr + OFF_MUSIC_MGR_WANTED_STATE);
    if (native_state != 0U && native_state != 2U) return NULL;
    void *score = *(void *volatile *)((const uint8_t *)mgr + OFF_MUSIC_MGR_WANTED_SCORE);
    if (out_score && peo_ptr_ok(score)) *out_score = score;
    return mgr;
}

int peo_audio_wanted_music_play(uint8_t tier, int init_score) {
    if (tier < PEO_WANTED_MUSIC_SEARCH || tier > PEO_WANTED_MUSIC_STAR5) return 0;
    void *score = NULL;
    void *mgr = read_music_mgr_idle_wanted(&score);
    if (!mgr || !score) return 0;

    static const uint32_t k_search[] = { OFF_WANTED_SCORE_SEARCH, OFF_WANTED_SCORE_STAR1 };
    static const uint32_t k_star1[]  = { OFF_WANTED_SCORE_STAR1, OFF_WANTED_SCORE_STAR2 };
    static const uint32_t k_star2[]  = { OFF_WANTED_SCORE_STAR2, OFF_WANTED_SCORE_STAR1 };
    static const uint32_t k_star3[]  = { OFF_WANTED_SCORE_STAR3, OFF_WANTED_SCORE_STAR2, OFF_WANTED_SCORE_STAR1 };
    static const uint32_t k_star4[]  = { OFF_WANTED_SCORE_STAR4, OFF_WANTED_SCORE_STAR3,
                                         OFF_WANTED_SCORE_STAR2, OFF_WANTED_SCORE_STAR1 };
    static const uint32_t k_star5[]  = { OFF_WANTED_SCORE_STAR5, OFF_WANTED_SCORE_STAR4,
                                         OFF_WANTED_SCORE_STAR3, OFF_WANTED_SCORE_STAR2,
                                         OFF_WANTED_SCORE_STAR1 };
    const uint32_t *offs = k_star1;
    unsigned count = (unsigned)(sizeof(k_star1) / sizeof(k_star1[0]));
    switch (tier) {
        case PEO_WANTED_MUSIC_SEARCH: offs = k_search; count = (unsigned)(sizeof(k_search) / sizeof(k_search[0])); break;
        case PEO_WANTED_MUSIC_STAR1:  offs = k_star1;  count = (unsigned)(sizeof(k_star1)  / sizeof(k_star1[0]));  break;
        case PEO_WANTED_MUSIC_STAR2:  offs = k_star2;  count = (unsigned)(sizeof(k_star2)  / sizeof(k_star2[0]));  break;
        case PEO_WANTED_MUSIC_STAR3:  offs = k_star3;  count = (unsigned)(sizeof(k_star3)  / sizeof(k_star3[0]));  break;
        case PEO_WANTED_MUSIC_STAR4:  offs = k_star4;  count = (unsigned)(sizeof(k_star4)  / sizeof(k_star4[0]));  break;
        case PEO_WANTED_MUSIC_STAR5:  offs = k_star5;  count = (unsigned)(sizeof(k_star5)  / sizeof(k_star5[0]));  break;
        default: return 0;
    }

    uint32_t state_ref = 0xFFFFFFFFU;
    for (unsigned i = 0; i < count; ++i) {
        state_ref = resolve_wanted_score_ref(score, offs[i]);
        if (state_ref + 2U >= 3U) break;
    }
    if (state_ref + 2U < 3U) return 0;

    if (init_score || score != g_last_wanted_score) {
        uint32_t start_ref = resolve_wanted_score_ref(score, OFF_WANTED_SCORE_START);
        if (start_ref + 2U >= 3U) (void)trigger_music_evt_ref(mgr, start_ref);
    }
    if (!trigger_music_evt_ref(mgr, state_ref)) return 0;
    g_last_wanted_score = score;
    return 1;
}

int peo_audio_wanted_music_stop(void) {
    void *score = NULL;
    void *mgr = read_music_mgr_idle_wanted(&score);
    void *target_score = score ? score : g_last_wanted_score;
    g_last_wanted_score = NULL;
    if (!mgr || !peo_ptr_ok(target_score)) return 0;
    uint32_t stop_ref = resolve_wanted_score_ref(target_score, OFF_WANTED_SCORE_STOP);
    if (stop_ref + 2U < 3U) return 0;
    return trigger_music_evt_ref(mgr, stop_ref);
}

/* ==================== 游戏原版语音引擎封装 ==================== */
static uint32_t g_last_good_gang_voice = 0U;

uint32_t peo_speech_get_ped_voice_hash(void *ped_ptr) {
    if (!peo_ptr_ok(ped_ptr)) return 0U;
    typedef void *(*GetAudCompFn)(void *, int);
    typedef void *(*GetSpeechFn)(void *, int);
    uint8_t *aud_comp = (uint8_t *)((GetAudCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_PED_GET_AUD_COMP))(ped_ptr, 8);
    if (!peo_ptr_ok(aud_comp)) return 0U;
    uint8_t *sp = (uint8_t *)((GetSpeechFn)(uintptr_t)PS5_VA(PS5_RVA_FN_AUD_GET_SPEECH))(aud_comp + 0x70U, 1);
    if (!peo_ptr_ok(sp)) return 0U;
    uint8_t *sp_data = *(uint8_t *const *)(sp + 0x1C8U);
    if (!peo_ptr_ok(sp_data)) return 0U;
    return *(const uint32_t *)(sp_data + 0xA30U);
}

void peo_speech_set_voice_hash(PeoEntityRef ped, uint32_t voice_hash) {
    if (!peo_ref_valid(ped) || !voice_hash) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)voice_hash };
    peo_nat_void(NAT_AUDIO_SET_AMBIENT_VOICE_NAME, args, 3);
}

uint32_t peo_speech_ensure_protagonist_voice(const PeoFrameCtx *ctx) {
    if (!ctx || !ctx->player_valid || !peo_ptr_ok(ctx->player_ptr)) return 0U;
    uint32_t cur = peo_speech_get_ped_voice_hash(ctx->player_ptr);
    if (cur != 0U) return cur;

    uint64_t model = peo_ent_model(ctx->player_ref);
    uint32_t target_voice = PEO_VOICE_JASON;
    if (model == 0xA6B910D64A400959ULL || model == 0x654E891AC94F1663ULL ||
        (uint32_t)model == 0xD058819FU) {
        target_voice = PEO_VOICE_LUCIA;
    }
    peo_speech_set_voice_hash(ctx->player_ref, target_voice);
    return target_voice;
}

uint32_t peo_speech_pick_gang_voice_hash(const PeoFrameCtx *ctx, PeoEntityRef target_ref) {
    if (!ctx || ctx->ped_count <= 0) return g_last_good_gang_voice;
    uint32_t fallback = 0U;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->ptr || !p->slot || p->is_dead || p->is_player || p->is_partner || p->is_cop) continue;
        if (peo_ref_valid(target_ref) && peo_ref_equal(p->ref, target_ref)) continue;
        if (peo_is_virtual_anchor_slot(p->slot)) continue;
        if (!peo_ped_is_human(p->ref)) continue;

        uint32_t vh = peo_speech_get_ped_voice_hash(p->ptr);
        if (!vh || vh == PEO_VOICE_JASON || vh == PEO_VOICE_LUCIA) continue;
        if (peo_ped_get_default_rel_group(p->ref) == PEO_REL_CIVMALE) {
            g_last_good_gang_voice = vh;
            return vh;
        }
        if (!fallback) fallback = vh;
    }
    if (fallback) {
        g_last_good_gang_voice = fallback;
        return fallback;
    }
    return g_last_good_gang_voice;
}

static int speech_submit_engine_req(void *aud_ent, const PeoVec3 *pos, uint32_t voice_hash,
                                    uint32_t context_hash, uint32_t params_hash) {
    if (!peo_ptr_ok(aud_ent) || !context_hash) return 0;

    typedef void (*ReqInitFn)(void *);
    typedef void *(*MetaLookupFn)(void *, uint32_t, int);
    typedef void (*SetParamsFn)(void *, void *);
    typedef int32_t (*AudPlayFn)(void *, void *);
    typedef void (*StrClearFn)(void *);
    typedef void (*ReqFreeFn)(void *);

    _Alignas(16) uint8_t req[0x1E0];
    peo_memset(req, 0, sizeof(req));
    ((ReqInitFn)(uintptr_t)PS5_VA(PS5_RVA_FN_SPEECH_REQ_INIT))(req);

    if (params_hash) {
        void *meta_mgr = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_AUDIO_META_MGR);
        if (peo_ptr_ok(meta_mgr)) {
            void *params_obj = ((MetaLookupFn)(uintptr_t)PS5_VA(PS5_RVA_FN_AUDIO_META_LKP))(
                meta_mgr, params_hash, 0x13);
            if (peo_ptr_ok(params_obj)) {
                ((SetParamsFn)(uintptr_t)PS5_VA(PS5_RVA_FN_SPEECH_PARAMS))(req, params_obj);
            }
        }
    }

    if (pos) {
        *(float *)(req + 0x00U) = pos->x;
        *(float *)(req + 0x04U) = pos->y;
        *(float *)(req + 0x08U) = pos->z;
        *(float *)(req + 0x0CU) = 0.0f;
    }
    if (voice_hash) {
        *(uint32_t *)(req + 0x118U) = voice_hash;
    }
    *(uint32_t *)(req + 0x130U) = context_hash;
    *(uint8_t *)(req + 0x19BU)  = 1U;

    int32_t rc = ((AudPlayFn)(uintptr_t)PS5_VA(PS5_RVA_FN_AUD_PLAY_SPEECH))(aud_ent, req);

    /* 与 0x06ED9883..0x06ED98AE 及 0x06ECDF48..0x06ECDF70 保持一致的完整清理 */
    ((StrClearFn)(uintptr_t)PS5_VA(PS5_RVA_FN_STR_CLEAR))(req + 0x120U);
    if (*(const uint16_t *)(req + 0xE2U) != 0U) {
        void *dyn = *(void *const *)(req + 0xD8U);
        if (peo_ptr_ok(dyn)) {
            ((ReqFreeFn)(uintptr_t)PS5_VA(PS5_RVA_FN_SPEECH_REQ_FREE))(dyn);
        }
    }
    return rc != 0 ? 1 : 0;
}

int peo_speech_play_ped_forced(void *ped_ptr, uint32_t context_hash, uint32_t params_hash) {
    if (!peo_ptr_ok(ped_ptr) || !context_hash) return 0;
    typedef void *(*GetAudCompFn)(void *, int);
    uint8_t *aud_comp = (uint8_t *)((GetAudCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_PED_GET_AUD_COMP))(ped_ptr, 8);
    if (!peo_ptr_ok(aud_comp)) return 0;
    return speech_submit_engine_req(aud_comp + 0x70U, NULL, 0U, context_hash,
                                    params_hash ? params_hash : PEO_SPEECH_PARAMS_FORCE);
}

int peo_speech_play_ped_any(PeoEntityRef ped, const uint32_t *contexts, unsigned count) {
    if (!peo_ref_valid(ped) || !contexts || !count) return 0;
    void *ped_ptr = peo_resolve_entity_ref(&ped);
    if (!peo_ptr_ok(ped_ptr)) return 0;
    for (unsigned i = 0; i < count; ++i) {
        if (!contexts[i]) continue;
        if (peo_speech_play_ped_forced(ped_ptr, contexts[i], PEO_SPEECH_PARAMS_FORCE)) return 1;
    }
    return 0;
}

int peo_speech_play_remote_forced(PeoVec3 pos, uint32_t voice_hash,
                                  uint32_t context_hash, uint32_t params_hash) {
    if (!voice_hash || !context_hash) return 0;
    void *global_ent = (void *)(uintptr_t)PS5_VA(PS5_RVA_GLOBAL_AUD_ENT);
    return speech_submit_engine_req(global_ent, &pos, voice_hash, context_hash,
                                    params_hash ? params_hash : PEO_SPEECH_PARAMS_FORCE_FRONTEND);
}

uint32_t peo_active_speech_context(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return 0;
    uint64_t voice[2] = { ped.lo, ped.hi };
    if (!peo_nat_bool(NAT_AUDIO_IS_ANY_SPEECH_PLAYING, voice, 2)) return 0;
    uint64_t args[2] = { ped.lo, ped.hi };
    return peo_nat_u32(NAT_AUDIO__GET_PLAYING_SPEECH_CONTEXT, args, 2);
}

int peo_speech_is_ped_playing(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return 0;
    uint64_t args[2] = { ped.lo, ped.hi };
    if (peo_nat_bool(NAT_AUDIO_IS_AMBIENT_SPEECH_PLAYING, args, 2)) return 1;
    if (peo_nat_bool(NAT_AUDIO_IS_ANY_SPEECH_PLAYING, args, 2)) return 1;
    return peo_nat_u32(NAT_AUDIO__GET_PLAYING_SPEECH_CONTEXT, args, 2) != 0U ? 1 : 0;
}

void peo_speech_stop_ped(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, 0ULL };
    peo_nat_void(NAT_AUDIO_STOP_CURRENT_PLAYING_AMBIENT_SPEECH, args, 3);
    peo_nat_void(NAT_AUDIO_STOP_CURRENT_PLAYING_SPEECH, args, 3);
}

int peo_mobile_begin_call(PeoEntityRef ped) {
    if (!peo_ref_valid(ped) || peo_ped_is_phone_active(ped) || peo_mobile_get_state(ped) != -1) return 0;
    uint64_t args[2] = { ped.lo, ped.hi };
    if (!peo_nat_bool(NAT_MOBILE__CAN_PED_USE_MOBILE_PHONE, args, 2)) return 0;
    uint64_t model = peo_nat_u64(NAT_MOBILE__GET_MOBILE_PHONE_MODEL_FOR_PED, args, 2);
    if (!model) return 0;
    /* CREATE 异步完成，按本角色手机型号举机并在后续帧回读持机状态。 */
    uint64_t create[8] = { ped.lo, ped.hi, 0, 4, peo_f2u(-1.f), 0, model, 0 };
    peo_nat_void(NAT_MOBILE__CREATE_MOBILE_PHONE_FOR_PED, create, 8);
    return 1;
}

void peo_mobile_set_state(PeoEntityRef ped, int state) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(int64_t)state };
    peo_nat_void(NAT_MOBILE__SET_MOBILE_PHONE_STATE_FOR_PED, args, 3);
}

int peo_mobile_get_state(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return -1;
    uint64_t args[2] = { ped.lo, ped.hi };
    return peo_nat_i32(NAT_MOBILE__GET_MOBILE_PHONE_STATE_FOR_PED, args, 2);
}

void peo_mobile_destroy(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[4] = { ped.lo, ped.hi, 0ULL, 0ULL };
    peo_nat_void(NAT_MOBILE__DESTROY_MOBILE_PHONE_FOR_PED, args, 4);
}

/* ==================== 异步派车、道路节点与武器发放 ==================== */
int peo_path_closest_veh_node(PeoVec3 in_pos, PeoVec3 *out_pos, float *out_heading) {
    float pos_buf[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    float hdg_buf[2] = {0.0f, 0.0f};
    /* 反汇编 0x070DC760 实测：Vector3 占 2 槽 (+0x00/+0x08)，+0x10=outPos*, +0x18=outHdg*, +0x20=nodeType */
    uint64_t args[7] = {
        peo_pack_xy(in_pos.x, in_pos.y),
        peo_pack_z(in_pos.z),
        (uint64_t)(uintptr_t)pos_buf,
        (uint64_t)(uintptr_t)hdg_buf,
        1ULL,
        (uint64_t)peo_f2u(3.0f),
        0ULL
    };
    int ok = peo_nat_bool(NAT_PATH_GET_CLOSEST_VEHICLE_NODE_WITH_HEADING, args, 7);
    if (ok) {
        if (out_pos) {
            out_pos->x = pos_buf[0];
            out_pos->y = pos_buf[1];
            out_pos->z = pos_buf[2];
        }
        if (out_heading) *out_heading = hdg_buf[0];
    }
    return ok;
}

void peo_streaming_request_model_u64(uint64_t model_key) {
    if (!model_key) return;
    uint64_t args[2] = { model_key, 0ULL };
    peo_nat_void(NAT_STREAMING_REQUEST_MODEL, args, 2);
}

int peo_streaming_has_model_u64(uint64_t model_key) {
    return peo_model_is_loaded_u64(model_key);
}

void peo_streaming_release_model_u64(uint64_t model_key) {
    if (!model_key) return;
    uint64_t args[2] = { model_key, 0ULL };
    peo_nat_void(NAT_STREAMING_SET_MODEL_AS_NO_LONGER_NEEDED, args, 2);
}

/* 01.002.001 的车辆队列接受一个可写的 0xb0 参数块。传空回调，避免任务
 * 取消或场景切换后引擎仍持有模块内的函数或订单指针。返回值只是请求号。 */
typedef struct {
    uint64_t model;
    uint8_t reserved08[0x14];
    uint32_t variant;
    float position[4], heading;
    uint8_t reserved34[6], use_heading, reserved3B;
    uint32_t options;
    uint8_t reserved40[5], flags45, reserved46[14];
    float param54;
    uint8_t reserved58[0x38];
    float rotation[4];
    uint32_t script, seed, reservedA8[2];
} VehicleRequest;
_Static_assert(sizeof(VehicleRequest) == 0xb0 && __builtin_offsetof(VehicleRequest, position) == 0x20 &&
               __builtin_offsetof(VehicleRequest, use_heading) == 0x3a &&
               __builtin_offsetof(VehicleRequest, flags45) == 0x45 &&
               __builtin_offsetof(VehicleRequest, param54) == 0x54 &&
               __builtin_offsetof(VehicleRequest, rotation) == 0x90, "vehicle queue ABI");

enum { VEH_POOL_LIMIT = 4096, VEH_QUEUE_BUSY = 1, VEH_QUEUE_ACCEPTED = 5 };
/* 只在脚本 tick 中读写。帮派、追捕和空援可同时预热模型，但逐辆提交和确认。 */
static struct {
    PeoAsyncVehLoad *owner;
    EntityPool before;
    /* 仅排除提交时已存在或先在远处出现的那一代，不永久封死被复用的槽。 */
    uint16_t excluded[VEH_POOL_LIMIT];
    struct {
        uint32_t scans, model_hits, wait_ref, wait_pos, wait_seats, far;
    } checks;
} g_vehicle_queue;

/* 引擎的实体键将池标记第 17..26 位放在键的高 10 位。其余标记变化不代表新车。 */
static uint16_t vehicle_generation(uint32_t flags) {
    return (uint16_t)((flags >> 17) & 0x3FFU);
}

static int read_vehicle_pool(EntityPool *out) {
    return read_entity_pool(PS5_RVA_VEH_POOL, VEH_POOL_LIMIT, out) &&
           out->stride == 0x100U && out->mask == 0x1ffffU;
}

#include "camera_pool.h"

int peo_find_police_vehicles(PeoVec3 center, float radius, PeoEntityRef *out, int capacity) {
    float distances[16];
    PeoEntityRef cands[64];
    int cand_count = 0;
    if (!out || capacity <= 0 || !(radius > 0.f)) return 0;
    if (capacity > 16) capacity = 16;

    native_lock_take();
    EntityPool pool;
    if (!read_vehicle_pool(&pool)) {
        native_lock_drop();
        return 0;
    }
    for (uint32_t i = 0; i < pool.count && cand_count < 64; ++i) {
        if ((pool.flags[i] & pool.mask) != pool.mask) continue;
        uint8_t *obj = pool.data + (size_t)i * pool.stride;
        if (obj[OFF_ENTITY_TYPE_BYTE] != 2U) continue;
        /* 先按本版 32m 网格粗筛，避免为全城车辆创建脚本引用。 */
        float dx = *(float *)(obj + 0x70) + *(int16_t *)(obj + 0x7c) * 32.f - center.x;
        float dy = *(float *)(obj + 0x74) + *(int16_t *)(obj + 0x7e) * 32.f - center.y;
        float limit = radius + 4.f;
        if (!(dx*dx + dy*dy <= limit*limit)) continue;
        PeoEntityRef ref;
        if (peo_build_entity_ref(obj, &ref)) cands[cand_count++] = ref;
    }
    native_lock_drop();

    int count = 0;
    for (int c = 0; c < cand_count; ++c) {
        PeoEntityRef ref = cands[c];
        if (!peo_ent_exists(ref)) continue;
        int shape_ok = 0;
        native_lock_take();
        const uint8_t *v = (const uint8_t *)peo_resolve_entity_ref(&ref);
        if (peo_ptr_ok(v) && v[OFF_ENTITY_TYPE_BYTE] == 2U &&
            peo_ptr_ok(*(void *const *)(v + OFF_ENTITY_MODEL_INFO))) {
            shape_ok = 1;
        }
        native_lock_drop();
        if (!shape_ok) continue;
        uint64_t args[2] = { ref.lo, ref.hi };
        if (!peo_nat_bool(NAT_VEHICLE__IS_LAW_ENFORCEMENT_VEHICLE, args, 2) ||
            peo_ent_is_dead(ref)) continue;
        float d = peo_dist_sq(center, peo_ent_coords(ref));
        if (!(d <= radius*radius) || (count == capacity && d >= distances[count-1])) continue;
        if (count < capacity) ++count;
        int j = count - 1;
        while (j > 0 && distances[j-1] > d) {
            distances[j] = distances[j-1];
            out[j] = out[j-1];
            --j;
        }
        distances[j] = d;
        out[j] = ref;
    }
    return count;
}

static int32_t submit_vehicle(const PeoAsyncVehLoad *st, uint32_t *status) {
    typedef int32_t (*QueueFn)(VehicleRequest *, void *, uint32_t *);
    _Alignas(16) VehicleRequest req;
    _Alignas(32) uint8_t callbacks[0x60];
    peo_memset(&req, 0, sizeof(req));
    peo_memset(callbacks, 0, sizeof(callbacks));
    req.model = st->model_key;
    req.variant = req.options = 0xffffffffU;
    req.position[0] = st->pos.x;
    req.position[1] = st->pos.y;
    req.position[2] = st->pos.z;
    req.heading = req.rotation[2] = st->heading_rad;
    req.use_heading = req.flags45 = 1;
    req.param54 = 3.f;
    req.seed = st->stage_start_ms & 0xffffU;
    return ((QueueFn)(uintptr_t)PS5_VA(PS5_RVA_FN_VEH_QUEUE))(&req, callbacks, status);
}

void peo_async_veh_release(PeoAsyncVehLoad *st) {
    if (!st) return;
    if (g_vehicle_queue.owner == st) g_vehicle_queue.owner = NULL;
    if (st->model_key) peo_streaming_release_model_u64(st->model_key);
    peo_memset(st, 0, sizeof(*st));
}

void peo_async_veh_start(PeoAsyncVehLoad *st, uint64_t model_key, PeoVec3 pos,
                         float heading_rad, uint32_t now_ms) {
    if (!st) return;
    peo_async_veh_release(st);
    if (!model_key || !(pos.x > -32768.f && pos.x < 32768.f &&
                        pos.y > -32768.f && pos.y < 32768.f &&
                        pos.z > -100.f && pos.z < 2700.f &&
                        heading_rad >= -6.283186f && heading_rad <= 6.283186f)) {
        peo_logf("[VehLoad] 无效车型、坐标或朝向 model=0x%llx", (unsigned long long)model_key);
        return;
    }
    st->model_key = model_key;
    st->pos = pos;
    st->heading_rad = heading_rad;
    st->stage = VEH_LOAD_WAIT_MODEL;
    st->stage_start_ms = st->last_req_ms = now_ms;
    peo_streaming_request_model_u64(model_key);
}

static int finish_vehicle(PeoAsyncVehLoad *st, const char *reason, int rc) {
    peo_logf("[VehLoad] %s model=0x%llx submitted=%u id=%u", reason,
             (unsigned long long)st->model_key, (unsigned)st->submitted, st->request_id);
    if (g_vehicle_queue.owner == st) g_vehicle_queue.owner = NULL;
    st->stage = VEH_LOAD_DONE;
    return rc;
}

static int collect_vehicle(PeoAsyncVehLoad *st, PeoEntityRef *out_ref) {
    struct {
        uint32_t idx;
        uint16_t gen;
        PeoEntityRef ref;
    } cands[32];
    int cand_count = 0;

    native_lock_take();
    EntityPool pool;
    const EntityPool *before = &g_vehicle_queue.before;
    if (g_vehicle_queue.owner != st || !read_vehicle_pool(&pool) ||
        pool.data != before->data || pool.flags != before->flags || pool.count != before->count) {
        native_lock_drop();
        return finish_vehicle(st, "车辆池变化", -1);
    }

    ++g_vehicle_queue.checks.scans;
    for (uint32_t i = 0; i < pool.count && cand_count < 32; ++i) {
        uint32_t flags = pool.flags[i];
        uint16_t generation = vehicle_generation(flags);
        if ((flags & pool.mask) != pool.mask || g_vehicle_queue.excluded[i] == generation) continue;
        uint8_t *obj = pool.data + (size_t)i * pool.stride;
        if (obj[OFF_ENTITY_TYPE_BYTE] != 2U) continue;
        uint8_t *info = *(uint8_t **)(obj + OFF_ENTITY_MODEL_INFO);
        if (!peo_ptr_ok(info) || *(uint64_t *)(info + OFF_MODELINFO_KEY) != st->model_key) continue;
        ++g_vehicle_queue.checks.model_hits;
        PeoEntityRef ref;
        if (!peo_build_entity_ref(obj, &ref) || peo_resolve_entity_ref(&ref) != obj) {
            ++g_vehicle_queue.checks.wait_ref;
            continue;
        }
        cands[cand_count].idx = i;
        cands[cand_count].gen = generation;
        cands[cand_count].ref = ref;
        ++cand_count;
    }
    native_lock_drop();

    PeoEntityRef match = {0};
    uint32_t match_index = 0;
    uint16_t match_generation = 0;
    for (int c = 0; c < cand_count; ++c) {
        uint32_t i = cands[c].idx;
        uint16_t generation = cands[c].gen;
        PeoEntityRef ref = cands[c].ref;
        if (!peo_ent_exists(ref) || peo_ent_model(ref) != st->model_key) {
            ++g_vehicle_queue.checks.wait_ref;
            continue;
        }
        PeoVec3 pos = peo_ent_coords(ref);
        /* 模型可能先于变换就绪。全零、非有限坐标不参与距离判断，留给下一帧复核。 */
        if ((pos.x == 0.f && pos.y == 0.f && pos.z == 0.f) ||
            !__builtin_isfinite(pos.x) || !__builtin_isfinite(pos.y) || !__builtin_isfinite(pos.z)) {
            ++g_vehicle_queue.checks.wait_pos;
            continue;
        }
        float dx = pos.x - st->pos.x, dy = pos.y - st->pos.y, dz = pos.z - st->pos.z;
        if (!(dx*dx + dy*dy <= 9.f && dz >= -4.f && dz <= 4.f)) {
            /* 不接管后来开进这个位置的路人车辆。 */
            g_vehicle_queue.excluded[i] = generation;
            ++g_vehicle_queue.checks.far;
            continue;
        }
        if (peo_ref_valid(match)) return finish_vehicle(st, "多辆车匹配，停止认领", -1);
        match = ref;
        match_index = i;
        match_generation = generation;
    }
    if (!peo_ref_valid(match)) return 0;
    if (peo_ent_is_dead(match)) return finish_vehicle(st, "车辆已损毁", -1);
    int seats = peo_veh_seat_count(match);
    if (!seats) {
        ++g_vehicle_queue.checks.wait_seats;
        return 0;
    }
    if (seats > 16) return finish_vehicle(st, "座位数异常", -1);
    for (int seat = -1; seat < seats - 1; ++seat) {
        if (!peo_veh_seat_free(match, seat) || peo_ref_valid(peo_veh_ped_in_seat(match, seat)))
            return finish_vehicle(st, "车辆已被占用", -1);
    }
    /* 校验座位跨越多次原生调用，交付前再核对引用及代际。 */
    int identity_ok = 0;
    native_lock_take();
    if (read_vehicle_pool(&pool) && pool.data == before->data && pool.flags == before->flags) {
        uint32_t final_flags = pool.flags[match_index];
        if ((final_flags & pool.mask) == pool.mask &&
            vehicle_generation(final_flags) == match_generation &&
            peo_resolve_entity_ref(&match) == pool.data + (size_t)match_index * pool.stride) {
            identity_ok = 1;
        }
    }
    native_lock_drop();
    if (!identity_ok || peo_ent_model(match) != st->model_key) {
        ++g_vehicle_queue.checks.wait_ref;
        return 0;
    }
    *out_ref = match;
    return finish_vehicle(st, "已确认新车", 1);
}

int peo_async_veh_poll(PeoAsyncVehLoad *st, uint32_t now_ms, PeoEntityRef *out_ref) {
    if (out_ref) *out_ref = (PeoEntityRef){0};
    if (!st || !out_ref || !st->model_key || st->stage == VEH_LOAD_DONE) return -1;
    uint32_t elapsed = now_ms - st->stage_start_ms;
    if (st->stage == VEH_LOAD_WAIT_ENTITY) {
        /* 帧间隔跨过截止点时，先核对这一帧已经抵达的结果。 */
        int rc = collect_vehicle(st, out_ref);
        if (rc || elapsed < 8000U) return rc;
        st->timed_out = 1;
        peo_logf("[VehLoad] 核验超时 id=%u elapsed=%u scans=%u modelHits=%u waitRef=%u waitPos=%u waitSeats=%u far=%u",
                 st->request_id, elapsed, g_vehicle_queue.checks.scans, g_vehicle_queue.checks.model_hits,
                 g_vehicle_queue.checks.wait_ref, g_vehicle_queue.checks.wait_pos,
                 g_vehicle_queue.checks.wait_seats, g_vehicle_queue.checks.far);
        return finish_vehicle(st, "等待新车超时", -1);
    }
    if (st->stage != VEH_LOAD_WAIT_MODEL) return -1;
    if (elapsed >= 10000U) return finish_vehicle(st, "模型或排队超时", -1);
    if (g_vehicle_queue.owner || (st->busy && now_ms - st->last_req_ms < 250U)) return 0;
    if (!peo_streaming_has_model_u64(st->model_key)) return 0;
    native_lock_take();
    EntityPool *pool = &g_vehicle_queue.before;
    if (!read_vehicle_pool(pool)) {
        native_lock_drop();
        return finish_vehicle(st, "车辆池不可用", -1);
    }
    uint32_t available = 0;
    for (uint32_t i = 0; i < pool->count; ++i) {
        uint32_t flags = pool->flags[i];
        if ((flags & pool->mask) == pool->mask) {
            g_vehicle_queue.excluded[i] = vehicle_generation(flags);
        } else {
            g_vehicle_queue.excluded[i] = UINT16_MAX;
            ++available;
        }
    }
    if (!available) {
        native_lock_drop();
        return finish_vehicle(st, "车辆池已满", -1);
    }
    uint32_t status = 0;
    int32_t id = submit_vehicle(st, &status);
    native_lock_drop();
    if (status == VEH_QUEUE_BUSY) {
        if (!st->busy) peo_logf("[VehLoad] 队列暂忙，等待重试");
        st->busy = 1;
        st->last_req_ms = now_ms;
        return 0;
    }
    if (status != VEH_QUEUE_ACCEPTED || id == -1) {
        peo_logf("[VehLoad] 创建被拒 status=%u id=%d", status, id);
        return finish_vehicle(st, "未入队", -1);
    }
    g_vehicle_queue.owner = st;
    peo_memset(&g_vehicle_queue.checks, 0, sizeof(g_vehicle_queue.checks));
    st->submitted = 1;
    st->request_id = (uint32_t)id;
    st->stage = VEH_LOAD_WAIT_ENTITY;
    st->stage_start_ms = now_ms;
    peo_logf("[VehLoad] 已入队 id=%u model=0x%llx pos=(%.1f,%.1f,%.1f) heading=%.3f",
             st->request_id, (unsigned long long)st->model_key,
             st->pos.x, st->pos.y, st->pos.z, st->heading_rad);
    return 0;
}

int peo_veh_set_on_ground(PeoEntityRef veh) {
    if (!peo_ref_valid(veh)) return 0;
    uint64_t args[5] = { veh.lo, veh.hi, 0ULL, 0ULL, 0ULL };
    return peo_nat_bool(NAT_VEHICLE_SET_VEHICLE_ON_GROUND_PROPERLY, args, 5);
}

void peo_veh_set_no_longer_needed(PeoEntityRef veh) {
    if (!peo_ref_valid(veh)) return;
    PeoEntityRef tmp = veh;
    uint64_t args[1] = { (uint64_t)(uintptr_t)&tmp };
    peo_nat_void(NAT_ENTITY_SET_VEHICLE_AS_NO_LONGER_NEEDED, args, 1);
}

void peo_veh_delete(PeoEntityRef veh) {
    if (!peo_ref_valid(veh)) return;
    PeoEntityRef tmp = veh;
    uint64_t args[1] = { (uint64_t)(uintptr_t)&tmp };
    peo_nat_void(NAT_VEHICLE_DELETE_VEHICLE, args, 1);
}

int peo_ped_has_weapon(PeoEntityRef ped, uint32_t weapon_hash) {
    uint64_t args[5] = {ped.lo, ped.hi, weapon_hash, 0, 0};
    return peo_ref_valid(ped) && weapon_hash && peo_nat_bool(NAT_WEAPON_HAS_PED_GOT_WEAPON, args, 5);
}

void peo_weapon_select(PeoEntityRef ped, uint32_t weapon_hash) {
    if (!peo_ref_valid(ped) || !weapon_hash) return;
    /* 经 eboot.bin 0x06D7EC50 -> 0x06DDB9B0 (0x06ddba3f) 与 LeonidaLoader 0x2fe84 实测：
     * args[6]=1 跳过 0x03B0E580 门控，立即触发切枪/掏枪。 */
    uint64_t args[8] = {ped.lo, ped.hi, weapon_hash, 1ULL, 0, 0, 1ULL, 0};
    peo_nat_void(NAT_WEAPON_SET_CURRENT_PED_WEAPON, args, 8);
}

/* 经 LeonidaLoader_v0.6.elf (0xef550 / 0xf8c20) 与 eboot.bin 0x02E39410 / 0x01AD8CB0 实测：
 * 武器集合项 +0x1C 与 AddWeaponRequest +0x60 均为 WeaponPreset 哈希（非弹药类型哈希）。
 * 19 把帮派武器与对应默认预设哈希逐一实测提取；未收录的武器返回 0 走 +0x18/+0x64 回退。 */
static uint32_t weapon_lookup_preset(uint32_t weapon_hash) {
    static const struct { uint32_t spec; uint32_t preset; } table[] = {
        { 0x29E48687U, 0x2ED3826AU }, /* 棒球棍 */
        { 0xED6E6008U, 0x75828886U }, /* 砍刀 */
        { 0xD39BACD9U, 0xF49EE9D4U }, /* 撬棍 */
        { 0x5875B5DCU, 0x25DF60B3U }, /* K17 手枪 */
        { 0xB46F4EFEU, 0x218D1B9BU }, /* ES18 手枪 */
        { 0x63900E61U, 0x0B5A2363U }, /* .357 左轮 */
        { 0x78F78BADU, 0x24DE69E6U }, /* PD-90 冲锋枪 */
        { 0x3B209582U, 0xB457DDECU }, /* DSG 冲锋枪 */
        { 0x62315124U, 0xA99DEB62U }, /* KVGA-12 霰弹枪 */
        { 0x5DD5E66DU, 0xBA1880BAU }, /* KZ-59 步枪 */
        { 0x298D4E30U, 0xAE11DBA5U }, /* Duke 556 步枪 */
        { 0xB371B958U, 0xC8F6B31DU }, /* VF-G1 步枪 */
        { 0xD1882243U, 0x636719B7U }, /* AdB M350 机枪 */
        { 0xF2FB85F4U, 0xBE776F6AU }, /* Goodwin LMG 6 机枪 */
        { 0x2F824957U, 0x85C04711U }, /* Fairview FF-SR 狙击枪 */
        { 0xF6F083A9U, 0xB5F1F0BFU }, /* FF-50 狙击枪 */
        { 0x9A605B86U, 0xE079F2A8U }, /* Hillinger Boomer 榴弹 */
        { 0x7115D13AU, 0x087C514FU }, /* Deever Tech GLR40 榴弹 */
        { 0x1FEF3CBDU, 0x48F1A820U }, /* Hauners H-AT 火箭筒 */
    };
    for (unsigned i = 0; i < sizeof(table) / sizeof(table[0]); ++i) {
        if (table[i].spec == weapon_hash) return table[i].preset;
    }
    return 0U;
}

static uint8_t *weapon_get_ped_cinv(PeoEntityRef ped, uint32_t *out_slot) {
    if (out_slot) *out_slot = 0U;
    if (!peo_ref_valid(ped)) return NULL;
    uint32_t slot = 0U;
    uint8_t *inv_comp = NULL;
    uint8_t *cinv = NULL;
    int type_ok = 0;

    native_lock_take();
    uint8_t *ped_ptr = (uint8_t *)peo_resolve_entity_ref(&ped);
    if (peo_ptr_ok(ped_ptr) && ped_ptr[OFF_ENTITY_TYPE_BYTE] == 3U) {
        slot = peo_entity_slot(ped_ptr);
        if (slot) {
            type_ok = 1;
            typedef void *(*GetCompFn)(uint32_t);
            inv_comp = (uint8_t *)((GetCompFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GET_INV_COMP))(slot);
            cinv = peo_ptr_ok(inv_comp) ? *(uint8_t *const *)(inv_comp + 0x18U) : NULL;
        }
    }
    native_lock_drop();

    if (!type_ok) return NULL;
    if (out_slot) *out_slot = slot;
    if (!peo_ptr_ok(cinv)) {
        peo_logf("[Weapon] 角色缺背包组件 slot=0x%X inv=%p cinv=%p", slot, inv_comp, cinv);
        return NULL;
    }
    return cinv;
}

/* 经 LeonidaLoader_v0.6.elf 保镖发枪函数 0x6b345 与 eboot.bin 0x02E39410 实测：
 * 临时改写 0x08171D92 单项集合（+0x18=weapon_hash, +0x1C=preset_hash, +0x24=ammo）后调用
 * NAT_WEAPON__GIVE_WEAPON_COLLECTION_TO_PED 并立即还原。交易为异步入队，提交后即返回 1，
 * 由调用方在后续帧通过 HAS_PED_GOT_WEAPON 确认入袋后再强制切枪。 */
static int weapon_give_collection(PeoEntityRef ped, uint32_t weapon_hash, uint32_t preset_hash, int ammo) {
    native_lock_take();
    uint8_t *tbl = *(uint8_t *volatile *)(uintptr_t)PS5_VA(PS5_RVA_WEP_COLLECTION_TBL);
    uint16_t cnt = *(volatile uint16_t *)(uintptr_t)PS5_VA(PS5_RVA_WEP_COLLECTION_CNT);
    if (!peo_ptr_ok(tbl) || cnt == 0U || cnt > 4096U) {
        native_lock_drop();
        return 0;
    }

    uint8_t *entry = NULL;
    for (uint32_t i = 0; i < (uint32_t)cnt; ++i) {
        uint8_t *slot = tbl + (size_t)i * 0x18U;
        if (*(const uint32_t *)(slot + 0x00U) == 0x08171D92U &&
            *(const uint16_t *)(slot + 0x10U) == 1U) {
            void *const *pp = *(void *const *const *)(slot + 0x08U);
            if (peo_ptr_ok(pp) && peo_ptr_ok(*pp)) {
                entry = (uint8_t *)(*pp);
            }
            break;
        }
    }
    if (!peo_ptr_ok(entry) || *(const uint64_t *)entry != PS5_VA_WEP_ENTRY_VTABLE) {
        native_lock_drop();
        return 0;
    }

    uint8_t backup[0x14];
    peo_memcpy(backup, entry + 0x18U, sizeof(backup));

    *(uint32_t *)(entry + 0x18U) = weapon_hash;
    *(uint32_t *)(entry + 0x1CU) = preset_hash;
    *(uint32_t *)(entry + 0x20U) = 0U;
    *(uint32_t *)(entry + 0x24U) = (uint32_t)(ammo > 0 ? ammo : 0);
    *(uint32_t *)(entry + 0x28U) = 0U;

    uint64_t gargs[4] = { ped.lo, ped.hi, 0x08171D92ULL, 0x066532DDULL };
    peo_nat_void(NAT_WEAPON__GIVE_WEAPON_COLLECTION_TO_PED, gargs, 4);

    peo_memcpy(entry + 0x18U, backup, sizeof(backup));
    native_lock_drop();
    return 1;
}

/* 经 eboot.bin 0x03914BF0、0x02E39410 与 LeonidaLoader 0x6e25d 实测：
 * 0x03914BF0(out_guid*, CInventory+0x190, req*, cb*) 将入库交易推入异步队列并写回 out_guid；
 * 补齐 +0x60=preset_hash、+0x6C=cinv->owner_id、+0x70=0xBC9403C8 与 +0x78=0xA1212100。 */
typedef struct AddWeaponRequest {
    uint8_t  has_dynamic_list;   /* +0x00: 0 = 无堆分配配件数组 */
    uint8_t  pad01[0x27];
    uint32_t equip_flag;         /* +0x28: 0 (与 LeonidaLoader 0x6e25d 一致) */
    uint32_t equip_mode;         /* +0x2C: 0 */
    uint8_t  pad30[0x30];
    uint32_t preset_hash;        /* +0x60: WeaponPreset 哈希，0 则回退 +0x64 */
    uint32_t weapon_hash;        /* +0x64: 32 位 WeaponSpec 哈希 */
    uint32_t pad68;              /* +0x68 */
    uint32_t owner_id;           /* +0x6C: *(uint32_t *)(cinv + 8) */
    uint32_t reason_hash;        /* +0x70: 0xBC9403C8U (与 LeonidaLoader 0x6e25d 一致) */
    uint32_t ammo_count;         /* +0x74: 弹药发数 */
    uint32_t slot_default_hash;  /* +0x78: 0xA1212100U (原厂默认槽位常量) */
    uint32_t overflow_action;    /* +0x7C: 0 */
    uint8_t  flags80[0x10];      /* +0x80..+0x8F: +0x81=1 时跳过 0x0398F230 限额检查 */
} AddWeaponRequest;
_Static_assert(sizeof(AddWeaponRequest) == 0x90 &&
               __builtin_offsetof(AddWeaponRequest, equip_flag) == 0x28 &&
               __builtin_offsetof(AddWeaponRequest, equip_mode) == 0x2C &&
               __builtin_offsetof(AddWeaponRequest, preset_hash) == 0x60 &&
               __builtin_offsetof(AddWeaponRequest, weapon_hash) == 0x64 &&
               __builtin_offsetof(AddWeaponRequest, owner_id) == 0x6C &&
               __builtin_offsetof(AddWeaponRequest, reason_hash) == 0x70 &&
               __builtin_offsetof(AddWeaponRequest, ammo_count) == 0x74 &&
               __builtin_offsetof(AddWeaponRequest, slot_default_hash) == 0x78 &&
               __builtin_offsetof(AddWeaponRequest, overflow_action) == 0x7C &&
               __builtin_offsetof(AddWeaponRequest, flags80) == 0x80,
               "add weapon request ABI");

static int weapon_add_direct_once(uint8_t *cinv, uint32_t weapon_hash, uint32_t preset_hash, int ammo,
                                  int bypass_limit, uint32_t invalid_guid, uint32_t *out_guid_res) {
    _Alignas(16) AddWeaponRequest req;
    _Alignas(16) uint8_t cb[0x70];
    peo_memset(&req, 0, sizeof(req));
    peo_memset(cb, 0, sizeof(cb));
    req.preset_hash       = preset_hash;
    req.weapon_hash       = weapon_hash;
    req.owner_id          = *(const uint32_t *)(cinv + 8U);
    req.reason_hash       = 0xBC9403C8U;
    req.ammo_count        = ammo > 0 ? (uint32_t)ammo : 0U;
    req.slot_default_hash = 0xA1212100U;
    req.overflow_action   = 0U;
    req.flags80[1]        = bypass_limit ? 1U : 0U;

    uint32_t out_guid = invalid_guid;
    typedef void (*AddWeaponFn)(uint32_t *, void *, AddWeaponRequest *, void *);
    ((AddWeaponFn)(uintptr_t)PS5_VA(PS5_RVA_FN_ADD_WEAPON))(&out_guid, cinv + 0x190U, &req, cb);
    if (out_guid_res) *out_guid_res = out_guid;
    return out_guid != 0U && out_guid != invalid_guid;
}

static int weapon_add_direct(uint8_t *cinv, uint32_t slot, uint32_t weapon_hash,
                             uint32_t preset_hash, int ammo) {
    native_lock_take();
    uint32_t invalid_guid = *(const uint32_t *)(uintptr_t)PS5_VA(PS5_RVA_INV_INVALID_GUID);
    uint32_t guid = invalid_guid;
    int rc = 0;
    if (weapon_add_direct_once(cinv, weapon_hash, preset_hash, ammo, 0, invalid_guid, &guid)) {
        rc = 1;
    } else if (weapon_add_direct_once(cinv, weapon_hash, preset_hash, ammo, 1, invalid_guid, &guid)) {
        rc = 2;
    }
    native_lock_drop();
    if (rc == 1) return 1;
    if (rc == 2) {
        peo_logf("[Weapon] 直发已受理(绕限) slot=0x%X weapon=0x%X guid=0x%X", slot, weapon_hash, guid);
        return 1;
    }
    peo_logf("[Weapon] 直发被引擎拒绝 slot=0x%X weapon=0x%X invalid=0x%X", slot, weapon_hash, invalid_guid);
    return 0;
}

void peo_weapon_give_basic_loadout(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    /* 优先走保镖同款单枪下发 K17，若无背包组件或双路径均不可用再退回原版基础包。 */
    const uint32_t fallback_pistol = 0x5875B5DCU;
    if (peo_weapon_give_to_ped(ped, fallback_pistol, 120)) return;
    uint64_t args[4] = {ped.lo, ped.hi, peo_joaat("LOADOUT_CHEAT_BASIC_WEAPONS"), peo_joaat("loadout")};
    peo_nat_void(NAT_WEAPON__GIVE_WEAPON_COLLECTION_TO_PED, args, 4);
}

int peo_weapon_give_finite(PeoEntityRef ped, uint32_t weapon_hash, int ammo) {
    if (!peo_ref_valid(ped) || !weapon_hash) return 0;

    uint32_t slot = 0U;
    uint8_t *cinv = weapon_get_ped_cinv(ped, &slot);
    if (!cinv) return 0;

    uint32_t preset_hash = weapon_lookup_preset(weapon_hash);
    /* 主路径：与 LeonidaLoader 保镖 0x6b345 一致的集合项发枪（+0x1C 填精确 preset_hash）。
     * 备选路径：集合表不可用时走 0x03914BF0 直发。两者均为异步入队，受理即返回 1。 */
    int ok = weapon_give_collection(ped, weapon_hash, preset_hash, ammo);
    if (!ok) ok = weapon_add_direct(cinv, slot, weapon_hash, preset_hash, ammo);
    if (!ok) return 0;

    peo_weapon_select(ped, weapon_hash);
    return 1;
}

int peo_weapon_give_to_ped(PeoEntityRef ped, uint32_t weapon_hash, int ammo) {
    if (!peo_weapon_give_finite(ped, weapon_hash, ammo)) return 0;
    if (ammo > 0) {
        uint64_t iargs[3] = { ped.lo, ped.hi, 1ULL };
        peo_nat_void(NAT_WEAPON__SET_PED_INFINITE_AMMO_ALL, iargs, 3);
    }
    return 1;
}

void peo_ped_set_accuracy(PeoEntityRef ped, int acc) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(uint32_t)acc };
    peo_nat_void(NAT_PED_SET_PED_ACCURACY, args, 3);
}

void peo_ped_set_armour(PeoEntityRef ped, int armour) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(uint32_t)armour };
    peo_nat_void(NAT_PED_SET_PED_ARMOUR, args, 3);
}

void peo_ped_set_combat_ability(PeoEntityRef ped, int level) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(uint32_t)level };
    peo_nat_void(NAT_PED_SET_PED_COMBAT_ABILITY, args, 3);
}

void peo_ped_set_combat_range(PeoEntityRef ped, int range) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(uint32_t)range };
    peo_nat_void(NAT_PED_SET_PED_COMBAT_RANGE, args, 3);
}

void peo_ped_set_combat_movement(PeoEntityRef ped, int movement) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(uint32_t)movement };
    peo_nat_void(NAT_PED_SET_PED_COMBAT_MOVEMENT, args, 3);
}

void peo_task_leave_any_vehicle(PeoEntityRef ped, int delay_ms, int flags) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[4] = { ped.lo, ped.hi, (uint64_t)(uint32_t)delay_ms, (uint64_t)(uint32_t)flags };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK_TASK_LEAVE_ANY_VEHICLE, args, 4, 0);
}

void peo_task_veh_drive_to_dest(PeoEntityRef ped, PeoEntityRef veh, PeoVec3 dest, float speed, uint32_t style) {
    if (!peo_ref_valid(ped) || !peo_ref_valid(veh)) return;
    /* 反汇编 0x07144460 实测 13 槽布局 */
    uint64_t args[13] = {
        ped.lo, ped.hi, veh.lo, veh.hi,
        peo_pack_xy(dest.x, dest.y), peo_pack_z(dest.z),
        (uint64_t)peo_f2u(speed),
        (uint64_t)style,
        0ULL,
        (uint64_t)peo_f2u(18.0f), /* 外圈要大于停车半径，避免引擎自动纠正为 19/18 */
        (uint64_t)peo_f2u(6.0f),
        0ULL,
        0ULL
    };
    task_dispatch(ped, veh, __func__, NAT_TASK_TASK_VEHICLE_DRIVE_TO_DESTINATION, args, 13, 0);
}

/* GTA VI vehicle tasks take two cells per entity and two per vector.
 * Only address the order's ped, never a replacement vehicle or coordinate. */
void peo_task_gang_air_fire(PeoEntityRef gunner, PeoEntityRef target, int alternate) {
    if (!peo_ref_valid(gunner) || !peo_ref_valid(target) || peo_ref_equal(gunner, target)) return;
    if (alternate) {
        /* The third float is undocumented on PS5. Keep this path experimental. */
        uint64_t args[5] = {gunner.lo, gunner.hi, target.lo, target.hi, peo_f2u(20.f)};
        task_dispatch(gunner, target, __func__, NAT_TASK_TASK_VEHICLE_SHOOT_AT_PED, args, 5, 0);
        return;
    }
    uint64_t args[12] = {
        gunner.lo, gunner.hi, target.lo, target.hi, 0, 0, 0, 0,
        peo_f2u(115.f), 60U, 0, 0
    };
    task_dispatch(gunner, target, __func__, NAT_TASK_TASK_DRIVE_BY, args, 12, 0);
}

void peo_veh_heli_ready(PeoEntityRef heli) {
    if (!peo_ref_valid(heli)) return;
    uint64_t args[2] = { heli.lo, heli.hi };
    peo_nat_void(NAT_VEHICLE_SET_HELI_BLADES_FULL_SPEED, args, 2);
}

/* Experimental position-only flight. The 1.0.2.1 script has two trailing
 * vectors. Leave both target references empty, including during egress. */
void peo_task_gang_flight(PeoEntityRef pilot, PeoEntityRef heli, PeoVec3 pos) {
    if (!peo_ref_valid(pilot) || !peo_ref_valid(heli)) return;
    uint64_t args[21] = {
        pilot.lo, pilot.hi, heli.lo, heli.hi, 0, 0, 0, 0,
        peo_pack_xy(pos.x, pos.y), peo_pack_z(pos.z), 4,
        peo_f2u(15.f), peo_f2u(20.f), peo_f2u(-1.f), 65U, peo_f2u(-1.f), 0,
        0, 0, 0, 0
    };
    task_dispatch(pilot, heli, __func__, NAT_TASK_TASK_HELI_MISSION, args, 21, 0);
}

void peo_task_veh_chase(PeoEntityRef ped, PeoEntityRef target) {
    if (!peo_ref_valid(ped) || !peo_ref_valid(target)) return;
    uint64_t args[5] = { ped.lo, ped.hi, target.lo, target.hi, 0ULL };
    if (task_dispatch(ped, target, __func__, NAT_TASK_TASK_VEHICLE_CHASE, args, 5, 0)) {
        peo_ped_set_driver_ability(ped, 1.0f);
        peo_ped_set_driver_aggr(ped, 1.0f);
        peo_ped_set_flee_attr(ped, 0x7FF, 0);
    }
}

void peo_task_go_to_entity_aiming(PeoEntityRef ped, PeoEntityRef walk_ent, PeoEntityRef aim_ent,
                                  float speed, float radius) {
    if (!peo_ref_valid(ped) || !peo_ref_valid(walk_ent) || !peo_ref_valid(aim_ent)) return;
    /* 经 PS5 0x07148D2F 反汇编实测 11 槽：+0x30=moveSpeed, +0x38=targetRadius, 后3槽=0(不开火) */
    uint64_t args[11] = {
        ped.lo, ped.hi,
        walk_ent.lo, walk_ent.hi,
        aim_ent.lo, aim_ent.hi,
        (uint64_t)peo_f2u(speed),
        (uint64_t)peo_f2u(radius),
        0ULL, 0ULL, 0ULL
    };
    task_dispatch(ped, walk_ent, __func__, NAT_TASK_TASK_GO_TO_ENTITY_WHILE_AIMING_AT_ENTITY, args, 11, 0);
}

void peo_task_follow_entity_aiming(PeoEntityRef ped, PeoEntityRef follow_ent, PeoEntityRef aim_ent,
                                   int duration_ms, float radius, float speed) {
    if (!peo_ref_valid(ped) || !peo_ref_valid(follow_ent) || !peo_ref_valid(aim_ent)) return;
    /* 经 PS5 0x0714A97F 反汇编实测 11 槽：+0x30=shoot(0), +0x38=duration, +0x40=radius, +0x48=speed */
    uint64_t args[11] = {
        ped.lo, ped.hi,
        follow_ent.lo, follow_ent.hi,
        aim_ent.lo, aim_ent.hi,
        0ULL,
        (uint64_t)(int64_t)duration_ms,
        (uint64_t)peo_f2u(radius),
        (uint64_t)peo_f2u(speed),
        0ULL
    };
    task_dispatch(ped, follow_ent, __func__, NAT_TASK_TASK_FOLLOW_ENTITY_WHILE_AIMING_AT_ENTITY, args, 11, 0);
}

void peo_task_hands_up(PeoEntityRef ped, int duration_ms, PeoEntityRef face_ped) {
    if (!peo_ref_valid(ped)) return;
    /* 经 PS5 0x0711CC1D 反汇编实测 7 槽 */
    uint64_t args[7] = {
        ped.lo, ped.hi,
        (uint64_t)(int64_t)duration_ms,
        face_ped.lo, face_ped.hi,
        (uint64_t)(int64_t)-1,
        0ULL
    };
    task_dispatch(ped, face_ped, __func__, NAT_TASK_TASK_HANDS_UP, args, 7, 0);
}

void peo_task_cuff_ped(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[2] = { ped.lo, ped.hi };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK__CUFF_PED, args, 2, 0);
}

void peo_task_uncuff_ped(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[2] = { ped.lo, ped.hi };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, NAT_TASK_UNCUFF_PED, args, 2, 0);
}

void peo_task_force_shoot_at_entity(PeoEntityRef ped, PeoEntityRef target, int duration_ms) {
    if (!peo_ref_valid(ped) || !peo_ref_valid(target)) return;
    /* 经 PS5 0x0713C420 反汇编实测 7 槽：ped[2], target[2], duration_ms, pattern=0, flags=0 */
    uint64_t args[7] = {
        ped.lo, ped.hi,
        target.lo, target.hi,
        (uint64_t)(int64_t)duration_ms,
        0ULL, 0ULL
    };
    task_dispatch(ped, target, __func__, NAT_TASK__TASK_FORCE_SHOOT_AT_ENTITY_WHILE_AIMING, args, 7, 0);
}

void peo_ped_set_vulnerable_to_execution(PeoEntityRef ped, int enable) {
    if (!peo_ref_valid(ped)) return;
    /* 经 PS5 0x0706A6F8 反汇编实测 3 槽：ped[2], enable */
    uint64_t args[3] = { ped.lo, ped.hi, enable ? 1ULL : 0ULL };
    peo_nat_void(NAT_PED__SET_ENTITY_VULNERABLE_TO_EXECUTION, args, 3);
}

/* ==================== 真实警员接管、NPC 血量、绝对零通缉、高空切镜与追逐增强 ==================== */

void peo_takeover_set_switch_guard(int active) {
    g_takeover_switch_guard = active ? 1U : 0U;
}

void peo_player_switch_start(PeoEntityRef from_ped, PeoEntityRef to_ped, uint32_t flags) {
    if (!peo_ref_valid(from_ped) || !peo_ref_valid(to_ped)) return;
    _Alignas(16) struct {
        PeoEntityRef from_ped;
        PeoEntityRef to_ped;
        uint32_t flags;
        uint32_t pad;
    } req = { from_ped, to_ped, flags, 0U };
    uint64_t args[1] = { (uint64_t)(uintptr_t)&req };
    peo_nat_void(PS5_RVA_NAT_START_PLAYER_SWITCH, args, 1);
}

void peo_player_switch_stop(void) {
    peo_nat_void(PS5_RVA_NAT_STOP_PLAYER_SWITCH, NULL, 0);
}

int peo_player_switch_in_progress(void) {
    return peo_nat_bool(NAT_STREAMING_IS_PLAYER_SWITCH_IN_PROGRESS, NULL, 0);
}

int peo_player_switch_state(void) {
    return peo_nat_i32(PS5_RVA_NAT_GET_PLAYER_SWITCH_STATE, NULL, 0);
}

PeoVec3 peo_blip_get_coords(int32_t blip) {
    if (blip <= 0) return (PeoVec3){0.0f, 0.0f, 0.0f};
    uint64_t args[1] = { (uint64_t)(uint32_t)blip };
    return peo_nat_vec3(PS5_RVA_NAT_GET_BLIP_COORDS, args, 1);
}

int peo_find_safehouse_pos(PeoVec3 ref_pos, PeoVec3 *out_pos) {
    if (!out_pos) return 0;
    int32_t cands[16];
    int cand_count = 0;

    native_lock_take();
    const uint8_t *pool = *(const uint8_t *const volatile *)(uintptr_t)PS5_VA(PS5_RVA_BLIP_POOL);
    if (peo_ptr_ok(pool)) {
        const uint8_t *data = *(const uint8_t *const *)(pool + 0x00U);
        uint32_t stride = *(const uint32_t *)(pool + 0x08U);
        uint32_t count = *(const uint32_t *)(pool + 0x0CU);
        const uint32_t *flags = *(const uint32_t *const *)(pool + 0x20U);
        uint32_t mask = *(const uint32_t *)(pool + 0x28U);
        if (stride >= 0x150U && stride <= 0x1000U && count > 0U && count <= 4096U &&
            peo_ptr_ok(data) && peo_ptr_ok(flags)) {
            for (uint32_t i = 0; i < count && cand_count < 16; ++i) {
                uint32_t fl = flags[i];
                if ((fl & mask) != mask) continue;
                const uint8_t *obj = data + (size_t)i * stride;
                if (obj[0x14AU] != 0U) continue;
                uint32_t scnt = *(const uint32_t *)(obj + 0x44U);
                const uint32_t *sarr = *(const uint32_t *const *)(obj + 0x48U);
                if (scnt == 0U || scnt > 32U || !peo_ptr_ok(sarr)) continue;
                int matched = 0;
                for (uint32_t s = 0; s < scnt; ++s) {
                    if (sarr[s] == PEO_BLIP_STYLE_SAFEHOUSE) {
                        matched = 1;
                        break;
                    }
                }
                if (matched) {
                    cands[cand_count++] = (int32_t)((i << 8) | ((fl >> 24) & 0x7FU));
                }
            }
        }
    }
    native_lock_drop();

    int found = 0;
    float best_d2 = 1e30f;
    PeoVec3 best_pos = {0.0f, 0.0f, 0.0f};
    for (int i = 0; i < cand_count; ++i) {
        int32_t h = cands[i];
        if (!peo_blip_exists(h)) continue;
        PeoVec3 pos = peo_blip_get_coords(h);
        if (!__builtin_isfinite(pos.x) || !__builtin_isfinite(pos.y) || !__builtin_isfinite(pos.z)) continue;
        if (pos.x == 0.0f && pos.y == 0.0f && pos.z == 0.0f) continue;
        float d2 = peo_dist_sq(pos, ref_pos);
        if (!found || d2 < best_d2) {
            found = 1;
            best_d2 = d2;
            best_pos = pos;
        }
    }
    if (!found) return 0;
    *out_pos = best_pos;
    return 1;
}

static int agency_matches_cop_badge(int agency, uint8_t badge) {
    if (badge >= 15U) return 0;
    if (agency == 0) return badge <= 2U;
    if (agency == 1) return badge >= 3U && badge <= 5U;
    if (agency == 2) return badge >= 6U && badge <= 8U;
    return 0;
}

int peo_find_real_officer_in_pool(const PeoFrameCtx *ctx, PeoVec3 anchor,
                                  PeoEntityRef orig_ref, PeoEntityRef dead_ref,
                                  uint32_t dead_slot, int prefer_agency,
                                  PeoEntityRef *out_ref, uint32_t *out_slot, PeoVec3 *out_pos) {
    if (!ctx || !out_ref || !out_slot || !out_pos) return 0;
    struct {
        PeoEntityRef ref;
        uint32_t slot;
        uint8_t is_buddy;
    } cands[64];
    int cand_count = 0;

    native_lock_take();
    EntityPool pool;
    if (read_ped_pool(&pool)) {
        for (uint32_t i = 0; i < pool.count && cand_count < 64; ++i) {
            void *ped = ped_at(&pool, i);
            if (!ped || ped == ctx->player_ptr) continue;
            uint32_t slot = peo_entity_slot(ped);
            if (!slot || (dead_slot && slot == dead_slot)) continue;
            if (peo_is_cop_in_arrest_session(slot) || peo_is_virtual_anchor_slot(slot)) continue;
            void *law = peo_get_law_comp(slot);
            if (!law || !(*(const uint32_t *)((const uint8_t *)law + OFF_LAWCOMP_FLAGS) & 1U)) continue;
            PeoEntityRef ref;
            if (!peo_build_entity_ref(ped, &ref) || peo_resolve_entity_ref(&ref) != ped) continue;
            cands[cand_count].ref = ref;
            cands[cand_count].slot = slot;
            cands[cand_count].is_buddy = (uint8_t)(peo_ref_valid(ctx->duty_buddy) &&
                                                   peo_ref_equal(ref, ctx->duty_buddy));
            cand_count++;
        }
    }
    native_lock_drop();

    int found = 0;
    float best_score = -1e30f;
    PeoEntityRef best_ref = {0};
    uint32_t best_slot = 0U;
    PeoVec3 best_pos = {0.0f, 0.0f, 0.0f};

    for (int i = 0; i < cand_count; ++i) {
        PeoEntityRef ref = cands[i].ref;
        uint32_t slot = cands[i].slot;
        if (!peo_ent_exists(ref)) continue;
        if (peo_ref_equal(ref, ctx->player_ref) || peo_ref_equal(ref, ctx->partner_ref)) continue;
        if (peo_ref_valid(orig_ref) && peo_ref_equal(ref, orig_ref)) continue;
        if (peo_ref_valid(dead_ref) && peo_ref_equal(ref, dead_ref)) continue;
        if (peo_ent_is_dead(ref) || peo_ped_is_fatally_injured(ref) ||
            peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref) ||
            !peo_ped_is_human(ref)) continue;

        PeoVec3 pos = peo_ent_coords(ref);
        if (!__builtin_isfinite(pos.x) || !__builtin_isfinite(pos.y) || !__builtin_isfinite(pos.z)) continue;
        float score = -peo_dist(pos, anchor) * 1.2f;
        if (cands[i].is_buddy) score += 900.0f;
        if (peo_ped_is_in_any_vehicle(ref)) {
            PeoEntityRef car = peo_ped_get_vehicle(ref);
            if (peo_ref_valid(car) && peo_ref_equal(peo_veh_ped_in_seat(car, -1), ref))
                score += 600.0f;
            else
                score += 250.0f;
        }
        void *c4a = peo_get_c4a(slot);
        if (c4a && peo_c4a_get_incident_id(c4a) != PEO_INCIDENT_NONE) score += 420.0f;
        uint64_t model = peo_ent_model(ref);
        if (model && agency_matches_cop_badge(prefer_agency, bodycam_badge_index(model))) score += 180.0f;

        if (!found || score > best_score) {
            found = 1;
            best_score = score;
            best_ref = ref;
            best_slot = slot;
            best_pos = pos;
        }
    }
    if (!found) return 0;
    *out_ref = best_ref;
    *out_slot = best_slot;
    *out_pos = best_pos;
    return 1;
}

int peo_player_change_ped(PeoEntityRef ped, int keep_scripted_tasks) {
    if (!peo_ref_valid(ped)) return 0;
    /* 经 eboot.bin 0x06C7C7A0 反汇编实测 6 槽：playerIndex(0), ped[2], keepTasks, clearTasks=0, unk=0 */
    uint64_t args[6] = { 0ULL, ped.lo, ped.hi, keep_scripted_tasks ? 1ULL : 0ULL, 0ULL, 0ULL };
    return peo_nat_bool(PS5_RVA_NAT_CHANGE_PLAYER_PED, args, 6);
}

int peo_player_is_dead(void) {
    uint64_t args[1] = { 0ULL };
    return peo_nat_bool(PS5_RVA_NAT_IS_PLAYER_DEAD, args, 1);
}

void peo_ped_clear_walk_style(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[2] = { ped.lo, ped.hi };
    peo_nat_void(PS5_RVA_NAT_CLEAR_PED_WALK_STYLE, args, 2);
}

uint32_t peo_ped_get_personality(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return 0U;
    uint64_t args[2] = { ped.lo, ped.hi };
    return peo_nat_u32(PS5_RVA_NAT_GET_PED_PERSONALITY, args, 2);
}

void peo_ped_set_personality(PeoEntityRef ped, uint32_t hash) {
    if (!peo_ref_valid(ped) || !hash) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)hash };
    peo_nat_void(PS5_RVA_NAT_SET_PED_PERSONALITY, args, 3);
}

int peo_ped_get_config_flag(PeoEntityRef ped, int flag) {
    if (!peo_ref_valid(ped)) return 0;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(uint32_t)flag };
    return peo_nat_bool(PS5_RVA_NAT_GET_PED_CONFIG_FLAG, args, 3);
}

uint32_t peo_ped_get_brawling_style(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return 0U;
    uint64_t args[2] = { ped.lo, ped.hi };
    return peo_nat_u32(PS5_RVA_NAT_GET_PED_BRAWLING_STYLE, args, 2);
}

void peo_ped_set_brawling_style(PeoEntityRef ped, uint32_t hash) {
    if (!peo_ref_valid(ped) || !hash) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)hash };
    peo_nat_void(PS5_RVA_NAT_SET_PED_BRAWLING_STYLE, args, 3);
}

uint32_t peo_ped_get_interact_personality(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return 0U;
    uint64_t args[2] = { ped.lo, ped.hi };
    return peo_nat_u32(PS5_RVA_NAT_GET_PED_INTERACT_PERS, args, 2);
}

void peo_ped_set_interact_personality(PeoEntityRef ped, uint32_t hash) {
    if (!peo_ref_valid(ped) || !hash) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)hash };
    peo_nat_void(PS5_RVA_NAT_SET_PED_INTERACT_PERS, args, 3);
}

int peo_ent_get_health(PeoEntityRef ent) {
    if (!peo_ref_valid(ent)) return 0;
    uint64_t args[2] = { ent.lo, ent.hi };
    return peo_nat_i32(PS5_RVA_NAT_GET_ENTITY_HEALTH, args, 2);
}

void peo_ent_set_health(PeoEntityRef ent, int hp) {
    if (!peo_ref_valid(ent)) return;
    if (hp < 0) hp = 0;
    /* 经 eboot.bin 0x06B5E690 反汇编实测 7 槽：ent[2], hp, attacker[2]=0, p3=0, p4=0 */
    uint64_t args[7] = { ent.lo, ent.hi, (uint64_t)(uint32_t)hp, 0ULL, 0ULL, 0ULL, 0ULL };
    peo_nat_void(PS5_RVA_NAT_SET_ENTITY_HEALTH, args, 7);
}

void peo_ent_set_max_health(PeoEntityRef ent, int max_hp) {
    if (!peo_ref_valid(ent) || max_hp <= 0) return;
    uint64_t args[3] = { ent.lo, ent.hi, (uint64_t)(uint32_t)max_hp };
    peo_nat_void(PS5_RVA_NAT_SET_ENTITY_MAX_HEALTH, args, 3);
}

int peo_ped_get_max_health(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return 0;
    uint64_t args[2] = { ped.lo, ped.hi };
    return peo_nat_i32(PS5_RVA_NAT_GET_PED_MAX_HEALTH, args, 2);
}

void peo_ped_set_max_health(PeoEntityRef ped, int max_hp) {
    if (!peo_ref_valid(ped) || max_hp <= 0) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)(uint32_t)max_hp };
    peo_nat_void(PS5_RVA_NAT_SET_PED_MAX_HEALTH, args, 3);
}

void peo_player_set_health_recharge_mult(float mult) {
    uint64_t args[2] = { 0ULL, (uint64_t)peo_f2u(mult) };
    peo_nat_void(PS5_RVA_NAT_SET_PLAYER_HP_RECHARGE, args, 2);
}

void peo_ped_set_health_recharge_mult(PeoEntityRef ped, float mult) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)peo_f2u(mult) };
    peo_nat_void(PS5_RVA_NAT_SET_PED_HP_RECHARGE, args, 3);
}

void peo_player_set_ai_defense_mult(float mult) {
    uint64_t args[2] = { 0ULL, (uint64_t)peo_f2u(mult) };
    peo_nat_void(PS5_RVA_NAT_SET_AI_PLAYER_DEFENSE, args, 2);
}

void peo_player_set_defense_type_mult(int type, float mult) {
    if (type < 0 || type > 0x12) return;
    uint64_t args[3] = { 0ULL, (uint64_t)(uint32_t)type, (uint64_t)peo_f2u(mult) };
    peo_nat_void(PS5_RVA_NAT_SET_PLAYER_DEF_TYPE, args, 3);
}

void peo_ped_set_to_player_weapon_dmg_mult(PeoEntityRef ped, float mult) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)peo_f2u(mult) };
    peo_nat_void(PS5_RVA_NAT_SET_PED_TO_PLY_WEP_DMG, args, 3);
}

void peo_player_set_police_ignore(PeoEntityRef ped, int ignore) {
    if (!peo_ref_valid(ped)) return;
    /* 经 eboot.bin 0x06BBA9D0 反汇编实测 3 槽：ped[2], bool ignore */
    uint64_t args[3] = { ped.lo, ped.hi, ignore ? 1ULL : 0ULL };
    peo_nat_void(PS5_RVA_NAT_SET_POLICE_IGNORE_PLY, args, 3);
}

void peo_player_set_max_wanted(int max_stars) {
    if (max_stars < 0) max_stars = 0;
    if (max_stars > 6) max_stars = 6;
    uint64_t args[1] = { (uint64_t)(uint32_t)max_stars };
    peo_nat_void(PS5_RVA_NAT_SET_MAX_WANTED_LEVEL, args, 1);
}

void peo_player_suppress_crime_this_frame(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    /* 经 eboot.bin 0x06BBE1F0 反汇编实测 6 槽：ped[2], crimeType(0), max<=8(8), min<=max(0), extra(0) */
    uint64_t args[6] = { ped.lo, ped.hi, 0ULL, 8ULL, 0ULL, 0ULL };
    peo_nat_void(PS5_RVA_NAT_SUPPRESS_CRIME_FRAME, args, 6);
}

void peo_veh_set_influences_wanted(PeoEntityRef veh, int influences) {
    if (!peo_ref_valid(veh)) return;
    uint64_t args[3] = { veh.lo, veh.hi, influences ? 1ULL : 0ULL };
    peo_nat_void(PS5_RVA_NAT_SET_VEH_INFL_WANTED, args, 3);
}

PeoVec3 peo_cam_gameplay_coord(void) {
    return peo_nat_vec3(NAT_CAM_GET_GAMEPLAY_CAM_COORD, NULL, 0);
}

PeoVec3 peo_cam_gameplay_rot(void) {
    uint64_t order = 2ULL;
    return peo_nat_vec3(NAT_CAM_GET_GAMEPLAY_CAM_ROT, &order, 1);
}

float peo_cam_gameplay_fov(void) {
    float fov = peo_nat_f32(PS5_RVA_NAT_CAM_GET_GAMEPLAY_FOV, NULL, 0);
    return (fov >= 15.f && fov <= 130.f) ? fov : 55.f;
}

int peo_cam_exists(int cam) {
    if (cam < 0) return 0;
    uint64_t args[1] = { (uint64_t)(uint32_t)cam };
    return peo_nat_bool(NAT_CAM_DOES_CAM_EXIST, args, 1);
}

int peo_cam_create(PeoVec3 pos, PeoVec3 rot, float fov) {
    uint64_t cargs[2] = { (uint64_t)peo_joaat("DEFAULT_SCRIPTED_CAMERA"), 0ULL };
    int id = peo_nat_i32(NAT_CAM_CREATE_CAMERA, cargs, 2);
    if (!peo_cam_exists(id)) return -1;
    peo_cam_set_coord(id, pos);
    peo_cam_set_rot(id, rot);
    peo_cam_set_fov(id, fov);
    return id;
}

void peo_cam_set_coord(int cam, PeoVec3 pos) {
    if (cam < 0) return;
    uint64_t args[4] = { (uint64_t)(uint32_t)cam, peo_pack_xy(pos.x, pos.y), peo_pack_z(pos.z), 0ULL };
    peo_nat_void(NAT_CAM_SET_CAM_COORD, args, 4);
}

void peo_cam_set_rot(int cam, PeoVec3 rot) {
    if (cam < 0) return;
    uint64_t args[5] = { (uint64_t)(uint32_t)cam, peo_pack_xy(rot.x, rot.y), peo_pack_z(rot.z), 2ULL, 0ULL };
    peo_nat_void(NAT_CAM_SET_CAM_ROT, args, 5);
}

void peo_cam_set_fov(int cam, float fov) {
    if (cam < 0) return;
    uint64_t args[2] = { (uint64_t)(uint32_t)cam, (uint64_t)peo_f2u(fov) };
    peo_nat_void(NAT_CAM_SET_CAM_FOV, args, 2);
}

void peo_cam_point_at_coord(int cam, PeoVec3 target) {
    if (cam < 0) return;
    uint64_t args[3] = { (uint64_t)(uint32_t)cam, peo_pack_xy(target.x, target.y), peo_pack_z(target.z) };
    peo_nat_void(PS5_RVA_NAT_CAM_POINT_AT_COORD, args, 3);
}

void peo_cam_point_at_entity(int cam, PeoEntityRef target, PeoVec3 offset) {
    if (cam < 0 || !peo_ref_valid(target)) return;
    uint64_t args[6] = {
        (uint64_t)(uint32_t)cam, target.lo, target.hi,
        peo_pack_xy(offset.x, offset.y), peo_pack_z(offset.z), 1ULL
    };
    peo_nat_void(PS5_RVA_NAT_CAM_POINT_AT_ENTITY, args, 6);
}

void peo_cam_set_active(int cam, int active) {
    if (cam < 0) return;
    uint64_t args[2] = { (uint64_t)(uint32_t)cam, active ? 1ULL : 0ULL };
    peo_nat_void(NAT_CAM_SET_CAM_ACTIVE, args, 2);
}

void peo_cam_set_active_with_interp(int cam_to, int cam_from, int duration_ms, int ease_loc, int ease_rot) {
    if (cam_to < 0 || cam_from < 0) return;
    if (duration_ms < 1) duration_ms = 1;
    uint64_t args[5] = {
        (uint64_t)(uint32_t)cam_to, (uint64_t)(uint32_t)cam_from,
        (uint64_t)(uint32_t)duration_ms, (uint64_t)(uint32_t)ease_loc, (uint64_t)(uint32_t)ease_rot
    };
    peo_nat_void(PS5_RVA_NAT_CAM_SET_ACTIVE_INTERP, args, 5);
}

int peo_cam_is_interpolating(int cam) {
    if (cam < 0) return 0;
    uint64_t args[1] = { (uint64_t)(uint32_t)cam };
    return peo_nat_bool(PS5_RVA_NAT_CAM_IS_INTERPOLATING, args, 1);
}

void peo_cam_render_script(int render, int ease, int ease_ms) {
    uint64_t args[6] = { render ? 1ULL : 0ULL, ease ? 1ULL : 0ULL, (uint64_t)(uint32_t)ease_ms, 1ULL, 0ULL, 0ULL };
    peo_nat_void(NAT_CAM_RENDER_SCRIPT_CAMS, args, 6);
}

void peo_cam_stop_catch_up(float dist, int blend_type) {
    uint64_t args[4] = { 0ULL, (uint64_t)peo_f2u(dist), (uint64_t)(uint32_t)blend_type, 0ULL };
    peo_nat_void(PS5_RVA_NAT_CAM_STOP_CATCH_UP, args, 4);
}

void peo_cam_destroy(int cam) {
    if (!peo_cam_exists(cam)) return;
    uint64_t args[2] = { (uint64_t)(uint32_t)cam, 0ULL };
    peo_nat_void(NAT_CAM_SET_CAM_ACTIVE, args, 2);
    peo_nat_void(NAT_CAM_DESTROY_CAM, args, 2);
}

void peo_streaming_set_focus_pos(PeoVec3 pos, PeoVec3 vel) {
    uint64_t args[4] = {
        peo_pack_xy(pos.x, pos.y), peo_pack_z(pos.z),
        peo_pack_xy(vel.x, vel.y), peo_pack_z(vel.z)
    };
    peo_nat_void(PS5_RVA_NAT_SET_FOCUS_POS_VEL, args, 4);
}

void peo_streaming_set_focus_entity(PeoEntityRef ent) {
    if (!peo_ref_valid(ent)) return;
    uint64_t args[2] = { ent.lo, ent.hi };
    peo_nat_void(PS5_RVA_NAT_SET_FOCUS_ENTITY, args, 2);
}

void peo_task_set_chase_behavior(PeoEntityRef ped, int flag, int enable) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[4] = { ped.lo, ped.hi, (uint64_t)(uint32_t)flag, enable ? 1ULL : 0ULL };
    peo_nat_void(PS5_RVA_NAT_SET_CHASE_BEHAVIOR, args, 4);
}

void peo_task_set_chase_ideal_dist(PeoEntityRef ped, float dist) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)peo_f2u(dist) };
    peo_nat_void(PS5_RVA_NAT_SET_CHASE_IDEAL_DIST, args, 3);
}

void peo_task_set_drive_cruise_speed(PeoEntityRef ped, float speed) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)peo_f2u(speed) };
    peo_nat_void(PS5_RVA_NAT_SET_DRIVE_CRUISE_SPD, args, 3);
}

void peo_task_set_drive_style(PeoEntityRef ped, uint32_t style) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[3] = { ped.lo, ped.hi, (uint64_t)style };
    peo_nat_void(PS5_RVA_NAT_SET_DRIVE_STYLE, args, 3);
}

void peo_task_flee_coord(PeoEntityRef ped, PeoVec3 from_pos, int flee_type, int time_ms) {
    if (!peo_ref_valid(ped)) return;
    uint64_t args[6] = {
        ped.lo, ped.hi,
        peo_pack_xy(from_pos.x, from_pos.y), peo_pack_z(from_pos.z),
        (uint64_t)(int64_t)flee_type, (uint64_t)(int64_t)time_ms
    };
    task_dispatch(ped, (PeoEntityRef){0}, __func__, PS5_RVA_NAT_TASK_FLEE_COORD, args, 6, 0);
}

void peo_task_flee_ped(PeoEntityRef ped, PeoEntityRef threat, int flee_type, int time_ms) {
    if (!peo_ref_valid(ped) || !peo_ref_valid(threat)) return;
    uint64_t args[6] = {
        ped.lo, ped.hi, threat.lo, threat.hi,
        (uint64_t)(int64_t)flee_type, (uint64_t)(int64_t)time_ms
    };
    task_dispatch(ped, threat, __func__, PS5_RVA_NAT_TASK_FLEE_PED, args, 6, 0);
}

void peo_veh_modify_top_speed(PeoEntityRef veh, float pct) {
    if (!peo_ref_valid(veh)) return;
    uint64_t args[3] = { veh.lo, veh.hi, (uint64_t)peo_f2u(pct) };
    peo_nat_void(PS5_RVA_NAT_VEH_MOD_TOP_SPEED, args, 3);
}

void peo_veh_set_cheat_power(PeoEntityRef veh, float mult) {
    if (!peo_ref_valid(veh)) return;
    uint64_t args[3] = { veh.lo, veh.hi, (uint64_t)peo_f2u(mult) };
    peo_nat_void(PS5_RVA_NAT_VEH_CHEAT_POWER, args, 3);
}

float peo_veh_get_engine_health(PeoEntityRef veh) {
    if (!peo_ref_valid(veh)) return 1000.f;
    uint64_t args[2] = { veh.lo, veh.hi };
    return peo_nat_f32(PS5_RVA_NAT_VEH_GET_ENGINE_HP, args, 2);
}
