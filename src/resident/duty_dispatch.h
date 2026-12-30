#pragma once
#include "game_api.h"

/* No actor handles cross the phone boundary. One serial space for genuine
 * cases and patrol assignments prevents an old tap matching a new job. */
int duty_next_token(void);
void duty_board_reset(const PeoFrameCtx *ctx);
void duty_board_start(uint32_t now);
int duty_station_near(PeoVec3 pos);
int duty_station_nearest_pos(PeoVec3 from, int skip_index, PeoVec3 *out_pos);
int duty_station_pin(const PeoFrameCtx *ctx);
int duty_direction(PeoVec3 here, PeoVec3 there);
void duty_board_location(const PeoFrameCtx *ctx, int32_t *v);
void duty_board_publish(const PeoFrameCtx *ctx, int32_t *v);
int duty_board_respond(const PeoFrameCtx *ctx, int token, int accept);
int duty_board_leave(const PeoFrameCtx *ctx, int token);
void duty_board_busy(const PeoFrameCtx *ctx);
void duty_board_idle(uint32_t now);
/* Unit availability only controls new invitations. It cannot close LAW cases. */
int duty_board_held(void);
int duty_board_hold(const PeoFrameCtx *ctx, int busy);
int duty_board_request(const PeoFrameCtx *ctx);
int duty_board_declined(int token);
void duty_career_taken(void);
void duty_career_result(int result);
int duty_suspended(uint32_t now);
int duty_board_active(void);
int duty_board_offered_actor(void);
int duty_board_take_auto_focus(void);
void duty_board_track(int row, int token, uint32_t serial);
void duty_career_review(int kind, int result, int verdict);
void duty_career_suspend(uint32_t now);
