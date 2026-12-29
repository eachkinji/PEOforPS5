/* Read-only shift identity. Never confer police powers from an outfit, a
 * model key or a relationship group. Only the duty state machine grants them. */
#pragma once
#include "game_api.h"
#include "bodycam_badges.h"

enum {
    DUTY_IDENT_UNKNOWN = 0, DUTY_IDENT_PLAIN = 1,
    DUTY_IDENT_MODEL = 2, DUTY_IDENT_NATIVE = 3,
    DUTY_IDENT_NO_BADGE = 16, DUTY_IDENT_INTERVAL = 750
};

typedef struct DutyIdentity {
    PeoEntityRef owner;
    const void *actor;
    uint64_t model;
    uint32_t slot, sampled;
    uint8_t status, badge;
} DutyIdentity;

static inline int duty_identity_end(DutyIdentity *unit) {
    if (unit) *unit = (DutyIdentity){.badge=DUTY_IDENT_NO_BADGE};
    return 0;
}

static inline int duty_identity_same(const DutyIdentity *unit, const PeoFrameCtx *ctx) {
    return unit && ctx && ctx->player_valid && !ctx->mission_suspended &&
           unit->slot && unit->actor &&
           peo_ref_equal(unit->owner, ctx->player_ref) && unit->actor == ctx->player_ptr &&
           peo_resolve_entity_ref(&unit->owner) == ctx->player_ptr &&
           peo_entity_slot(ctx->player_ptr) == unit->slot;
}

/* Check owner and slot every frame. Read the full 64-bit model and the
 * native law component / IS_PED_A_COP only on sign-in and at a bounded rate. */
static inline int duty_identity_update(DutyIdentity *unit, const PeoFrameCtx *ctx) {
    if (!duty_identity_same(unit, ctx)) return duty_identity_end(unit);
    if (ctx->now_ms - unit->sampled < DUTY_IDENT_INTERVAL) return 1;
    if (!peo_ent_exists(unit->owner) || peo_ent_is_dead(unit->owner)) return duty_identity_end(unit);
    uint64_t model = peo_ent_model(unit->owner);
    if ((unit->model && model && model != unit->model) || !duty_identity_same(unit, ctx))
        return duty_identity_end(unit);
    int officer = peo_ped_is_cop_fast(ctx->player_ptr, unit->owner);
    if (!duty_identity_same(unit, ctx)) return duty_identity_end(unit);
    unit->sampled = ctx->now_ms;
    /* A transient failed read cannot replace the original model or preserve
     * an old uniform badge. A different model must sign in again. */
    if (model) unit->model = model;
    unit->badge = (uint8_t)(model ? bodycam_badge_index(model) : DUTY_IDENT_NO_BADGE);
    unit->status = officer ? DUTY_IDENT_NATIVE : unit->badge < 15 ? DUTY_IDENT_MODEL :
                   model ? DUTY_IDENT_PLAIN : DUTY_IDENT_UNKNOWN;
    return 1;
}

static inline int duty_identity_begin(DutyIdentity *unit, const PeoFrameCtx *ctx) {
    if (!unit || !ctx || !ctx->player_valid || ctx->mission_suspended || ctx->player_wanted_level ||
        !ctx->player_ptr || !peo_ref_valid(ctx->player_ref) ||
        peo_resolve_entity_ref(&ctx->player_ref) != ctx->player_ptr) return duty_identity_end(unit);
    *unit = (DutyIdentity){.owner=ctx->player_ref, .actor=ctx->player_ptr,
        .slot=peo_entity_slot(ctx->player_ptr), .badge=DUTY_IDENT_NO_BADGE,
        .sampled=ctx->now_ms - DUTY_IDENT_INTERVAL};
    return duty_identity_update(unit, ctx);
}
