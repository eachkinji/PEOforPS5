#pragma once
#include "game_api.h"

/* 仅观察，不派警、不写位置、不改变任务。先采样，自动补援前再查询；
 * 手动呼援可跳过 allow。只有已执行的额外请求才调用 requested。 */
void patrol_progress_reset(void);
void patrol_progress_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg);
/* 只读最近一次匹配的巡逻采样。原生 LAW 号 0 有效，-1 表示未知。 */
int32_t patrol_progress_native_case(const PeoFrameCtx *ctx, const PeoPedSnap *p);
int  patrol_progress_allow(const PeoFrameCtx *ctx, const PeoPedSnap *p);
void patrol_progress_requested(const PeoFrameCtx *ctx, const PeoPedSnap *p);
