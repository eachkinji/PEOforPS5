/* A shift borrows clothes only. Keep the original loaded until the same
 * protagonist has put it back on. No waits, model swaps or inventory writes. */
#include "duty_uniform.h"
#include "duty_look.h"

#define JASON_MODEL 0xfbf1dae41545b75dULL
#define LUCIA_MODEL 0x6b13b6b43f959856ULL
/* Indexed by department, uniform and protagonist. Same model keys as the
 * recorder's badge catalogue. Special detail is bike (VC) or marine (LC/KC). */
static const uint64_t templates[3][2][2] = {
    {{0x905a787467808668ULL,0xd7514b926f90f07dULL},{0xb16cfc6294dbbbdcULL,0xdff477347fac5072ULL}},
    {{0xb626fc185e068812ULL,0x51e85dcde2e476a1ULL},{0x3242bde393884576ULL,0xc98208540e810abaULL}},
    {{0x291d791ac94a7815ULL,0xcd43f95909c75ebeULL},{0x4f0306372e5cb13cULL,0x94d07ef2a436a0d3ULL}}
};

typedef struct {
    PeoEntityRef owner, source;
    uint64_t owner_model, source_model;
    uint32_t owner_slot, source_slot, began, settled;
    int state, created, changed, rollback;
    DutyLook saved, fitted;
    PeoAsyncPedSpawn request;
} Dressing;
static Dressing dresser;

int duty_uniform_state(void) { return dresser.state; }

static int same_actor(PeoEntityRef ref, uint32_t slot, uint64_t model) {
    if (!peo_ref_valid(ref) || !peo_ent_exists(ref)) return 0;
    void *actor = peo_resolve_entity_ref(&ref);
    return actor && slot && peo_entity_slot(actor) == slot && peo_ent_model(ref) == model;
}

static void release_source(const PeoFrameCtx *ctx) {
    if (dresser.created && !peo_ref_equal(ctx->player_ref, dresser.source) &&
        !peo_ref_equal(ctx->partner_ref, dresser.source) &&
        same_actor(dresser.source, dresser.source_slot, dresser.source_model)) {
        peo_ent_delete(dresser.source);
    }
    dresser.source = (PeoEntityRef){0};
    dresser.created = 0;
}

static void finish(const PeoFrameCtx *ctx, int status) {
    release_source(ctx);
    peo_async_ped_cancel(&dresser.request);
    duty_look_drop(&dresser.fitted);
    duty_look_drop(&dresser.saved);
    dresser = (Dressing){.state=status};
    peo_logf("[Uniform] result=%d", status);
}

static int same_owner(const PeoFrameCtx *ctx) {
    return ctx->player_valid && peo_ref_equal(ctx->player_ref, dresser.owner) &&
           ctx->player_ptr && peo_resolve_entity_ref(&dresser.owner) == ctx->player_ptr &&
           same_actor(dresser.owner, dresser.owner_slot, dresser.owner_model);
}

/* Return a matching existing officer read-only. Only a confirmed PEO-created
 * source can be hidden or deleted. A switch never transfers ownership. */
static int find_source(const PeoFrameCtx *ctx) {
    if (!dresser.request.active) {
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            if (p->is_cop && !p->is_dead && !p->is_player && !p->is_partner &&
                !p->is_being_arrested && !p->is_cuffed && !p->wanted_level &&
                same_actor(p->ref, p->slot, dresser.source_model)) {
                dresser.source = p->ref;
                dresser.source_slot = p->slot;
                return 1;
            }
        }
        /* Off the street, below the station. No on-screen/nearby ped is
         * claimed solely from its model or approximate coordinates. */
        PeoVec3 pos = ctx->player_pos;
        pos.z -= 12.0f;
        int rc = peo_async_ped_start(&dresser.request,ctx,dresser.source_model,pos,0.f,PEO_UNIFORM_TAG,0);
        return rc < 0 ? -1 : 0;
    }
    void *actor = NULL;
    PeoEntityRef ref = {0};
    int rc = peo_async_ped_poll(&dresser.request,ctx,&ref,&actor);
    if (rc <= 0) return rc;
    if (!actor || !peo_ref_valid(ref) || peo_ref_equal(ref,ctx->player_ref) ||
        peo_ref_equal(ref,ctx->partner_ref) || peo_resolve_entity_ref(&ref) != actor) return -1;
    dresser.source = ref;
    dresser.source_slot = peo_entity_slot(actor);
    dresser.created = 1;
    if (!same_actor(ref,dresser.source_slot,dresser.source_model)) return -1;
    peo_ent_freeze(ref,1);
    peo_ent_set_visible(ref,0);
    peo_ent_set_collision(ref,0);
    peo_ped_set_block_events(ref,1);
    return 1;
}

void duty_uniform_begin(const PeoFrameCtx *ctx, int agency, int uniform) {
    if (dresser.saved.owned || dresser.request.active || dresser.created) return;
    dresser = (Dressing){0};
    if (uniform == 2) return;
    dresser.state = DRESS_FAILED;
    if ((unsigned)agency >= 3 || (unsigned)uniform >= 2 || !ctx->player_valid ||
        !ctx->player_ptr || !peo_ref_valid(ctx->player_ref) || ctx->mission_suspended) return;
    uint64_t model = peo_ent_model(ctx->player_ref);
    if (model != JASON_MODEL && model != LUCIA_MODEL) return;
    dresser.owner = ctx->player_ref;
    dresser.owner_slot = peo_entity_slot(ctx->player_ptr);
    dresser.owner_model = model;
    dresser.source_model = templates[agency][uniform][model == LUCIA_MODEL];
    if (!same_owner(ctx) || !peo_model_is_ped(dresser.source_model) ||
        !duty_look_capture(&dresser.saved,dresser.owner)) return;
    dresser.state = DRESS_LOADING;
    dresser.began = ctx->now_ms;
    peo_logf("[Uniform] fitting agency=%d style=%d",agency,uniform);
}

static void restore(const PeoFrameCtx *ctx) {
    if (!ctx->player_valid || ctx->mission_suspended) return;
    /* Let an already submitted job finish so that a quick sign-off does not
     * leave a template in the world. Never submit a new job while leaving. */
    if (dresser.request.active && dresser.request.spawn_sent &&
        peo_ref_equal(dresser.owner,ctx->player_ref) && !peo_ctrl()->shutdown_req &&
        !find_source(ctx)) return;
    release_source(ctx);
    if (dresser.fitted.owned) duty_look_drop(&dresser.fitted);
    if (!dresser.saved.owned || !dresser.changed) {
        finish(ctx,DRESS_PLAIN);
        return;
    }
    if (!same_actor(dresser.owner,dresser.owner_slot,dresser.owner_model) ||
        duty_look_ready(&dresser.saved) < 0) {
        peo_logf("[Uniform] original character or outfit expired");
        finish(ctx,DRESS_FAILED);
        return;
    }
    if (!same_owner(ctx) || peo_ent_is_dead(dresser.owner)) {
        dresser.state = DRESS_RETRY;
        return;
    }
    if (dresser.state == DRESS_RETRY && ctx->now_ms - dresser.settled < 1000U &&
        !peo_ctrl()->shutdown_req) return;
    if (duty_look_apply(&dresser.saved,dresser.owner)) {
        finish(ctx,dresser.rollback ? DRESS_FAILED : DRESS_PLAIN);
        return;
    }
    dresser.settled = ctx->now_ms;
    dresser.state = DRESS_RETRY;
}

void duty_uniform_tick(const PeoFrameCtx *ctx) {
    if (!ctx->player_valid) return;
    if (dresser.state >= DRESS_RESTORE) {
        restore(ctx);
        return;
    }
    if (dresser.state != DRESS_LOADING) return;
    if (ctx->mission_suspended || !ctx->player_on_duty || !same_owner(ctx) ||
        peo_ent_is_dead(dresser.owner)) {
        duty_uniform_end(ctx);
        return;
    }
    int saved = duty_look_ready(&dresser.saved);
    if (saved < 0 || ctx->now_ms - dresser.began >= 15000U) goto failed;
    if (!saved) return;
    if (!peo_ref_valid(dresser.source)) {
        int found = find_source(ctx);
        if (found < 0) goto failed;
        if (found > 0) dresser.settled = ctx->now_ms;
        return;
    }
    if (!dresser.fitted.owned) {
        if (ctx->now_ms - dresser.settled < (dresser.created ? 1000U : 100U)) return;
        if (!same_actor(dresser.source,dresser.source_slot,dresser.source_model) ||
            peo_ent_is_dead(dresser.source) ||
            !duty_look_tailor(&dresser.fitted,dresser.owner,dresser.source)) goto failed;
        return;
    }
    int ready = duty_look_ready(&dresser.fitted);
    if (!ready) return;
    if (ready < 0 || !same_owner(ctx)) goto failed;
    dresser.changed = 1; /* even a failed setter can already have queued an edit */
    if (!duty_look_apply(&dresser.fitted,dresser.owner)) {
        dresser.rollback = 1;
        duty_uniform_end(ctx);
        return;
    }
    dresser.state = DRESS_WORN;
    release_source(ctx);
    duty_look_drop(&dresser.fitted);
    peo_logf("[Uniform] applied");
    return;
failed:
    finish(ctx,DRESS_FAILED);
}

void duty_uniform_end(const PeoFrameCtx *ctx) {
    if (!ctx) { dresser = (Dressing){0}; return; }
    if (dresser.state == DRESS_PLAIN) return;
    if (dresser.state == DRESS_FAILED) { dresser = (Dressing){0}; return; }
    if (dresser.state < DRESS_RESTORE) dresser.state = DRESS_RESTORE;
    if (ctx->player_valid) restore(ctx);
}
