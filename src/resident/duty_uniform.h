#pragma once
#include "game_api.h"

enum DutyDress {
    DRESS_PLAIN, DRESS_LOADING, DRESS_WORN, DRESS_FAILED, DRESS_RESTORE, DRESS_RETRY
};

void duty_uniform_begin(const PeoFrameCtx *ctx, int agency, int uniform);
void duty_uniform_tick(const PeoFrameCtx *ctx);
void duty_uniform_end(const PeoFrameCtx *ctx);
int duty_uniform_state(void);
