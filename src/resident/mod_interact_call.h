/* AI爽窥 直瞄高亮选人与贴耳拨号派发。 */
#pragma once
#include "game_api.h"

void    mod_interact_call_init(void);
void    mod_interact_invalidate(void); /* 立即作废输入、通话和订单，仅暂存同一角色恢复时所需的清理信息 */
void    mod_interact_call_tick(const PeoFrameCtx *ctx);
void    mod_interact_call_shutdown(const PeoFrameCtx *ctx);

void    mod_interact_cancel_pending(const PeoFrameCtx *ctx, int gang);
int32_t mod_interact_gang_order_id(void);
int     mod_interact_is_calling(void);
int     mod_interact_valid_target(const PeoFrameCtx *ctx, PeoEntityRef target_ref);

/* 手机应用可在通话开始后标记当前应用正在使用的手机。 */
void    mod_interact_app_handset(const PeoFrameCtx *ctx);
int     mod_interact_begin_fake_police(const PeoFrameCtx *ctx, PeoEntityRef target_ref, uint8_t stars, uint16_t crime_idx);
int     mod_interact_begin_vcpd_call(const PeoFrameCtx *ctx, uint8_t stars, uint16_t crime_idx, uint8_t dispatch_mode);
int     mod_interact_begin_gang_call(const PeoFrameCtx *ctx, PeoEntityRef target_ref);
int     mod_interact_begin_gang_kidnap(const PeoFrameCtx *ctx, PeoEntityRef target_ref);
int     mod_interact_begin_gang_hold(const PeoFrameCtx *ctx, PeoEntityRef target_ref, PeoVec3 center);
