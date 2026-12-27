#pragma once
#include "game_api.h"

/* Shared FPV and bodycam phone session. Only the script thread owns a camera. */
void mod_fpv_tick(const PeoFrameCtx *ctx, uint32_t now_ms);
void mod_fpv_reset(void);
int mod_fpv_phone_request(const PeoFrameCtx *ctx, int bodycam, int options);
void mod_fpv_phone_publish(const PeoFrameCtx *ctx, PeoPhoneState *state);
int mod_fpv_active(void);
int mod_fpv_is_bodycam(void);
