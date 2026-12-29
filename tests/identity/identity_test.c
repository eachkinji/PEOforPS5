#include <assert.h>
#include <stdio.h>
#include "duty_identity.h"

static uint32_t actor_slot, other_slot;
static PeoFrameCtx ctx;
static PeoEntityRef live;
static DutyIdentity unit;
static uint64_t model;
static int officer, dead, changed;
static unsigned probes, reads;

int peo_ent_exists(PeoEntityRef ref) {
    return peo_ref_equal(ref, live);
}
void *peo_resolve_entity_ref(const PeoEntityRef *ref) {
    return peo_ent_exists(*ref) ? &actor_slot : NULL;
}
uint32_t peo_entity_slot(void *actor) {
    assert(actor == &actor_slot);
    return actor_slot;
}
int peo_ent_is_dead(PeoEntityRef ref) {
    assert(peo_ent_exists(ref));
    return dead;
}
uint64_t peo_ent_model(PeoEntityRef ref) {
    assert(peo_ent_exists(ref));
    ++reads;
    if (changed == 1) ++live.hi;
    return model;
}
int peo_ped_is_cop_fast(void *actor, PeoEntityRef ref) {
    assert(peo_ent_exists(ref) && actor == &actor_slot);
    ++probes;
    if (changed == 2) ++actor_slot;
    return officer;
}

static void prepare(uint64_t key, int cop) {
    live = (PeoEntityRef){.lo=42, .hi=81};
    ctx = (PeoFrameCtx){.player_valid=1, .player_ref=live, .player_ptr=&actor_slot,
                        .now_ms=0xffffff00U};
    actor_slot = 0x60001U;
    model = key;
    officer = cop;
    reads = probes = changed = dead = 0;
}

static void ended(void) {
    assert(!unit.status && unit.badge == DUTY_IDENT_NO_BADGE);
    assert(!unit.slot && !unit.actor && !unit.model && !peo_ref_valid(unit.owner));
    assert(!duty_identity_update(&unit, &ctx)); /* no silent restart */
}

int main(void) {
    const uint64_t marker = 0x905A787467808668ULL; /* VCPD dispatch */
    prepare(marker, 0);
    assert(duty_identity_begin(&unit, &ctx));
    assert(unit.status == DUTY_IDENT_MODEL && unit.badge == 0);
    for (unsigned i=0; i<749; ++i) {
        ++ctx.now_ms;
        assert(duty_identity_update(&unit, &ctx));
    }
    assert(reads == 1 && probes == 1); /* includes clock wrap */
    officer = 1;
    ++ctx.now_ms;
    assert(duty_identity_update(&unit, &ctx));
    assert(unit.status == DUTY_IDENT_NATIVE && unit.badge == 0 && probes == 2);
    model = 0;
    officer = 0;
    ctx.now_ms += 750;
    assert(duty_identity_update(&unit, &ctx));
    assert(unit.status == DUTY_IDENT_UNKNOWN && unit.badge == DUTY_IDENT_NO_BADGE);
    model = marker ^ (1ULL << 32);
    ctx.now_ms += 750;
    assert(!duty_identity_update(&unit, &ctx));
    ended();
    assert(duty_identity_begin(&unit, &ctx));
    assert(unit.status == DUTY_IDENT_PLAIN && unit.badge == DUTY_IDENT_NO_BADGE);
    officer = 1;
    ctx.now_ms += 750;
    assert(duty_identity_update(&unit, &ctx) && unit.status == DUTY_IDENT_NATIVE);
    assert(unit.badge == DUTY_IDENT_NO_BADGE); /* no uniform required */
    ++ctx.player_ref.hi;
    assert(!duty_identity_update(&unit, &ctx));
    ended();
    prepare(marker, 1);
    assert(duty_identity_begin(&unit, &ctx));
    ctx.player_ptr = &other_slot;
    assert(!duty_identity_update(&unit, &ctx));
    ended();
    prepare(marker, 1);
    assert(duty_identity_begin(&unit, &ctx));
    ++actor_slot;
    assert(!duty_identity_update(&unit, &ctx));
    ended();
    prepare(marker, 1);
    assert(duty_identity_begin(&unit, &ctx));
    ctx.mission_suspended = 1;
    assert(!duty_identity_update(&unit, &ctx));
    ended();
    prepare(marker, 1);
    dead = 1;
    assert(!duty_identity_begin(&unit, &ctx));
    ended();
    prepare(marker, 1);
    changed = 1;
    assert(!duty_identity_begin(&unit, &ctx) && !probes);
    ended();
    prepare(marker, 1);
    changed = 2;
    assert(!duty_identity_begin(&unit, &ctx));
    ended();
    puts("PASS shift identity, native flags vs full model, throttling, actor changes and stale slots");
}
