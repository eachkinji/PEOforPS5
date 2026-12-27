/*
 * 模块 4：PursuitDispatch（逃逸通缉 NPC 持续追踪、阶梯升星、随机间隔增援与逃逸驾驶）
 */
#pragma once
#include "game_api.h"

void     mod_pursuit_init(void);
void     mod_pursuit_tick(const PeoFrameCtx *ctx);
void     mod_pursuit_shutdown(const PeoFrameCtx *ctx);
int      mod_pursuit_spawn_test(const PeoFrameCtx *ctx);
uint32_t mod_pursuit_active_count(void);
/* 只读最近一次追捕扫描。实际拦截前仍须复核本帧的目击、身份和驾驶席。 */
int      mod_pursuit_tracking(PeoEntityRef ref, uint32_t incident);
