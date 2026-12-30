/*
 * 原生 2D HUD 图集渲染模块（Gallery 自定义透明 BC7 图集 + 每帧无闪烁精灵绘制）
 * 负责绘制：
 * 1. AI爽窥 固定人物扫描准星（瞄准态 / 按住 R1 分析进度 / 分析完成锁定态）
 * 2. 滴滴打人通话时右下角固定接电话/通话中标识（药丸底板 + 听筒 + 声波，颜色标记状态）
 * 3. Radio 警情卡、语音字幕和媒体信息
 * 4. FPV 飞行取景准星及相对距离和高度
 * 5. 警员、警车和直升机共用的记录仪时钟、设备编号、单位警徽、频道状态和光学效果
 */
#pragma once
#include <stdint.h>
#include "officer_status.h"
#include "peo_phone.h"
#include "peo_radio.h"
#include "world_clock.h"

typedef enum PeoHudScanState {
    PEO_HUD_SCAN_NONE = 0,
    PEO_HUD_SCAN_DETECTED,
    PEO_HUD_SCAN_ANALYZING,
    PEO_HUD_SCAN_SELECTED
} PeoHudScanState;

typedef enum PeoHudCallState {
    PEO_HUD_CALL_NONE = 0,
    PEO_HUD_CALL_DIALING,
    PEO_HUD_CALL_JASON,
    PEO_HUD_CALL_GANG,
    PEO_HUD_CALL_PAUSE,
    PEO_HUD_CALL_HANGUP
} PeoHudCallState;

/* 保持日志中的活动镜头值，旧版的 1、2 不再触发任何绘制。 */
typedef enum PeoHudFpvState {
    PEO_HUD_FPV_NONE = 0,
    PEO_HUD_FPV_FLIGHT = 3
} PeoHudFpvState;

typedef enum PeoHudBodycamState {
    PEO_HUD_BODYCAM_NONE = 0,
    PEO_HUD_BODYCAM_ACTIVE = 3
} PeoHudBodycamState;

void mod_hud_gfx_init(void);
void mod_hud_gfx_invalidate(void); /* 读档/切场景期间清空本地状态，不触碰旧指针 */
void mod_hud_gfx_shutdown(void);   /* 退出或卸载时按 owntex 路径归还 Gallery 纹理槽 */

/* 世界稳定就绪并有可见内容后才按需提交一次图集 */
void mod_hud_gfx_set_scan(PeoHudScanState state, float progress, uint8_t color_mode);
void mod_hud_gfx_set_call(PeoHudCallState state, uint32_t phase_elapsed_ms);
void mod_hud_gfx_set_fpv(unsigned mode, unsigned distance_m, int height_m);
typedef enum PeoHudFeed {
    PEO_HUD_FEED_BODY = 0,
    PEO_HUD_FEED_DASH,
    PEO_HUD_FEED_AIR
} PeoHudFeed;

typedef struct PeoBodycamInfo {
    PeoWorldClock clock;
    uint64_t model; /* Verified officer model for the agency badge, or 0. */
    OfficerStatus status;
    uint8_t speaking, chinese, mount, effects, feed;
    unsigned speed_kmh, zoom_x10;
} PeoBodycamInfo;

/* source_id 为当前警员或载具的本机槽号。index 为同类频道中从 1 开始的序号。 */
void mod_hud_gfx_set_bodycam(unsigned mode, unsigned source_id, unsigned index, unsigned count,
                             unsigned elapsed_s, int in_vehicle, PeoBodycamInfo info);
void mod_hud_gfx_set_duty(const PeoPhoneState *phone);
void mod_hud_gfx_set_duty_takeover(int switching, uint32_t officer_seq);
/* Copies the displayed glyphs on update. NULL clears both caption areas. */
void mod_hud_radio_update(const PeoRadioFrame *frame);
void mod_hud_radio_intel(const PeoRadioFrame *frame, uint32_t now);
void mod_hud_radio_pause(void);
void mod_hud_radio_case(const PeoRadioCase *snapshot, uint32_t now);
int  mod_hud_gfx_is_active(void);

/* 每游戏帧在镜头更新后调用（内部按时间戳去重，非活跃时零绘制开销） */
void mod_hud_gfx_draw_frame(uint32_t now_ms);
