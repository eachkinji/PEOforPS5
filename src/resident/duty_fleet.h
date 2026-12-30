/* One shift owns at most one car and one officer. Phone state never carries handles. */
#pragma once
#include "game_api.h"

void duty_fleet_reset(const PeoFrameCtx *ctx);
/* Set once after signing in. Never triggers a load or changes a pending car. */
void duty_fleet_plan(const PeoFrameCtx *ctx, int car);
void duty_fleet_update(const PeoFrameCtx *ctx, int role, PeoEntityRef suspect);
void duty_fleet_refs(PeoFrameCtx *ctx);
void duty_fleet_adopt_or_request_partner(const PeoFrameCtx *ctx, int role);
int duty_fleet_command(const PeoFrameCtx *ctx, int field, int role);
int duty_fleet_car(void);
int duty_fleet_buddy(void);
int duty_fleet_equip(const PeoFrameCtx *ctx, int role);
int duty_fleet_buy(const PeoFrameCtx *ctx, int role);

/* Independent of the issued car and partner. No pointers retained across frames. */
void duty_backup_reset(const PeoFrameCtx *ctx);
void duty_backup_update(const PeoFrameCtx *ctx, PeoEntityRef subject);
int duty_backup_request(const PeoFrameCtx *ctx, int kind, PeoEntityRef subject);
int duty_backup_status(const PeoFrameCtx *ctx, int kind, PeoEntityRef subject);
