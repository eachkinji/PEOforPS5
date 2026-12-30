/*
 * PS5 GTA VI 底层引擎数据访问、ECS 法律组件操作与 Native 封装层
 */
#pragma once
#include <stdint.h>
#include "crt_mini.h"
#include "world_clock.h"

#define PEO_MAX_SCANNED_PEDS    160
#define PEO_CAMERA_RANGE        85.f
#define PEO_MAX_SCANNED_VEHS    64
#define PEO_MAX_GANG_SLOTS      144
#define PEO_INCIDENT_NONE       0x1FFFFU

/* 常用犯罪哈希（JOAAT，经 PS5 运行态 CrimeDescriptorManager 实测核验） */
#define PEO_CRIME_ASSAULT_MELEE     0x5098CC5AU /* CRIME_UNARMED_ASSAULT */
#define PEO_CRIME_ASSAULT_ARMED     0x0BADC882U /* CRIME_ASSAULT */
#define PEO_CRIME_CARJACK          0x6B981F4CU /* CRIME_JACK_VEHICLE */
#define PEO_CRIME_HIT_AND_RUN      0xFF0A3CC4U /* CRIME_HIT_AND_RUN */
#define PEO_CRIME_HIT_AND_RUN_COP  0x064814AFU /* CRIME_HIT_AND_RUN_LAW */
#define PEO_CRIME_DISCHARGE_GUN     0x123B539FU /* CRIME_ATTEMPTED_MURDER */
#define PEO_CRIME_ASSAULT_DEADLY    0x123B539FU /* CRIME_ATTEMPTED_MURDER */
#define PEO_CRIME_COP_ASSAULT       0x1D8A80B3U /* CRIME_UNARMED_ASSAULT_LAW */
#define PEO_CRIME_COP_DEADLY        0x201B821EU /* CRIME_ATTEMPTED_MURDER_LAW */

/* Blip 样式与红蓝闪烁修饰符哈希（经原版 NpcCrimeReport.asi 0x3BCB9AFAE / 0x3BCB93A3E 实测） */
#define PEO_BLIP_STYLE_RADIUS       0x10A213F3U /* 原模组 NpcCrimeReport.ini 的无中心点区域样式 */
#define PEO_BLIP_MOD_BLUE           0x6414AA9AU /* BLIP_MODIFIER_FRIENDLY */
#define PEO_BLIP_MOD_RED            0x382616F3U /* BLIP_MODIFIER_ENEMY */
#define PEO_BLIP_MOD_YELLOW         0xE80A86F4U /* BLIP_MODIFIER_OBJECTIVE 金黄色 */

/* 原版 ArrestNPC.asi / PoliceAiFix.asi 实测战斗风格与通缉战斗信息哈希 */
#define PEO_COMBAT_STYLE_NONLETHAL  0x17530809U
#define PEO_COMBAT_MOD_NONLETHAL_1  0xCCB0F9C3U
#define PEO_COMBAT_MOD_NONLETHAL_2  0x11B9829BU
#define PEO_COMBAT_INFO_NONLETHAL   0xD09FF217U /* LAW::_SET_WANTED_AI_COMBAT_INFO 非致命/无枪 */
#define PEO_COMBAT_INFO_LETHAL      0x11CA4541U /* LAW::_SET_WANTED_AI_COMBAT_INFO 持枪武装 */
#define PEO_PED_COMBAT_INFO_COP     0xC91D8B07U /* PED::_SET_PED_COMBAT_INFO 警员致命交战 */

/* 原版标准平民关系组哈希 */
#define PEO_REL_CIVMALE             0x02B8FA80U
#define PEO_REL_CIVFEMALE           0x47033600U
#define PEO_REL_PLAYER              0x6F0783F5U

/* 每帧扫描出的 Ped 精简快照，供 5 个模块共享，避免重复遍历池 */
typedef struct PeoPedSnap {
    void        *ptr;
    PeoEntityRef ref;
    uint32_t     slot;
    PeoVec3      pos;
    uint8_t      is_player;
    uint8_t      is_partner;
    uint8_t      is_cop;
    uint8_t      is_dead;
    uint8_t      in_vehicle;
    uint8_t      wanted_level;
    uint8_t      is_cuffed;
    uint8_t      is_being_arrested;
    uint32_t     incident_id;
    int32_t      wanted_score;
} PeoPedSnap;

/* 每帧共享帧上下文（由 entry.c 统一刷新一次，传递给 5 大模块） */
typedef struct PeoFrameCtx {
    uint32_t     now_ms;
    void        *player_ptr;
    PeoEntityRef player_ref;
    PeoEntityRef partner_ref;
    PeoVec3      player_pos;
    uint8_t      player_valid;
    uint8_t      player_wanted_level;
    uint8_t      mission_suspended;
    uint8_t      player_on_duty;         /* 当轮玩家警员身份，绝不作为 AI 警员分配 */
    uint8_t      duty_agency;
    uint8_t      duty_handoff;           /* 本帧刚完成执勤接管/阵亡换警，各模块无缝续接案件不清空 */
    uint8_t      duty_switching;         /* 高空角色切换镜头播放中 */
    uint8_t      duty_takeover_active;   /* 当前操控的是接管的真实警员 */
    uint32_t     active_incidents;
    int          ped_count;
    int          cop_count;
    PeoPedSnap   peds[PEO_MAX_SCANNED_PEDS];
    /* 仅供本帧相机选人。补齐警务名单外的屏幕目标，不参与自动派警、报案和交战。 */
    const PeoPedSnap *camera_extra;
    int          camera_extra_count;
    /* 自由漫游中其他脚本的警员只参与目击和本人袭击取证，不列入派警和主动选敌。 */
    const PeoPedSnap *witness_cops;
    int          witness_cop_count;
    /* 只读警员中的阵亡者仅供执法记录仪切换，绝不投递给目击和接敌逻辑。 */
    const PeoPedSnap *fallen_cops;
    int          fallen_cop_count;
    PeoEntityRef duty_threat, duty_car, duty_buddy; /* player duty only, not autonomous units */
} PeoFrameCtx;

/* 全局共享逮捕会话协调（供 PoliceAiFix / PursuitDispatch / ArrestNPC 互通） */
#define PEO_MAX_ARREST_SLOTS 4
typedef struct PeoSharedArrestSlot {
    uint8_t      active;
    uint8_t      cuffed;
    uint8_t      in_cruiser;
    uint8_t      _pad;
    uint32_t     suspect_slot;
    uint32_t     cop_slot;
    PeoEntityRef suspect_ref;
    PeoEntityRef cop_ref;
    uint32_t     transport_driver_slot, transport_partner_slot;
    /* 只有已核实的原生拘捕转押送才能使用二星接应通道。 */
    uint32_t     escort_incident;
    uint8_t      native_escort_stars;
} PeoSharedArrestSlot;

extern PeoSharedArrestSlot g_peo_shared_arrests[PEO_MAX_ARREST_SLOTS];

int peo_is_suspect_in_arrest_session(uint32_t suspect_slot);
int peo_is_cop_in_arrest_session(uint32_t cop_slot);

/* 共享虚拟锚点注册表（防止其他模块把 callVCPD 的隐身锚点当作普通犯罪 NPC） */
#define PEO_MAX_ANCHORS 4
int  peo_is_virtual_anchor_slot(uint32_t slot);
void peo_register_virtual_anchor_slot(uint32_t slot);
void peo_unregister_virtual_anchor_slot(uint32_t slot);

/* ==================== 基础全局读取与任务保护 ==================== */
uint32_t     peo_game_time_ms(void);
void        *peo_get_local_player_ptr(void);
void        *peo_resolve_entity_ref(const PeoEntityRef *ref);
int          peo_build_entity_ref(void *entity, PeoEntityRef *out);
uint32_t     peo_entity_slot(void *entity);
/* 只核对当前快照身份。不得在持锁期间调用。 */
int          peo_ped_snapshot_current(const PeoPedSnap *p);
int          peo_is_local_player_slot(uint32_t slot);
int          peo_language_chinese(void);
int          peo_mission_guard_update(uint32_t now_ms);
int          peo_mission_active(void);
int          peo_ped_is_ambient(PeoEntityRef ref);

/* ==================== ECS 法律组件 (C4A / C40 / LawComp) ==================== */
void        *peo_get_law_comp(uint32_t slot);
void        *peo_get_c4a(uint32_t slot);
int          peo_has_c4a(uint32_t slot);
void        *peo_get_c40(uint32_t slot);
int          peo_has_c40(uint32_t slot);
int          peo_ped_is_cop_fast(void *ped, PeoEntityRef ref);
int          peo_c4a_can_arrest(void *c4a);
void        *peo_incident_resolve(uint32_t handle);
int          peo_incident_targets(uint32_t h, const void *ped);
int          peo_veh_seat_count(PeoEntityRef veh);
int          peo_ensure_npc_law_components(void *ped);

/* 组件可随出流或派警更换。仅用当前解析出的组件，不能靠同一槽号认领。 */
static inline int peo_c4a_owned_by(const void *component, const void *ped) {
    if (!component || !ped) return 0;
    uintptr_t owner = *(const uintptr_t *)((const uint8_t *)component + OFF_C4A_OWNER_PED);
    return (owner & ~(uintptr_t)15) == (uintptr_t)ped;
}
int32_t      peo_c4a_get_wanted_score(void *c4a);
int32_t      peo_c4a_get_wanted_level(void *c4a);
uint32_t     peo_c4a_get_incident_id(void *c4a);
uint32_t     peo_c4a_get_jurisdiction(void *c4a);
void         peo_c4a_set_can_arrest(void *c4a, int can_arrest);
void         peo_c4a_set_wanted_score(void *c4a, int32_t score);
int          peo_wanted_threshold(int stars);
void         peo_raise_wanted(void *ped, int stars);
void         peo_raise_wanted_report(void *ped, int stars, int police_witness);
void         peo_clear_wanted(void *ped, PeoEntityRef ref);
int          peo_clamp_incident_threat_nonlethal(uint32_t ped_slot);

/* 生成时记录全池占用，不受常规帧快照数量限制。 */
#define PEO_PED_POOL_LIMIT 4096U
typedef struct PeoAsyncPedSpawn {
    uint8_t  active;
    uint8_t  spawn_sent;
    uint8_t  separated_seats;
    uint8_t  tag;
    uint8_t  extra_u8;
    uint32_t start_ms;
    uint64_t model_key;
    uint32_t raw_handle; /* 仅供诊断的队列请求号 */
    uint32_t last_submit_ms;
    uint32_t queue_status;
    PeoVec3  pos;
    float    heading;
    PeoEntityRef owner;
    uintptr_t pool_base, pool_flags;
    uint32_t pool_count, pool_stride, pool_mask;
    uint8_t occupied[PEO_PED_POOL_LIMIT / 8U];
} PeoAsyncPedSpawn;

/* ==================== 世界对象池扫描与车辆查询 ==================== */
void         peo_frame_refresh(PeoFrameCtx *ctx);
int          peo_read_reported_ped(const PeoFrameCtx *ctx, PeoEntityRef ref, const void *expected_ped,
                                  uint32_t slot, PeoPedSnap *out);
uint32_t     peo_count_active_law_incidents(void);
int          peo_veh_is_police_ptr(void *veh, PeoEntityRef ref);
int          peo_find_police_vehicles(PeoVec3 center, float radius, PeoEntityRef *out, int capacity);

/* Read-only recorder discovery. Revalidate before use. No pointers across frames. */
enum { PEO_CAMERA_VEHICLES = 32 };
typedef struct PeoCameraVehicle {
    PeoEntityRef ref;
    uint64_t model;
    uint32_t slot;
    uint8_t air;
} PeoCameraVehicle;
int peo_camera_vehicles(PeoVec3 center, PeoCameraVehicle *out, int capacity);
int peo_camera_vehicle_current(const PeoCameraVehicle *v);
uint64_t     peo_pick_loaded_civilian_model(const PeoFrameCtx *ctx);
#define PEO_DUTY_BUDDY_TAG 7U
#define PEO_UNIFORM_TAG 8U
#define PEO_TAKEOVER_TAG 9U
void         peo_async_ped_cancel(PeoAsyncPedSpawn *req);
/* 1 受理，0 已有请求或全局冷却，-1 参数或世界状态无效 */
int          peo_async_ped_start(PeoAsyncPedSpawn *req, const PeoFrameCtx *ctx,
                                 uint64_t model_key, PeoVec3 pos, float heading,
                                 uint8_t tag, uint8_t extra_u8);
/* 返回值：0=等待中，1=成功认领到新 Ped，-1=超时或失败 */
int          peo_async_ped_poll(PeoAsyncPedSpawn *req, const PeoFrameCtx *ctx,
                                PeoEntityRef *out_ref, void **out_ptr);

/* ==================== 犯罪上报、派警、电台、HUD 与按键 ==================== */
void         peo_submit_report_crime(PeoEntityRef suspect, PeoVec3 pos, uint32_t crime_hash);
void         peo_create_dispatch_response(PeoEntityRef target, PeoVec3 pos, uint32_t jurisdiction);
void         peo_scanner_audio_apply(int active);
int          peo_hud_is_ready(void);
int          peo_hud_show_welcome(void);
void         peo_hud_show_text(const char *text);
int          peo_hud_try_notice(const char *text);

float        peo_pad_axis(uint32_t input_hash);
int          peo_pad_pressed(uint32_t input_hash);
int          peo_pad_just_pressed(uint32_t input_hash);
void         peo_pad_disable_action(uint32_t input_hash);
int          peo_ped_is_phone_active(PeoEntityRef ref);

/* 手机状态与 AI爽窥 直瞄接口，适用于游戏版本 01.002.001。 */
enum { PEO_PHONE_PHOTO = 13, PEO_PHONE_SELFIE = 14, PEO_PHONE_APP = 9 };

/* 原版主角语音与 SpeechParams 常量（经 PS5 01.002.001 反汇编与实测验证） */
#define PEO_VOICE_JASON                     0x257E5BACU
#define PEO_VOICE_LUCIA                     0x2FE5AF54U
#define PEO_SPEECH_PARAMS_FORCE             0xF85DD899U
#define PEO_SPEECH_PARAMS_FORCE_FRONTEND    0x8CCE3B6BU

int          peo_cell_cam_active(PeoEntityRef ped);
int          peo_ui_close_all(void);
int          peo_uiapp_is_running(uint32_t app_hash);
uint32_t     peo_hw_pad_buttons(void);
int          peo_hw_pad_primary(uint32_t *buttons);
int          peo_photo_project(PeoEntityRef ref, PeoVec3 point, float *x, float *y);
void         peo_ent_set_highlight(PeoEntityRef ref, int enable, float r, float g, float b, float a);

/* 原生 2D 精灵绘制（配合 Gallery 自定义纹理字典使用） */
void         peo_gfx_set_draw_order(int order);
void         peo_gfx_draw_sprite_uv(uint64_t dict_key, uint32_t tex_hash,
                                    float x, float y, float w, float h, float rot,
                                    int r, int g, int b, int a,
                                    float u1, float v1, float u2, float v2);

/* 原厂 SoundBank 音效接口（Phone_SoundSet_Default 等） */
int32_t      peo_audio_sb_create(uint32_t bank_hash, int flags);
int          peo_audio_sb_check_sound(int32_t bank_id, uint32_t sound_hash);
void         peo_audio_sb_cleanup(int32_t bank_id);
int32_t      peo_audio_sb_sound_create(int32_t bank_id, uint32_t sound_hash);
void         peo_audio_sb_sound_prepare(int32_t sound_id);
void         peo_audio_sb_sound_play(int32_t sound_id);
int          peo_audio_sb_sound_is_playing(int32_t sound_id);
void         peo_audio_sb_sound_stop(int32_t sound_id);
void         peo_audio_sb_sound_cleanup(int32_t sound_id);

/* 游戏原版动态通缉音乐接口（直连 PS5 01.002.001 g_MusicManager 区域通缉配乐表） */
enum PeoWantedMusicTier {
    PEO_WANTED_MUSIC_STOP   = 0, /* 停止/摆脱通缉配乐 (+0x24) */
    PEO_WANTED_MUSIC_SEARCH = 1, /* 警情调查/失视搜寻 (+0x28) */
    PEO_WANTED_MUSIC_STAR1  = 2, /* 1 星通缉追捕 (+0x2C) */
    PEO_WANTED_MUSIC_STAR2  = 3, /* 2 星通缉追捕 (+0x30) */
    PEO_WANTED_MUSIC_STAR3  = 4, /* 3 星通缉追捕 (+0x34) */
    PEO_WANTED_MUSIC_STAR4  = 5, /* 4 星通缉追捕 (+0x38) */
    PEO_WANTED_MUSIC_STAR5  = 6  /* 5 星通缉追捕 (+0x3C) */
};
int          peo_audio_music_is_playing(void);
int          peo_audio_wanted_music_play(uint8_t tier, int init_score);
int          peo_audio_wanted_music_stop(void);
void         peo_audio_wanted_music_invalidate(void);

/* 游戏原版语音引擎接口（无自拟字幕，触发游戏原版语音、口型与自带字幕） */
uint32_t     peo_speech_get_ped_voice_hash(void *ped_ptr);
void         peo_speech_set_voice_hash(PeoEntityRef ped, uint32_t voice_hash);
uint32_t     peo_speech_ensure_protagonist_voice(const PeoFrameCtx *ctx);
uint32_t     peo_speech_pick_gang_voice_hash(const PeoFrameCtx *ctx, PeoEntityRef target_ref);
int          peo_speech_play_ped_forced(void *ped_ptr, uint32_t context_hash, uint32_t params_hash);
int          peo_speech_play_ped_any(PeoEntityRef ped, const uint32_t *contexts, unsigned count);
int          peo_speech_play_remote_forced(PeoVec3 pos, uint32_t voice_hash,
                                           uint32_t context_hash, uint32_t params_hash);
int          peo_speech_is_ped_playing(PeoEntityRef ped);
uint32_t     peo_active_speech_context(PeoEntityRef ped);
void         peo_speech_stop_ped(PeoEntityRef ped);

int          peo_mobile_begin_call(PeoEntityRef ped);
void         peo_mobile_set_state(PeoEntityRef ped, int state);
int          peo_mobile_get_state(PeoEntityRef ped);
void         peo_mobile_destroy(PeoEntityRef ped);

/* ==================== 异步派车、道路节点与武器发放 ==================== */
enum PeoAsyncVehStage {
    VEH_LOAD_IDLE,
    VEH_LOAD_WAIT_MODEL,
    VEH_LOAD_WAIT_ENTITY,
    VEH_LOAD_DONE
};

typedef struct PeoAsyncVehLoad {
    uint64_t model_key;
    PeoVec3  pos;
    float    heading_rad;
    uint32_t stage_start_ms, last_req_ms, request_id;
    uint8_t  stage, submitted, busy, timed_out;
} PeoAsyncVehLoad;

int          peo_path_closest_veh_node(PeoVec3 in_pos, PeoVec3 *out_pos, float *out_heading);
void         peo_streaming_request_model_u64(uint64_t model_key);
int          peo_streaming_has_model_u64(uint64_t model_key);
void         peo_streaming_release_model_u64(uint64_t model_key);
/* 一个请求只对应一辆车。返回 1 才交付实体，0 等待，-1 失败。已提交时禁止补发同一请求。 */
void         peo_async_veh_start(PeoAsyncVehLoad *st, uint64_t model_key, PeoVec3 pos,
                                 float heading_rad, uint32_t now_ms);
int          peo_async_veh_poll(PeoAsyncVehLoad *st, uint32_t now_ms, PeoEntityRef *out_ref);
void         peo_async_veh_release(PeoAsyncVehLoad *st);
int          peo_veh_set_on_ground(PeoEntityRef veh);
void         peo_veh_set_no_longer_needed(PeoEntityRef veh);
void         peo_veh_delete(PeoEntityRef veh);

int          peo_model_is_ped(uint64_t key);
int          peo_ped_has_weapon(PeoEntityRef ped, uint32_t weapon_hash);
void         peo_weapon_select(PeoEntityRef ped, uint32_t weapon_hash);
void         peo_weapon_give_basic_loadout(PeoEntityRef ped);
int          peo_weapon_give_finite(PeoEntityRef ped, uint32_t weapon_hash, int ammo);
int          peo_weapon_give_to_ped(PeoEntityRef ped, uint32_t weapon_hash, int ammo);
void         peo_ped_set_accuracy(PeoEntityRef ped, int acc);
void         peo_ped_set_armour(PeoEntityRef ped, int armour);
void         peo_ped_set_combat_ability(PeoEntityRef ped, int level);
void         peo_ped_set_combat_range(PeoEntityRef ped, int range);
void         peo_ped_set_combat_movement(PeoEntityRef ped, int movement);
void         peo_task_leave_any_vehicle(PeoEntityRef ped, int delay_ms, int flags);
void         peo_task_veh_drive_to_dest(PeoEntityRef ped, PeoEntityRef veh, PeoVec3 dest, float speed, uint32_t style);
void         peo_task_gang_flight(PeoEntityRef pilot, PeoEntityRef heli, PeoVec3 pos);
void         peo_task_gang_air_fire(PeoEntityRef gunner, PeoEntityRef target, int alternate);
void         peo_veh_heli_ready(PeoEntityRef heli);
void         peo_task_veh_chase(PeoEntityRef ped, PeoEntityRef target);

/* 帮派成员槽位屏蔽检查（避免被 NpcCrimeReport/ArrestNPC 当作普通报警对象处理） */
int          peo_is_gang_member_slot(uint32_t slot);
void         peo_register_gang_member_slot(uint32_t slot);
void         peo_unregister_gang_member_slot(uint32_t slot);
void         peo_clear_all_gang_member_slots(void);

/* ==================== 高频 Native 强类型封装 ==================== */
int          peo_ent_exists(PeoEntityRef ref);
int          peo_ent_on_screen(PeoEntityRef ref);
int          peo_ent_is_dead(PeoEntityRef ref);
PeoVec3      peo_ent_coords(PeoEntityRef ref);
float        peo_ent_heading(PeoEntityRef ref);
float        peo_ent_speed(PeoEntityRef ref);
uint64_t     peo_ent_model(PeoEntityRef ref);
/* Snapshot of the current wearables, never pointers into a streamed look. */
typedef struct { uint64_t item_variant; uint32_t category; } PeoWearable;
int          peo_worn_items(PeoEntityRef ref, PeoWearable *items, unsigned capacity);
int32_t      peo_ent_interior(PeoEntityRef ref);
int          peo_ent_has_los(PeoEntityRef a, PeoEntityRef b);
int          peo_ent_damaged_by(PeoEntityRef victim, PeoEntityRef attacker);
void         peo_ent_clear_last_damage(PeoEntityRef ref);
void         peo_ent_set_coords(PeoEntityRef ref, PeoVec3 pos);
void         peo_ent_set_visible(PeoEntityRef ref, int visible);
void         peo_ent_set_invincible(PeoEntityRef ref, int inv);
void         peo_ent_set_collision(PeoEntityRef ref, int enable);
void         peo_ent_freeze(PeoEntityRef ref, int freeze);
void         peo_ent_set_mission(PeoEntityRef ref, int mission);
void         peo_ent_set_alpha(PeoEntityRef ref, int alpha);
void         peo_ent_delete(PeoEntityRef ref);

PeoEntityRef peo_player_ped_id(void);
PeoEntityRef peo_player_partner_ped(void);
int          peo_player_get_wanted(PeoEntityRef player_ref);
void         peo_player_set_wanted(PeoEntityRef player_ref, int stars);
void         peo_player_clear_wanted(PeoEntityRef player_ref);

int          peo_ped_is_human(PeoEntityRef ref);
int          peo_ped_is_shooting(PeoEntityRef ref);
int          peo_ped_is_jacking(PeoEntityRef ref);
int          peo_ped_is_in_melee(PeoEntityRef ref);
int          peo_ped_is_in_combat(PeoEntityRef ref);
int          peo_ped_in_combat_with(PeoEntityRef ped, PeoEntityRef target);
int          peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef ped);
int          peo_ped_is_getting_up(PeoEntityRef ped);
/* 同一帧先取失能采样。KO 或瘫倒不能证明施加了电击。 */
typedef enum PeoDownRecovery {
    PEO_RECOVERY_NONE, PEO_RECOVERY_STUN, PEO_RECOVERY_KO, PEO_RECOVERY_FALL
} PeoDownRecovery;
PeoDownRecovery peo_ped_down_recovery(const PeoFrameCtx *ctx, PeoEntityRef ped);
int          peo_ped_is_fleeing(PeoEntityRef ref);
int          peo_ped_is_ragdoll(PeoEntityRef ref);
int          peo_ped_is_stunned(PeoEntityRef ref);
int          peo_ped_was_knocked_out(PeoEntityRef ref);
int          peo_ped_is_fatally_injured(PeoEntityRef ref);
int          peo_ped_is_in_any_vehicle(PeoEntityRef ref);
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef ref);
PeoRadioTuning peo_car_radio(PeoEntityRef player);
PeoEntityRef peo_ped_get_melee_target(PeoEntityRef ref);
int          peo_ped_is_armed(PeoEntityRef ref, int flags);
int          peo_ped_is_cuffed(PeoEntityRef ref);
int          peo_ped_is_being_arrested(PeoEntityRef ref);
int          peo_ped_is_arresting_any(PeoEntityRef ref);
int          peo_ped_is_spotted_by_law(PeoEntityRef ref);
void         peo_ped_set_can_law_arrest(PeoEntityRef ref, int allow);
int          peo_ped_set_handcuffs(PeoEntityRef ref, int enable);
void         peo_ped_set_block_events(PeoEntityRef ref, int block);
void         peo_ped_set_keep_task(PeoEntityRef ref, int keep);
void         peo_ped_set_combat_attr(PeoEntityRef ref, int attr, int enable);
void         peo_ped_set_config_flag(PeoEntityRef ref, int flag, int enable);
void         peo_ped_set_flee_attr(PeoEntityRef ref, int attr, int enable);
void         peo_ped_set_combat_info(PeoEntityRef ref, uint32_t info_hash);
void         peo_ped_set_combat_style(PeoEntityRef ref, uint32_t style_hash, int priority, float duration);
void         peo_ped_clear_combat_style(PeoEntityRef ref, int priority);
void         peo_ped_set_combat_style_mod(PeoEntityRef ref, uint32_t mod_hash, float duration);
void         peo_ped_clear_combat_style_mod(PeoEntityRef ref, uint32_t mod_hash);
int32_t      peo_law_get_wanted_incident(PeoEntityRef ref);
/* expected < 0 表示首派尚无 LAW 编号。成功返回本次实际采用的编号，0 也有效。 */
int          peo_law_request_case_dispatch(PeoEntityRef ref, int32_t expected, int32_t *used_id);
int          peo_law_update_position(PeoEntityRef ref, PeoVec3 pos, int32_t expected);
void         peo_ped_set_wanted_ai_combat_info(PeoEntityRef ref, uint32_t info_hash);
void         peo_law_set_all_police_ignore_ped(PeoEntityRef ped, int ignore);
void         peo_law_suppress_reactions_to_ped(PeoEntityRef ped, int suppress);
void         peo_law_set_wanted_action_ignored(PeoEntityRef ped, int ignore);
void         peo_ped_set_rel_group_affects_wanted(uint32_t group_hash, int affects);
uint32_t     peo_ped_add_rel_group(const char *name);
void         peo_ped_set_rel_between(int rel, uint32_t g1, uint32_t g2);
int          peo_ped_get_rel_between_peds(PeoEntityRef a, PeoEntityRef b);
uint32_t     peo_ped_get_rel_group(PeoEntityRef ref);
uint32_t     peo_ped_get_default_rel_group(PeoEntityRef ref);
void         peo_ped_set_rel_group(PeoEntityRef ref, uint32_t group_hash);
void         peo_ped_register_target(PeoEntityRef ped, PeoEntityRef target);
void         peo_ped_set_into_vehicle(PeoEntityRef ped, PeoEntityRef veh, int seat);
void         peo_ped_set_driver_ability(PeoEntityRef ped, float v);
void         peo_ped_set_driver_aggr(PeoEntityRef ped, float v);
void         peo_ped_set_no_longer_needed(PeoEntityRef ref);

/* 预检不占名额。实际下令时由引擎封装再次检查，并按当前脚本阶段登记。 */
int          peo_task_can_issue(PeoEntityRef ped);
void         peo_task_release_crew(PeoEntityRef ped);
void         peo_task_clear(PeoEntityRef ped);
void         peo_task_clear_immediately(PeoEntityRef ped);
void         peo_task_combat_ped(PeoEntityRef ped, PeoEntityRef target);
void         peo_task_combat_hated(PeoEntityRef ped, float radius);
#define PEO_ARREST_STANDING_ACTION 0x5AC5EE48U
void         peo_ped_holster(PeoEntityRef ped);
int          peo_task_standing_arrest(PeoEntityRef cop, PeoEntityRef suspect);
PeoEntityRef peo_ped_grappler(PeoEntityRef ped);
uint32_t     peo_ped_grapple_action(PeoEntityRef ped);
void         peo_task_stand_still(PeoEntityRef ped, int duration_ms);
void         peo_task_gang_face(PeoEntityRef ped, PeoEntityRef other);
void         peo_task_gang_run_to(PeoEntityRef ped, PeoVec3 dest);
void         peo_task_respond_to(PeoEntityRef cop, PeoVec3 dest);
void         peo_task_go_to_entity(PeoEntityRef ped, PeoEntityRef target, int duration_ms, float dist, float speed);
void         peo_task_go_to_entity_aiming(PeoEntityRef ped, PeoEntityRef walk_ent, PeoEntityRef aim_ent, float speed, float radius);
void         peo_task_follow_entity_aiming(PeoEntityRef ped, PeoEntityRef follow_ent, PeoEntityRef aim_ent, int duration_ms, float radius, float speed);
void         peo_task_hands_up(PeoEntityRef ped, int duration_ms, PeoEntityRef face_ped);
void         peo_task_cuff_ped(PeoEntityRef ped);
void         peo_task_uncuff_ped(PeoEntityRef ped);
void         peo_task_force_shoot_at_entity(PeoEntityRef ped, PeoEntityRef target, int duration_ms);
void         peo_ped_set_vulnerable_to_execution(PeoEntityRef ped, int enable);
void         peo_task_enter_vehicle(PeoEntityRef ped, PeoEntityRef veh, int timeout_ms, int seat, float speed, int flag);
void         peo_task_veh_drive_wander(PeoEntityRef ped, PeoEntityRef veh, float speed, int style);
void         peo_task_veh_flee_coord(PeoEntityRef ped, PeoEntityRef veh, PeoVec3 from_pos, float speed);
void         peo_task_veh_temp_action(PeoEntityRef ped, PeoEntityRef veh, int action, int time_ms);
void         peo_task_knocked_out_duration(PeoEntityRef ped, int ms);
void         peo_task_wake_knocked_out(PeoEntityRef ped);
int          peo_task_request_getup(PeoEntityRef ped);

/* 原版脚本动画与实体附着封装（供双人拘捕场景与脱附清理使用） */
int          peo_anim_dict_ready(uint32_t dict_hash);
void         peo_anim_dict_remove(uint32_t dict_hash);
int          peo_anim_play(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash,
                           float from_phase, float rate, float blend_in, float blend_out,
                           uint32_t flags, int under);
int          peo_anim_is_playing(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash);
float        peo_anim_current_time(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash);
void         peo_anim_stop(PeoEntityRef ent, uint32_t dict_hash, uint32_t clip_hash);
void         peo_ent_attach_to_entity(PeoEntityRef child, PeoEntityRef parent, int bone,
                                      PeoVec3 offset, PeoVec3 rot_rad);
void         peo_ent_detach(PeoEntityRef ent);
int          peo_ent_is_attached(PeoEntityRef ent);
void         peo_ent_set_no_collision(PeoEntityRef a, PeoEntityRef b, int this_frame_only);
void         peo_ped_set_can_ragdoll(PeoEntityRef ped, int enable);

int          peo_veh_seat_free(PeoEntityRef veh, int seat);
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef veh, int seat);
void         peo_veh_set_doors_locked(PeoEntityRef veh, int state);
void         peo_veh_set_engine_on(PeoEntityRef veh, int on);
void         peo_veh_set_siren_ai(PeoEntityRef veh, int on);
void         peo_veh_halt(PeoEntityRef veh, float dist, int duration_sec);
void         peo_veh_stop_halt(PeoEntityRef veh);

int32_t      peo_blip_add_radius(uint32_t style_hash, PeoVec3 pos, float radius);
int          peo_blip_exists(int32_t blip);
PeoVec3      peo_blip_get_coords(int32_t blip);
int          peo_find_safehouse_pos(PeoVec3 ref_pos, PeoVec3 *out_pos);
void         peo_blip_set_coords(int32_t blip, PeoVec3 pos);
void         peo_blip_add_modifier(int32_t blip, uint32_t mod_hash);
void         peo_blip_remove_modifier(int32_t blip, uint32_t mod_hash);
void         peo_blip_remove(int32_t blip);

/* ==================== 真实警员接管、NPC 血量、绝对零通缉、高空切镜与追逐增强 ==================== */
void         peo_player_switch_start(PeoEntityRef from_ped, PeoEntityRef to_ped, uint32_t flags);
void         peo_player_switch_stop(void);
int          peo_player_switch_in_progress(void);
int          peo_player_switch_state(void);
void         peo_takeover_set_switch_guard(int active);
int          peo_find_real_officer_in_pool(const PeoFrameCtx *ctx, PeoVec3 anchor,
                                           PeoEntityRef orig_ref, PeoEntityRef dead_ref,
                                           uint32_t dead_slot, int prefer_agency,
                                           PeoEntityRef *out_ref, uint32_t *out_slot, PeoVec3 *out_pos);
int          peo_player_change_ped(PeoEntityRef ped, int keep_scripted_tasks);
int          peo_player_is_dead(void);
void         peo_ped_clear_walk_style(PeoEntityRef ped);
uint32_t     peo_ped_get_personality(PeoEntityRef ped);
void         peo_ped_set_personality(PeoEntityRef ped, uint32_t hash);
int          peo_ped_get_config_flag(PeoEntityRef ped, int flag);
uint32_t     peo_ped_get_brawling_style(PeoEntityRef ped);
void         peo_ped_set_brawling_style(PeoEntityRef ped, uint32_t hash);
uint32_t     peo_ped_get_interact_personality(PeoEntityRef ped);
void         peo_ped_set_interact_personality(PeoEntityRef ped, uint32_t hash);

int          peo_ent_get_health(PeoEntityRef ent);
void         peo_ent_set_health(PeoEntityRef ent, int hp);
void         peo_ent_set_max_health(PeoEntityRef ent, int max_hp);
int          peo_ped_get_max_health(PeoEntityRef ped);
void         peo_ped_set_max_health(PeoEntityRef ped, int max_hp);
void         peo_player_set_health_recharge_mult(float mult);
void         peo_ped_set_health_recharge_mult(PeoEntityRef ped, float mult);
void         peo_player_set_ai_defense_mult(float mult);
void         peo_player_set_defense_type_mult(int type, float mult);
void         peo_ped_set_to_player_weapon_dmg_mult(PeoEntityRef ped, float mult);

void         peo_player_set_police_ignore(PeoEntityRef ped, int ignore);
void         peo_player_set_max_wanted(int max_stars);
void         peo_player_suppress_crime_this_frame(PeoEntityRef ped);
void         peo_veh_set_influences_wanted(PeoEntityRef veh, int influences);

PeoVec3      peo_cam_gameplay_coord(void);
PeoVec3      peo_cam_gameplay_rot(void);
float        peo_cam_gameplay_fov(void);
int          peo_cam_create(PeoVec3 pos, PeoVec3 rot, float fov);
int          peo_cam_exists(int cam);
void         peo_cam_set_coord(int cam, PeoVec3 pos);
void         peo_cam_set_rot(int cam, PeoVec3 rot);
void         peo_cam_set_fov(int cam, float fov);
void         peo_cam_point_at_coord(int cam, PeoVec3 target);
void         peo_cam_point_at_entity(int cam, PeoEntityRef target, PeoVec3 offset);
void         peo_cam_set_active(int cam, int active);
void         peo_cam_set_active_with_interp(int cam_to, int cam_from, int duration_ms, int ease_loc, int ease_rot);
int          peo_cam_is_interpolating(int cam);
void         peo_cam_render_script(int render, int ease, int ease_ms);
void         peo_cam_stop_catch_up(float dist, int blend_type);
void         peo_cam_destroy(int cam);
void         peo_streaming_set_focus_pos(PeoVec3 pos, PeoVec3 vel);
void         peo_streaming_set_focus_entity(PeoEntityRef ent);

void         peo_task_set_chase_behavior(PeoEntityRef ped, int flag, int enable);
void         peo_task_set_chase_ideal_dist(PeoEntityRef ped, float dist);
void         peo_task_set_drive_cruise_speed(PeoEntityRef ped, float speed);
void         peo_task_set_drive_style(PeoEntityRef ped, uint32_t style);
void         peo_task_flee_coord(PeoEntityRef ped, PeoVec3 from_pos, int flee_type, int time_ms);
void         peo_task_flee_ped(PeoEntityRef ped, PeoEntityRef threat, int flee_type, int time_ms);
void         peo_veh_modify_top_speed(PeoEntityRef veh, float pct);
void         peo_veh_set_cheat_power(PeoEntityRef veh, float mult);
float        peo_veh_get_engine_health(PeoEntityRef veh);
