/*
 * 模块 8：滴滴打人（帮派驾车来袭灭口 + 多轮增援机制，个人通缉与成员身份核对）
 */
#pragma once
#include "game_api.h"
#include "peo_gang_phase.h"
#include "peo_gang_factions.h"

void     mod_gang_hit_init(void);
void     mod_gang_hit_tick(const PeoFrameCtx *ctx);
void     mod_gang_hit_shutdown(const PeoFrameCtx *ctx);

int32_t  mod_gang_hit_reserve_id(void);
int32_t  mod_gang_hit_order_id(void);
/* 只读身份凭据。正数为本人已确认的派系，0 表示无记录，-1 表示在册槽位核验失败。 */
int      mod_gang_hit_known_faction(const PeoPedSnap *p);
/* 绑架单使用的手铐不能作为警方押送的依据。 */
int      mod_gang_hit_is_kidnap_target(PeoEntityRef ref);
/* Pass the ID reserved at dial time, or zero for a direct order. */
int      mod_gang_hit_start(const PeoFrameCtx *ctx, PeoEntityRef target_ref, int32_t pending_id);
/* One immutable photo selection, one order and one shared reinforcement budget. */
int      mod_gang_hit_start_group(const PeoFrameCtx *ctx, const PeoEntityRef *refs, int count, int32_t pending_id);
/* 滴滴绑架：3 名帮派开 4 座车到达，举枪威慑、擒抱拷住、押进后排并锁门载走 */
int      mod_gang_hit_start_kidnap(const PeoFrameCtx *ctx, PeoEntityRef target_ref, int32_t pending_id);
/* 滴滴占点：围绕 center 50m 设置占点区域，全敌对清场巡逻，支持增援，仅手机撤退或增援打光结束 */
int      mod_gang_hit_start_hold(const PeoFrameCtx *ctx, PeoVec3 center, int32_t pending_id);
int      mod_gang_hit_is_hold_mode(void);
void     mod_gang_hit_cancel_all(const PeoFrameCtx *ctx);

uint32_t mod_gang_hit_active_members(void);
uint32_t mod_gang_hit_current_wave(void);
int      mod_gang_hit_is_active(void);
int      mod_gang_hit_phase(void); /* 后台分队状态 */
int      mod_gang_hit_order_phase(void); /* 手机前台的订单结果 */
int      mod_gang_hit_faction(void);
const char *mod_gang_hit_member_name(PeoEntityRef ref);
