/*
 * 原厂电话音效（Phone_SoundSet_Default）与双人原版语音调度模块
 * 只调用游戏原版语音引擎发声，不生成任何自拟台词字幕。
 */
#pragma once
#include "game_api.h"

#define PEO_SB_PHONE_DEFAULT    0x028C8633U /* Phone_SoundSet_Default */
#define PEO_SFX_NOTIFICATION    0x175D347AU /* notification */
#define PEO_SFX_PHONE_RING      0xE078DA14U /* phone_default_ring */
#define PEO_SFX_HANG_UP         0xC45824E7U /* hang_up */

void mod_phone_audio_init(void);
void mod_phone_audio_invalidate(void); /* 读档/世界失效时仅重置本地句柄 */
void mod_phone_audio_tick(uint32_t now_ms);
void mod_phone_audio_shutdown(void);

int  mod_phone_audio_play_sfx(uint32_t sound_hash, uint32_t now_ms);
int  mod_phone_audio_start_ring(uint32_t now_ms);
void mod_phone_audio_stop_ring(void);
void mod_phone_audio_stop_all(void);

/* 播放主角（杰森/露西亚）原版语音：line_index 0=开场招呼，1=确认托付 */
int  mod_phone_audio_play_jason_line(const PeoFrameCtx *ctx, int line_index);
/* 播放对方帮派听筒原版语音：line_index 0=接单应答，1=狠话/收尾 */
int  mod_phone_audio_play_gang_line(const PeoFrameCtx *ctx, uint32_t gang_voice, int line_index);
