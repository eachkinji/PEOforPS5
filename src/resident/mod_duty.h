/* 执勤只占用玩家自己的关注状态，不接管警员或嫌犯的任务。 */
#pragma once
#include "game_api.h"

void mod_duty_reset(void);
void mod_duty_update(PeoFrameCtx *ctx);
void mod_duty_publish(const PeoFrameCtx *ctx, PeoPhoneState *out);
int  mod_duty_command(PeoFrameCtx *ctx, int field, int value);
