#pragma once
#include "game_api.h"
#include "peo_ipc.h"

void pursuit_roadblock_init(void);
void pursuit_roadblock_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg);
void pursuit_roadblock_reset(const PeoFrameCtx *ctx);
int  pursuit_roadblock_active(void);
