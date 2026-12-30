/*
 * 宿主 Loader (PEO_PS5.elf) 与游戏内驻留模块 (peo_resident.elf) 共享控制页协议
 * 固定映射在游戏进程虚拟地址 PEO_CTRL_PAGE_VA (0x9300000000)，大小 64 KB。
 */
#pragma once
#include <stdint.h>
#include "peo_phone.h"
#include "peo_radio.h"
#include "peo_hud_assets.h"

#define PEO_CTRL_MAGIC      0x50454F35U /* "PEO5" */
#define PEO_CTRL_VERSION    23U

#ifndef PEO_VERSION_STR
#define PEO_VERSION_STR     "v1.50.2"
#endif

/* 远程命令枚举（由网页 UI 或手柄写入，驻留模块在脚本主循环消费） */
enum PeoCmdType {
    PEO_CMD_NONE            = 0,
    PEO_CMD_CALL_VCPD       = 1, /* arg0 = stars (1..5), arg1 = dispatch_mode (1=蓝圈0星, 0=直通缉) */
    PEO_CMD_CANCEL_VCPD     = 2, /* 撤回归属可确认的 callVCPD 警情并清理锚点 */
    PEO_CMD_SET_SCANNER     = 3, /* arg0 = 0(自动) / 1(强制开) / 2(强制关) */
    PEO_CMD_APPLY_CONFIG    = 6, /* 旧协议保留，拒绝整页配置写回 */
    PEO_CMD_SHUTDOWN        = 7, /* 清理全部实体与补丁，准备安全卸载 */
    PEO_CMD_GANG_CALL       = 8, /* 旧协议保留，选人下单已改由原生 AI爽窥 直接触发 */
    PEO_CMD_GANG_CANCEL     = 9, /* 撤回全部滴滴打人帮派成员与载具 */
    PEO_CMD_SET_MODULE      = 10, /* arg0: PeoModule, arg1: 0/1 */
    PEO_CMD_PHONE           = 11, /* arg0 = PeoPhoneField, arg1 = 绝对值（按钮为 0） */
};

enum PeoModule { PEO_MOD_VCPD, PEO_MOD_CRIME, PEO_MOD_AI, PEO_MOD_PURSUIT, PEO_MOD_ARREST };

/* 全部 5 个模块的配置参数（对应 /data/peo/peo.ini，覆盖原版 5 份 .ini 关键项） */
/* 模式只约束自动调度。手动呼援、押送和主动 VCPD 地点报警独立。 */
enum PeoResponseMode {
    PEO_RESPONSE_LEGACY = 0,   /* 旧步战、追捕、配额及拦截，供回归对照 */
    PEO_RESPONSE_NATIVE,       /* A 只立案 */
    PEO_RESPONSE_ONCE,         /* B 首次启用原案调度 */
    PEO_RESPONSE_SIGHT,        /* C 加入真实最后目击 */
    PEO_RESPONSE_ASSISTED      /* C + 现场确认无进展后有限补援 */
};

typedef struct PeoConfig {
    /* [callVCPD] */
    uint8_t  vcpd_enabled;
    uint8_t  vcpd_initial_level;         /* 1..5, 默认 2（与报假警共用） */
    uint8_t  vcpd_dispatch_mode;         /* 1=原地蓝圈玩家0星, 0=直接通缉玩家 */
    uint8_t  vcpd_scanner_audio;         /* 1=蓝圈自动开调度电台 */
    uint8_t  vcpd_gamepad_shortcuts;     /* 旧版保留配置位 */
    uint8_t  vcpd_phone_app_enabled;     /* 1=启用游戏内 3D 手机原生应用 */
    uint8_t  vcpd_fake_call_enabled;     /* 1=启用 AI爽窥 举报（假警） */
    uint8_t  vcpd_max_reinforce;         /* 警察增援最多轮数: 0..10 轮, 默认 255=不限 */
    uint16_t vcpd_crime_index;           /* 当前选中的犯罪事由索引 0..119 */
    /* [NpcCrimeReport] 沿用控制页 v7 的两个预留字节。 */
    uint8_t  crime_report_carjack;       /* 1=允许上报 NPC 劫车 */
    uint8_t  crime_report_hit_and_run;   /* 1=允许上报 NPC 肇事逃逸 */
    float    vcpd_anchor_z_offset;       /* 默认 -8.0 */

    /* [GangHit] 滴滴打人（帮派驾车灭口与多轮增援） */
    uint8_t  gang_enabled;               /* 1=启用滴滴打人与 AI爽窥 直瞄下单 */
    uint8_t  gang_wave_size;             /* 每波帮派人数 1..12, 默认 3 */
    uint8_t  gang_max_reinforce;         /* 最多增援轮数 0..10, 默认 5 */
    uint8_t  gang_weapon_tier;           /* PeoGangPreset 0..9，默认 9 帮派默认武装 */
    uint8_t  gang_vehicle_style;         /* 0=帮派默认, 1=面包车, 2=摩托车, 3=黑帮轿车SUV, 默认 0 */
    uint8_t  fruitbasket_enabled;        /* 1=手机界面交由 FruitBasket */
    uint8_t  gang_faction;               /* 0=随机, 1..8=指定帮派 */
    uint8_t  gang_air_support;           /* 1=允许高级帮派派出带枪手的直升机 */

    /* [NpcCrimeReport] */
    uint8_t  crime_enabled;
    uint8_t  crime_report_shooting;
    uint8_t  crime_report_melee;
    uint8_t  pursuit_response_mode;      /* 复用偏移 27，见 PeoResponseMode */
    uint8_t  crime_stars_shooting;       /* 默认 3 */
    uint8_t  crime_stars_melee;          /* 默认 1 */
    uint8_t  crime_wanted_blip_enabled;  /* NPC 淡蓝核心圈及 HUD 星级 */
    uint8_t  crime_cop_spot_assist;      /* 近距离识别辅助 */
    uint32_t crime_tick_ms;              /* 默认 100 */
    uint32_t crime_post_circle_cd_ms;    /* 默认 15000，路人报警和警员直击不受此冷却限制 */
    uint32_t crime_melee_confirm_ms;     /* 默认 800 */
    uint32_t crime_blip_flash_ms;        /* 旧配置兼容，单色核心圈不闪烁 */
    uint32_t crime_blip_lost_grace_ms;   /* 默认 1500 */
    float    crime_witness_radius;       /* 默认 45.0 */
    float    crime_gun_witness_radius;   /* 默认 70.0 */
    float    crime_group_radius;         /* 复用偏移 60，0 禁用团伙关联 */
    float    crime_blip_radius;          /* 默认 22.5 */
    float    crime_cop_spot_radius;      /* 默认 25.0 */

    /* [PoliceAiFix] */
    uint8_t  ai_enabled;
    uint8_t  ai_fix_blue_shooters;
    uint8_t  ai_only_in_blue_circle;
    uint8_t  ai_fix_cop_direct_witness;
    uint8_t  ai_cop_attack_create_bc;
    uint8_t  ai_combat_mode;             /* 0=HATED_TARGETS, 1=COMBAT_PED */
    uint8_t  ai_override_combat_info;
    uint8_t  ai_cop_attack_melee_stars;  /* 默认 1 */
    uint8_t  ai_cop_attack_gun_stars;    /* 默认 3 */
    uint8_t  ai_max_engaged_cops;        /* 默认 16 */
    uint8_t  ai_hideout_cop_conflict;    /* 1=启用犯罪据点警匪主动冲突联动, 默认 1 */
    uint8_t  crime_report_gang_members;  /* [NpcCrimeReport] 1=允许上报帮派队员犯罪，复用 v7 预留位 */
    float    ai_react_radius;            /* 默认 85.0 */
    float    ai_disengage_radius;        /* 默认 130.0 */
    float    ai_melee_witness_radius;    /* 默认 25.0 */
    float    ai_gun_witness_radius;      /* 默认 55.0 */
    uint32_t ai_threat_memory_ms;        /* 默认 15000 */

    /* [PursuitDispatch] */
    uint8_t  pursuit_enabled;
    uint8_t  pursuit_require_fleeing;
    uint8_t  pursuit_min_stars;          /* 默认 1 */
    uint8_t  pursuit_escape_task;
    uint32_t pursuit_tick_ms;            /* 默认 250 */
    uint32_t pursuit_star3_ms;           /* 默认 60000 */
    uint32_t pursuit_star4_ms;           /* 默认 180000 */
    uint32_t pursuit_star5_ms;           /* 默认 300000 */
    uint32_t pursuit_disp_min_sec;       /* 默认 5 */
    uint32_t pursuit_disp_max_sec;       /* 默认 30 */
    float    pursuit_flee_speed_min;     /* 默认 1.5 */

    /* [ArrestNPC] */
    uint8_t  arrest_enabled;
    uint8_t  arrest_max_concurrent;      /* 1..4, 默认 2 */
    uint8_t  arrest_ignore_when_wanted;  /* 玩家通缉时暂停 */
    uint8_t  arrest_patch_is_local;      /* 启用 CTaskArrestPed 3 处补丁 */
    uint8_t  arrest_nonlethal_force;     /* 无枪一星优先近身抓捕、限制致命升级 */
    uint8_t  arrest_call_backup_veh;     /* 无警车时呼叫增援 */
    /* [PursuitDispatch] 复用控制页 v7 的两个预留字节，保持后续字段偏移不变。 */
    uint8_t  law_last_seen_search;       /* 保留旧配置布局，所有模式只使用最后目击点 */
    uint8_t  law_dynamic_backup;         /* 1=按现场警力调度增援并保障押送 */
    float    arrest_cop_detect_radius;   /* 默认 3.5 */
    float    arrest_search_cruiser_r;    /* 默认 55.0 */
    float    arrest_nonlethal_radius;    /* 默认 80.0 */
    uint32_t arrest_standoff_ms;         /* 默认 2500 */
    uint32_t arrest_timeout_ms;          /* 默认 14000 */

    /* 全局任务保护与调试 */
    uint8_t  mission_guard_enabled;      /* 默认 1 */
    uint8_t  debug_log;                  /* 默认 1 */
    uint8_t  crime_fallback_report;      /* [NpcCrimeReport] 1=开启 PEO 路人报警 */
    uint8_t  reserved_crime_167;         /* 控制页 v7 保留位 */
    uint32_t mission_resume_delay_ms;    /* 默认 2000 */
    /* v8 appends fields after the original 172-byte prefix. */
    uint8_t  vcpd_scanner_mode;
    uint8_t  crime_report_armed;
    uint8_t  crime_stars_carjack;
    uint8_t  crime_require_los;
    uint8_t  crime_max_tracked;
    uint8_t  crime_when_wanted;
    uint8_t  crime_notify;
    uint8_t  crime_notify_detail;
    uint32_t crime_fallback_ms;
    uint32_t crime_retry_ms;
    uint32_t crime_notify_cd_ms;
    float    crime_melee_range;
    uint32_t pursuit_step12_sec;
    uint32_t pursuit_step23_sec;
    uint32_t pursuit_step34_sec;
    uint32_t pursuit_step45_sec;
    uint32_t pursuit_max_requests;
    uint32_t pursuit_escape_reissue_ms;
    float    pursuit_escape_speed;
    uint8_t  pursuit_dispatch_initial;
    uint8_t  pursuit_dispatch_tier;
    uint8_t  pursuit_idle_recruit;
    uint8_t  pursuit_stale_reassign;
    uint8_t  pursuit_quota_boost;
    uint8_t  pursuit_quota1;
    uint8_t  pursuit_quota2;
    uint8_t  pursuit_quota3;
    uint8_t  pursuit_quota4;
    uint8_t  pursuit_quota5;
    uint8_t  arrest_unblock_grapple;
    uint8_t  arrest_native_escort;
    uint32_t arrest_pair_wait_ms;
    uint32_t arrest_anim_cap_ms;
    float    arrest_start_dist;
    float    arrest_depart_speed;
    float    arrest_backup_spawn_distance;
    float    arrest_backup_drive_speed;
    uint8_t  pursuit_legacy_timing;
    uint8_t  pursuit_manual_dispatch;
    uint8_t  reserved_legacy[8];
    uint8_t  vcpd_ui_mode;
    uint32_t vcpd_startup_delay_ms;
    uint32_t vcpd_close_block_grace_ms;
    uint8_t  vcpd_block_controls;
    uint8_t  crime_one_circle;
    float    crime_skip_cop_radius;
    uint8_t  crime_attach_description;
    uint8_t  ai_melee_player;
    uint8_t  ai_melee_ignore_wanted;
    float    ai_melee_react_radius;
    uint8_t  ai_melee_foot_only;
    uint32_t ai_reissue_ms;
    uint8_t  gang_hold_radius;           /* 占点范围 5..30 米, 默认 20 */
    uint8_t  law_player_cordon_shield;   /* 旧玩家保护开关，默认 0，交由原生警务处理 */
    uint8_t  crime_blip_live;            /* 保留旧配置布局，不再允许追踪失视目标 */
    uint8_t  callout_mask;               /* bit per PeoCalloutFamily */
    uint32_t callout_min_sec;
    uint32_t callout_max_sec;
    uint8_t  pursuit_roadblock_enabled;  /* [PursuitDispatch] 1=为2星及以上逃逸NPC动态布设路障 */
    uint8_t  duty_wanted_music;          /* [callVCPD] 1=执勤时按主案通缉状态联动通缉音乐 */
} PeoConfig;

/* 宿主仅采样最后观察到的脚本阶段。阶段名不能代替故障栈。 */
enum PeoScriptStage {
    PEO_STAGE_IDLE, PEO_STAGE_HUD, PEO_STAGE_SNAPSHOT, PEO_STAGE_LAW,
    PEO_STAGE_WORLD, PEO_STAGE_PHONE, PEO_STAGE_GANG, PEO_STAGE_ARREST,
    PEO_STAGE_POLICE, PEO_STAGE_CALLOUTS, PEO_STAGE_CRIME, PEO_STAGE_MAP,
    PEO_STAGE_PURSUIT, PEO_STAGE_STATUS, PEO_STAGE_SHUTDOWN,
    PEO_STAGE_CONTACTS, PEO_STAGE_TRAFFIC, PEO_STAGE_WITNESS, PEO_STAGE_REPORT,
    PEO_STAGE_WITNESS_SCAN, PEO_STAGE_WITNESS_CHECK, PEO_STAGE_WITNESS_CASE,
    PEO_STAGE_INTERCEPT, PEO_STAGE_WITNESS_PICK, PEO_STAGE_WITNESS_LOS,
    PEO_STAGE_WITNESS_SAFE, PEO_STAGE_OFFICER_REPORT, PEO_STAGE_WITNESS_DAMAGE,
    PEO_STAGE_WITNESS_NEARBY, PEO_STAGE_WITNESS_SPACE, PEO_STAGE_COP_LOS,
    PEO_STAGE_WITNESS_FACING, PEO_STAGE_FPV, PEO_STAGE_BODYCAM, PEO_STAGE_DUTY,
    PEO_STAGE_COUNT
};

/* 实时运行遥测（由驻留模块每 250ms 刷新，供宿主日志与网页 UI 展示） */
typedef struct PeoTelemetry {
    uint32_t tick_count;
    uint32_t game_time_ms;
    uint8_t  resident_alive;
    uint8_t  mission_suspended;
    uint8_t  player_wanted_level;
    uint8_t  scanner_override;           /* 0=自动, 1=强制开, 2=强制关 */
    uint8_t  scanner_active;
    uint8_t  arrest_patches_applied;     /* 已成功打上的 CTaskArrestPed 补丁数 (0..3) */
    uint8_t  selected_vcpd_stars;        /* 当前选中的报警星级 1..5 */
    uint8_t  phone_gfx_ready;            /* 游戏内 3D 手机 Scaleform 渲染就绪状态 */
    uint8_t  phone_app_open;             /* 游戏内 3D 手机 VCPD 应用是否已打开 */
    volatile uint8_t script_stage;       /* 复用对齐空隙，脚本切换模块时立即更新 */
    volatile uint16_t witness_slot_low;  /* 保留旧布局，v11 采样以完整槽位为准 */
    uint32_t active_blue_circles;
    uint32_t vcpd_active_anchors;
    uint32_t crime_reports_total;
    uint32_t ai_engaged_cops;
    uint32_t pursuit_active_count;
    uint32_t arrest_active_sessions;
    uint32_t gang_active_members;        /* 当前场上存活帮派打手数 */
    uint32_t gang_wave_current;          /* 当前滴滴打人波次 */
    uint32_t last_ped_pool_count;
    uint32_t last_cop_count;
    volatile uint32_t sample_actor;      /* 本次取证或警员提交的主对象槽位 */
    volatile uint32_t sample_other;      /* 当前核验的另一对象槽位，未知时为零 */
    char     last_status_msg[128];
    PeoPhoneState phone;                /* FruitBasket 只读状态，在确认命令前同步 */
    PeoRadioBatch radio;                /* Only media metadata, never audio samples. */
    uint32_t hud_ticket;                /* One requested sheet part, zero when idle. */
    uint8_t  duty_music_state;          /* enum PeoDutyMusicState: 0=OFF,1=LOW,2=HIGH,3=SEARCH */
    uint8_t  duty_music_stars;          /* 当前执勤主案对应通缉星级 (0..5) */
} PeoTelemetry;

/* 环形日志缓冲（游戏内零文件 IO，直接由宿主周期刷盘到 /data/peo/resident.log） */
#define PEO_LOG_RING_SIZE   16384U

typedef struct PeoControlPage {
    uint32_t     magic;                  /* PEO_CTRL_MAGIC */
    uint32_t     version;                /* PEO_CTRL_VERSION */
    uint64_t     resident_base;          /* 0x9300400000 */
    uint64_t     resident_entry;         /* peo_on_script_tick 绝对地址 */
    uint64_t     gfx_entry;              /* peo_on_gfx_acquire 绝对地址 */
    uint64_t     trampoline_va;          /* 0x20000 */
    volatile uint32_t shutdown_req;      /* 宿主请求卸载 */
    volatile uint32_t cmd_seq;           /* 命令序列号（宿主递增） */
    volatile uint32_t cmd_ack;           /* 驻留确认号 */
    uint32_t     cmd_type;               /* enum PeoCmdType */
    int32_t      cmd_arg0;
    int32_t      cmd_arg1;
    uint32_t     cmd_reserved;         /* v13 保留位，始终为 0。 */
    uint64_t     pad_entry;              /* peo_on_pad_read_state 绝对地址 */
    uint64_t     orig_pad_read_state;    /* 原始 scePadReadState 地址（链式转发） */
    uint64_t     inc_threat_entry;       /* peo_on_raise_threat_state 绝对地址 */
    uint64_t     c4a_threat_entry;       /* peo_on_c4a_raise_threat 绝对地址 */

    uint32_t     script_cleanup_done;
    uint32_t     gfx_cleanup_done;
    uint32_t     cmd_rejected;
    uint32_t     expired_phone_seq;     /* 手机确认超时，尚未消费时丢弃本序号 */
    uint32_t     threat_hooks_ready;
    uint32_t     startup_complete;
    uint32_t     camera_native_input;   /* FruitBasket 持有手柄时，镜头走游戏输入 */
    PeoConfig    cfg;
    PeoTelemetry tel;
    PeoDutyCareer career; /* 宿主读入。游戏线程只维护本地职业数据。 */

    /* 环形日志 */
    volatile uint32_t log_write_pos;
    volatile uint32_t log_read_pos;
    char         log_ring[PEO_LOG_RING_SIZE];
    PeoHudUpdate hud;
    uint32_t captions_end;
} PeoControlPage;

_Static_assert(sizeof(PeoControlPage) <= 0x00010000U, "PeoControlPage exceeds 64KB");

static inline void peo_config_set_defaults(PeoConfig *c) {
    uint8_t *p = (uint8_t *)c;
    for (uint32_t i = 0; i < (uint32_t)sizeof(*c); ++i) p[i] = 0;

    c->vcpd_enabled            = 1;
    c->vcpd_initial_level      = 2;
    c->vcpd_dispatch_mode      = 1;
    c->vcpd_scanner_audio      = 1; /* 自动模式按警情联动游戏自带的调度电台 */
    c->vcpd_gamepad_shortcuts  = 0;
    c->vcpd_phone_app_enabled  = 1;
    c->fruitbasket_enabled     = 1;
    c->vcpd_fake_call_enabled  = 1;
    c->vcpd_max_reinforce      = 255;
    c->vcpd_crime_index        = 1; /* 默认: 谋杀未遂/枪击 */
    c->vcpd_anchor_z_offset    = -8.0f;

    c->gang_enabled            = 1;
    c->gang_wave_size          = 3;
    c->gang_max_reinforce      = 5;
    c->gang_weapon_tier        = 9;
    c->gang_vehicle_style      = 0;
    c->gang_faction            = 0;
    c->gang_air_support        = 0;

    c->crime_enabled           = 1;
    c->crime_fallback_report   = 1;
    c->crime_report_shooting   = 1;
    c->crime_report_melee      = 1;
    c->crime_report_carjack    = 1;
    c->crime_report_hit_and_run= 1;
    c->crime_report_gang_members = 1;
    c->crime_stars_shooting    = 3;
    c->crime_stars_melee       = 1;
    c->crime_wanted_blip_enabled = 1;
    c->crime_cop_spot_assist   = 1;
    c->crime_tick_ms           = 100;
    c->crime_post_circle_cd_ms = 15000;
    c->crime_melee_confirm_ms  = 800;
    c->crime_blip_flash_ms     = 350;
    c->crime_blip_lost_grace_ms= 1500;
    c->crime_witness_radius    = 45.0f;
    c->crime_gun_witness_radius= 70.0f;
    c->crime_blip_radius       = 22.5f;
    c->crime_cop_spot_radius   = 25.0f;

    c->ai_enabled              = 1;
    c->ai_fix_blue_shooters    = 1;
    c->ai_only_in_blue_circle  = 1;
    c->ai_fix_cop_direct_witness = 1;
    c->ai_cop_attack_create_bc = 1;
    c->ai_combat_mode          = 0;
    c->ai_override_combat_info = 1;
    c->ai_cop_attack_melee_stars = 1;
    c->ai_cop_attack_gun_stars = 3;
    c->ai_max_engaged_cops     = 16;
    c->ai_hideout_cop_conflict = 1;
    c->ai_react_radius         = 85.0f;
    c->ai_disengage_radius     = 130.0f;
    c->ai_melee_witness_radius = 25.0f;
    c->ai_gun_witness_radius   = 55.0f;
    c->ai_threat_memory_ms     = 15000;

    c->crime_group_radius      = 40.f;
    c->pursuit_response_mode   = 4; /* PEO_RESPONSE_ASSISTED */
    c->pursuit_enabled         = 1;
    c->pursuit_require_fleeing = 1;
    c->pursuit_min_stars       = 1;
    c->pursuit_escape_task     = 1;
    c->law_last_seen_search    = 1;
    c->law_dynamic_backup      = 1;
    c->pursuit_tick_ms         = 250;
    c->pursuit_star3_ms        = 60000;
    c->pursuit_star4_ms        = 180000;
    c->pursuit_star5_ms        = 300000;
    c->pursuit_disp_min_sec    = 5;
    c->pursuit_disp_max_sec    = 30;
    c->pursuit_flee_speed_min  = 1.5f;

    c->arrest_enabled          = 1;
    c->arrest_max_concurrent   = 2;
    c->arrest_ignore_when_wanted = 1;
    c->arrest_patch_is_local   = 1;
    c->arrest_nonlethal_force  = 1;
    c->arrest_call_backup_veh  = 1;
    c->arrest_cop_detect_radius= 3.5f;
    c->arrest_search_cruiser_r = 55.0f;
    c->arrest_nonlethal_radius = 80.0f;
    c->arrest_standoff_ms      = 2500;
    c->arrest_timeout_ms       = 14000;

    c->mission_guard_enabled   = 1;
    c->debug_log               = 1;
    c->mission_resume_delay_ms = 2000;
    c->ai_melee_player = 1;
    c->ai_melee_ignore_wanted = 1;
    c->ai_melee_react_radius = 30.0f;
    c->ai_melee_foot_only = 0;
    c->ai_reissue_ms = 1200;
    c->crime_attach_description = 1;
    c->crime_one_circle = 0;
    c->crime_skip_cop_radius = 7.0f;
    c->vcpd_ui_mode = 1;
    c->vcpd_startup_delay_ms = 0;
    c->vcpd_close_block_grace_ms = 220;
    c->vcpd_block_controls = 1;
    c->pursuit_manual_dispatch = 0;
    c->vcpd_scanner_mode = 0;
    c->crime_report_armed = 0;
    c->crime_stars_carjack = 2;
    c->crime_require_los = 1;
    c->crime_max_tracked = 16;
    c->crime_when_wanted = 1;
    c->crime_notify = 1;
    c->crime_notify_detail = 0;
    c->crime_fallback_ms = 4000;
    c->crime_retry_ms = 30000;
    c->crime_notify_cd_ms = 5000;
    c->crime_melee_range = 6.0f;
    c->pursuit_step12_sec = 45;
    c->pursuit_step23_sec = 100;
    c->pursuit_step34_sec = 120;
    c->pursuit_step45_sec = 150;
    c->pursuit_max_requests = 0;
    c->pursuit_escape_reissue_ms = 0;
    c->pursuit_escape_speed = 0.0f;
    c->pursuit_dispatch_initial = 1;
    c->pursuit_dispatch_tier = 1;
    c->pursuit_idle_recruit = 1;
    c->pursuit_stale_reassign = 1;
    c->pursuit_quota_boost = 1;
    c->pursuit_quota1 = 4;
    c->pursuit_quota2 = 6;
    c->pursuit_quota3 = 8;
    c->pursuit_quota4 = 10;
    c->pursuit_quota5 = 12;
    c->arrest_unblock_grapple = 1;
    c->arrest_native_escort = 1;
    c->arrest_pair_wait_ms = 2200;
    c->arrest_anim_cap_ms = 6000;
    c->arrest_start_dist = 1.55f;
    c->arrest_depart_speed = 14.0f;
    c->arrest_backup_spawn_distance = 65.0f;
    c->arrest_backup_drive_speed = 15.0f;
    c->gang_hold_radius = 20;
    c->law_player_cordon_shield = 0;
    c->crime_blip_live = 0;
    c->callout_mask = 15;
    c->callout_min_sec = 75;
    c->callout_max_sec = 150;
    c->pursuit_roadblock_enabled = 1;
    c->duty_wanted_music = 1;
}
