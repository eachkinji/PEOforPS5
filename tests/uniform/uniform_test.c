/* Run the full dressing state machine and collection adapter with simulated
 * game operations. The real protagonist and the read-only donor must survive. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "duty_look.h"
static uintptr_t mapped(uint32_t rva);
#undef PS5_VA
#define PS5_VA(rva) mapped(rva)
#include "duty_look.c"
#include "duty_uniform.c"

static PeoControlPage page;
uint64_t peo_ctrl_page_va;
static PeoFrameCtx ctx;
static LookRecord slots[3];
static uint32_t actors[4];
#define REF(id) ((PeoEntityRef){id,9})
static struct {
    uint64_t model, kit;
    int allocs, captures, frees, remove, add, fits, restores, hidden, deleted, spawns;
    int fail_save, fail_add, fail_apply, fail_restore, loading, missing_shoes, queued;
} t;
static uint8_t stream(uint32_t h, uint32_t kind, LookOptions x, LookOptions y) {
    assert(kind == 6 && h >= 1 && h <= 2);
    for (int i=0;i<4;i++) assert(!x.fields[i] && !y.fields[i]);
    slots[h].request = 8000 + h;
    slots[h].type = 13;
    return 1;
}
static uintptr_t mapped(uint32_t rva) {
    if (rva == LOOK_COMMIT) return (uintptr_t)stream;
    assert(rva == LOOK_COLLECTIONS);
    return (uintptr_t)slots;
}
PeoEntityRef peo_player_ped_id(void) { return ctx.player_ref; }
int peo_ent_exists(PeoEntityRef ref) { return ref.lo >= 1 && ref.lo <= 3 && ref.hi == 9; }
int peo_ent_is_dead(PeoEntityRef ref) { return 0; }
void *peo_resolve_entity_ref(const PeoEntityRef *ref) {
    return peo_ent_exists(*ref) ? &actors[ref->lo] : NULL;
}
uint32_t peo_entity_slot(void *p) { return *(uint32_t *)p; }
uint64_t peo_ent_model(PeoEntityRef ref) { return ref.lo == 2 ? t.kit : t.model; }
int peo_model_is_ped(uint64_t key) { t.kit = key; return key != 0; }
void peo_logf(const char *fmt, ...) {}
uint32_t peo_nat_u32(uint32_t rva, uint64_t *args, int32_t n) {
    assert(rva == LOOK_ALLOC && !n && !args && t.allocs < 2);
    return ++t.allocs;
}
void peo_nat_void(uint32_t rva,uint64_t *args,int32_t n) {
    assert(rva == LOOK_FREE && n == 1 && args[0] > 0 && args[0] <= 2);
    assert(!slots[args[0]].generation++);
    ++t.frees;
}
int peo_nat_bool(uint32_t rva, uint64_t *args, int32_t n) {
    switch (rva) {
    case LOOK_CAPTURE:
        assert(n == 3 && args[0] == 1 && args[1] == 9);
        ++t.captures;
        return !t.fail_save;
    case LOOK_REMOVE:
        assert(n == 2 && args[0] == 2 && args[1] == 77);
        ++t.remove;
        return 1;
    case LOOK_ADD:
        assert(n == 2 && args[0] == 2 && args[1] == 0x1b00000001ULL + (unsigned)t.add);
        ++t.add;
        return !t.fail_add;
    case NAT_MISC__HAS_OUTFIT_REQUEST_LOADED:
        assert(n == 2 && args[1] == 13);
        return !t.loading;
    case LOOK_APPLY:
        assert(n == 5 && args[0] == 1 && args[1] == 9 && args[3] == 13 && args[4] == 0);
        if (args[2] == 8001) { ++t.restores; return !t.fail_restore; }
        assert(args[2] == 8002);
        ++t.fits;
        return !t.fail_apply;
    default: assert(0); return 0;
    }
}
int peo_worn_items(PeoEntityRef ref,PeoWearable *items,unsigned capacity) {
    assert(capacity >= 5);
    items[0] = (PeoWearable){44,0x01fe84ee}; /* face */
    items[1] = (PeoWearable){45,0x01020304}; /* unknown */
    if (ref.lo == 1) { items[2] = (PeoWearable){77,0x1b3e549c}; return 3; }
    items[2] = (PeoWearable){0x1b00000001ULL,0x1b3e549c};
    items[3] = (PeoWearable){0x1b00000002ULL,0x1d4c528a};
    items[4] = (PeoWearable){0x1b00000003ULL,0xd7c6badd};
    return t.missing_shoes ? 4 : 5;
}
int peo_async_ped_start(PeoAsyncPedSpawn *r,const PeoFrameCtx *c,uint64_t key,PeoVec3 p,float a,
                        uint8_t tag,uint8_t extra) {
    assert(key == t.kit && tag == PEO_UNIFORM_TAG && p.z < c->player_pos.z);
    r->active = 1; ++t.spawns; return 1;
}
int peo_async_ped_poll(PeoAsyncPedSpawn *r,const PeoFrameCtx *c,PeoEntityRef *ref,void **p) {
    assert(r->active);
    if (t.queued) { r->spawn_sent=1; return 0; }
    *ref=REF(2); *p=&actors[2]; r->active=0; return 1;
}
void peo_async_ped_cancel(PeoAsyncPedSpawn *r) { *r = (PeoAsyncPedSpawn){0}; }
void peo_ent_set_visible(PeoEntityRef ref,int enabled) { assert(!enabled && ref.lo==2); ++t.hidden; }
void peo_ent_freeze(PeoEntityRef ref,int enabled) { assert(enabled && ref.lo==2); }
void peo_ent_set_collision(PeoEntityRef ref,int enabled) { assert(!enabled && ref.lo==2); }
void peo_ped_set_block_events(PeoEntityRef ref,int enabled) { assert(enabled && ref.lo==2); }
void peo_ent_delete(PeoEntityRef ref) { assert(t.spawns && ref.lo==2); ++t.deleted; }

static void setup(uint64_t model) {
    peo_ctrl_page_va = (uintptr_t)&page;
    duty_uniform_end(NULL);
    memset(slots,0,sizeof(slots));
    memset(&t,0,sizeof(t)); t.model=model;
    for (int i=1;i<4;++i) actors[i]=0x60000+i;
    ctx = (PeoFrameCtx){.player_valid=1,.player_ref=REF(1),.player_ptr=&actors[1],
                        .player_on_duty=1,.ped_count=1,.now_ms=UINT32_MAX-500};
    ctx.peds[0]=(PeoPedSnap){.is_cop=1,.slot=actors[2],.ref=REF(2),.ptr=&actors[2]};
}
static void tick(uint32_t dt) { ctx.now_ms+=dt; duty_uniform_tick(&ctx); }
static void wear(void) { tick(20); tick(110); tick(20); }
int main(void) {
    for (int sex=0;sex<2;sex++) for(int dept=0;dept<3;dept++) for(int style=0;style<2;style++) {
        setup(sex ? LUCIA_MODEL : JASON_MODEL);
        duty_uniform_begin(&ctx,dept,style);
        assert(t.kit == templates[dept][style][sex]);
        wear();
        assert(duty_uniform_state()==DRESS_WORN && t.remove==1 && t.add==3 && t.fits==1);
        assert(t.captures==2 && t.frees==1 && !t.hidden && !t.deleted);
        duty_uniform_end(&ctx); duty_uniform_end(&ctx);
        assert(duty_uniform_state()==0 && t.frees==2 && t.restores==1);
    }
    puts("PASS two protagonists, three agencies, two kits, preserve face, variants, read-only officer");
    setup(JASON_MODEL); duty_uniform_begin(&ctx,0,2); assert(!t.allocs && !dresser.state);
    setup(93); duty_uniform_begin(&ctx,0,0); assert(!t.allocs && dresser.state==DRESS_FAILED);
    setup(JASON_MODEL); t.fail_save=1; duty_uniform_begin(&ctx,0,0);
    assert(dresser.state==DRESS_FAILED && t.frees==1 && !t.spawns && !t.fits);
    setup(LUCIA_MODEL); t.missing_shoes=1; duty_uniform_begin(&ctx,1,1); wear();
    assert(dresser.state==DRESS_FAILED && t.frees==1 && !t.remove && !t.fits);
    setup(JASON_MODEL); t.fail_add=1; duty_uniform_begin(&ctx,2,1); wear();
    assert(dresser.state==DRESS_FAILED && !t.fits && t.frees==2);
    setup(JASON_MODEL); t.loading=1; duty_uniform_begin(&ctx,0,0); tick(15000);
    assert(dresser.state==DRESS_FAILED && t.frees==1 && !t.fits);
    setup(LUCIA_MODEL); t.fail_apply=1; duty_uniform_begin(&ctx,1,0); wear();
    assert(dresser.state==DRESS_FAILED && t.restores==1 && t.frees==2);
    puts("PASS no partial outfit on failure, unsupported model, plain clothes and timeout wrap");
    setup(JASON_MODEL); duty_uniform_begin(&ctx,0,0); wear();
    t.fail_restore=1; duty_uniform_end(&ctx); tick(999);
    assert(dresser.state==DRESS_RETRY && t.restores==1 && t.frees==1);
    t.fail_restore=0; tick(1);
    assert(!dresser.state && t.restores==2 && t.frees==2);
    setup(LUCIA_MODEL); duty_uniform_begin(&ctx,2,0); wear();
    ctx.player_ref=REF(3); ctx.player_ptr=&actors[3]; duty_uniform_end(&ctx);
    assert(dresser.state==DRESS_RETRY && !t.restores);
    ctx.player_ref=REF(1); ctx.player_ptr=&actors[1]; tick(1100);
    assert(!dresser.state && t.restores==1);
    setup(JASON_MODEL); duty_uniform_begin(&ctx,0,0); wear();
    ++slots[1].generation; duty_uniform_end(&ctx);
    assert(t.frees==1 && !t.restores && dresser.state==DRESS_FAILED);
    puts("PASS restore retry, character switch, no stale generation use or release");
    setup(JASON_MODEL); ctx.ped_count=0; duty_uniform_begin(&ctx,0,0);
    tick(20); tick(20); tick(1001); tick(20);
    assert(dresser.state==DRESS_WORN && t.fits==1 && t.hidden==1 && t.deleted==1);
    duty_uniform_end(&ctx);
    assert(t.restores==1 && t.deleted==1);
    setup(JASON_MODEL); ctx.ped_count=0; t.queued=1; duty_uniform_begin(&ctx,0,0);
    tick(20); tick(20); duty_uniform_end(&ctx);
    assert(dresser.state==DRESS_RESTORE && !t.deleted);
    t.queued=0; tick(300);
    assert(!dresser.state && t.deleted==1 && !t.fits && !t.restores);
    puts("PASS isolated temporary donor, late spawn on immediate sign-off");
    return 0;
}
