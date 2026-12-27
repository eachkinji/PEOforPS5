/*
 * 模块 2：PoliceAiFix（蓝圈反开枪 / 警察直击目击上报 / 袭警自动建蓝圈 / 接敌调度）
 */
#pragma once
#include "game_api.h"

void     mod_police_ai_init(void);
void     mod_police_ai_tick(const PeoFrameCtx *ctx);
void     mod_police_ai_shutdown(const PeoFrameCtx *ctx);
uint32_t mod_police_ai_engaged_count(void);
int      mod_police_ai_cop_engaged(PeoEntityRef cop);
int      mod_police_ai_engaged_with(PeoEntityRef cop, PeoEntityRef suspect);
int      mod_police_ai_responding(uint32_t cop_slot);
int      mod_police_ai_busy_elsewhere(PeoEntityRef cop, PeoEntityRef suspect);
