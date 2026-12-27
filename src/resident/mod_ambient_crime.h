/* 随机街头事件只选择演员。报案、派警与执法仍由原有模块决定。 */
#pragma once
#include "game_api.h"

void mod_ambient_crime_reset(void);
void mod_ambient_crime_tick(const PeoFrameCtx *ctx);
int  mod_ambient_crime_status(void);
