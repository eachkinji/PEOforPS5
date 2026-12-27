#pragma once
#include "game_api.h"

/* 仅观察，不派警、不写位置、不改变任务。先采样，自动补援前再查询；
 * 手动呼援可跳过 allow。只有已执行的额外请求才调用 requested。 */
void patrol_progress_reset(void);
void patrol_progress_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg);
int  patrol_progress_allow(const PeoFrameCtx *ctx, const PeoPedSnap *p);
void patrol_progress_requested(const PeoFrameCtx *ctx, const PeoPedSnap *p);
