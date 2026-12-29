/* 只管理调度电台的播放状态，不决定报案或派警能否受理。 */
#pragma once
#include "game_api.h"

/* Shared by the scanner and the player card's anonymous traffic guard. */
static inline int dispatch_radio_wanted_npc(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return p->ptr && p->slot && peo_ref_valid(p->ref) && !p->is_player && !p->is_partner &&
           !p->is_cop && !p->is_dead && !p->is_cuffed && !p->is_being_arrested &&
           p->wanted_level && p->wanted_level <= 5 && !peo_ref_equal(ctx->player_ref, p->ref) &&
           !peo_ref_equal(ctx->partner_ref, p->ref);
}

void dispatch_radio_init(void);
uint8_t dispatch_radio_mode(void);
void dispatch_radio_set_mode(uint8_t mode);

/* 通过所有受理检查后、发出原生请求前调用一次。重复派警和补交不续时。 */
void dispatch_radio_report(const PeoFrameCtx *ctx, int from_vcpd);
void dispatch_radio_player(const PeoFrameCtx *ctx);
void dispatch_radio_tick(const PeoFrameCtx *ctx, int has_anchor);
/* 由 VCPD 在撤回本次手动报警且已清理所有锚点之后调用。 */
void dispatch_radio_cancel_vcpd(const PeoFrameCtx *ctx);
void dispatch_radio_shutdown(void);
