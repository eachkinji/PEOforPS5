/*
 * 模块 8 实现：滴滴打人（帮派乘经典犯罪载具赶来灭口 + 最多增援 X 轮）
 *
 * 设计要点：
 *   1. 不挂载 C4A/C40、不上报犯罪、不触发玩家通缉，完全独立于警方通缉机制；
 *   2. 挂专属帮派关系组 PEO_GANG_CREW（对主角/搭档中立，单向指定目标，保留目标自主反应）；
 *   3. 先派车再招募，确认司机上车后出发，派车失败时取消该波次；
 *   4. 目标解决后保留幸存者，归车或徒步撤离。遇袭支援和此前增援共享同一额度。
 */
#include "mod_gang_hit.h"
#include "mod_arrest.h"
#include "peo_gang_weapons.h"
#include "gang_models.h"
#include "ps5_offsets.h"

#define GANG_MAX_MEMBERS  12
#define GANG_MAX_VEHICLES 6
#define GANG_MAX_WAVES    11

/* 01.002.001 原生车辆任务使用的两组行驶参数（RVA 0x7EC3A33 / 0x7EC39A3）。
 * 用游戏本身的组合，堵车时再换路线；各位标记的含义仍需实机验证。 */
#define GANG_DRIVE_URGENT  0x00100214U
#define GANG_DRIVE_BYPASS  0x00110214U
#define GANG_ROUTE_MAX_MS  75000U

typedef struct GangVehSpec {
    uint64_t    model_key;
    uint8_t     seats;
    uint8_t     style; /* 1=面包车, 2=摩托, 3=黑帮车/SUV */
    const char *cn_name;
} GangVehSpec;

/* 前 16 辆为原有通用车队，后续车型用于帮派默认车队。 */
static const GangVehSpec g_gang_vehs[] = {
    /* 面包车（1） */
    { 0x6D2E53BDC0867BE1ULL, 4U, 1U, "布里托面包车" }, /* burrito */
    { 0xF1F7FF01F23FE089ULL, 4U, 1U, "朗波面包车"   }, /* rumpo */
    { 0xFBE64412FD712CE6ULL, 4U, 1U, "斯皮多厢车"   }, /* speedo */
    { 0x9694FFEC76339500ULL, 4U, 1U, "复古双门厢车" }, /* youga2 */
    /* 摩托车（2） */
    { 0x10D323D555AC74DBULL, 2U, 2U, "桑切斯摩托"   }, /* sanchez */
    { 0xABC6A0AF403D7B74ULL, 2U, 2U, "僵尸帮派摩托" }, /* zombieb */
    { 0xBBE573F0B7DA49A8ULL, 2U, 2U, "双缸街车摩托" }, /* double */
    { 0x0664E3ECEF2012C2ULL, 2U, 2U, "重型巡航摩托" }, /* cliffhanger */
    /* 经典黑帮车 / 大 SUV（3） */
    { 0x1226EFAFEE3CCE80ULL, 4U, 3U, "格兰杰黑帮SUV" }, /* granger */
    { 0xE10EC77986103679ULL, 4U, 3U, "卡瓦凯德SUV"   }, /* cavalcade3 */
    { 0xAC66DA55BED1EB5FULL, 4U, 3U, "巴勒帮派SUV"   }, /* baller2 */
    { 0x2E0B7176D1978A5CULL, 4U, 3U, "杜布斯塔越野"  }, /* dubsta */
    { 0x8DB3B5E206EACA67ULL, 4U, 3U, "帝王黑帮轿车"  }, /* emperor */
    { 0x334A71C4C0F2E29EULL, 4U, 3U, "普里莫帮派车"  }, /* primo */
    { 0x17E47FD641C94862ULL, 4U, 3U, "苏丹街头轿跑"  }, /* sultan */
    { 0x5E9E7A5F19DC7A1AULL, 2U, 3U, "海盗低趴肌肉车" }, /* buccaneer */
    /* 帮派专车，来自 PS5 01.002.001 车型表。座位数在生成时再次核对。 */
    { 0x94A0AD092C470C9DULL, 2U, 2U, "阿瓦鲁斯巡航车" }, /* avarus */
    { 0xFDC2384703533C75ULL, 4U, 3U, "牧场主越野车" },    /* rancher */
    { 0x502184DCCEADEC47ULL, 2U, 2U, "曼切兹越野摩托" }, /* manchez */
    { 0xA01897A6CC17886AULL, 4U, 3U, "托罗斯 SUV" },    /* toros */
    { 0x3D45E1E69EC09232ULL, 4U, 3U, "郁金香肌肉车" },   /* tulip */
    { 0xEAA63C6E490A96D5ULL, 4U, 3U, "格兰杰 3600 LX" }, /* granger3600lx */
    { 0x42DC813EB4C33611ULL, 4U, 3U, "卡马乔越野车" },   /* kamacho */
    { 0xBD6121AD56729DC4ULL, 4U, 3U, "装甲运钞车" },     /* stockade */
    { 0xDEAC79748CD8CB2CULL, 4U, 3U, "竞争者皮卡" },     /* contender */
    { 0xA31EFFE428B7274CULL, 2U, 2U, "夜刃巡航摩托" },   /* nightblade2 */
};
#define GANG_VEH_COUNT (sizeof(g_gang_vehs) / sizeof(g_gang_vehs[0]))

/* 这里使用游戏 WEAPONSPEC，不能混入任务版、WEAPONPRESET 或整套角色装备。
 * 新条目来自公开的 1.0.2.1 names/weapons.tsv，仍需在 PS5 上验证普通 NPC 的持用表现。 */
typedef struct GangWeaponPool {
    uint32_t spec[3];
    uint16_t ammo;
    uint8_t count;
} GangWeaponPool;

typedef struct GangAssignment {
    uint8_t role;
    uint32_t spec;
} GangAssignment;

static const GangWeaponPool g_weapons[GR_RANDOM] = {
    [GR_MELEE]   = {{0x29E48687U, 0xED6E6008U, 0xD39BACD9U},   0, 3}, /* 棒球棍 / 砍刀 / 撬棍 */
    [GR_PISTOL]  = {{0x5875B5DCU, 0xB46F4EFEU, 0x63900E61U}, 120, 3}, /* K17 / ES18 / .357 */
    [GR_SMG]     = {{0x78F78BADU, 0x3B209582U}, 180, 2}, /* PD-90 / DSG */
    [GR_SHOTGUN] = {{0x62315124U}, 180, 1}, /* KVGA-12 */
    [GR_RIFLE]   = {{0x5DD5E66DU, 0x298D4E30U, 0xB371B958U}, 240, 3}, /* KZ-59 / Duke 556 / VF-G1 */
    [GR_MG]      = {{0xD1882243U, 0xF2FB85F4U}, 240, 2}, /* AdB M350 / Goodwin LMG 6 */
    [GR_SNIPER]  = {{0x2F824957U, 0xF6F083A9U},  24, 2}, /* Fairview FF-SR / FF-50 */
    [GR_GRENADE] = {{0x9A605B86U, 0x7115D13AU},   6, 2}, /* Hillinger Boomer / Deever Tech GLR40 */
    [GR_ROCKET]  = {{0x1FEF3CBDU},                3, 1}, /* Hauners H-AT */
};

enum GangStage {
    GANG_IDLE           = 0,
    GANG_REQ_VEH        = 1, /* 等待真实车辆生成 */
    GANG_SPAWN_CREW     = 2, /* 逐个异步刷出本波帮派打手并上车配枪 */
    GANG_DRIVING        = 3, /* 帮派车队高速赶往目标 */
    GANG_COMBAT         = 4, /* 全员下车围攻灭口 */
    GANG_WAIT_REINFORCE = 5, /* 等待 3 秒拉起下一轮增援 */
    GANG_EVAC           = 6, /* 已到场队伍由撤离流程管理 */
    GANG_KIDNAP         = 7, /* 滴滴绑架：举枪威慑 -> 擒抱拷住 -> 押进后排 -> 锁门载走 */
    GANG_HOLD           = 8, /* 滴滴占点：50m 区域全敌对清场与持续巡逻 */
};

typedef struct GangMember {
    uint8_t      active;
    uint8_t      veh_idx;     /* 所属车辆索引 0..1 */
    int8_t       seat;        /* -1=驾驶座, 0=副驾, 1=后左, 2=后右 */
    uint8_t      dismounted, seat_retry;
    uint8_t      assignment;  /* 1-based index into this order's photo. Zero until dismounted. */
    uint8_t      weapon_equipped; /* 已在确认入袋后强制掏枪 */
    uint8_t      approaching;     /* 徒步追赶当前分配的目标 */
    uint8_t      fire_stage, ground_logged, foot_melee, line_state;
    uint32_t     ground_check_ms, line_lost_ms;
    uint32_t     slot;
    uint32_t     last_cmd_ms;
    GangAssignment gear;
    uint32_t     gear_ms;
    uint8_t      gear_checks;
    PeoEntityRef ref;
    uint32_t     original_rel; /* 入队前实际关系组，可能不同于模型默认值 */
    PeoEntityRef damage_sources[4]; /* 按伤害来源去重，不清除游戏共享伤害记录 */
    PeoEntityRef police_seen, police_focus, police_attacker;
    uint32_t     police_seen_ms, police_attack_ms;
    uint8_t      police_wave, personal_defense;
    uint8_t      exit_task;
    PeoEntityRef passenger_target;
    uint32_t     passenger_fire_ms;
    uint8_t      passenger_observed, passenger_cooldown;
    PeoVec3      patrol_pt;
    uint32_t     patrol_ms;
    PeoEntityRef hold_target;
    uint32_t     hold_exit_ms;
    uint32_t     hold_last_fire_ms;
    uint32_t     hold_no_flee_ms;
    uint32_t     hold_panic_ms;
    uint32_t     hold_engage_ms;
    uint8_t      hold_burst_stage;
    uint8_t      walk_detour, walk_retry;
    uint32_t     walk_progress_ms;
    float        walk_remaining;
    PeoVec3      walk_origin;
    float        walk_best;
    uint32_t     walk_best_ms, hold_guard_ms;
    uint8_t      walk_phase, walk_lane;
    PeoEntityRef walk_guide;
    uint32_t     hold_idle_ms;
} GangMember;

typedef struct GangVehicle {
    uint8_t      active;
    uint8_t      dismount_ordered, assembling;
    uint8_t      rejoin_state, intercepting;
    uint32_t     rejoin_ms, missing_driver_ms;
    uint8_t      movement_logged;
    uint8_t      routed, chasing, braking, progress;
    uint8_t      corrections;
    uint8_t      via_active;  /* 绕行途经点不能当成下车点 */
    uint8_t      using_drop;  /* 1 = 目标离路较远，导航到最近路边停车点 drive_goal */
    float        closest, progress_distance;
    uint32_t     brake_ms;
    uint32_t     progress_ms;
    PeoVec3      via;
    PeoVec3      last_goal;
    PeoVec3      drive_goal;  /* 实际下发给载具的导航目的地（路边停车点或目标点） */
    uint8_t      seats;
    uint8_t      departing;
    uint8_t      abandoned;
    PeoEntityRef ref;
    PeoVec3      spawn_pos;
    float        spawn_hdg;
    uint32_t     stall_since_ms;
    uint32_t     last_drive_ms;
    uint32_t     approach_ms;
    float        approach_best;
} GangVehicle;

/* Reserve room for two aircrew when retaining teammates across support waves. */
typedef struct EvacWave {
    GangMember   members[GANG_MAX_MEMBERS];
    GangVehicle  vehs[GANG_MAX_VEHICLES];
    uint8_t      active, initial, casualties, requested;
    uint8_t      attacked, covering, covered, boarding;
    uint32_t     arrived_ms, contact_ms, cover_ms, board_ms, requested_ms;
    uint32_t     last_threat_ms;
    uint8_t      has_threat, regroup_interrupted;
    PeoVec3      retreat_dir;
    PeoEntityRef aggressor, cover_target;
    PeoVec3      contact_pos;
} EvacWave;

enum TargetState { TARGET_LIVE, TARGET_DEAD, TARGET_DOWN, TARGET_LOST, TARGET_GAP, TARGET_CUSTODY };
typedef struct GangTarget {
    PeoEntityRef ref;
    uint32_t slot, original_rel, gap_ms, vehicle_ms;
    uint8_t was_in_vehicle, was_cop;
    enum TargetState state;
} GangTarget;

typedef struct ChaseTrack {
    PeoEntityRef target, car;
    PeoVec3 last, sample, lead, stopped_pos;
    uint32_t sample_ms, stop_ms, vehicle_ms;
    uint8_t riding, mobile, stopping, vehicle_seen;
} ChaseTrack;

typedef struct GangOrder {
    int32_t      order_id;
    uint8_t          active;
    uint8_t          stage;
    uint8_t          kidnap_mode;      /* 1 = 滴滴绑架模式（3人4座车，举枪押进后排载走） */
    uint8_t          hold_mode;        /* 1 = 滴滴占点模式 */
    uint8_t          hold_retreating;  /* 1 = 占点收到手机撤退命令，正在真实撤离 */
    PeoVec3          hold_center;
    float            hold_radius;      /* 占点范围 5..30 米，默认 20 */
    int32_t          hold_blip;
    uint32_t         hold_enemy_groups[16];
    uint8_t          hold_enemy_group_cnt;
    uint8_t          wave_num;         /* 当前波次: 1 = 首波, 2.. = 增援波 */
    uint8_t          max_waves;        /* 1 + gang_max_reinforce */
    uint8_t          want_members;     /* 本波需要刷出的人数 1..12 */
    uint8_t          spawned_members;
    uint8_t          preset;           /* 本单及全部增援共用的队伍预设 */
    uint8_t          crew_size;        /* 按呼叫时的人数决定阵容，不受后续调节影响 */
    uint8_t          faction, vehicle_style;
    uint32_t         tried_vehicles;
    GangAssignment   loadout[GANG_MAX_MEMBERS];
    uint8_t          want_vehicles;    /* 由本波人数和车型座位数确定 */
    uint8_t          car_index, ready_vehicles;
    uint8_t          veh_spec_idx;
    uint8_t          veh_retry_count, rerouted_timeout;
    uint8_t          route_replaced, late_model_mask, fill_retry;
    uint8_t          rejoin_mask;
    ChaseTrack       chase;
    uint8_t          awaiting_target;
    PeoVec3          expired_road;
    uint8_t          target_count;
    uint8_t          exiting, casualties, scanning, leaving;
    uint32_t         resolved_ms, scanned_ms, last_exit_tick;
    PeoVec3          scene, rendezvous;
    EvacWave         evac[GANG_MAX_WAVES];
    uint32_t         stage_enter_ms;
    uint32_t         order_start_ms;
    uint32_t         last_spawn_try_ms;
    PeoAsyncVehLoad  veh_load;
    GangTarget       targets[PEO_PHOTO_MAX];
    PeoEntityRef     target_ref; /* Current driving and helicopter destination only. */
    uint64_t         ped_model_key;
    uint8_t          model_index, unavailable_models;
    PeoAsyncPedSpawn ped_spawn;
    GangMember       boarding;  /* 座位确认之前不发枪、不计入队伍 */
    GangVehicle      vehs[GANG_MAX_VEHICLES];
    GangMember       members[GANG_MAX_MEMBERS];
} GangOrder;

static GangOrder g_order;
/* Script thread only. Keep the serial across cleanups and character changes.
 * Zero means no pending or active gang order. */
static int32_t g_last_order_id;

int32_t mod_gang_hit_reserve_id(void) {
    if (g_last_order_id == INT32_MAX) g_last_order_id = 0;
    return ++g_last_order_id;
}

int32_t mod_gang_hit_order_id(void) {
    return g_order.active && (!g_order.exiting || g_order.hold_retreating) ? g_order.order_id : 0;
}

int mod_gang_hit_is_hold_mode(void) {
    return g_order.active && g_order.hold_mode && !g_order.exiting;
}

static uint8_t g_completed;
static uint32_t g_completed_ms;
static uint32_t  g_rel_gang_crew   = 0U;
static uint32_t  g_rel_gang_target = 0U;

static int select_crew_model(unsigned member) {
    const uint64_t *pool = g_faction_peds[g_order.faction];
    unsigned count = pool[2] ? 3U : 2U;
    for (unsigned i = 0; i < count; ++i) {
        unsigned index = (member + i) % count;
        if ((g_order.unavailable_models | g_order.late_model_mask) & (1U << index)) continue;
        if (!peo_model_is_ped(pool[index])) {
            peo_logf("[GangHit] 角色类型校验失败 faction=%u model=0x%llx",
                     (unsigned)g_order.faction, (unsigned long long)pool[index]);
            g_order.unavailable_models |= (uint8_t)(1U << index);
            continue;
        }
        g_order.model_index = (uint8_t)index;
        g_order.ped_model_key = pool[index];
        return 1;
    }
    return 0;
}

static int kidnap_is_executing(void);
static int kidnap_phone_phase(void);
static int kidnap_allows_dead_target(void);
static int kidnap_is_offsite_phase(void);
static int kidnap_target_executed(void);
static void kidnap_reset(void);
static void begin_exit(const PeoFrameCtx *ctx);
static void hold_register_enemy_group(const PeoFrameCtx *ctx, uint32_t group);
static int hold_enemy_valid(const PeoFrameCtx *ctx, const PeoPedSnap *p);
static void hold_apply_no_flee(GangMember *m, uint32_t now, int force);

static int is_order_target_ref(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0;
    for (unsigned i = 0; i < g_order.target_count; ++i) {
        if (g_order.targets[i].state != TARGET_CUSTODY && peo_ref_equal(g_order.targets[i].ref, ref)) return 1;
    }
    return 0;
}

/* 只写专属队伍的关系。若玩家/搭档中途加入曾经敌对的组，撤销该项，
 * 之后双方不再共享阵营时，仍可重新登记现场警员。 */
static void crew_neutral_with(uint32_t group) {
    if (!group || group == g_rel_gang_crew || group == g_rel_gang_target) return;
    for (uint8_t i = 0; i < g_order.hold_enemy_group_cnt; ++i) {
        if (g_order.hold_enemy_groups[i] != group) continue;
        g_order.hold_enemy_groups[i] = g_order.hold_enemy_groups[--g_order.hold_enemy_group_cnt];
        break;
    }
    peo_ped_set_rel_between(3, g_rel_gang_crew, group);
    peo_ped_set_rel_between(3, group, g_rel_gang_crew);
}

static void ensure_gang_rel_groups(const PeoFrameCtx *ctx) {
    if (!g_rel_gang_crew) {
        g_rel_gang_crew = peo_ped_add_rel_group("PEO_GANG_CREW");
    }
    if (!g_rel_gang_target) {
        g_rel_gang_target = peo_ped_add_rel_group("PEO_GANG_TARGET");
    }
    if (!g_rel_gang_crew || !g_rel_gang_target || g_rel_gang_crew == g_rel_gang_target) return;

    /* 帮派成员之间互为同伴 (0=COMPANION) */
    peo_ped_set_rel_between(0, g_rel_gang_crew, g_rel_gang_crew);

    /* 中立，不将接单队员标成玩家友军，也不将其行为计入玩家通缉。 */
    peo_ped_set_rel_group_affects_wanted(g_rel_gang_crew, 0);
    if (ctx && ctx->player_valid) {
        crew_neutral_with(peo_ped_get_rel_group(ctx->player_ref));
        if (peo_ref_valid(ctx->partner_ref) && peo_ent_exists(ctx->partner_ref) &&
            !is_order_target_ref(ctx->partner_ref)) {
            crew_neutral_with(peo_ped_get_rel_group(ctx->partner_ref));
        }
    }

    /* 只给队员指定对手。目标不因接单、看到来车或看见同车成员获得仇恨。 */
    int attack = !g_order.kidnap_mode || (g_order.stage == GANG_KIDNAP && kidnap_is_executing());
    peo_ped_set_rel_between(attack ? 5 : 1, g_rel_gang_crew, g_rel_gang_target);
    peo_ped_set_rel_between(3, g_rel_gang_target, g_rel_gang_crew);
}

static void ensure_crew_group(PeoEntityRef ped) {
    if (peo_ped_get_rel_group(ped) != g_rel_gang_crew)
        peo_ped_set_rel_group(ped, g_rel_gang_crew);
}

static uint32_t join_crew_group(PeoEntityRef ped) {
    uint32_t original = peo_ped_get_rel_group(ped);
    if (original != g_rel_gang_crew) peo_ped_set_rel_group(ped, g_rel_gang_crew);
    return original;
}

static void release_crew_group(PeoEntityRef ped, uint32_t original) {
    if (peo_ent_is_dead(ped) || peo_ped_get_rel_group(ped) != g_rel_gang_crew) return;
    if (!original || original == g_rel_gang_crew) original = peo_ped_get_default_rel_group(ped);
    if (original && original != g_rel_gang_crew) peo_ped_set_rel_group(ped, original);
}

/* 首 16 辆保留给手选车型和加载失败时的后备车。 */
enum { STANDARD_FLEET_SIZE = 16 };
_Static_assert(GANG_VEH_COUNT <= 32, "vehicle retry mask too small");
typedef struct GangProfile {
    uint8_t armour, accuracy, movement, range;
    float aggression, speed;
    uint8_t count, fleet[4];
} GangProfile;

static const GangProfile g_profiles[] = {
    [PEO_FACTION_FINAL_CHAPTER] = {55, 48, 3, 1, 1.00f, 30.f, 4, {16, 25, 5, 7}},
    [PEO_FACTION_KINGFISHERS]  = {45, 52, 1, 2, 0.65f, 23.f, 3, {17, 24, 4}},
    [PEO_FACTION_PTT]          = {30, 39, 3, 1, 0.95f, 29.f, 3, {18, 14, 12}},
    [PEO_FACTION_SAN4SAN]      = {50, 49, 2, 1, 0.90f, 27.f, 3, {19, 20, 2}},
    [PEO_FACTION_M7]           = {65, 55, 2, 2, 0.85f, 26.f, 4, {15, 12, 0, 1}},
    [PEO_FACTION_KOLT]         = {80, 62, 1, 2, 0.75f, 24.f, 3, {24, 8, 11}},
    [PEO_FACTION_GUARDIA]      = {90, 68, 2, 2, 0.80f, 28.f, 4, {21, 19, 9, 10}},
    [PEO_FACTION_BLACK_MOTH]   = {100,72, 1, 2, 0.70f, 22.f, 3, {23, 22, 21}},
};
_Static_assert(sizeof(g_profiles) / sizeof(*g_profiles) == PEO_GANG_FACTION_MAX + 1,
               "missing gang profile");

static int vehicle_available(uint8_t i) {
    if (i >= GANG_VEH_COUNT || (g_order.tried_vehicles & (1U << i))) return 0;
    if (g_order.kidnap_mode) {
        return g_gang_vehs[i].style != 2U && g_gang_vehs[i].seats >= 4U;
    }
    return g_gang_vehs[i].seats >= 2U;
}

static uint8_t pick_vehicle_spec_idx(void) {
    const GangProfile *p = &g_profiles[g_order.faction];
    uint8_t cands[STANDARD_FLEET_SIZE];
    unsigned n = 0;
    int prefer_4seat = !g_order.vehicle_style && g_order.want_members > 4U;
    if (!g_order.vehicle_style) {
        for (int pass = 0; pass < (prefer_4seat ? 2 : 1) && !n; ++pass) {
            for (unsigned j = 0; j < p->count; ++j) {
                uint8_t i = p->fleet[(j + g_order.wave_num - 1U) % p->count];
                if (!vehicle_available(i)) continue;
                if (prefer_4seat && pass == 0 && g_gang_vehs[i].seats < 4U) continue;
                /* 旗舰车首发，后续波次沿本帮车队轮换。 */
                if (g_order.faction >= PEO_FACTION_GUARDIA) return i;
                cands[n++] = i;
            }
        }
    }
    if (!n) {
        for (int pass = 0; pass < (prefer_4seat ? 2 : 1) && !n; ++pass) {
            for (uint8_t i = 0; i < STANDARD_FLEET_SIZE; ++i) {
                if (g_order.vehicle_style && g_gang_vehs[i].style != g_order.vehicle_style) continue;
                if (!vehicle_available(i)) continue;
                if (prefer_4seat && pass == 0 && g_gang_vehs[i].seats < 4U) continue;
                cands[n++] = i;
            }
        }
    }
    /* 最多三次换车，每个手选类别都至少有四辆可用。 */
    return n ? cands[peo_rand_u32() % n] : 0U;
}

/* Keep the member order stable across delayed spawns, fewer seats and retries.
 * Only a new wave draws a fresh selection. */
static void plan_wave_weapons(void) {
    const PeoGangLoadout *preset = peo_gang_team_loadout(g_order.preset, g_order.faction);
    uint8_t random_roles[] = {GR_PISTOL, GR_SMG, GR_SHOTGUN, GR_RIFLE, GR_MG, GR_SNIPER};
    uint8_t melee[] = {0, 1, 2};
    unsigned rand_pos = 0, melee_pos = 0;

    for (unsigned i = 0; i < GANG_MAX_MEMBERS; ++i) {
        uint8_t role = preset->roles[i % 4U];
        if (i >= 4U && (role == GR_GRENADE || role == GR_ROCKET)) {
            role = (role == GR_GRENADE) ? GR_MG : GR_RIFLE;
        }
        if (g_order.kidnap_mode) {
            /* 绑架模式确保看守均持手枪或冲锋枪/步枪，避免近战棒棍或爆炸物误杀目标 */
            if (role == GR_MELEE || role == GR_SNIPER || role == GR_GRENADE ||
                role == GR_ROCKET || role == GR_RANDOM) {
                role = (i == 1U) ? GR_SMG : GR_PISTOL;
            }
        } else if (role == GR_RANDOM) {
            if (rand_pos >= sizeof(random_roles)) rand_pos = 0;
            unsigned span = (unsigned)sizeof(random_roles) - rand_pos;
            unsigned j = rand_pos + peo_rand_u32() % span;
            role = random_roles[j];
            random_roles[j] = random_roles[rand_pos];
            random_roles[rand_pos] = role;
            ++rand_pos;
        }
        const GangWeaponPool *pool = &g_weapons[role];
        unsigned pick;
        if (role == GR_MELEE) {
            if (melee_pos >= sizeof(melee)) melee_pos = 0;
            unsigned span = (unsigned)sizeof(melee) - melee_pos;
            unsigned j = melee_pos + peo_rand_u32() % span;
            pick = melee[j];
            melee[j] = melee[melee_pos];
            melee[melee_pos] = (uint8_t)pick;
            ++melee_pos;
        } else {
            pick = peo_rand_u32() % pool->count;
        }
        g_order.loadout[i].role = role;
        g_order.loadout[i].spec = pool->spec[pick];
    }
}

static void equip_gang_member(GangMember *m, int idx) {
    const GangAssignment *item = &g_order.loadout[idx];
    m->gear = *item;
    if (peo_weapon_give_to_ped(m->ref, item->spec, g_weapons[item->role].ammo)) return;

    /* Only the specialist equipment has the one-shot rifle fallback. */
    int fallback = 0;
    if ((item->role == GR_MG || item->role == GR_SNIPER || item->role == GR_GRENADE ||
         item->role == GR_ROCKET) && peo_ent_exists(m->ref) && !peo_ent_is_dead(m->ref)) {
        const GangWeaponPool *rifle = &g_weapons[GR_RIFLE];
        fallback = peo_weapon_give_to_ped(m->ref, rifle->spec[0], rifle->ammo);
        if (fallback) m->gear = (GangAssignment){GR_RIFLE, rifle->spec[0]};
    }
    peo_logf("[GangHit] 配装失败 wave=%u member=%u preset=%u role=%u weapon=0x%X fallback=%d",
             (unsigned)g_order.wave_num, (unsigned)idx, (unsigned)g_order.preset,
             (unsigned)item->role, item->spec, fallback);
}

/* Vehicle tasks can holster a weapon or discard a request entirely. Re-select
 * existing equipment on foot and verify on later ticks. Never keep gifting
 * ammunition every time the AI takes cover or drops a weapon. */
static void check_ground_gear(GangMember *m, uint32_t now) {
    if (m->gear_checks >= 4) {
        /* 对齐 LeonidaLoader 0x2fe12：异步入库若在首轮检查后才落地，补一次强制掏枪。 */
        if (!m->weapon_equipped && m->gear.spec && peo_ped_has_weapon(m->ref, m->gear.spec)) {
            peo_weapon_select(m->ref, m->gear.spec);
            m->weapon_equipped = 1U;
            peo_logf("[GangHit] 延迟入袋确认并切枪 slot=0x%X spec=0x%X", m->slot, m->gear.spec);
        }
        return;
    }
    if (m->gear_checks && now - m->gear_ms < 900U) return;
    m->gear_ms = now;
    ++m->gear_checks;
    int owned = peo_ped_has_weapon(m->ref, m->gear.spec);
    int armed = peo_ped_is_armed(m->ref, 7);
    int issued = 0;
    if (m->gear_checks == 4) {
        /* A final readback is strictly observational except for selecting
         * an existing sidearm from the stock loadout. */
        if (owned && (!armed || !m->weapon_equipped)) {
            peo_weapon_select(m->ref, m->gear.spec);
            m->weapon_equipped = 1U;
        } else if (!armed) {
            for (unsigned i = 0; i < g_weapons[GR_PISTOL].count; ++i) {
                uint32_t sidearm = g_weapons[GR_PISTOL].spec[i];
                if (!peo_ped_has_weapon(m->ref, sidearm)) continue;
                peo_weapon_select(m->ref, sidearm);
                owned = 1;
                m->gear = (GangAssignment){GR_PISTOL, sidearm};
                m->weapon_equipped = 1U;
                break;
            }
        }
        peo_logf("[GangHit] 基础装备回读 slot=0x%X spec=0x%X owned=%d armed=%d",
                 m->slot, m->gear.spec, owned, armed);
        return;
    }
    int basic = !owned && !armed && m->gear_checks == 3 && m->gear.role != GR_MELEE;
    if (basic) {
        peo_weapon_give_basic_loadout(m->ref);
        peo_logf("[GangHit] 配装未生效，尝试基础装备 slot=0x%X", m->slot);
    } else if (owned && (!armed || m->gear_checks == 1)) {
        peo_weapon_select(m->ref, m->gear.spec);
        m->weapon_equipped = 1U;
        if (!armed && m->gear_checks == 3)
            peo_logf("[GangHit] 持有但未拿出武器 slot=0x%X spec=0x%X", m->slot, m->gear.spec);
    } else if (!owned && m->gear_checks < 3) {
        if (m->gear_checks == 2) {
            unsigned role = m->gear.role == GR_MELEE ? GR_MELEE : GR_PISTOL;
            const GangWeaponPool *pool = &g_weapons[role];
            unsigned pick = m->gear.spec == pool->spec[0] ? 1U : 0U;
            m->gear = (GangAssignment){(uint8_t)role, pool->spec[pick]};
        }
        issued = peo_weapon_give_to_ped(m->ref, m->gear.spec, g_weapons[m->gear.role].ammo);
    }
    peo_logf("[GangHit] 离车配装 slot=0x%X check=%u spec=0x%X owned=%d armed=%d issued=%d",
             m->slot, (unsigned)m->gear_checks, m->gear.spec, owned, armed, issued);
    if ((owned && armed && m->gear_checks > 1) || (m->gear_checks == 3 && !basic)) m->gear_checks = 4;
}

static int empty_vehicle(PeoEntityRef veh) {
    int n = peo_veh_seat_count(veh);
    if (n <= 0 || n > 32) return 0;
    for (int seat = -1; seat < n - 1; ++seat) {
        if (!peo_veh_seat_free(veh, seat) || peo_ref_valid(peo_veh_ped_in_seat(veh, seat))) return 0;
    }
    return 1;
}

static int order_target(PeoEntityRef ref) {
    for (unsigned i = 0; i < g_order.target_count; ++i) {
        if (peo_ref_equal(ref, g_order.targets[i].ref)) return 1;
    }
    return 0;
}

static void passenger_stop_all(uint32_t now, const char *reason);
static void passenger_stop(GangMember *m, uint32_t now, const char *reason);
static PeoEntityRef passenger_target_car(const PeoFrameCtx *ctx, PeoEntityRef target);
#include "gang_air.h"

static int crew_matches(PeoEntityRef ref, uint32_t slot) {
    if (!g_order.active || !peo_ref_valid(ref)) return 0;
    if ((g_air.slot && (!slot || g_air.slot == slot) && peo_ref_equal(ref, g_air.pilot)) ||
        (g_air.gun_slot && (!slot || g_air.gun_slot == slot) && peo_ref_equal(ref, g_air.gunner))) return 1;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        const GangMember *m = &g_order.members[i];
        if (m->active && (!slot || m->slot == slot) && peo_ref_equal(ref, m->ref)) return 1;
    }
    for (int i = 0; i < g_order.wave_num; ++i) {
        const EvacWave *w = &g_order.evac[i];
        if (!w->active) continue;
        for (int k = 0; k < GANG_MAX_MEMBERS; ++k) {
            const GangMember *m = &w->members[k];
            if (m->active && (!slot || m->slot == slot) && peo_ref_equal(ref, m->ref)) return 1;
        }
    }
    return 0;
}

static int is_crew_ref(PeoEntityRef ref) {
    return crew_matches(ref, 0);
}

/* 活人交还游戏后只保留有限的身份凭据。旧指针只比较，不解引用，
 * 不保留订单、任务权、实体所有权，也不延长帮派槽位的登记。 */
typedef struct ReleasedMember {
    PeoEntityRef ref;
    const void *actor;
    uint32_t slot;
    uint8_t faction;
} ReleasedMember;
static ReleasedMember g_released[PEO_MAX_GANG_SLOTS];
static unsigned g_released_count, g_released_next;

int mod_gang_hit_known_faction(const PeoPedSnap *p) {
    if (!p || !p->ptr || !p->slot || !peo_ref_valid(p->ref)) return -1;
    if (peo_is_gang_member_slot(p->slot)) {
        int faction = peo_gang_faction_id(g_order.faction);
        return faction && crew_matches(p->ref, p->slot) ? faction : -1;
    }
    for (unsigned i = 0; i < g_released_count; ++i) {
        const ReleasedMember *r = &g_released[i];
        if (r->slot == p->slot && r->actor == p->ptr && peo_ref_equal(r->ref, p->ref))
            return r->faction;
    }
    return 0;
}

const char *mod_gang_hit_member_name(PeoEntityRef ref) {
    static const char *const names[] = {
        NULL, "终章帮", "翠鸟帮", "PTT帮", "S4S帮", "M7帮", "寇特帮", "加迪亚帮", "黑蛾帮"
    };
    _Static_assert(sizeof(names) / sizeof(*names) == PEO_GANG_FACTION_MAX + 1, "missing short name");
    return is_crew_ref(ref) ? names[g_order.faction] : NULL;
}

/* Only the verified, empty vehicle supplied by this order can be held.
 * Release it before issuing any drive task and on every teardown path. */
static void finish_parking(GangVehicle *v) {
    if (!v->assembling) return;
    v->assembling = 0;
    if (peo_ref_valid(v->ref) && peo_ent_exists(v->ref)) peo_ent_freeze(v->ref, 0);
}

static void release_gang_vehicle(GangVehicle *v, int delete_entities) {
    finish_parking(v);
    if (!v->active) return;
    if (peo_ref_valid(v->ref) && peo_ent_exists(v->ref)) {
        if (delete_entities && empty_vehicle(v->ref)) {
            peo_veh_delete(v->ref);
        } else {
            peo_veh_set_doors_locked(v->ref, 1);
            peo_ent_set_mission(v->ref, 0);
            peo_veh_set_no_longer_needed(v->ref);
        }
    }
    peo_memset(v, 0, sizeof(*v));
}

static void end_ground_assignment(GangMember *m) {
    if (!m->active || !m->assignment || !peo_ent_exists(m->ref) || peo_ent_is_dead(m->ref)) return;
    peo_ped_set_combat_attr(m->ref, 5, 0);
    peo_ped_set_combat_attr(m->ref, 46, 0);
    peo_ped_set_can_law_arrest(m->ref, 1);
    if (m->foot_melee) {
        peo_ped_set_combat_movement(m->ref, g_profiles[g_order.faction].movement);
        peo_ped_set_combat_range(m->ref, g_profiles[g_order.faction].range);
    }
    m->assignment = 0;
}

/* 原生拘捕不一定建立 PEO 会话。调用方先核实引用和槽位，不凭星级、阵营或警员距离判断。 */
static int gang_actor_in_custody(PeoEntityRef ref, uint32_t slot) {
    return peo_is_suspect_in_arrest_session(slot) || mod_arrest_has_officer(slot) ||
           peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref);
}

/* 被警方接管后，订单只能归还自己占用的关系组和实体引用。 */
static int gang_member_in_custody(const GangMember *m) {
    return gang_actor_in_custody(m->ref, m->slot);
}

/* 刷新目标或车辆之前，先核实成员仍是登记的角色。失联不操作复用槽位的新实体。 */
static int crew_member_exists(const GangMember *m) {
    if (!m->slot || !peo_ref_valid(m->ref) || !peo_ent_exists(m->ref)) return 0;
    void *ptr = peo_resolve_entity_ref(&m->ref);
    return ptr && peo_entity_slot(ptr) == m->slot;
}

/* 交还只撤销本单登记和受控属性。撤离、超时、换单共用同一套规则，
 * 不能凭旧 assignment 对正在驾驶、遭遇战或已由警方接管的角色清任务。 */
static void release_member(GangMember *m, int delete_entities) {
    if (!m->active) return;
    passenger_stop(m, g_order.scanned_ms, "release");
    if (m->slot) peo_unregister_gang_member_slot(m->slot);
    void *ped = peo_ref_valid(m->ref) && peo_ent_exists(m->ref) ? peo_resolve_entity_ref(&m->ref) : NULL;
    if (ped && peo_entity_slot(ped) == m->slot) {
        int alive = !peo_ent_is_dead(m->ref);
        int held = alive && gang_member_in_custody(m);
        if (!held) {
            peo_ped_set_block_events(m->ref, 0);
            peo_ped_set_keep_task(m->ref, 0);
        }
        if (delete_entities && !held) {
            peo_ent_delete(m->ref);
        } else {
            if (alive) {
                g_released[g_released_next] = (ReleasedMember){m->ref, ped, m->slot, g_order.faction};
                g_released_next = (g_released_next + 1U) % PEO_MAX_GANG_SLOTS;
                if (g_released_count < PEO_MAX_GANG_SLOTS) ++g_released_count;
            }
            end_ground_assignment(m);
            if (!held && !peo_ent_is_dead(m->ref)) {
                peo_ped_set_combat_attr(m->ref, 5, 0);
                peo_ped_set_combat_attr(m->ref, 46, 0);
                peo_ped_set_can_law_arrest(m->ref, 1);
            }
            release_crew_group(m->ref, m->original_rel);
            peo_ent_set_mission(m->ref, 0);
            if (!held && !peo_ent_is_dead(m->ref)) peo_task_release_crew(m->ref);
            peo_ped_set_no_longer_needed(m->ref);
        }
    }
    peo_memset(m, 0, sizeof(*m));
}

static void handover_crew(GangMember *members) {
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &members[i];
        if (!m->active) continue;
        /* 抓捕在帮派更新之后认领对象，下一帧立即移交，不等低频扫描。 */
        if (!peo_is_suspect_in_arrest_session(m->slot)) {
            if (!g_order.scanning || !peo_ent_exists(m->ref)) continue;
            void *ped = peo_resolve_entity_ref(&m->ref);
            if (ped && peo_entity_slot(ped) != m->slot) {
                peo_unregister_gang_member_slot(m->slot);
                peo_memset(m, 0, sizeof(*m));
                continue;
            }
            if (!ped || peo_ent_is_dead(m->ref) || !gang_member_in_custody(m)) continue;
        }
        peo_logf("[GangHit] custody_handoff slot=0x%X", m->slot);
        release_member(m, 0);
    }
}

static void release_group(GangMember *members, GangVehicle *vehs, int delete_entities) {
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) release_member(&members[i], delete_entities);
    for (int i = 0; i < GANG_MAX_VEHICLES; ++i) release_gang_vehicle(&vehs[i], delete_entities);
}

static void cancel_boarding(void) {
    GangMember *pending = &g_order.boarding;
    if (!pending->active) return;
    if (peo_ent_exists(pending->ref)) peo_ped_set_no_longer_needed(pending->ref);
    peo_memset(pending, 0, sizeof(*pending));
}

static void release_wave_entities(int delete_entities) {
    cancel_boarding();
    release_group(g_order.members, g_order.vehs, delete_entities);
    peo_async_ped_cancel(&g_order.ped_spawn);
    peo_async_veh_release(&g_order.veh_load);
}

static int same_target(const GangTarget *t) {
    if (!peo_ent_exists(t->ref)) return 0;
    void *ptr = peo_resolve_entity_ref(&t->ref);
    return ptr && peo_entity_slot(ptr) == t->slot;
}

int mod_gang_hit_is_kidnap_target(PeoEntityRef ref) {
    const GangTarget *t = &g_order.targets[0];
    return g_order.active && g_order.kidnap_mode && g_order.target_count == 1 &&
           t->state == TARGET_LIVE && peo_ref_valid(ref) && peo_ref_equal(t->ref, ref) &&
           same_target(t) && !peo_ent_is_dead(ref);
}

/* Restore only a relationship that is still ours. Never change the occupant
 * of a recycled slot, or keep revisiting someone who has streamed out. */
static void release_target(GangTarget *t) {
    if (t->original_rel && same_target(t) && peo_ped_get_rel_group(t->ref) == g_rel_gang_target)
        peo_ped_set_rel_group(t->ref, t->original_rel);
    t->original_rel = 0;
}

static void restore_targets(void) {
    for (unsigned i = 0; i < g_order.target_count; ++i) release_target(&g_order.targets[i]);
}

static void hold_restore_enemy_groups(void) {
    if (g_rel_gang_crew) {
        for (uint8_t i = 0; i < g_order.hold_enemy_group_cnt; ++i) {
            uint32_t grp = g_order.hold_enemy_groups[i];
            if (grp && grp != g_rel_gang_crew)
                peo_ped_set_rel_between(3, g_rel_gang_crew, grp);
        }
    }
    g_order.hold_enemy_group_cnt = 0U;
}

static void finish_order(const char *reason, int delete_entities, const char *hud_msg) {
    if (!g_order.active) return;
    peo_logf("[GangHit] 开始收队 order=%d stage=%u wave=%u reason=%s delete=%d",
             g_order.order_id, (unsigned)g_order.stage, (unsigned)g_order.wave_num, reason, delete_entities);
    /* release_member stops any active passenger task exactly once. */
    if (g_order.kidnap_mode) kidnap_reset();
    if (g_order.hold_blip > 0 && peo_blip_exists(g_order.hold_blip)) {
        peo_blip_remove(g_order.hold_blip);
        g_order.hold_blip = 0;
    }
    hold_restore_enemy_groups();
    restore_targets();
    if (!delete_entities) air_depart();
    air_stop(delete_entities);
    release_wave_entities(delete_entities);
    for (int i = 0; i < GANG_MAX_WAVES; ++i) {
        EvacWave *w = &g_order.evac[i];
        if (w->active) release_group(w->members, w->vehs, delete_entities);
    }
    peo_clear_all_gang_member_slots();

    peo_logf("[GangHit] 行动结束 wave=%u/%u reason=%s",
             (unsigned)g_order.wave_num, (unsigned)g_order.max_waves, reason);
    peo_memset(&g_order, 0, sizeof(g_order));
    if (hud_msg && hud_msg[0]) {
        peo_hud_show_text(hud_msg);
        peo_set_status("%s", hud_msg);
    }
}

/* 为步行目标寻找最近的可行车路边节点。直接查询失败或过远时做多圈补探，
 * 支持目标在沙滩、广场、公园或院子内时把最近马路边作为停车点。 */
static int resolve_drop_point(PeoVec3 target, PeoVec3 *out_pos, float *out_hdg, float *out_offset) {
    PeoVec3 best = {0};
    float best_hdg = 0.f;
    float best_d = 1e9f;
    int found = 0;

    PeoVec3 node;
    float hdg = 0.f;
    if (peo_path_closest_veh_node(target, &node, &hdg) &&
        hdg >= -6.283186f && hdg <= 6.283186f) {
        float d = peo_dist(node, target);
        if (d <= 220.f) {
            best = node;
            best_hdg = hdg;
            best_d = d;
            found = 1;
        }
    }
    if (!found || best_d > 80.f) {
        static const float radii[3] = { 36.f, 75.f, 120.f };
        for (unsigned r = 0; r < 3U; ++r) {
            for (int i = 0; i < 8; ++i) {
                float s, c;
                peo_sincosf_deg(45.f * (float)i, &s, &c);
                PeoVec3 probe = { target.x + c * radii[r], target.y + s * radii[r], target.z };
                if (!peo_path_closest_veh_node(probe, &node, &hdg) ||
                    !(hdg >= -6.283186f && hdg <= 6.283186f)) continue;
                float d = peo_dist(node, target);
                if (d <= 220.f && (!found || d < best_d)) {
                    best = node;
                    best_hdg = hdg;
                    best_d = d;
                    found = 1;
                }
            }
            if (found && best_d <= 80.f) break;
        }
    }
    if (!found) return 0;
    if (out_pos) *out_pos = best;
    if (out_hdg) *out_hdg = best_hdg;
    if (out_offset) *out_offset = best_d;
    return 1;
}

static int fleet_space_free(const PeoVec3 *positions, unsigned count, PeoVec3 pos) {
    for (unsigned j = 0; j < count; ++j)
        if (peo_dist_sq(pos, positions[j]) < 3.5f * 3.5f) return 0;
    return 1;
}

static int commit_road_spawn(const PeoFrameCtx *ctx, PeoVec3 target, PeoVec3 road, float heading) {
    if (g_order.rerouted_timeout && !(peo_dist_sq(road, g_order.expired_road) >= 400.f)) return 0;
    if (!(peo_dist(road, ctx->player_pos) >= 70.f && peo_dist(road, target) >= 85.f)) return 0;
    float s, c;
    peo_sincosf_deg(heading * 57.2957795f, &s, &c);
    float spacing = g_gang_vehs[g_order.veh_spec_idx].style == 2U ? 4.5f : 7.5f;
    /* 整个候选车队通过检查后再提交，避免后车无落点时覆盖前一个有效方案。 */
    PeoVec3 positions[GANG_MAX_VEHICLES];
    float headings[GANG_MAX_VEHICLES];
    positions[0] = road;
    headings[0] = heading;
    for (uint8_t k = 1U; k < g_order.want_vehicles; ++k) {
        PeoVec3 pos = {
            road.x + s * (spacing * (float)k),
            road.y - c * (spacing * (float)k),
            road.z
        };
        float hdg = heading;
        PeoVec3 node;
        float node_hdg;
        if (peo_path_closest_veh_node(pos, &node, &node_hdg) &&
            node_hdg >= -6.283186f && node_hdg <= 6.283186f &&
            peo_fabsf(node.z - road.z) <= 4.0f &&
            peo_dist(node, ctx->player_pos) >= 70.f &&
            peo_dist(node, target) >= 85.f && fleet_space_free(positions, k, node)) {
            pos = node;
            hdg = node_hdg;
        }
        if (!(peo_dist(pos, ctx->player_pos) >= 70.f && peo_dist(pos, target) >= 85.f) ||
            !fleet_space_free(positions, k, pos)) return 0;
        positions[k] = pos;
        headings[k] = hdg;
    }
    for (uint8_t k = 0; k < g_order.want_vehicles; ++k) {
        g_order.vehs[k].spawn_pos = positions[k];
        g_order.vehs[k].spawn_hdg = headings[k];
    }
    return 1;
}

/* 只在有效道路上派车。目标离路较远时以最近路边停车点为中心多圈多方向探测，
 * 后车沿车道依次后移，落点之间留出间距。 */
static int plan_road_spawn(const PeoFrameCtx *ctx, PeoVec3 target) {
    float angle = (float)(peo_rand_u32() % 360U);
    float base_dist = 110.f + (float)(peo_rand_u32() % 31U);

    PeoVec3 drop = {0};
    float drop_off = 0.f;
    int has_drop = resolve_drop_point(target, &drop, NULL, &drop_off);
    int off_road = has_drop && drop_off > 16.f;
    PeoVec3 anchor = off_road ? drop : target;

    const float radii[4] = { base_dist, 150.f, 100.f, 180.f };
    /* 同样距离的出车点，优先选择车头本来就朝向目的地的车道。
     * 第一圈有合适车道就结束，避免在单行道上为了掉头先驶离几百米。 */
    float best_score = 1e9f;
    int found = 0;
    for (unsigned r = 0; r < 4U; ++r) {
        for (int i = 0; i < 8; ++i) {
            float s, c, heading;
            peo_sincosf_deg(angle + 45.f * (float)i, &s, &c);
            PeoVec3 probe = { anchor.x + c * radii[r], anchor.y + s * radii[r], anchor.z };
            PeoVec3 road;
            if (!peo_path_closest_veh_node(probe, &road, &heading) ||
                !(heading >= -6.283186f && heading <= 6.283186f)) continue;
            float d_target = peo_dist(road, target);
            if (!(d_target >= 85.f && d_target <= 240.f)) continue;
            if (off_road) {
                float d_drop = peo_dist(road, drop);
                if (!(d_drop >= 70.f && d_drop <= 185.f)) continue;
            } else if (!(d_target >= 85.f && d_target <= 190.f)) {
                continue;
            }
            float to_goal = peo_dist(road, anchor);
            peo_sincosf_deg(heading * 57.2957795f, &s, &c);
            float alignment = (c * (anchor.y - road.y) - s * (anchor.x - road.x)) / to_goal;
            float height = anchor.z - road.z;
            float deviation = to_goal > base_dist ? to_goal - base_dist : base_dist - to_goal;
            float score = deviation + 50.f * (1.f - alignment) + height * height;
            if (score < best_score && commit_road_spawn(ctx, target, road, heading)) {
                best_score = score;
                found = 1;
            }
        }
        if (best_score <= 26.f) break;
    }
    if (found) {
        PeoVec3 origin = g_order.vehs[0].spawn_pos;
        peo_logf("[GangHit] 派车位置 order=%d wave=%u target=%.1f player=%.1f",
                 g_order.order_id, (unsigned)g_order.wave_num, peo_dist(origin, target),
                 peo_dist(origin, ctx->player_pos));
        return 1;
    }
    /* No usable approach road. Don't materialize at the pickup point. */
    peo_logf("[GangHit] 无远端道路 order=%d wave=%u", g_order.order_id, (unsigned)g_order.wave_num);
    return 0;
}

static void request_car(uint32_t now) {
    GangVehicle *slot = &g_order.vehs[g_order.car_index];
    peo_async_veh_start(&g_order.veh_load, g_gang_vehs[g_order.veh_spec_idx].model_key,
                        slot->spawn_pos, slot->spawn_hdg, now);
}

static void request_fleet(const PeoFrameCtx *ctx, PeoVec3 target) {
    g_order.car_index = g_order.ready_vehicles = 0U;
    uint8_t seats = g_gang_vehs[g_order.veh_spec_idx].seats;
    if (seats < 1U) seats = 2U;
    uint8_t needed = (uint8_t)((g_order.want_members + seats - 1U) / seats);
    if (needed < 1U) needed = 1U;
    if (needed > GANG_MAX_VEHICLES) needed = GANG_MAX_VEHICLES;
    g_order.want_vehicles = needed;
    if (plan_road_spawn(ctx, target)) request_car(ctx->now_ms);
}

static uint32_t crew_assembly_timeout_ms(void) {
    return 18000U + (g_order.want_members > 4U ? (uint32_t)(g_order.want_members - 4U) * 3500U : 0U);
}

static void begin_wave(const PeoFrameCtx *ctx, uint8_t wave_num) {
    release_wave_entities(0);
    if (wave_num > 1U) {
        if (g_air.stage < AIR_ESCORT) air_stop(1);
        else air_cancel_recruitment();  /* Give ground replacements priority. */
    }

    uint8_t crew = g_order.crew_size;
    if (crew < 1U) crew = 1U;
    if (crew > GANG_MAX_MEMBERS) crew = GANG_MAX_MEMBERS;

    g_order.wave_num         = wave_num;
    g_order.want_members     = crew;
    g_order.spawned_members  = 0U;
    g_order.casualties       = 0U;
    plan_wave_weapons();
    g_order.veh_retry_count  = 0U;
    g_order.rerouted_timeout = 0U;
    g_order.route_replaced = g_order.late_model_mask = g_order.fill_retry = 0;
    g_order.tried_vehicles   = 0U;
    g_order.veh_spec_idx     = pick_vehicle_spec_idx();
    g_order.stage             = GANG_REQ_VEH;
    g_order.stage_enter_ms    = ctx->now_ms;
    g_order.last_spawn_try_ms = ctx->now_ms;
    g_order.ped_model_key     = 0;

    const GangVehSpec *vs = &g_gang_vehs[g_order.veh_spec_idx];
    request_fleet(ctx, g_order.exiting ? g_order.rendezvous :
                       g_order.hold_mode ? g_order.hold_center : peo_ent_coords(g_order.target_ref));

    peo_logf("[GangHit] 启动第 %u/%u 波: crew=%u vehs=%u weapon=%s model=%s(0x%llx) (异步派车)",
             (unsigned)wave_num, (unsigned)g_order.max_waves, (unsigned)crew,
             (unsigned)g_order.want_vehicles, peo_gang_weapon_name(g_order.preset),
             vs->cn_name, (unsigned long long)vs->model_key);

    /* Only the first wave acknowledges the order on screen. Wave details
     * remain available through the phone state and status channel. */
    if (wave_num == 1U) {
        const char *name = peo_gang_faction_name(g_order.faction);
        char notice[64];
        peo_snprintf(notice, sizeof(notice),
                     g_order.hold_mode ? "%s占点小队已出动" :
                     g_order.kidnap_mode ? "%s绑架车队已出动" : "%s已接单", name);
        peo_hud_show_text(notice);
        peo_set_status("%s · %u 人集结中 · %s", name, (unsigned)crew, vs->cn_name);
    } else if (g_order.exiting) {
        peo_set_status("滴滴打人: 第 %u/%u 轮增援赶往现场接应",
                       (unsigned)(wave_num - 1U), (unsigned)(g_order.max_waves - 1U));
    } else if (g_order.hold_mode) {
        peo_set_status("滴滴占点: 第 %u/%u 轮增援，%u 人赶往据点",
                       (unsigned)(wave_num - 1U), (unsigned)(g_order.max_waves - 1U), (unsigned)crew);
    } else {
        peo_set_status("滴滴打人: 第 %u/%u 轮增援驾驶%s赶来！",
                       (unsigned)(wave_num - 1U), (unsigned)(g_order.max_waves - 1U), vs->cn_name);
    }
}

void mod_gang_hit_init(void) {
    g_released_count = g_released_next = 0;
    peo_memset(&g_order, 0, sizeof(g_order));
    peo_memset(&g_air, 0, sizeof(g_air));
    kidnap_reset();
    g_completed = 0;
    g_rel_gang_crew   = 0U;
    g_rel_gang_target = 0U;
    peo_clear_all_gang_member_slots();
}

void mod_gang_hit_shutdown(const PeoFrameCtx *ctx) {
    g_completed = 0;
    finish_order("shutdown", 1, NULL);
    g_released_count = g_released_next = 0;
    (void)ctx;
}

uint32_t mod_gang_hit_active_members(void) {
    if (!mod_gang_hit_is_active()) return 0U;
    uint32_t n = 0U;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (g_order.members[i].active &&
            peo_ent_exists(g_order.members[i].ref) &&
            !peo_ent_is_dead(g_order.members[i].ref)) {
            n++;
        }
    }
    for (int i = 0; i < GANG_MAX_WAVES; ++i) {
        const EvacWave *w = &g_order.evac[i];
        if (!w->active) continue;
        for (int j = 0; j < GANG_MAX_MEMBERS; ++j) {
            const GangMember *m = &w->members[j];
            if (m->active && peo_ent_exists(m->ref) && !peo_ent_is_dead(m->ref)) ++n;
        }
    }
    return n;
}

int mod_gang_hit_phase(void) {
    if (!mod_gang_hit_is_active()) return g_completed ? PEO_GANG_PHASE_DONE : PEO_GANG_PHASE_IDLE;
    if (g_order.exiting) {
        if (g_order.stage != GANG_EVAC) return PEO_GANG_PHASE_SUPPORT;
        for (int i = 0; i < GANG_MAX_WAVES; ++i)
            if (g_order.evac[i].active && g_order.evac[i].covering) return PEO_GANG_PHASE_COMBAT;
        return g_order.leaving ? PEO_GANG_PHASE_LEAVING : PEO_GANG_PHASE_RESOLVED;
    }
    if (g_order.stage == GANG_HOLD) return PEO_GANG_PHASE_HOLDING;
    if (g_order.stage == GANG_KIDNAP) return kidnap_phone_phase();
    if (g_order.stage == GANG_COMBAT) return PEO_GANG_PHASE_COMBAT;
    if (g_order.stage == GANG_DRIVING) return PEO_GANG_PHASE_DRIVING;
    return PEO_GANG_PHASE_ASSEMBLING;
}

int mod_gang_hit_order_phase(void) {
    if (mod_gang_hit_order_id()) return mod_gang_hit_phase();
    return g_completed ? PEO_GANG_PHASE_DONE : PEO_GANG_PHASE_IDLE;
}

uint32_t mod_gang_hit_current_wave(void) {
    return mod_gang_hit_is_active() ? (uint32_t)g_order.wave_num : 0U;
}

int mod_gang_hit_faction(void) {
    return mod_gang_hit_is_active() ? g_order.faction : PEO_FACTION_RANDOM;
}

int mod_gang_hit_is_active(void) {
    return g_order.active != 0;
}

void mod_gang_hit_cancel_all(const PeoFrameCtx *ctx) {
    if (!mod_gang_hit_is_active()) {
        peo_hud_show_text("滴滴打人: 当前没有进行中的行动");
        return;
    }
    if (g_order.hold_mode && !g_order.exiting) {
        if (mod_gang_hit_active_members() == 0U) {
            finish_order("user_cancel", 1, "已撤回队伍");
            return;
        }
        if (g_order.hold_blip > 0 && peo_blip_exists(g_order.hold_blip)) {
            peo_blip_remove(g_order.hold_blip);
            g_order.hold_blip = 0;
        }
        g_order.hold_retreating = 1U;
        g_order.scene = g_order.rendezvous = g_order.hold_center;
        for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
            GangMember *m = &g_order.members[i];
            if (m->active && peo_ref_valid(m->ref) && peo_ent_exists(m->ref) && !peo_ent_is_dead(m->ref)) {
                peo_ped_set_combat_attr(m->ref, 46, 0);
                peo_ped_set_block_events(m->ref, 0);
                peo_ped_set_keep_task(m->ref, 0);
            }
        }
        for (int w = 0; w < GANG_MAX_WAVES; ++w) {
            if (!g_order.evac[w].active) continue;
            for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
                GangMember *m = &g_order.evac[w].members[i];
                if (m->active && peo_ref_valid(m->ref) && peo_ent_exists(m->ref) && !peo_ent_is_dead(m->ref)) {
                    peo_ped_set_combat_attr(m->ref, 46, 0);
                    peo_ped_set_block_events(m->ref, 0);
                    peo_ped_set_keep_task(m->ref, 0);
                }
            }
            for (int v = 0; v < GANG_MAX_VEHICLES; ++v) {
                GangVehicle *gv = &g_order.evac[w].vehs[v];
                if (gv->active && peo_ref_valid(gv->ref) && peo_ent_exists(gv->ref) && !peo_ent_is_dead(gv->ref)) {
                    peo_veh_set_doors_locked(gv->ref, 1);
                    peo_veh_set_engine_on(gv->ref, 1);
                }
            }
        }
        for (int v = 0; v < GANG_MAX_VEHICLES; ++v) {
            GangVehicle *gv = &g_order.vehs[v];
            if (gv->active && peo_ref_valid(gv->ref) && peo_ent_exists(gv->ref) && !peo_ent_is_dead(gv->ref)) {
                peo_veh_set_doors_locked(gv->ref, 1);
                peo_veh_set_engine_on(gv->ref, 1);
            }
        }
        begin_exit(ctx);
        peo_logf("[GangHold] 收到撤退命令，转入真实撤离 order=%d", g_order.order_id);
        peo_hud_show_text("已下达撤退命令，帮派正在撤离区域（再次撤回将立即清场）");
        return;
    }
    finish_order("user_cancel", 1, "已撤回队伍");
}

/* 只有一份调度器。下一单通过完整校验以后，旧队伍保留撤离任务交还游戏。
 * 不删除车和成员，也不让上一个订单占用新的订单号。 */
static void handover_previous_order(void) {
    if (!g_order.active || !g_order.exiting) return;
    for (int i = 0; i < GANG_MAX_WAVES; ++i) {
        EvacWave *w = &g_order.evac[i];
        if (w->active) release_group(w->members, w->vehs, 0);
        w->active = 0;
    }
    finish_order("next_order", 0, NULL);
}

int mod_gang_hit_start(const PeoFrameCtx *ctx, PeoEntityRef target_ref, int32_t pending_id) {
    return mod_gang_hit_start_group(ctx, &target_ref, 1, pending_id);
}

int mod_gang_hit_start_group(const PeoFrameCtx *ctx, const PeoEntityRef *refs, int count, int32_t pending_id) {
    if (ctx && ctx->player_on_duty) return 0;
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid || ctx->mission_suspended || !ctrl->cfg.gang_enabled ||
        !refs || count < 1 || count > PEO_PHOTO_MAX) return 0;
    if (mod_gang_hit_order_id()) {
        peo_hud_show_text("滴滴打人: 当前订单尚未结束");
        return 0;
    }

    /* Validate the entire selection before changing any pedestrian's group.
     * A stale photo cannot silently dispatch on a different person. */
    uint32_t slots[PEO_PHOTO_MAX];
    uint8_t officers[PEO_PHOTO_MAX];
    for (int i = 0; i < count; ++i) {
        PeoEntityRef ref = refs[i];
        if (!peo_ref_valid(ref) || !peo_ent_exists(ref) || peo_ent_is_dead(ref)) {
            peo_hud_show_text("滴滴打人: 目标已失效或死亡");
            return 0;
        }
        void *ptr = peo_resolve_entity_ref(&ref);
        uint32_t slot = ptr ? peo_entity_slot(ptr) : 0;
        if (!slot || peo_ref_equal(ctx->player_ref, ref) ||
            peo_is_virtual_anchor_slot(slot) || peo_is_gang_member_slot(slot)) return 0;
        for (int j = 0; j < i; ++j)
            if (slots[j] == slot || peo_ref_equal(refs[j], ref)) return 0;
        officers[i] = (uint8_t)!!peo_ped_is_cop_fast(ptr, ref);
        if (gang_actor_in_custody(ref, slot)) {
            peo_logf("[GangHit] 拒绝接单 order=%d target=%d/%d slot=0x%X reason=target_custody",
                     pending_id, i + 1, count, slot);
            peo_hud_show_text("滴滴打人: 目标已被警方控制，请重新选择");
            return 0;
        }
        slots[i] = slot;
    }

    ensure_gang_rel_groups(ctx);
    if (!g_rel_gang_crew || !g_rel_gang_target || g_rel_gang_crew == g_rel_gang_target) return 0;

    handover_previous_order();
    peo_memset(&g_order, 0, sizeof(g_order));
    g_completed = 0;
    g_order.active         = 1U;
    g_order.order_id       = pending_id ? pending_id : mod_gang_hit_reserve_id();
    g_order.target_ref     = refs[0];
    g_order.chase.last     = peo_ent_coords(refs[0]);
    g_order.target_count   = (uint8_t)count;
    g_order.order_start_ms = ctx->now_ms;
    g_order.preset         = (uint8_t)peo_gang_weapon_tier(ctrl->cfg.gang_weapon_tier);
    g_order.crew_size      = ctrl->cfg.gang_wave_size;
    g_order.faction        = (uint8_t)peo_gang_faction_id(ctrl->cfg.gang_faction);
    if (!g_order.faction) g_order.faction = (uint8_t)(1U + peo_rand_u32() % PEO_GANG_FACTION_MAX);
    g_order.vehicle_style = ctrl->cfg.gang_vehicle_style <= 3U ? ctrl->cfg.gang_vehicle_style : 0U;
    g_order.max_waves      = (uint8_t)(1U + (ctrl->cfg.gang_max_reinforce > 10U ? 10U : ctrl->cfg.gang_max_reinforce));

    for (int i = 0; i < count; ++i) {
        GangTarget *t = &g_order.targets[i];
        t->ref = refs[i];
        t->slot = slots[i];
        t->was_cop = officers[i];
        t->was_in_vehicle = (uint8_t)peo_ped_is_in_any_vehicle(t->ref);
        t->vehicle_ms = ctx->now_ms;
        t->original_rel = peo_ped_get_rel_group(t->ref);
        if (!t->original_rel) t->original_rel = peo_ped_get_default_rel_group(t->ref);
    }
    ensure_gang_rel_groups(ctx);
    peo_logf("[GangHit] 接单 order=%d targets=%d", g_order.order_id, count);

    if (ctrl->cfg.gang_air_support == 1U && !g_order.vehicle_style &&
        (g_order.faction == PEO_FACTION_GUARDIA || g_order.faction == PEO_FACTION_BLACK_MOTH))
        g_air.stage = AIR_WAIT_GROUND;
    begin_wave(ctx, 1U);
    return 1;
}

int mod_gang_hit_start_kidnap(const PeoFrameCtx *ctx, PeoEntityRef target_ref, int32_t pending_id) {
    if (ctx && ctx->player_on_duty) return 0;
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid || ctx->mission_suspended || !ctrl->cfg.gang_enabled) return 0;
    if (mod_gang_hit_order_id()) {
        peo_hud_show_text("滴滴打人: 当前订单尚未结束");
        return 0;
    }
    if (!peo_ref_valid(target_ref) || !peo_ent_exists(target_ref) || peo_ent_is_dead(target_ref)) {
        peo_hud_show_text("滴滴绑架: 目标已失效或死亡");
        return 0;
    }
    void *ptr = peo_resolve_entity_ref(&target_ref);
    uint32_t slot = ptr ? peo_entity_slot(ptr) : 0U;
    if (!slot || peo_ref_equal(ctx->player_ref, target_ref) ||
        peo_is_virtual_anchor_slot(slot) || peo_is_gang_member_slot(slot)) return 0;

    handover_previous_order();
    peo_memset(&g_order, 0, sizeof(g_order));
    kidnap_reset();
    g_completed = 0;
    g_order.active         = 1U;
    g_order.kidnap_mode    = 1U;
    g_order.order_id       = pending_id ? pending_id : mod_gang_hit_reserve_id();
    g_order.target_ref     = target_ref;
    g_order.target_count   = 1U;
    g_order.order_start_ms = ctx->now_ms;
    g_order.preset         = (uint8_t)peo_gang_weapon_tier(ctrl->cfg.gang_weapon_tier);
    g_order.crew_size      = 3U; /* 固定 3 名帮派分子，留出第 4 座给人质 */
    g_order.faction        = (uint8_t)peo_gang_faction_id(ctrl->cfg.gang_faction);
    if (!g_order.faction) g_order.faction = (uint8_t)(1U + peo_rand_u32() % PEO_GANG_FACTION_MAX);
    /* 绑架模式禁用双座摩托，仅选 4 座轿车/SUV/面包车 */
    g_order.vehicle_style  = (ctrl->cfg.gang_vehicle_style == 1U || ctrl->cfg.gang_vehicle_style == 3U)
                           ? ctrl->cfg.gang_vehicle_style : 0U;
    g_order.max_waves      = 1U;

    ensure_gang_rel_groups(ctx);
    if (!g_rel_gang_crew || !g_rel_gang_target || g_rel_gang_crew == g_rel_gang_target) {
        peo_memset(&g_order, 0, sizeof(g_order));
        return 0;
    }

    GangTarget *t = &g_order.targets[0];
    t->ref          = target_ref;
    t->slot         = slot;
    t->original_rel = peo_ped_get_rel_group(target_ref);
    if (!t->original_rel) t->original_rel = peo_ped_get_default_rel_group(target_ref);
    /* 警察目标不改自身关系组，仅单向敌对并登记以便结束后恢复中立 */
    if (peo_ped_is_cop_fast(ptr, target_ref)) {
        if (t->original_rel && t->original_rel != g_rel_gang_crew)
            hold_register_enemy_group(ctx, t->original_rel);
    } else if (t->original_rel) {
        peo_ped_set_rel_group(target_ref, g_rel_gang_target);
    }

    peo_logf("[GangKidnap] 接单 order=%d slot=0x%X faction=%u",
             g_order.order_id, slot, (unsigned)g_order.faction);
    begin_wave(ctx, 1U);
    return 1;
}

int mod_gang_hit_start_hold(const PeoFrameCtx *ctx, PeoVec3 center, int32_t pending_id) {
    if (ctx && ctx->player_on_duty) return 0;
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid || ctx->mission_suspended || !ctrl->cfg.gang_enabled) return 0;
    if (mod_gang_hit_order_id()) {
        peo_hud_show_text("滴滴打人: 当前订单尚未结束");
        return 0;
    }
    if (!(center.x > -32768.f && center.x < 32768.f && center.y > -32768.f && center.y < 32768.f &&
          center.z > -100.f && center.z < 2700.f)) return 0;

    ensure_gang_rel_groups(ctx);
    if (!g_rel_gang_crew || !g_rel_gang_target || g_rel_gang_crew == g_rel_gang_target) return 0;

    handover_previous_order();
    peo_memset(&g_order, 0, sizeof(g_order));
    g_completed = 0;
    g_order.active         = 1U;
    g_order.hold_mode      = 1U;
    g_order.order_id       = pending_id ? pending_id : mod_gang_hit_reserve_id();
    g_order.hold_center    = center;
    g_order.scene          = center;
    g_order.rendezvous     = center;
    g_order.chase.last     = center;
    g_order.order_start_ms = ctx->now_ms;
    g_order.preset         = (uint8_t)peo_gang_weapon_tier(ctrl->cfg.gang_weapon_tier);
    g_order.crew_size      = ctrl->cfg.gang_wave_size;
    if (g_order.crew_size < 1U) g_order.crew_size = 1U;
    if (g_order.crew_size > GANG_MAX_MEMBERS) g_order.crew_size = GANG_MAX_MEMBERS;
    g_order.faction        = (uint8_t)peo_gang_faction_id(ctrl->cfg.gang_faction);
    if (!g_order.faction) g_order.faction = (uint8_t)(1U + peo_rand_u32() % PEO_GANG_FACTION_MAX);
    g_order.vehicle_style  = ctrl->cfg.gang_vehicle_style <= 3U ? ctrl->cfg.gang_vehicle_style : 0U;
    g_order.max_waves      = ctrl->cfg.gang_max_reinforce < GANG_MAX_WAVES ?
                             (uint8_t)(1U + ctrl->cfg.gang_max_reinforce) : GANG_MAX_WAVES;
    float hr = (float)ctrl->cfg.gang_hold_radius;
    if (!(hr >= 5.0f && hr <= 30.0f)) hr = 20.0f;
    g_order.hold_radius    = hr;

    g_order.hold_blip = peo_blip_add_radius(PEO_BLIP_STYLE_RADIUS, center, hr);
    if (g_order.hold_blip > 0) peo_blip_add_modifier(g_order.hold_blip, PEO_BLIP_MOD_RED);

    peo_logf("[GangHold] 接单 order=%d faction=%u radius=%.0fm center=(%.1f,%.1f,%.1f) blip=%d",
             g_order.order_id, (unsigned)g_order.faction, (double)hr,
             (double)center.x, (double)center.y, (double)center.z, g_order.hold_blip);

    if (ctrl->cfg.gang_air_support == 1U && !g_order.vehicle_style &&
        (g_order.faction == PEO_FACTION_GUARDIA || g_order.faction == PEO_FACTION_BLACK_MOTH))
        g_air.stage = AIR_WAIT_GROUND;
    begin_wave(ctx, 1U);
    return 1;
}

/* 优先分配每辆车的司机，再分配已经确认空闲的乘客席。 */
static int assign_member_seat(int member_idx, uint8_t *out_vidx, int8_t *out_seat) {
    for (int seat = -1; seat < GANG_MAX_MEMBERS - 1; ++seat) {
        for (uint8_t i = 0; i < g_order.want_vehicles; ++i) {
            GangVehicle *v = &g_order.vehs[i];
            if (!v->active || seat + 1 >= v->seats || !peo_ent_exists(v->ref) || peo_ent_is_dead(v->ref)) continue;
            if (seat + 1 >= peo_veh_seat_count(v->ref)) continue;
            if (seat >= 0) {
                PeoEntityRef driver = peo_veh_ped_in_seat(v->ref, -1);
                int ours = 0;
                for (int k = 0; k < member_idx; ++k) {
                    const GangMember *m = &g_order.members[k];
                    if (m->active && m->veh_idx == i && m->seat == -1 && peo_ref_equal(m->ref, driver) &&
                        peo_ent_exists(driver) && !peo_ent_is_dead(driver)) ours = 1;
                }
                if (!ours) continue;
            }
            int taken = 0;
            for (int k = 0; k < member_idx; ++k) {
                GangMember *m = &g_order.members[k];
                if (m->active && m->veh_idx == i && m->seat == seat) taken = 1;
            }
            if (taken || !peo_veh_seat_free(v->ref, seat) ||
                peo_ref_valid(peo_veh_ped_in_seat(v->ref, seat))) continue;
            *out_vidx = i;
            *out_seat = (int8_t)seat;
            return 1;
        }
    }
    return 0;
}

static int begin_boarding(const PeoFrameCtx *ctx, PeoEntityRef ref, void *ptr) {
    uint8_t vidx;
    int8_t seat;
    if (!peo_ref_valid(ref) || order_target(ref) ||
        peo_ref_equal(ref, ctx->player_ref) || peo_ref_equal(ref, ctx->partner_ref) ||
        is_crew_ref(ref) || peo_is_gang_member_slot(peo_entity_slot(ptr))) return 0;
    if (!assign_member_seat(g_order.spawned_members, &vidx, &seat)) {
        peo_ped_set_no_longer_needed(ref);
        return 0;
    }
    g_order.boarding = (GangMember){
        .active = 1, .veh_idx = vidx, .seat = seat, .slot = peo_entity_slot(ptr),
        .ref = ref, .last_cmd_ms = ctx->now_ms
    };
    peo_ped_set_into_vehicle(ref, g_order.vehs[vidx].ref, seat);
    return 1;
}

/* 座位与车辆分帧更新。双方都为空、座位仍空闲时才可补发一次。 */
static int confirm_boarding(const PeoFrameCtx *ctx) {
    GangMember *pending = &g_order.boarding;
    int idx = g_order.spawned_members;
    uint8_t vidx = pending->veh_idx;
    int seat = pending->seat;
    PeoEntityRef ref = pending->ref, car = g_order.vehs[vidx].ref;
    if (!peo_ent_exists(ref) || peo_ent_is_dead(ref) || !peo_ent_exists(car) ||
        peo_ent_is_dead(car) || seat + 1 >= peo_veh_seat_count(car)) return -1;
    PeoEntityRef occupant = peo_veh_ped_in_seat(car, seat);
    PeoEntityRef current = peo_ped_is_in_any_vehicle(ref) ? peo_ped_get_vehicle(ref) : (PeoEntityRef){0};
    if ((peo_ref_valid(occupant) && !peo_ref_equal(occupant, ref)) ||
        (peo_ref_valid(current) && !peo_ref_equal(current, car))) return -1;
    if (!peo_ref_valid(occupant) || !peo_ref_valid(current)) {
        uint32_t waited = ctx->now_ms - pending->last_cmd_ms;
        if (waited >= 650U && !pending->seat_retry && !peo_ref_valid(occupant) &&
            !peo_ref_valid(current) && !peo_ped_is_in_any_vehicle(ref) && peo_veh_seat_free(car, seat) &&
            !peo_ped_is_cuffed(ref) && !peo_ped_is_being_arrested(ref) &&
            peo_dist(peo_ent_coords(ref), peo_ent_coords(car)) <= 7.f) {
            pending->seat_retry = 1;
            pending->last_cmd_ms = ctx->now_ms;
            peo_ped_set_into_vehicle(ref, car, seat);
            peo_logf("[GangHit] 入座重试 slot=0x%X seat=%d", pending->slot, seat);
            return 0;
        }
        return waited < 1500U ? 0 : -1;
    }

    GangMember *m = &g_order.members[idx];
    *m = *pending;
    peo_memset(pending, 0, sizeof(*pending));
    m->last_cmd_ms = ctx->now_ms;
    peo_register_gang_member_slot(m->slot);
    peo_logf("[GangHit] 入座确认 wave=%u car=%u seat=%d slot=0x%X",
             (unsigned)g_order.wave_num, (unsigned)vidx, seat, m->slot);

    peo_ent_set_mission(ref, 1);
    peo_ped_set_block_events(ref, 1);
    peo_ped_set_keep_task(ref, 1);
    m->original_rel = join_crew_group(ref);
    const GangProfile *profile = &g_profiles[g_order.faction];
    peo_ped_set_armour(ref, profile->armour);
    peo_ped_set_accuracy(ref, profile->accuracy);
    peo_ped_set_combat_ability(ref, 2);
    peo_ped_set_combat_range(ref, profile->range);
    peo_ped_set_combat_movement(ref, profile->movement);
    /* 作战期间保持不逃跑与持续战斗属性，订单结束或撤离时再释放。 */
    peo_ped_set_combat_attr(ref, 5, 1);
    peo_ped_set_combat_attr(ref, 46, 1);
    peo_ped_set_flee_attr(ref, 0x7FF, 0); /* 清除全部 11 位逃跑属性 */
    peo_ped_set_can_law_arrest(ref, 0);

    equip_gang_member(m, idx);

    if (vidx < GANG_MAX_VEHICLES && g_order.vehs[vidx].active && peo_ent_exists(g_order.vehs[vidx].ref)) {
        if (seat == -1) {
            peo_ped_set_driver_ability(ref, 1.0f);
            peo_ped_set_driver_aggr(ref, profile->aggression < 0.95f ? 0.95f : profile->aggression);
        }
    }
    /* 乘客的车内射击须等发车后再核实座位和目标。 */
    return 1;
}

/* 选择车前方且更接近终点的另一个道路节点，左右交替尝试。原地、跨层、
 * 过近或越绕越远的道路均不采用。途经点到达后仍须开到事发地。 */
static int drive_via_node(PeoVec3 car, PeoVec3 goal, uint8_t attempt, PeoVec3 *out) {
    float distance = peo_dist(car, goal);
    if (distance < 42.f) return 0;
    float dx = (goal.x - car.x) / distance, dy = (goal.y - car.y) / distance;
    float advance = distance > 88.f ? 40.f : distance * 0.5f;
    float side = (attempt & 1) ? 18.f : -18.f;
    for (int i = 0; i < 3; ++i) {
        float bias = i == 0 ? side : i == 1 ? -side : 0.f;
        PeoVec3 probe = {car.x + dx * advance - dy * bias, car.y + dy * advance + dx * bias, car.z};
        PeoVec3 node;
        float hdg;
        if (!peo_path_closest_veh_node(probe, &node, &hdg)) continue;
        float ahead = peo_dist(car, node), left = peo_dist(node, goal);
        if (!(ahead >= 18.f && ahead <= 64.f && left >= 15.f && left <= distance - 8.f &&
              node.z < car.z + 8.f && node.z > car.z - 8.f)) continue;
        *out = node;
        return 1;
    }
    return 0;
}

/* 一辆车只保留一份行驶任务。原生追车会自行跟踪，步行目标离路较远时
 * 优先导航到最近路边停车点，到达后由队员下车徒步奔向目标。 */
#include "gang_chase.h"

static int issue_drive_orders(const PeoFrameCtx *ctx, PeoVec3 tpos, int target_in_veh) {
    int drivers = 0;
    if (!(tpos.x > -32768.f && tpos.x < 32768.f && tpos.y > -32768.f && tpos.y < 32768.f &&
          tpos.z > -100.f && tpos.z < 2700.f)) return 0;

    PeoVec3 drop = tpos;
    float drop_off = 0.f;
    int has_drop = -1;

    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || m->seat != -1 || m->dismounted || m->veh_idx >= g_order.want_vehicles) continue;
        if (g_order.rejoin_mask && !(g_order.rejoin_mask & (1U << m->veh_idx))) continue;
        GangVehicle *v = &g_order.vehs[m->veh_idx];
        if (!v->active || v->dismount_ordered || v->braking) continue;
        uint32_t age = ctx->now_ms - v->last_drive_ms;
        if (v->routed && age < 2200U && !v->via_active) continue;
        if (!peo_ent_exists(m->ref) || peo_ent_is_dead(m->ref) || peo_ped_is_fatally_injured(m->ref) ||
            !peo_ent_exists(v->ref) || peo_ent_is_dead(v->ref) ||
            !peo_ref_equal(peo_veh_ped_in_seat(v->ref, -1), m->ref) ||
            !peo_ped_is_in_any_vehicle(m->ref) || !peo_ref_equal(peo_ped_get_vehicle(m->ref), v->ref)) continue;

        PeoVec3 car = peo_ent_coords(v->ref);
        if (v->routed && age < 2200U && peo_dist_sq(car, v->via) > 196.f) continue;
        int moved = v->chasing != !!target_in_veh ||
                    (!target_in_veh && peo_dist_sq(tpos, v->last_goal) >= 100.f);
        int stuck = v->stall_since_ms && ctx->now_ms - v->stall_since_ms >= 2600U;
        int correction = 0;
        if (v->routed && !moved) {
            int mobile = target_in_veh && !g_order.kidnap_mode && g_order.chase.mobile;
            float d = peo_dist(car, mobile ? tpos : v->drive_goal);
            int diverging = (!target_in_veh || mobile) && age >= 4500U && d > v->closest + 14.f &&
                            ctx->now_ms - v->progress_ms >= 3200U;
            int no_progress = (!target_in_veh || (mobile && d > 45.f)) && age >= 8000U &&
                              ctx->now_ms - v->progress_ms >= 8000U;
            if (v->intercepting) {
                v->intercepting = 0;
            } else if (v->via_active) {
                if (age < 5500U && peo_dist_sq(car, v->via) > 14.f * 14.f && !stuck) continue;
            } else {
                if (!stuck && !diverging && !no_progress) continue;
                /* 堵车时保留绕行任务的执行窗口。目标移动、抵达途经点和追车不受此限制。 */
                if (!target_in_veh && !g_order.kidnap_mode && !g_order.exiting &&
                    v->corrections >= 2U && age < 5000U) continue;
                correction = 1;
                ++v->corrections;
            }
        }
        PeoVec3 dest = tpos;
        uint8_t dest_is_drop = 0U;
        v->via_active = 0;
        v->intercepting = 0;
        if (target_in_veh && !g_order.kidnap_mode && correction && g_order.chase.mobile &&
            peo_dist_sq(car, tpos) > 24.f * 24.f) {
            dest = chase_bypass_point(tpos);
            peo_ped_set_driver_aggr(m->ref, 1.f);
            peo_task_veh_drive_to_dest(m->ref, v->ref, dest, 36.f, GANG_DRIVE_BYPASS);
            v->intercepting = 1;
            v->stall_since_ms = 0;
            peo_logf("[GangHit] chase_bypass order=%d car=%u distance=%.1f", g_order.order_id,
                     (unsigned)m->veh_idx, peo_dist(car, tpos));
        } else if (target_in_veh) {
            peo_logf("[GangHit] 行驶任务 car=%u update=%u chase=1 slot=0x%X",
                     (unsigned)m->veh_idx, (unsigned)v->routed, m->slot);
            peo_task_veh_chase(m->ref, g_order.target_ref);
        } else {
            /* 固定的路边终点不能随着每次绕行来回跳。目标累计移动 10 米再重新选点。 */
            int reuse = v->routed && !moved && !g_order.kidnap_mode && !g_order.exiting;
            if (reuse && v->using_drop) {
                dest = v->drive_goal;
                dest_is_drop = 1U;
            } else if (!reuse || (correction && (v->corrections & 1U))) {
                if (has_drop < 0) has_drop = resolve_drop_point(tpos, &drop, NULL, &drop_off);
                if (has_drop && drop_off > 16.f) {
                    dest = drop;
                    dest_is_drop = 1U;
                }
            }
            if (correction) {
                if (!dest_is_drop && (v->corrections & 1) && has_drop > 0 &&
                    drop.z - tpos.z < 4.f && tpos.z - drop.z < 4.f) {
                    dest = drop;
                }
                v->via_active = (uint8_t)drive_via_node(car, dest, v->corrections, &v->via);
                peo_ped_set_driver_aggr(m->ref, 1.0f);
            }
            uint32_t style = correction ? GANG_DRIVE_BYPASS : GANG_DRIVE_URGENT;
            float speed = g_profiles[g_order.faction].speed;
            if (speed < 27.f) speed = 27.f;
            peo_task_veh_drive_to_dest(m->ref, v->ref, v->via_active ? v->via : dest, speed, style);
            peo_logf("[GangHit] 行驶任务 car=%u update=%u correction=%u stuck=%d via=%u dist=%.1f dropOffset=%.1f style=0x%X",
                     (unsigned)m->veh_idx, (unsigned)v->routed, (unsigned)v->corrections, stuck,
                     (unsigned)v->via_active, peo_dist(car, dest), peo_dist(dest, tpos), style);
        }
        if (!v->routed || moved || peo_dist_sq(v->drive_goal, dest) >= 100.f) {
            v->progress_distance = v->closest = peo_dist(car, dest);
            v->progress_ms = ctx->now_ms;
        }
        if (!v->routed || moved || v->using_drop != dest_is_drop) {
            v->approach_ms = ctx->now_ms;
            v->approach_best = peo_dist(car, dest_is_drop ? dest : tpos);
            v->last_goal = tpos;
        }
        v->drive_goal = dest;
        v->using_drop = dest_is_drop;
        v->routed = 1;
        v->chasing = (uint8_t)!!target_in_veh;
        if (target_in_veh || g_order.kidnap_mode || g_order.exiting) v->last_goal = tpos;
        v->last_drive_ms = ctx->now_ms;
        ++drivers;
    }
    return drivers;
}

/* Keep a working assignment while counts differ by at most one. A newly
 * dismounted member or one whose target is gone takes the least covered one.
 * Only compare indices here. The tick already validated all live references. */
static PeoEntityRef assigned_target(GangMember *m) {
    unsigned load[PEO_PHOTO_MAX] = {0};
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        const GangMember *other = &g_order.members[i];
        if (other->active && other->assignment) ++load[other->assignment - 1U];
    }
    unsigned best = 0;
    for (unsigned i = 0; i < g_order.target_count; ++i) {
        if (g_order.targets[i].state != TARGET_LIVE) continue;
        if (!best || load[i] < load[best - 1U]) best = i + 1U;
    }
    if (!best) return (PeoEntityRef){0};
    if (!m->assignment || g_order.targets[m->assignment - 1U].state != TARGET_LIVE ||
        load[m->assignment - 1U] > load[best - 1U] + 1U) {
        m->assignment = (uint8_t)best;
        m->ground_logged = 0;
        peo_logf("[GangHit] 队员分工 order=%d member=0x%X target=%u/%u",
                 g_order.order_id, m->slot, best, (unsigned)g_order.target_count);
    }
    return g_order.targets[m->assignment - 1U].ref;
}

static int targeting_ally(const GangMember *m, const PeoFrameCtx *ctx, PeoEntityRef intended);
#include "gang_ground.h"

/* 以实际接近目标或停车点的距离计时。原地挪动、反复改道都不能伪造到场进度。
 * 靠近时允许提前刹车，较远处只有低速堵住后才能改为步行。 */
static int can_finish_on_foot(GangVehicle *v, uint32_t now, float speed, float distance,
                              int roadside, float remaining) {
    float near = g_order.hold_mode ? g_order.hold_radius + 25.f : 30.f;
    int close = distance <= near || (roadside && remaining <= 28.f);
    /* 刹车滑行几米也会刷新进度，已在步行范围内就不要再次起步。 */
    if (v->braking && close) return 1;
    if (remaining + 2.f < v->approach_best) {
        v->approach_best = remaining;
        v->approach_ms = now;
    }
    /* 绕行驶远后正在回头接近时，历史最佳距离可能仍很小。 */
    if (now - v->progress_ms < 3000U) return 0;
    uint32_t blocked = now - v->approach_ms;
    if (close) return blocked >= (speed <= 2.f ? 3000U : 10000U);
    if (speed > 2.f) return 0;
    if (distance <= (g_order.hold_mode ? 75.f : 55.f) || (roadside && remaining <= 35.f))
        return blocked >= 6000U;
    return blocked >= 10000U && (distance <= (g_order.hold_mode ? 110.f : 75.f) ||
                                (roadside && remaining <= (g_order.hold_mode ? 75.f : 38.f)));
}

/* 下车命令和战斗命令覆盖同一个任务槽。必须等游戏在后续帧确认离车。 */
static int step_dismount(const PeoFrameCtx *ctx, uint8_t vidx, int usable) {
    GangVehicle *v = &g_order.vehs[vidx];
    int first = !v->dismount_ordered;
    v->dismount_ordered = 1U;
    /* 车辆重新加速时暂停补发，但仍接收已经离车的队员。 */
    float speed = !first && usable ? peo_ent_speed(v->ref) : 0.f;
    int safe = speed >= 0.f && speed <= 2.f;
    int done = 1;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || m->veh_idx != vidx || m->dismounted) continue;
        if (!peo_ent_exists(m->ref) || peo_ent_is_dead(m->ref) || peo_ped_is_fatally_injured(m->ref)) continue;
        passenger_stop(m, ctx->now_ms, "dismount");
        if (peo_ped_is_in_any_vehicle(m->ref)) {
            done = 0;
            if (safe && (first || ctx->now_ms - m->last_cmd_ms >= 2500U) &&
                peo_ref_equal(peo_ped_get_vehicle(m->ref), v->ref)) {
                m->last_cmd_ms = ctx->now_ms;
                peo_logf("[GangHit] 请求离车 car=%u seat=%d", (unsigned)vidx, m->seat);
                peo_task_leave_any_vehicle(m->ref, 0, 0);
            }
            continue;
        }
        if ((usable && peo_ref_equal(peo_veh_ped_in_seat(v->ref, m->seat), m->ref)) ||
            (g_order.hold_mode && peo_ref_valid(peo_ped_get_vehicle(m->ref)))) {
            done = 0;
            continue;
        }
        m->dismounted = 1U;
        m->last_cmd_ms = ctx->now_ms;
        peo_logf("[GangHit] 离车确认 car=%u seat=%d", (unsigned)vidx, m->seat);
        if (g_order.hold_mode && !g_order.exiting) {
            /* 下车回执可能先于动作结束。交给占点调度在后续帧从走位和交战中选一个。 */
            m->hold_exit_ms = ctx->now_ms;
            hold_apply_no_flee(m, ctx->now_ms, 1);
            if (!peo_ped_is_shooting(m->ref) && !peo_ped_is_in_melee(m->ref))
                check_ground_gear(m, ctx->now_ms);
            continue;
        }
        ensure_crew_group(m->ref);
        check_ground_gear(m, ctx->now_ms);
        if (!g_order.kidnap_mode && !g_order.exiting) {
            /* 驾驶员也要切换为步战。绑架看守的任务仍由绑架流程独占。 */
            peo_ped_set_combat_attr(m->ref, 5, 1);
            peo_ped_set_combat_attr(m->ref, 46, 1);
            peo_ped_set_flee_attr(m->ref, 0x7FF, 0);
            peo_ped_set_can_law_arrest(m->ref, 0);
            maintain_ground_attack(m, ctx);
        }
    }
    return done;
}

/* Pedestrians can switch to retaliation even while the generic in-combat
 * flag stays set. Only interrupt fire confirmed against a protected actor. */
static int targeting_ally(const GangMember *m, const PeoFrameCtx *ctx, PeoEntityRef intended) {
    if (peo_ped_is_in_melee(m->ref)) {
        PeoEntityRef victim = peo_ped_get_melee_target(m->ref);
        if (peo_ref_valid(victim) && (is_crew_ref(victim) || peo_ref_equal(victim, ctx->player_ref) ||
                                      (peo_ref_equal(victim, ctx->partner_ref) && !is_order_target_ref(victim)))) return 1;
    }
    if (!peo_ped_is_in_combat(m->ref) || (peo_ref_valid(intended) &&
        peo_ent_exists(intended) && peo_ped_in_combat_with(m->ref, intended))) return 0;
    if (peo_ped_in_combat_with(m->ref, ctx->player_ref) ||
        (peo_ref_valid(ctx->partner_ref) && !is_order_target_ref(ctx->partner_ref) &&
         peo_ent_exists(ctx->partner_ref) && peo_ped_in_combat_with(m->ref, ctx->partner_ref))) return 1;
    for (int wave = -1; wave < g_order.wave_num; ++wave) {
        if (wave >= 0 && !g_order.evac[wave].active) continue;
        const GangMember *members = wave < 0 ? g_order.members : g_order.evac[wave].members;
        for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
            const GangMember *other = &members[i];
            if (other != m && other->active && peo_ent_exists(other->ref) &&
                peo_ped_in_combat_with(m->ref, other->ref)) return 1;
        }
    }
    return (g_air.slot && peo_ent_exists(g_air.pilot) && peo_ped_in_combat_with(m->ref, g_air.pilot)) ||
           (g_air.gun_slot && peo_ent_exists(g_air.gunner) && peo_ped_in_combat_with(m->ref, g_air.gunner));
}

#include "gang_evac.h"

static int count_survivors(const PeoFrameCtx *ctx) {
    int alive = 0;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active) continue;
        int exists = crew_member_exists(m);
        int dead = exists && (peo_ent_is_dead(m->ref) || peo_ped_is_fatally_injured(m->ref));
        if (exists) detect_contact(ctx, &g_order.evac[g_order.wave_num - 1], m, dead);
        if (exists && !dead) {
            if (g_order.scanning) ensure_crew_group(m->ref);
            if (!g_order.kidnap_mode && !g_order.hold_mode && m->dismounted &&
                !gang_police_fight(ctx, m)) maintain_ground_attack(m, ctx);
            ++alive;
            continue;
        }
        if (m->slot) peo_unregister_gang_member_slot(m->slot);
        if (exists) {
            ++g_order.casualties;
            release_crew_group(m->ref, m->original_rel);
            peo_ent_set_mission(m->ref, 0);
            peo_ped_set_no_longer_needed(m->ref);
        } else {
            m->ref = (PeoEntityRef){0};
        }
        /* 保留阵亡成员的 ref 与 veh_idx，避免撤离期 owned_seats 将车内尸体误判为陌生人 */
        m->active = 0;
        m->slot = 0;
        m->assignment = 0;
        m->dismounted = 0;
        m->exit_task = 0;
    }
    return alive;
}

#include "gang_passenger.h"
#include "gang_rejoin.h"
#include "gang_kidnap.h"
#include "gang_hold.h"

/* Drivers can lose their seats while the next passenger is streaming in. */
static int check_assembly_seats(const PeoFrameCtx *ctx) {
    for (int i = 0; i < g_order.spawned_members; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || m->veh_idx >= g_order.want_vehicles || !peo_ent_exists(m->ref) ||
            peo_ent_is_dead(m->ref)) {
            dispatch_failure(ctx, "crew_unavailable", "滴滴打人: 队员无法出发");
            return 0;
        }
        PeoEntityRef car = g_order.vehs[m->veh_idx].ref;
        if (!peo_ent_exists(car) || peo_ent_is_dead(car)) {
            dispatch_failure(ctx, "car_unavailable", "滴滴打人: 集结车辆失效");
            return 0;
        }
        PeoEntityRef occupant = peo_veh_ped_in_seat(car, m->seat);
        int seated = peo_ped_is_in_any_vehicle(m->ref);
        if (!peo_ref_equal(occupant, m->ref) || !seated || !peo_ref_equal(peo_ped_get_vehicle(m->ref), car)) {
            if (!seated && !peo_ref_valid(occupant) && !m->seat_retry &&
                ctx->now_ms - g_order.stage_enter_ms < crew_assembly_timeout_ms() &&
                peo_veh_seat_free(car, m->seat) && !peo_ped_is_cuffed(m->ref) &&
                !peo_ped_is_being_arrested(m->ref) && peo_dist(peo_ent_coords(m->ref), peo_ent_coords(car)) <= 7.f) {
                m->seat_retry = 1;
                peo_ped_set_into_vehicle(m->ref, car, m->seat);
                peo_logf("[GangHit] 发车前补位 slot=0x%X seat=%d", m->slot, m->seat);
                return 0;
            }
            if (ctx->now_ms - g_order.stage_enter_ms < crew_assembly_timeout_ms() &&
                (!peo_ref_valid(occupant) || peo_ref_equal(occupant, m->ref))) return 0;
            dispatch_failure(ctx, "crew_seat_lost", "滴滴打人: 出发前座位失效");
            return 0;
        }
    }
    return 1;
}

static void finish_wave_assembly(const PeoFrameCtx *ctx, PeoVec3 tpos) {
    /* A timed-out request can still leave a ped at the spawn point. Never
     * count a pending request as a passenger, or leave a booked member behind. */
    if (g_order.spawned_members < g_order.want_members || g_order.boarding.active ||
        (g_order.kidnap_mode && g_order.spawned_members != 3U)) {
        dispatch_failure(ctx, "crew_incomplete", "滴滴打人: 队员未集齐，停止发车");
        return;
    }
    if (!check_assembly_seats(ctx)) return;
    g_order.stage_enter_ms = ctx->now_ms;
    /* 只放行已核对成员的车辆。 */
    uint8_t assigned[GANG_MAX_VEHICLES] = {0};
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        const GangMember *m = &g_order.members[i];
        if (m->active) assigned[m->veh_idx] = 1;
    }
    for (int i = 0; i < g_order.want_vehicles; ++i) {
        if (!assigned[i]) release_gang_vehicle(&g_order.vehs[i], 0);
        else finish_parking(&g_order.vehs[i]);
    }
    if (!issue_drive_orders(ctx, tpos, !g_order.exiting && !g_order.hold_mode && !g_order.awaiting_target && peo_ped_is_in_any_vehicle(g_order.target_ref))) {
        dispatch_failure(ctx, "no_driver", "未能确认司机，派车已取消");
        return;
    }
    g_order.stage = GANG_DRIVING;
    peo_logf("[GangHit] 第 %u 波 %u 名队员已上车，正在赶往现场",
             (unsigned)g_order.wave_num, (unsigned)g_order.spawned_members);
}

/* 一波共享换车次数。车型实际座位与配置不符也只能在这份预算内重试。 */
static void request_alternate_fleet(const PeoFrameCtx *ctx, PeoVec3 target) {
    g_order.tried_vehicles |= 1U << g_order.veh_spec_idx;
    ++g_order.veh_retry_count;
    g_order.veh_spec_idx = pick_vehicle_spec_idx();
    if (!vehicle_available(g_order.veh_spec_idx)) {
        dispatch_failure(ctx, "no_alternate_car", "没有可用的备选车辆");
        return;
    }
    peo_logf("[GangHit] 改派车型 #%u %s", (unsigned)g_order.veh_retry_count,
             g_gang_vehs[g_order.veh_spec_idx].cn_name);
    request_fleet(ctx, target);
    if (g_order.veh_load.stage == VEH_LOAD_IDLE)
        dispatch_failure(ctx, "no_alternate_road", "未找到其他派车点");
}

static void poll_fleet(const PeoFrameCtx *ctx, PeoVec3 target) {
    if (g_order.veh_load.stage == VEH_LOAD_IDLE) {
        dispatch_failure(ctx, "no_dispatch_point", "找不到派车点，请到道路附近重试");
        return;
    }
    while (g_order.car_index < g_order.want_vehicles) {
        PeoEntityRef ref = {0};
        int rc = peo_async_veh_poll(&g_order.veh_load, ctx->now_ms, &ref);
        if (!rc) return;
        int submitted = g_order.veh_load.submitted;
        int timeout = submitted && g_order.veh_load.timed_out && !g_order.rerouted_timeout;
        PeoVec3 requested = g_order.veh_load.pos;
        peo_async_veh_release(&g_order.veh_load);
        if (rc < 0) {
            if (g_order.ready_vehicles) break;
            if ((!submitted || timeout) && g_order.veh_retry_count < 3U) {
                if (timeout) {
                    g_order.rerouted_timeout = 1;
                    g_order.expired_road = requested;
                }
                request_alternate_fleet(ctx, target);
            } else {
                dispatch_failure(ctx, "vehicle_unavailable", "派车失败，请稍后重试");
            }
            return;
        }
        if (peo_ref_valid(ref) && peo_ent_exists(ref) && !peo_ent_is_dead(ref) && empty_vehicle(ref) &&
            (!g_order.kidnap_mode || peo_veh_seat_count(ref) >= 4)) {
            GangVehicle *car = &g_order.vehs[g_order.ready_vehicles++];
            *car = g_order.vehs[g_order.car_index];
            car->ref = ref;
            car->active = 1U;
            int seats = peo_veh_seat_count(ref);
            car->seats = (uint8_t)(seats > GANG_MAX_MEMBERS ? GANG_MAX_MEMBERS : seats);
            peo_ent_set_mission(ref, 1);
            peo_veh_set_on_ground(ref);
            peo_ent_freeze(ref, 1);
            car->assembling = 1;
            peo_veh_set_engine_on(ref, 1);
            peo_veh_set_doors_locked(ref, 1);
        }
        if (++g_order.car_index < g_order.want_vehicles) request_car(ctx->now_ms);
    }
    if (!g_order.ready_vehicles) {
        dispatch_failure(ctx, "no_empty_vehicle", "派车失败，车辆已不可用");
        return;
    }
    uint8_t seats = 0;
    for (unsigned i = 0; i < g_order.ready_vehicles; ++i) seats += g_order.vehs[i].seats;
    if (g_order.hold_mode && seats < g_order.want_members) {
        /* 不能把座位不足当作一支满编队伍发到据点，随后再消耗一波补缺。 */
        if (g_order.car_index == g_order.want_vehicles && g_order.veh_retry_count < 3U) {
            release_wave_entities(1);
            request_alternate_fleet(ctx, target);
        } else {
            dispatch_failure(ctx, "hold_missing_seats", "滴滴占点: 车辆座位不足，无法按设定人数出发");
        }
        return;
    }
    g_order.want_vehicles = g_order.ready_vehicles;
    if (g_order.want_members > seats) g_order.want_members = seats;
    g_order.stage = GANG_SPAWN_CREW;
    g_order.stage_enter_ms = ctx->now_ms;
    peo_logf("[GangHit] 已确认 %u 辆%s，可用座位 %u，开始登车",
             (unsigned)g_order.ready_vehicles, g_gang_vehs[g_order.veh_spec_idx].cn_name, (unsigned)seats);
}

/* A short streaming gap on a vehicle target can recover. No car, nearby
 * actor or recycled slot can stand in for the originally selected person. */
static int update_targets(const PeoFrameCtx *ctx) {
    PeoEntityRef next = {0};
    unsigned lost = 0, pending = 0, held = 0, newly_held = 0;
    for (unsigned i = 0; i < g_order.target_count; ++i) {
        GangTarget *t = &g_order.targets[i];
        if (t->state == TARGET_LIVE || t->state == TARGET_GAP) {
            void *actor = peo_ent_exists(t->ref) ? peo_resolve_entity_ref(&t->ref) : NULL;
            int expired = t->state == TARGET_GAP && ctx->now_ms - t->gap_ms >= CHASE_GAP_MS;
            if (!actor && !expired && !g_order.kidnap_mode && t->was_in_vehicle &&
                (t->state == TARGET_GAP || ctx->now_ms - t->vehicle_ms < 3000U)) {
                if (t->state != TARGET_GAP) {
                    t->gap_ms = ctx->now_ms;
                    t->state = TARGET_GAP;
                    peo_logf("[GangHit] chase_gap order=%d slot=0x%X", g_order.order_id, t->slot);
                }
                if (ctx->now_ms - g_order.order_start_ms <= 360000U) {
                    ++pending;
                    continue;
                }
            }
            if (expired || !actor || peo_entity_slot(actor) != t->slot) {
                peo_logf("[GangHit] target_invalid order=%d slot=0x%X resolved=%d", g_order.order_id,
                         t->slot, actor != NULL);
                t->state = TARGET_LOST;
                if (!actor || peo_entity_slot(actor) != t->slot) t->original_rel = 0;
            } else if (peo_ref_equal(t->ref, ctx->player_ref) ||
                       peo_is_gang_member_slot(t->slot) || peo_is_virtual_anchor_slot(t->slot) ||
                       (g_order.kidnap_mode && peo_is_suspect_in_arrest_session(t->slot))) {
                t->state = TARGET_LOST;
            } else if (!g_order.kidnap_mode && gang_actor_in_custody(t->ref, t->slot)) {
                /* 只摘除被接管的这一人。解铐、死亡或换人都不能让旧订单重新认领他。 */
                t->state = TARGET_CUSTODY;
                ++newly_held;
            } else if (peo_ent_is_dead(t->ref)) {
                t->state = TARGET_DEAD;
            } else if (!g_order.kidnap_mode && peo_ped_incapacitated(ctx, t->ref)) {
                t->state = TARGET_DOWN;
            } else if (!g_order.kidnap_mode) {
                if (t->state == TARGET_GAP) {
                    peo_logf("[GangHit] chase_recovered order=%d slot=0x%X ms=%u",
                             g_order.order_id, t->slot, ctx->now_ms - t->gap_ms);
                    t->state = TARGET_LIVE;
                }
                if (peo_ped_is_in_any_vehicle(t->ref)) {
                    t->was_in_vehicle = 1;
                    t->vehicle_ms = ctx->now_ms;
                }
            }
            if (t->state != TARGET_LIVE) {
                if (!g_order.kidnap_mode && (t->state == TARGET_DEAD || t->state == TARGET_DOWN))
                    g_order.scene = peo_ent_coords(t->ref);
                release_target(t);
                peo_logf("[GangHit] 目标更新 order=%d target=%u/%u result=%s", g_order.order_id,
                         i + 1U, (unsigned)g_order.target_count, t->state == TARGET_DEAD ? "dead" :
                       t->state == TARGET_DOWN ? "incapacitated" :
                       t->state == TARGET_CUSTODY ? "custody" : "lost");
            }
        }
        if (t->state == TARGET_LOST) ++lost;
        if (t->state == TARGET_CUSTODY) ++held;
        if (t->state == TARGET_LIVE && !peo_ref_valid(next)) next = t->ref;
    }
    if (held && !peo_ref_valid(next) && !pending) {
        finish_order("target_custody", 0, "滴滴打人: 目标已被警方控制，订单未完成");
        return 0;
    }
    if (newly_held) peo_hud_show_text("滴滴打人: 已跳过被警方控制的目标");
    if (!peo_ref_valid(next) && pending) {
        if (!g_order.awaiting_target) {
            passenger_stop_all(ctx->now_ms, "target_gap");
            air_cease_fire();
            invalidate_chase_routes();
            g_order.awaiting_target = 1;
        }
        /* Finish outstanding spawn requests, but never read a missing actor. */
        return g_order.stage == GANG_REQ_VEH || g_order.stage == GANG_SPAWN_CREW;
    }
    if (g_order.awaiting_target) {
        g_order.awaiting_target = 0;
        /* Preserve the vehicle range when the same actor reappears on foot.
         * Do not extrapolate velocity across a period with no position samples. */
        g_order.chase.stopping = 0;
        g_order.chase.lead = (PeoVec3){0};
        g_order.chase.sample = g_order.chase.last;
        g_order.chase.sample_ms = ctx->now_ms;
        invalidate_chase_routes();
    }
    if (!peo_ref_valid(next)) {
        if (lost) {
            if (g_order.kidnap_mode && g_order.stage == GANG_KIDNAP &&
                kidnap_allows_dead_target() && kidnap_target_executed()) {
                return 1;
            }
            finish_order("target_missing", 0, g_order.kidnap_mode
                         ? "滴滴绑架: 目标失联，行动中止"
                         : "滴滴打人: 目标失联，订单未完成");
            return 0;
        }
        if (g_order.kidnap_mode) {
            if (g_order.stage == GANG_KIDNAP && kidnap_allows_dead_target()) {
                return 1;
            }
            finish_order("kidnap_target_dead", 0, "滴滴绑架: 目标已死亡，行动中止");
            return 0;
        }
        for (int i = 0; i < GANG_MAX_MEMBERS; ++i) end_ground_assignment(&g_order.members[i]);
        passenger_stop_all(ctx->now_ms, "complete");
        g_completed = 1;
        g_completed_ms = ctx->now_ms;
        peo_logf("[GangHit] order_complete order=%d targets=%u", g_order.order_id,
                 (unsigned)g_order.target_count);
        peo_hud_show_text("订单完成");
        begin_exit(ctx);
    } else if (!peo_ref_equal(next, g_order.target_ref)) {
        passenger_stop_all(ctx->now_ms, "retarget");
        g_order.target_ref = next;
        air_cease_fire();
        g_air.observed = g_air.alternate = 0;
        invalidate_chase_routes();
    }
    return 1;
}

static void gang_step_order(const PeoFrameCtx *ctx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid) return;
    if (g_completed && (ctx->now_ms - g_completed_ms >= RESULT_MS ||
                        !ctrl->cfg.gang_enabled || ctx->mission_suspended)) g_completed = 0;
    if (!g_order.active) return;

    const PeoConfig *cfg = &ctrl->cfg;
    if (!cfg->gang_enabled || ctx->mission_suspended) {
        finish_order("disabled_or_mission", 1, NULL);
        return;
    }

    /* Vehicle and sight checks run at most ten times per second. Keep servicing
     * the asynchronous spawn requests on every frame. */
    if (g_order.exiting && g_order.stage != GANG_REQ_VEH && g_order.stage != GANG_SPAWN_CREW &&
        ctx->now_ms - g_order.last_exit_tick < 100U) return;
    g_order.scanning = ctx->now_ms - g_order.scanned_ms >= SCAN_MS;
    if (g_order.scanning) g_order.scanned_ms = ctx->now_ms;
    handover_crew(g_order.members);
    for (int i = 0; i < GANG_MAX_WAVES; ++i)
        if (g_order.evac[i].active) handover_crew(g_order.evac[i].members);
    if (!g_order.exiting && !g_order.hold_mode && !update_targets(ctx)) return;
    if (!g_order.exiting && !g_order.kidnap_mode && !g_order.hold_mode && !g_order.awaiting_target)
        tick_combat_waves(ctx);
    if (g_order.hold_mode && !g_order.exiting && g_order.stage != GANG_HOLD) hold_tick_garrison(ctx);

    PeoVec3 tpos;
    if (g_order.exiting) {
        g_order.last_exit_tick = ctx->now_ms;
        if (!tick_exit(ctx)) return;
        tpos = g_order.rendezvous;
    } else if (g_order.hold_mode) {
        tpos = g_order.hold_center;
    } else if (g_order.awaiting_target) {
        tpos = g_order.chase.last;
    } else {
        int kidnap_escaping = g_order.kidnap_mode && g_order.stage == GANG_KIDNAP && g_kidnap.stage == KIDNAP_ESCAPE;
        int kidnap_offsite  = g_order.kidnap_mode && g_order.stage == GANG_KIDNAP && kidnap_is_offsite_phase();
        if (kidnap_escaping && g_order.vehs[0].active && peo_ent_exists(g_order.vehs[0].ref)) {
            tpos = peo_ent_coords(g_order.vehs[0].ref);
        } else {
            tpos = peo_ent_coords(g_order.target_ref);
        }
        if (!g_order.kidnap_mode) sample_chase(ctx, tpos);
        float max_dist = kidnap_offsite ? 480.f : g_order.chase.vehicle_seen ? CHASE_RANGE : 260.f;
        if ((!kidnap_escaping && peo_dist(ctx->player_pos, tpos) > max_dist) ||
            ctx->now_ms - g_order.order_start_ms > 360000U) {
            finish_order("far_or_timeout", 0, g_order.kidnap_mode
                         ? "滴滴绑架: 距离过远或超时，帮派撤离"
                         : "滴滴打人: 距离过远或超时，帮派撤离");
            return;
        }
    }

    if (g_order.scanning) ensure_gang_rel_groups(ctx);
    if (!g_order.awaiting_target) air_tick(ctx, tpos);

    switch (g_order.stage) {
        case GANG_REQ_VEH:
            poll_fleet(ctx, tpos);
            break;

        case GANG_SPAWN_CREW: {
            if (g_order.spawned_members < g_order.want_members && !check_assembly_seats(ctx)) break;
            if (g_order.ped_spawn.active) {
                PeoEntityRef mref = {0ULL, 0ULL};
                void *mptr = NULL;
                int rc = peo_async_ped_poll(&g_order.ped_spawn, ctx, &mref, &mptr);
                if (rc == 1 && mptr && peo_ent_exists(mref)) {
                    if (!begin_boarding(ctx, mref, mptr)) {
                        dispatch_failure(ctx, "seat_lost", "滴滴打人 登车失败，已收队");
                        return;
                    }
                } else if (rc < 0 && !g_order.ped_spawn.spawn_sent &&
                           !g_order.ped_spawn.queue_status) {
                    /* 加载阶段即失败的模型，本单后续不再使用。 */
                    peo_logf("[GangHit] 角色加载失败 faction=%u model=0x%llx",
                             (unsigned)g_order.faction, (unsigned long long)g_order.ped_model_key);
                    g_order.unavailable_models |= (uint8_t)(1U << g_order.model_index);
                } else if (rc < 0 && g_order.fill_retry < 2U &&
                           g_order.ped_spawn.spawn_sent && ctx->now_ms - g_order.ped_spawn.start_ms > 4000U &&
                           ctx->now_ms - g_order.stage_enter_ms < 13000U) {
                    ++g_order.fill_retry;
                    g_order.late_model_mask |= (uint8_t)(1U << g_order.model_index);
                    peo_logf("[GangHit] 换位补员 member=%u previous=0x%llx",
                             (unsigned)g_order.spawned_members, (unsigned long long)g_order.ped_model_key);
                } else if (rc != 0) {
                    peo_logf("[GangHit] 集结缺员 order=%d have=%u want=%u id=%u",
                             g_order.order_id, (unsigned)g_order.spawned_members,
                             (unsigned)g_order.want_members, g_order.ped_spawn.raw_handle);
                    dispatch_failure(ctx, "crew_spawn_failed", "滴滴打人: 帮派人手集结失败");
                    return;
                }
            }

            if (g_order.boarding.active) {
                int seated = confirm_boarding(ctx);
                if (!seated) break;
                if (seated < 0) {
                    cancel_boarding();
                    dispatch_failure(ctx, "seat_lost", "滴滴打人 登车失败，已收队");
                    return;
                }
                ++g_order.spawned_members;
            }

            if (g_order.spawned_members >= g_order.want_members) {
                finish_wave_assembly(ctx, tpos);
                break;
            }

            if (!g_order.ped_spawn.active && (ctx->now_ms - g_order.last_spawn_try_ms >= 350U)) {
                g_order.last_spawn_try_ms = ctx->now_ms;
                if (!select_crew_model(g_order.spawned_members)) {
                    if (g_order.late_model_mask && g_order.spawned_members) {
                        finish_wave_assembly(ctx, tpos);
                        return;
                    }
                    dispatch_failure(ctx, "no_faction_model", "滴滴打人: 帮派模型不可用");
                    return;
                } else {
                    uint8_t vidx = 0U;
                    int8_t  seat = -1;
                    if (!assign_member_seat((int)g_order.spawned_members, &vidx, &seat)) {
                        dispatch_failure(ctx, "seat_unavailable", "滴滴打人 车辆已无空位");
                        return;
                    }
                    /* 按车身方向在门外集合，避免世界 X 偏移把队员放进车头或车尾。 */
                    const GangVehicle *car = &g_order.vehs[vidx];
                    PeoVec3 spos = peo_ent_coords(car->ref);
                    float s, c;
                    peo_sincosf_rad(car->spawn_hdg, &s, &c);
                    float side = (seat == -1 || seat == 1) ? -2.4f : 2.4f;
                    float forward = seat < 1 ? 1.45f : -1.45f;
                    if (g_order.fill_retry == 1U) side = -side;
                    if (g_order.fill_retry > 1U) forward = -forward;
                    spos.x += side * c - forward * s;
                    spos.y += side * s + forward * c;
                    int rc = peo_async_ped_start(&g_order.ped_spawn, ctx, g_order.ped_model_key, spos,
                                        g_order.vehs[vidx].spawn_hdg, 4U, g_order.spawned_members);
                    if (rc > 0) g_order.ped_spawn.separated_seats = 1U;
                    if (rc < 0) {
                        dispatch_failure(ctx, "spawn_rejected", "滴滴打人 集结请求失败");
                        return;
                    }
                }
            }

            if (ctx->now_ms - g_order.stage_enter_ms > crew_assembly_timeout_ms()) {
                peo_async_ped_cancel(&g_order.ped_spawn);
                if (g_order.spawned_members > 0U) {
                    finish_wave_assembly(ctx, tpos);
                } else {
                    dispatch_failure(ctx, "crew_stage_timeout", "滴滴打人: 帮派集结超时");
                }
            }
            break;
        }

        case GANG_DRIVING: {
            int mobile = !g_order.kidnap_mode && !g_order.hold_mode && g_order.chase.mobile;
            if (!g_order.kidnap_mode && !g_order.hold_mode && rejoin_chase(ctx, tpos, mobile)) break;
            int alive = count_survivors(ctx);
            if (g_order.hold_mode && !alive) {
                hold_wave_lost(ctx, NULL);
                break;
            }
            int all_dismounted = 1;
            int target_in_veh = !g_order.hold_mode && peo_ped_is_in_any_vehicle(g_order.target_ref);
            if (!g_order.kidnap_mode && !g_order.hold_mode) passenger_chase(ctx);

            int reroute = 0;
            for (uint8_t v = 0; v < g_order.want_vehicles; ++v) {
                GangVehicle *gv = &g_order.vehs[v];
                if (!gv->active) continue;
                if (gv->rejoin_state == REJOIN_BOARDING) { all_dismounted = 0; continue; }
                int usable = peo_ent_exists(gv->ref) && !peo_ent_is_dead(gv->ref);
                if (!usable || gv->dismount_ordered) {
                    if (!step_dismount(ctx, v, usable)) all_dismounted = 0;
                    continue;
                }
                PeoVec3 vpos = peo_ent_coords(gv->ref);
                float d_target = peo_dist(vpos, tpos);
                int current_stop = !target_in_veh && gv->using_drop && peo_dist_sq(tpos, gv->last_goal) < 100.f;
                float d_goal = current_stop ? peo_dist(vpos, gv->drive_goal) : d_target;
                /* 到路边点的进度必须在同一坐标系比较。重新下发同一任务不抹掉历史。 */
                if (d_goal < gv->closest || !gv->closest) gv->closest = d_goal;
                /* 绕过路障开始回头时，即使尚未突破历史最近距离，也给司机继续开近的机会。 */
                if (d_goal + 3.f < gv->progress_distance) {
                    gv->progress_distance = d_goal;
                    gv->progress_ms = ctx->now_ms;
                } else if (d_goal > gv->progress_distance) {
                    gv->progress_distance = d_goal;
                }
                float spd = peo_ent_speed(gv->ref);
                if (!(spd >= 0.f)) {
                    all_dismounted = 0;
                    continue;
                }
                if (!gv->movement_logged && spd >= 1.2f) {
                    gv->movement_logged = 1;
                    peo_logf("[GangHit] 车辆开始移动 wave=%u car=%u speed=%.1f distTarget=%.1f distGoal=%.1f",
                             (unsigned)g_order.wave_num, (unsigned)v, spd, d_target, d_goal);
                }
                uint32_t driving_ms = ctx->now_ms - g_order.stage_enter_ms;
                if ((gv->progress == 0 && driving_ms >= 2000U) ||
                    (gv->progress == 1 && driving_ms >= 5000U)) {
                    ++gv->progress;
                    peo_logf("[GangHit] 途中 car=%u elapsed=%u speed=%.1f distTarget=%.1f distGoal=%.1f targetInCar=%d",
                             (unsigned)v, driving_ms, spd, d_target, d_goal, target_in_veh);
                }
                if (spd < 1.2f) {
                    if (!gv->stall_since_ms) gv->stall_since_ms = ctx->now_ms;
                } else {
                    gv->stall_since_ms = 0U;
                }
                /* Stay in pursuit while the nearby target car is moving.
                 * Resume the chase if the target accelerates during braking. */
                if (mobile) {
                    gv->approach_ms = ctx->now_ms;
                    gv->approach_best = d_goal;
                    /* A stopped car without a driver must not strand its passengers
                     * until the six-minute order limit. Ignore brief seat desync. */
                    if (spd > 2.f) gv->missing_driver_ms = 0;
                    else if (g_order.scanning) {
                        if (chase_driver_present(v)) gv->missing_driver_ms = 0;
                        else if (!gv->missing_driver_ms) gv->missing_driver_ms = ctx->now_ms;
                        else if (ctx->now_ms - gv->missing_driver_ms >= 2500U) {
                            gv->missing_driver_ms = 0;
                            peo_logf("[GangHit] chase_driver_lost order=%d car=%u", g_order.order_id, (unsigned)v);
                            if (!step_dismount(ctx, v, usable)) all_dismounted = 0;
                            continue;
                        }
                    }
                    all_dismounted = 0;
                    if (gv->braking) {
                        if (!chase_driver_present(v)) continue;
                        peo_veh_stop_halt(gv->ref);
                        gv->braking = gv->routed = 0;
                        gv->stall_since_ms = 0;
                    }
                    if (target_in_veh && (!gv->routed || ctx->now_ms - gv->last_drive_ms >= 2200U))
                        reroute = 1;
                    continue;
                }
                gv->missing_driver_ms = 0;
                float hold_arr = g_order.hold_mode ? (hold_radius_val() + 15.f) : 18.f;
                int arrived = d_target <= (target_in_veh ? 13.f : hold_arr) ||
                              (current_stop && d_goal <= (spd > 2.f ? 12.f : 22.f));
                int stalled;
                if (!g_order.kidnap_mode && !g_order.exiting && gv->routed) {
                    stalled = (target_in_veh || peo_dist_sq(tpos, gv->last_goal) < 100.f) &&
                              can_finish_on_foot(gv, ctx->now_ms, spd, d_target, current_stop, d_goal);
                } else {
                    stalled = gv->stall_since_ms && ctx->now_ms - gv->stall_since_ms >= 10000U &&
                              (d_target <= (g_order.hold_mode ? 110.f : 55.f) ||
                               (current_stop && d_goal <= (g_order.hold_mode ? 75.f : 38.f)));
                }
                int timed = driving_ms >= GANG_ROUTE_MAX_MS ||
                            (driving_ms >= 40000U && gv->corrections >= 3 &&
                             ctx->now_ms - gv->progress_ms >= 22000U);
                /* The photographed group can split while we are braking.
                 * Finish stopping, then follow the new route before unloading. */
                if (gv->braking && spd <= 2.f && !arrived && !stalled && !timed &&
                    (!gv->routed || (d_target > 26.f && (!current_stop || d_goal > 21.f)))) {
                    gv->braking = 0;
                    gv->routed = 0;
                    gv->stall_since_ms = 0;
                    all_dismounted = 0;
                    reroute = 1;
                    continue;
                }
                float drop_target_r = g_order.hold_mode ? 125.f : 75.f;
                float drop_goal_r = g_order.hold_mode ? 85.f : 40.f;
                if (timed && d_target > drop_target_r && !(current_stop && d_goal <= drop_goal_r)) {
                    /* Losing one route must not cancel the other car or turn
                     * a distant vehicle into a fictitious arrival. */
                    peo_logf("[GangHit] 车辆未到场 car=%u distTarget=%.1f distGoal=%.1f",
                             (unsigned)v, d_target, d_goal);
                    for (int k = 0; k < GANG_MAX_MEMBERS; ++k) {
                        GangMember *m = &g_order.members[k];
                        if (!m->active || m->veh_idx != v) continue;
                        release_member(m, 0);
                        --alive;
                        --g_order.spawned_members;
                    }
                    PeoVec3 failed_road = gv->spawn_pos;
                    release_gang_vehicle(gv, 0);
                    if (!alive) {
                        /* 同一波全员受阻时，换一个出发路段再派一次，绝不把旧车瞬移到目标面前。 */
                        if (!g_order.route_replaced && !g_order.casualties && !target_in_veh &&
                            (g_order.hold_mode || ctx->now_ms - g_order.order_start_ms < 270000U)) {
                            g_order.route_replaced = 1;
                            g_order.late_model_mask = 0;
                            g_order.rerouted_timeout = 1;
                            g_order.expired_road = failed_road;
                            g_order.stage = GANG_REQ_VEH;
                            g_order.last_spawn_try_ms = g_order.stage_enter_ms = ctx->now_ms;
                            request_fleet(ctx, tpos);
                            if (g_order.veh_load.stage != VEH_LOAD_IDLE) {
                                peo_logf("[GangHit] 换路改派 order=%d wave=%u elapsed=%u",
                                         g_order.order_id, (unsigned)g_order.wave_num, driving_ms);
                                return;
                            }
                        }
                        if (g_order.hold_mode && g_order.wave_num > 1U)
                            hold_wave_lost(ctx, "route_unreachable");
                        else
                            finish_order("route_unreachable", 0, "滴滴打人: 车辆无法抵达目标附近");
                        return;
                    }
                    continue;
                }
                if (!gv->braking && !arrived && !stalled && !timed) {
                    all_dismounted = 0;
                    if (!gv->routed || ctx->now_ms - gv->last_drive_ms >= 2200U ||
                        (gv->via_active && peo_dist_sq(vpos, gv->via) <= 196.f)) reroute = 1;
                    continue;
                }
                if (!gv->braking) {
                    peo_logf("[GangHit] 到场判定 car=%u reason=%s distTarget=%.1f distGoal=%.1f speed=%.1f",
                             (unsigned)v, arrived ? "arrived" : stalled ? "stalled" : "timeout",
                             d_target, d_goal, spd);
                    if (spd > 2.0f) {
                        /* 确认仍是本车司机，避免刹停途中被其他人开走的车。 */
                        PeoEntityRef driver = peo_veh_ped_in_seat(gv->ref, -1);
                        int ours = 0;
                        for (int k = 0; k < GANG_MAX_MEMBERS; ++k) {
                            const GangMember *m = &g_order.members[k];
                            if (m->active && m->veh_idx == v && m->seat == -1 &&
                                peo_ref_equal(driver, m->ref)) ours = 1;
                        }
                        if (!ours && peo_ref_valid(driver)) {
                            dispatch_failure(ctx, "driver_replaced", "司机已更换，已收队");
                            return;
                        }
                        gv->braking = 1;
                        gv->brake_ms = ctx->now_ms;
                        if (ours) peo_veh_halt(gv->ref, 6.f, 3); /* 此接口时长单位为秒 */
                    }
                }
                if (gv->braking && spd > 2.0f) {
                    all_dismounted = 0;
                    if (ctx->now_ms - gv->brake_ms >= 6000U) {
                        dispatch_failure(ctx, "halt_timeout", "车辆未能停稳，已收队");
                        return;
                    }
                    continue;
                }
                if (!step_dismount(ctx, v, usable)) all_dismounted = 0;
            }
            if (reroute) issue_drive_orders(ctx, tpos, target_in_veh);
            if (!mobile && !all_dismounted && ctx->now_ms - g_order.stage_enter_ms >= GANG_ROUTE_MAX_MS + 16000U) {
                dispatch_failure(ctx, "dismount_timeout", "未能确认队员下车，已收队");
                return;
            }

            if (alive == 0) {
                if (!g_order.kidnap_mode && recover_combat_wave(ctx)) break;
                if (g_order.wave_num < g_order.max_waves) {
                    g_order.stage          = GANG_WAIT_REINFORCE;
                    g_order.stage_enter_ms = ctx->now_ms;
                } else {
                    finish_order("all_waves_wiped", 0, "滴滴打人: 帮派人手已全部阵亡，行动结束");
                }
                break;
            }
            if (all_dismounted) {
                if (g_order.hold_mode) {
                    hold_enter_stage(ctx);
                } else if (g_order.kidnap_mode) {
                    kidnap_begin(ctx);
                } else {
                    g_order.stage          = GANG_COMBAT;
                    g_order.stage_enter_ms = ctx->now_ms;
                    peo_logf("[GangHit] 第 %u 波已下车，开始徒步接敌", (unsigned)g_order.wave_num);
                }
            }
            break;
        }

        case GANG_HOLD:
            step_hold_order(ctx);
            break;

        case GANG_KIDNAP:
            step_kidnap(ctx);
            break;

        case GANG_COMBAT: {
            if (rejoin_chase(ctx, tpos, g_order.chase.mobile)) break;
            if (combat_support(ctx) || recover_combat_wave(ctx)) break;
            if (g_order.wave_num < g_order.max_waves) {
                g_order.stage          = GANG_WAIT_REINFORCE;
                g_order.stage_enter_ms = ctx->now_ms;
                peo_logf("[GangHit] 第 %u 波全灭，准备派第 %u/%u 波增援",
                         (unsigned)g_order.wave_num, (unsigned)(g_order.wave_num + 1U),
                         (unsigned)g_order.max_waves);
            } else {
                finish_order("all_waves_wiped", 0, "滴滴打人: 全部帮派增援已耗尽，行动结束");
            }
            break;
        }

        case GANG_WAIT_REINFORCE: {
            if (ctx->now_ms - g_order.stage_enter_ms >= 3000U) {
                begin_wave(ctx, (uint8_t)(g_order.wave_num + 1U));
            }
            break;
        }

        default:
            finish_order("invalid_stage", 1, NULL);
            break;
    }
}

void mod_gang_hit_tick(const PeoFrameCtx *ctx) {
    gang_step_order(ctx);
    if (!ctx || !ctx->player_valid || ctx->mission_suspended) g_released_count = g_released_next = 0;
}
