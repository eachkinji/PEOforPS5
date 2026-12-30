/* 真实警员接管、原生角色切换镜头、安全屋下岗回位、NPC 等效生命值守护与阵亡自动续接 */
#pragma once
#include "game_api.h"

typedef enum DutyTakeoverStage {
    DT_IDLE = 0,
    DT_FINDING_REAL_COP,
    DT_NATIVE_SWITCH,
    DT_ACTIVE,
    DT_DYING_HOLD
} DutyTakeoverStage;

void         duty_takeover_reset(const PeoFrameCtx *ctx);
int          duty_takeover_begin_shift(const PeoFrameCtx *ctx, int agency, int role,
                                       PeoVec3 focus_hint, int has_focus_hint);
int          duty_takeover_begin_exit(const PeoFrameCtx *ctx);
void         duty_takeover_tick(PeoFrameCtx *ctx, PeoVec3 focus_hint, int has_focus_hint);

int          duty_takeover_active(void);
int          duty_takeover_switching(void);
int          duty_takeover_exiting(void);
int          duty_takeover_stage(void);
int          duty_takeover_take_handoff(void);
int          duty_takeover_take_started(void);
int          duty_takeover_take_respawned(void);
int          duty_takeover_take_exited(void);

PeoEntityRef duty_takeover_current_cop(void);
PeoEntityRef duty_takeover_origin_player(void);
PeoVec3      duty_takeover_target_pos(void);
int          duty_takeover_has_target_pos(void);
uint32_t     duty_takeover_officer_count(void);
int          duty_takeover_cop_health_cap(void);
