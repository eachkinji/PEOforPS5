/*
 * 原版双人逮捕动画场景模块（复用 GTA VI 本体逮捕剪辑与相对轨迹）
 * 支持站立四方向抓取上铐与倒地跪压上铐，供 AI 警员与执勤玩家共用。
 */
#pragma once
#include <stdint.h>
#include "game_api.h"

typedef enum ArrestSceneState {
    ARREST_SCENE_NONE = 0,     /* 无记录 */
    ARREST_SCENE_ACTIVE = 1,   /* 正在加载或播放双人动作 */
    ARREST_SCENE_DONE = 2,     /* 已到达上铐节点并完成收尾 */
    ARREST_SCENE_FALLBACK = 3  /* 动画未就绪或中断，调用方应走常规补铐或收尾 */
} ArrestSceneState;

void             arrest_scene_init(void);
void             arrest_scene_shutdown(void);
void             arrest_scene_tick(uint32_t now_ms);

/* 启动双人逮捕动作。is_player=1 表示逮捕者为执勤玩家，prone=1 表示嫌犯倒地。 */
int              arrest_scene_start(PeoEntityRef officer, PeoEntityRef suspect,
                                    int is_player, int prone, uint32_t now_ms);
ArrestSceneState arrest_scene_state(PeoEntityRef suspect);
int              arrest_scene_cuffs_applied(PeoEntityRef suspect);
int              arrest_scene_busy(PeoEntityRef ped);
void             arrest_scene_cancel(PeoEntityRef ped);
void             arrest_scene_consume(PeoEntityRef suspect);
