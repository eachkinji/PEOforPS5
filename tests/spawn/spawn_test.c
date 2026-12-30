/* Only in-memory fixtures. No external native or game process is called. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "game_api.h"
#include "ps5_natives.h"

static _Alignas(16) uint64_t actors[163][32];
static uint64_t descriptor[20], ped_pool[8];
#define actor actors[162]
static uint64_t *ped_pool_ptr = ped_pool;
static uint32_t flags[164];
static PeoEntityRef live;
static uint64_t cars[4][32], veh_info[4][15], veh_pool[8];
static uint64_t *veh_pool_ptr = veh_pool;
static _Alignas(8) uint32_t vehicle_flags[4];
static const uint64_t car_key = 0x6D2E53BDC0867BE1ULL;
static const PeoVec3 road = {12.5f, -42.f, 6.f};
static int fake_lock_depth;
#include "camera_pool_cases.h"
static struct {
    unsigned requests, releases, calls, status;
    int32_t id;
    int missing, occupied, seats_pending, reuse_on_check;
    unsigned law_mask, dead_mask, law_checked;
    PeoVec3 pos[4];
} car;
static struct {
    uintptr_t component[2];
    unsigned present, lookups, sets, approaches, entries;
    unsigned holsters, grapple_calls;
    uint32_t unarmed;
} custody;
static uint8_t *get_cuff_component(uint32_t slot) {
    assert(slot == 0x60001);
    ++custody.lookups;
    return custody.present ? (uint8_t *)custody.component : NULL;
}
static struct {
    uint64_t model;
    int active, state, allowed;
    unsigned creates;
} phone;
static void build_ref(void *p, PeoEntityRef *ref, int type) {
    assert(type == 2);
    if (fleet.enabled) { fleet_build(p, ref); return; }
    if (p == actors[161]) { *ref = (PeoEntityRef){9,24}; return; }
    for (int i = 0; i < 4; ++i) {
        if (p == cars[i]) { *ref = (PeoEntityRef){100+i, 42}; return; }
    }
    assert(p == actor);
    *ref = live;
}
static void *no_comp(uint32_t slot) { return NULL; }
enum SnapshotFault { PED_STABLE, PED_REPLACED, PED_TYPE_CHANGED, PED_SLOT_CHANGED };
static struct {
    enum SnapshotFault fault;
    int enabled, replaced;
    unsigned coords, components;
    PeoVec3 position;
    _Alignas(16) uint8_t c4a[OFF_C4A_WANTED_LEVEL + sizeof(int32_t)];
} sample;
static void *sample_component(uint32_t slot) {
    if (!sample.enabled) return NULL;
    assert(slot == 0x60001);
    ++sample.components;
    return sample.c4a;
}
static PeoEntityRef created = {9, 23};
static PeoFrameCtx frame;
static uint32_t requests, releases;
static void *resolve(const PeoEntityRef *ref) {
    if (fleet.enabled) return fleet_resolve(*ref);
    if (ref->lo == 9 && ref->hi == 24) return actors[161];
    if (ref->lo >= 100 && ref->lo <= 103 && ref->hi == 42) return cars[ref->lo-100];
    assert(peo_ref_equal(*ref, created));
    return sample.replaced ? actors[161] : actor;
}
static uintptr_t mapped(uint32_t rva);
#undef PS5_VA
#define PS5_VA(rva) mapped(rva)
#include "game_api.c"

static unsigned ped_status = 5, ped_calls;
static int32_t ped_id = 42;
static int32_t submit_ped(PedRequest *req, void *callbacks, uint32_t *status) {
    assert(!((uintptr_t)req & 15U) && !((uintptr_t)callbacks & 31U));
    assert(req->model == 7 || req->model == 0x100000007ULL);
    assert(req->mission_entity && req->script_host && !req->script);
    assert(!req->outfit[0] && !req->outfit[1] && req->outfit[2] == 0xff030025U);
    assert(req->region == UINT32_MAX && !req->count && req->capacity == 16);
    assert(!req->position[3]);
    if (!ped_calls)
        assert(req->position[0] == 0.2f && req->position[1] == -0.1f &&
               req->position[2] == 0.9f && req->heading == -1.25f);
    for (int i = 0; i < 96; ++i) assert(!((uint8_t *)callbacks)[i]);
    ++ped_calls;
    *status = ped_status;
    return ped_id;
}

static int32_t queue_car(VehicleRequest *req, void *callbacks, uint32_t *status) {
    assert(!((uintptr_t)req & 15U) && !((uintptr_t)callbacks & 31U));
    assert(req->model == car_key && !car.missing && req->variant == UINT32_MAX);
    assert(req->options == UINT32_MAX && !req->script);
    assert(req->use_heading == 1 && req->flags45 == 1 && req->param54 == 3.f);
    assert(req->position[0] == road.x && req->position[1] == road.y && req->position[2] == road.z);
    assert(req->heading == 1.25f && req->rotation[2] == 1.25f);
    for (int i = 0; i < 96; ++i) assert(!((uint8_t *)callbacks)[i]);
    ++car.calls;
    *status = car.status;
    return car.id;
}

/* The game requires an eight-byte aligned HUD manager. Plain unsigned
 * fields only guarantee four-byte alignment on the Linux test runner. */
static _Alignas(8) struct {
    uint8_t ready;
    unsigned writes, shows, duration, welcomes;
    char text[64];
} hud;
static void *frontend = &hud, *text_manager = &hud;
static void show_welcome(void *mgr, const char *text) {
    assert(mgr == frontend && !strcmp(text, "PEO " PEO_VERSION_STR " 已加载"));
    ++hud.welcomes;
}
static void set_objective(void *mgr, const char *text) {
    assert(mgr == &hud && text && strlen(text) < sizeof(hud.text));
    strcpy(hud.text, text);
    ++hud.writes;
}

static uint8_t mock_mission;
static int switching, cutscene, scripted, population, fixture_cop, fixture_fallen;
static uint32_t language;
static struct {
    unsigned calls;
    int stars, spotted, description;
} wanted_args;

static void mock_raise_wanted(void *ped, int stars, int mode, int spotted, int description) {
    assert(ped == actor && mode == 1);
    ++wanted_args.calls;
    wanted_args.stars = stars;
    wanted_args.spotted = spotted;
    wanted_args.description = description;
}

static uint32_t fake_native_lock;
static int missing_ped;
static void fake_lock_take(void *p) {
    assert(p == &fake_native_lock);
    ++fake_lock_depth;
}
static void fake_lock_drop(void *p) {
    assert(p == &fake_native_lock && fake_lock_depth > 0);
    --fake_lock_depth;
}

static uint32_t wear_width = 8;
static _Alignas(8) uint16_t wear_indices[16];
static uint16_t *index_ptr = wear_indices;
static _Alignas(8) uint8_t wear_data[0x400];
static uint64_t wear_pools[16];
static uint64_t *pools_ptr = wear_pools;
static _Alignas(16) uint8_t fake_grapple_comp[0x700];
static _Alignas(16) uint8_t fake_bb_comp[0x100];
static uint32_t fake_ecs_mgr;
static void *fake_ecs_mgr_ptr = &fake_ecs_mgr;
static int grapple_comp_present, grapple_attaches, bb_clears;
static uint64_t bb_cleared_keys[4];

static void *get_grapple_component(uint32_t slot) {
    assert(slot);
    return grapple_comp_present ? fake_grapple_comp : NULL;
}
static void *attach_component(void *mgr, void *ped, uint32_t key, uint32_t id,
                              uint32_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    assert(mgr == &fake_ecs_mgr && ped && id == PEO_ECS_COMP_GRAPPLE_ID);
    assert(a == 1U && b == 1U && c == 1U && d == 1U && e == 5U);
    (void)key;
    grapple_comp_present = 1;
    ++grapple_attaches;
    return fake_grapple_comp;
}
static void *get_bb_component(uint32_t slot) {
    assert(slot);
    return fake_bb_comp;
}
static void clear_bb_key(void *bb, uint64_t key) {
    assert(bb == fake_bb_comp + OFF_BB_COMP_BLACKBOARD);
    if (bb_clears < 4) bb_cleared_keys[bb_clears] = key;
    ++bb_clears;
}

static uintptr_t mapped(uint32_t rva) {
    if (rva == PS5_RVA_ECS_COMP_STRIDE) return (uintptr_t)&wear_width;
    if (rva == PS5_RVA_ECS_INDEX_TABLE) return (uintptr_t)&index_ptr;
    if (rva == PS5_RVA_ECS_POOL_TABLE) return (uintptr_t)&pools_ptr;
    if (rva == PS5_RVA_ECS_MANAGER) return (uintptr_t)&fake_ecs_mgr_ptr;
    if (rva == PS5_RVA_FN_ATTACH_COMP) return (uintptr_t)&attach_component;
    if (rva == PS5_RVA_FN_GET_GRAPPLE_COMP) return (uintptr_t)&get_grapple_component;
    if (rva == PS5_RVA_FN_GET_BB_COMP) return (uintptr_t)&get_bb_component;
    if (rva == PS5_RVA_FN_BB_CLEAR_KEY) return (uintptr_t)&clear_bb_key;
    if (rva == PS5_RVA_NATIVE_LOCK) return (uintptr_t)&fake_native_lock;
    if (rva == PS5_RVA_NATIVE_LOCK_FN) return (uintptr_t)&fake_lock_take;
    if (rva == PS5_RVA_NATIVE_UNLOCK_FN) return (uintptr_t)&fake_lock_drop;
    if (rva == PS5_RVA_FN_RAISE_WANTED) return (uintptr_t)&mock_raise_wanted;
    if (rva == PS5_RVA_MISSION_FLAG) return (uintptr_t)&mock_mission;
    if (rva == PS5_RVA_FN_PED_QUEUE) return (uintptr_t)&submit_ped;
    if (rva == PS5_RVA_VEH_POOL) return (uintptr_t)&veh_pool_ptr;
    if (rva == PS5_RVA_FN_VEH_QUEUE) return (uintptr_t)&queue_car;
    if (rva == PS5_RVA_HUD_UI_READY_FLAG) return (uintptr_t)&hud.ready;
    if (rva == PS5_RVA_HUD_FRONTEND_MGR) return (uintptr_t)&frontend;
    if (rva == PS5_RVA_HUD_SHOW_HELP_TEXT) return (uintptr_t)&show_welcome;
    if (rva == PS5_RVA_HUD_TEXT_MGR) return (uintptr_t)&text_manager;
    if (rva == PS5_RVA_HUD_OBJ_TEXT_SET) return (uintptr_t)&set_objective;
    if (rva == PS5_RVA_PED_POOL) return (uintptr_t)&ped_pool_ptr;
    if (rva == PS5_RVA_FN_BUILD_REF) return (uintptr_t)&build_ref;
    if (rva == PS5_RVA_FN_GET_CUFF_COMP) return (uintptr_t)&get_cuff_component;
    if (rva == PS5_RVA_FN_GET_LAW_COMP) return (uintptr_t)&no_comp;
    if (rva == PS5_RVA_FN_GET_C4A) return (uintptr_t)&sample_component;
    if (rva == PS5_RVA_FN_RESOLVE) return (uintptr_t)&resolve;
    assert(0 && "unexpected game address");
    return 0;
}
uint64_t peo_ctrl_page_va;
size_t peo_strlen(const char *str) { return strlen(str); }
uint32_t peo_joaat(const char *s) {
    if (!strcmp(s, "zh-tw")) return 0x11111U;
    if (!strcmp(s, "zh-hans")) return 0x22222U;
    return 0x33333U;
}
PeoEntityRef peo_nat_ref(uint32_t rva, uint64_t *args, int32_t n) {
    if (rva == NAT_PED__GET_PED_GRAPPLER) {
        assert(n == 2 && args[0] == 9 && args[1] == 24);
        return created;
    }
    assert(rva == NAT_VEHICLE_GET_PED_IN_VEHICLE_SEAT && n == 3);
    if (car.reuse_on_check) {
        vehicle_flags[args[0] - 100U] += 1U << 17;
        car.reuse_on_check = 0;
    }
    return car.occupied && !args[2] ? created : (PeoEntityRef){0};
}
PeoVec3 peo_nat_vec3(uint32_t rva, uint64_t *args, int32_t n) { assert(rva == NAT_ENTITY_GET_ENTITY_COORDS);
    if (fleet.enabled) return fleet_coords(args, n);
    if (sample.enabled) {
        assert(!fake_lock_depth && args[0] == created.lo);
        ++sample.coords;
        return sample.position;
    }
    return args[0] >= 100 ? car.pos[args[0]-100] : (PeoVec3){0}; }
static void check_actor(uint64_t *args, int32_t n, int32_t slots) {
    assert(n == slots && args[0] == created.lo && args[1] == created.hi);
}
int32_t peo_nat_i32(uint32_t rva, uint64_t *args, int32_t n) {
    if (rva == NAT_ENTITY_GET_ENTITY_POPULATION_TYPE) {
        assert(n == 2 && args[0] == 9);
        return population;
    }
    if (rva == NAT_MOBILE__GET_MOBILE_PHONE_STATE_FOR_PED) {
        check_actor(args, n, 2);
        return phone.state;
    }
    assert(rva == NAT_VEHICLE_GET_VEHICLE_MODEL_NUMBER_OF_SEATS && args[0] == car_key);
    return car.seats_pending ? 0 : 4;
}
float peo_nat_f32(uint32_t rva, uint64_t *args, int32_t n) { assert(0); return 0; }
void *peo_memset(void *p, int v, size_t n) { return memset(p, v, n); }
void *peo_memcpy(void *p, const void *q, size_t n) { return memcpy(p, q, n); }
void peo_logf(const char *fmt, ...) {}
static int air_tasks, drive_tasks, ped_handoffs, stand_tasks;
void peo_nat_void(uint32_t rva, uint64_t *args, int32_t n) {
    if (rva == NAT_TASK_TASK_STAND_STILL) {
        assert(n == 3 && args[0] && args[2] == 1200);
        ++stand_tasks;
        return;
    }
    if (rva == NAT_ENTITY_SET_PED_AS_NO_LONGER_NEEDED) {
        assert(n == 1 && args[0]);
        PeoEntityRef *tmp = (PeoEntityRef *)(uintptr_t)args[0];
        assert(peo_ref_equal(*tmp, created));
        *tmp = (PeoEntityRef){0};
        ++ped_handoffs;
        return;
    }
    if (rva == NAT_WEAPON_SET_CURRENT_PED_WEAPON) {
        check_actor(args, n, 8);
        assert(args[2] == (custody.unarmed ? custody.unarmed : 0xA2719263U) && args[3] == 1);
        assert(!args[4] && !args[5] && args[6] == 1ULL && !args[7]);
        ++custody.holsters;
        return;
    }
    if (rva == NAT_PED_SET_ENABLE_HANDCUFFS) {
        check_actor(args, n, 4);
        assert(args[2] == (custody.sets == 0) && !args[3]);
        ++custody.sets;
        return;
    }
    if (rva == NAT_TASK_TASK_GO_TO_ENTITY) {
        check_actor(args, n, 7);
        assert(args[2] == 9 && args[3] == 24 && args[4] == 3500);
        assert(args[5] == peo_f2u(1.25f) && args[6] == peo_f2u(2.f));
        ++custody.approaches;
        return;
    }
    if (rva == NAT_TASK_TASK_GO_STRAIGHT_TO_COORD) {
        check_actor(args, n, 12);
        assert(args[2] == peo_pack_xy(road.x, road.y) && args[3] == peo_pack_z(road.z));
        assert((uint32_t)args[4] == peo_f2u(3.0f) && args[4] >> 32 == 10000U);
        assert(!args[5] && args[6] == peo_f2u(1.f));
        for (int i = 7; i < n; ++i) assert(!args[i]);
        return;
    }
    if (rva == NAT_VEHICLE_BRING_VEHICLE_TO_HALT) {
        assert(n == 6 && args[0] == 103 && args[1] == 42);
        assert(args[2] == peo_f2u(6.f) && args[3] == 3 && !args[4] && !args[5]);
        return;
    }
    if (rva == NAT_TASK_TASK_VEHICLE_DRIVE_WANDER) {
        check_actor(args, n, 7);
        assert(args[2] == 103 && args[3] == 42 && args[4] == peo_f2u(14.f));
        assert(args[5] == 0xC002CU && !args[6]);
        return;
    }
    if (rva == NAT_TASK_TASK_ENTER_VEHICLE) {
        check_actor(args, n, 8);
        assert(args[2] == 103 && args[3] == 42 && args[4] == 6500);
        assert(args[5] == UINT64_MAX && args[6] == peo_f2u(1.5f) && args[7] == 16);
        ++custody.entries;
        return;
    }
    if (rva == NAT_MOBILE__CREATE_MOBILE_PHONE_FOR_PED) {
        check_actor(args, n, 8);
        assert(!phone.active && phone.state == -1 && phone.allowed && phone.model);
        assert(!args[2] && args[3] == 4U && args[4] == peo_f2u(-1.f));
        assert(!args[5] && args[6] == phone.model && !args[7]);
        ++phone.creates;
        return;
    }
    if (rva == NAT_TASK_TASK_VEHICLE_DRIVE_TO_DESTINATION) {
        assert(n == 13 && args[0] == 9 && args[1] == 23 && args[2] == 103 && args[3] == 42);
        assert(args[4] == peo_pack_xy(road.x, road.y) && args[5] == peo_pack_z(road.z));
        assert(args[6] == peo_f2u(27.f) && args[7] == 0xc002cU && !args[8]);
        assert(args[9] == peo_f2u(18.f) && args[10] == peo_f2u(6.f) && !args[11] && !args[12]);
        ++drive_tasks;
        return;
    }
    if (rva == PS5_RVA_HUD_OBJ_NATIVE) {
        assert(n == 1 && hud.writes == hud.shows + 1);
        hud.duration = (unsigned)args[0];
        ++hud.shows;
        return;
    }
    if ((rva == NAT_STREAMING_REQUEST_MODEL || rva == NAT_STREAMING_SET_MODEL_AS_NO_LONGER_NEEDED)
        && args[0] == car_key) {
        if (rva == NAT_STREAMING_REQUEST_MODEL) ++car.requests;
        else ++car.releases;
        return;
    }
    if (rva == NAT_TASK_TASK_DRIVE_BY || rva == NAT_TASK_TASK_VEHICLE_SHOOT_AT_PED) {
        assert(args[0] == 19 && args[1] == 21 && args[2] == 27 && args[3] == 39);
        if (rva == NAT_TASK_TASK_DRIVE_BY) {
            assert(n == 12 && !air_tasks);
            for (int i = 4; i < 8; ++i) assert(!args[i]);
            assert(args[8] == peo_f2u(115.f) && args[9] == 60 && !args[10] && !args[11]);
        } else assert(n == 5 && air_tasks == 1 && args[4] == peo_f2u(20.f));
        ++air_tasks;
        return;
    }
    if (rva == NAT_STREAMING_REQUEST_MODEL) ++requests;
    else if (rva == NAT_STREAMING_SET_MODEL_AS_NO_LONGER_NEEDED) ++releases;
    else assert(rva == NAT_ENTITY_DELETE_ENTITY);
}
int peo_nat_bool(uint32_t rva, uint64_t *args, int32_t n) {
    if (fleet.enabled) return fleet_bool(rva, args, n);
    if (sample.enabled) {
        assert(!fake_lock_depth);
        if (rva == NAT_ENTITY_DOES_ENTITY_EXIST && missing_ped) return 0;
        if (rva == NAT_ENTITY_IS_ENTITY_ON_SCREEN || rva == NAT_PED_IS_PED_IN_ANY_VEHICLE) return 1;
        if (rva == NAT_PED__IS_PED_A_COP) {
            if (sample.fault == PED_REPLACED) sample.replaced = 1;
            if (sample.fault == PED_TYPE_CHANGED) ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 2;
            if (sample.fault == PED_SLOT_CHANGED) {
                uint32_t slot = 0x60002;
                memcpy((uint8_t *)actor + OFF_ENTITY_SLOT, &slot, sizeof(slot));
            }
            return fixture_cop;
        }
    }
    if (rva == NAT_STREAMING_IS_PLAYER_SWITCH_IN_PROGRESS || rva == NAT_ANIMSCENE__IS_CUTSCENE_PLAYING) {
        assert(!args && !n);
        return rva == NAT_STREAMING_IS_PLAYER_SWITCH_IN_PROGRESS ? switching : cutscene;
    }
    if (rva == NAT_ENTITY__ENTITY_IS_IN_ANY_SCRIPTED_SCENE) {
        assert(n == 2 && args[0] == 9);
        return scripted;
    }
    if (rva == NAT_TASK_TASK_GRAPPLE) {
        const uint64_t expected[9] = {9, 23, 9, 24, 0x5AC5EE4800000001ULL, 0x3F80000000000000ULL};
        assert(n == 1 && args[0] && !(args[0] & 15U));
        assert(!memcmp((const void *)(uintptr_t)args[0], expected, sizeof expected));
        return ++custody.grapple_calls == 1;
    }
    if (rva == NAT_VEHICLE__IS_LAW_ENFORCEMENT_VEHICLE) {
        assert(n == 2 && args[0] >= 100 && args[0] <= 103 && args[1] == 42);
        unsigned bit = 1u << (args[0] - 100);
        car.law_checked |= bit;
        return !!(car.law_mask & bit);
    }
    if (rva == NAT_ENTITY_IS_ENTITY_DEAD && args[0] == created.lo) return fixture_fallen;
    if (rva == NAT_ENTITY_IS_ENTITY_DEAD && args[0] >= 100 && args[0] <= 103)
        return !!(car.dead_mask & (1u << (args[0] - 100)));
    if (rva == NAT_UIAPPS__CLOSE_ALL_UIAPPS) {
        assert(!n && !args);
        return 1;
    }
    if (rva == NAT_MOBILE__IS_PED_MOBILE_PHONE_ACTIVE || rva == NAT_MOBILE__CAN_PED_USE_MOBILE_PHONE) {
        check_actor(args, n, 2);
        return rva == NAT_MOBILE__IS_PED_MOBILE_PHONE_ACTIVE ? phone.active : phone.allowed;
    }
    if (rva == NAT_STREAMING_HAS_MODEL_LOADED && args[0] == car_key) return !car.missing;
    if (rva == NAT_ENTITY_DOES_ENTITY_EXIST || rva == NAT_VEHICLE_IS_VEHICLE_SEAT_FREE) return 1;
    return rva == NAT_STREAMING_HAS_MODEL_LOADED;
}
uint64_t peo_nat_u64(uint32_t rva, uint64_t *args, int32_t n) {
    if (rva == NAT_MOBILE__GET_MOBILE_PHONE_MODEL_FOR_PED) {
        check_actor(args, n, 2);
        return phone.model;
    }
    assert(rva == NAT_ENTITY_GET_ENTITY_MODEL);
    return args[0] >= 100 ? car_key : 7;
}
#include "world_clock_cases.h"
uint32_t peo_nat_u32(uint32_t rva, uint64_t *args, int32_t n) {
    if (clock_fixture.active) {
        assert(!args && n == 0);
        return world_clock_getter(rva);
    }
    if (rva == NAT_LOCALIZATION_GET_CURRENT_LANGUAGE) {
        assert(!args && !n);
        return language;
    }
    if (rva == NAT_WEAPON__GET_DEFAULT_UNARMED_WEAPON_HASH || rva == NAT_PED__GET_PED_GRAPPLE_ACTION) {
        check_actor(args, n, 2);
        return rva == NAT_WEAPON__GET_DEFAULT_UNARMED_WEAPON_HASH ? custody.unarmed : 0x5AC5EE48U;
    }
    assert(rva == NAT_PED_GET_PED_RELATIONSHIP_GROUP_DEFAULT_HASH);
    return PEO_REL_CIVMALE;
}

static void reset_cars(void) {
    memset(&car, 0, sizeof(car));
    car.status = 5;
    veh_pool[0] = (uintptr_t)cars;
    veh_pool[1] = ((uint64_t)4 << 32) | sizeof(cars[0]);
    veh_pool[4] = (uintptr_t)vehicle_flags;
    veh_pool[5] = 0x1ffff;
    for (int i = 0; i < 4; ++i) {
        vehicle_flags[i] = i ? 0 : 0x1ffffU;
        ((uint8_t *)cars[i])[OFF_ENTITY_TYPE_BYTE] = 2;
        cars[i][OFF_ENTITY_MODEL_INFO / 8] = (uintptr_t)veh_info[i];
        veh_info[i][OFF_MODELINFO_KEY / 8] = car_key;
        car.pos[i] = road;
    }
}

static void test_vehicle_loading(void) {
    PeoAsyncVehLoad load = {0}, other = {0};
    PeoEntityRef out = {0};
    reset_cars();
    peo_async_veh_start(&load, car_key, road, 90.f, 0);
    assert(!car.requests && peo_async_veh_poll(&load, 0, &out) < 0);
    peo_async_veh_start(&load, car_key, road, 1.25f, 1000);
    car.missing = 1;
    assert(!peo_async_veh_poll(&load, 1100, &out) && !car.calls);
    car.missing = 0;
    car.status = 1;
    assert(!peo_async_veh_poll(&load, 1200, &out) && car.calls == 1 && !load.submitted);
    car.status = 5;
    assert(!peo_async_veh_poll(&load, 1449, &out) && car.calls == 1);
    assert(!peo_async_veh_poll(&load, 1450, &out) && car.calls == 2 && load.submitted && !load.request_id);
    peo_async_veh_start(&other, car_key, road, 1.25f, 1500);
    assert(!peo_async_veh_poll(&other, 1550, &out) && car.calls == 2);
    /* Slot zero was already occupied by the right model at the right position. */
    assert(!peo_async_veh_poll(&load, 1600, &out) && !peo_ref_valid(out));
    vehicle_flags[1] = vehicle_flags[2] = 0x1ffffU;
    veh_info[1][OFF_MODELINFO_KEY / 8] ^= 1ULL << 48;
    car.pos[2].x += 9.f;
    assert(!peo_async_veh_poll(&load, 1650, &out) && !peo_ref_valid(out));
    car.pos[2] = road;
    vehicle_flags[3] = 0x1ffffU;
    assert(peo_async_veh_poll(&load, 1700, &out) == 1 && out.lo == 103 && out.hi == 42);
    peo_task_veh_drive_to_dest(created, out, road, 27.f, 0xc002cU);
    assert(drive_tasks == 1);
    assert(peo_async_veh_poll(&load, 1750, &out) < 0 && !peo_ref_valid(out));
    peo_async_veh_release(&load);
    vehicle_flags[2] = 0;
    assert(!peo_async_veh_poll(&other, 1800, &out) && car.calls == 3);
    peo_async_veh_release(&other);
    peo_async_veh_release(&other);
    assert(!g_vehicle_queue.owner && car.requests == 2 && car.releases == 2);
    for (unsigned i = 0; i < 11; ++i) {
        reset_cars();
        if (i <= 2) car.status = i + 2;
        if (i == 3) car.id = -1;
        if (i == 4) veh_pool[1] = (1ULL << 32) | 0x100;
        if (i == 5) car.missing = 1;
        peo_async_veh_start(&load, car_key, road, 1.25f, 1000);
        int rc = peo_async_veh_poll(&load, 1000, &out);
        if (i <= 4) assert(rc < 0 && !load.submitted);
        else {
            assert(!rc && load.submitted == (i != 5));
            if (i == 6) veh_pool[1] = (3ULL << 32) | 0x100;
            if (i == 7) vehicle_flags[1] = vehicle_flags[2] = 0x1ffffU;
            if (i == 8) { vehicle_flags[1] = 0x1ffffU; car.occupied = 1; }
            if (i == 9) veh_pool[5] = 0;
            assert(peo_async_veh_poll(&load, i == 5 || i == 10 ? 11000 : 1200, &out) < 0);
        }
        assert(!peo_ref_valid(out) && car.calls == (i == 4 || i == 5 ? 0U : 1U));
        assert(load.timed_out == (i == 10));
        peo_async_veh_release(&load);
        assert(!g_vehicle_queue.owner && car.releases == 1 && car.requests == 1);
    }
    puts("PASS vehicle queue ABI, id zero, busy retry, serialized handoff, unique empty vehicle, rejection and timeout");
}

static void test_vehicle_generations(void) {
    PeoAsyncVehLoad load = {0};
    PeoEntityRef out = {0};
    reset_cars();
    car.id = 4458874; /* Request IDs do not index the vehicle pool. */
    peo_async_veh_start(&load, car_key, road, 1.25f, 1000);
    assert(!peo_async_veh_poll(&load, 1000, &out) && load.request_id == 4458874);
    vehicle_flags[0] |= 1U << 27; /* State outside the generation field must not make an old car new. */
    assert(!peo_async_veh_poll(&load, 1100, &out) && !g_vehicle_queue.checks.model_hits);
    vehicle_flags[0] |= 1U << 26; /* Reused occupied slot with the highest generation bit changed. */
    car.pos[0] = (PeoVec3){0};
    assert(!peo_async_veh_poll(&load, 1200, &out));
    car.pos[0].x = __builtin_nanf("");
    assert(!peo_async_veh_poll(&load, 1300, &out));
    assert(g_vehicle_queue.checks.wait_pos == 2 && !g_vehicle_queue.checks.far);
    car.pos[0] = road;
    car.seats_pending = 1;
    assert(!peo_async_veh_poll(&load, 8999, &out) && g_vehicle_queue.checks.wait_seats == 1);
    car.seats_pending = 0;
    assert(peo_async_veh_poll(&load, 9000, &out) == 1 && out.lo == 100 && !load.timed_out);
    assert(car.calls == 1 && !g_vehicle_queue.owner);
    peo_async_veh_release(&load);

    reset_cars();
    peo_async_veh_start(&load, car_key, road, 1.25f, 0);
    assert(!peo_async_veh_poll(&load, 0, &out));
    vehicle_flags[1] = vehicle_flags[2] = 0x1ffffU;
    car.pos[1].x += 3.01f;
    car.pos[2].z -= 4.01f;
    assert(!peo_async_veh_poll(&load, 1, &out) && g_vehicle_queue.checks.far == 2);
    car.pos[1] = car.pos[2] = road;
    assert(!peo_async_veh_poll(&load, 2, &out)); /* Both arrived from outside the allowed area. */
    vehicle_flags[1] += 1U << 17;
    car.reuse_on_check = 1;
    assert(!peo_async_veh_poll(&load, 3, &out) && !peo_ref_valid(out));
    assert(peo_async_veh_poll(&load, 4, &out) == 1 && out.lo == 101);
    assert(car.calls == 1 && !load.timed_out);
    peo_async_veh_release(&load);

    reset_cars();
    peo_async_veh_start(&load, car_key, road, 1.25f, 1000);
    assert(!peo_async_veh_poll(&load, 1000, &out));
    vehicle_flags[1] = 0x1ffffU;
    car.pos[1] = (PeoVec3){0};
    assert(peo_async_veh_poll(&load, 9001, &out) < 0 && load.timed_out && !peo_ref_valid(out));
    assert(g_vehicle_queue.checks.scans == 1 && g_vehicle_queue.checks.wait_pos == 1);
    assert(car.calls == 1 && !g_vehicle_queue.owner);
    peo_async_veh_release(&load);
    assert(!load.timed_out);
    puts("PASS vehicle generations, unready transforms, late arrivals, distance, seat and identity guards");
}

static void test_police_vehicles(void) {
    reset_cars();
    PeoVec3 center = {0};
    PeoEntityRef out[3] = {0};
    for (int i = 0; i < 4; ++i) vehicle_flags[i] = 0x1ffffU;
    car.law_mask = 0xD;
    car.pos[0] = (PeoVec3){40.f, 0, 0};
    car.pos[1] = (PeoVec3){1.f, 0, 0}; /* 更近的非执法车辆 */
    car.pos[2] = (PeoVec3){0, 12.f, 0};
    car.pos[3] = (PeoVec3){3.f, -4.f, 0};
    float local_x = 8.f;
    int16_t cell_x = 1;
    memcpy((uint8_t *)cars[0] + 0x70, &local_x, sizeof(local_x));
    memcpy((uint8_t *)cars[0] + 0x7c, &cell_x, sizeof(cell_x));
    assert(!peo_find_police_vehicles(center, 55.f, NULL, 1));
    assert(!peo_find_police_vehicles(center, 55.f, out, 0));
    assert(!peo_find_police_vehicles(center, 0, out, 3) && !car.law_checked);
    assert(peo_find_police_vehicles(center, 55.f, out, 2) == 2);
    assert(out[0].lo == 103 && out[0].hi == 42 && out[1].lo == 102 && out[1].hi == 42);
    assert(!peo_ref_valid(out[2]) && car.law_checked == 0xF);
    car.law_checked = 0;
    car.dead_mask = 8;
    assert(peo_find_police_vehicles(center, 20.f, out, 3) == 1 && out[0].lo == 102);
    assert(!(car.law_checked & 1)); /* 远车在查询 native 前已被网格筛掉 */
    car.pos[2].z = 21.f;
    assert(!peo_find_police_vehicles(center, 20.f, out, 3));
    veh_pool[5] = 0;
    assert(!peo_find_police_vehicles(center, 55.f, out, 3));
    puts("PASS police vehicle filtering, grid bounds, nearest selection and height");
}

static void test_custody_tasks(void) {
    PeoEntityRef suspect = {9, 24}, invalid = {0};
    peo_ped_holster(invalid);
    peo_ped_holster(created);
    custody.unarmed = 0xBAADF00DU;
    peo_ped_holster(created);
    assert(custody.holsters == 2);
    assert(!peo_task_standing_arrest(invalid, suspect) && !peo_task_standing_arrest(created, invalid));
    assert(!peo_task_standing_arrest(created, created) && !custody.grapple_calls);
    grapple_comp_present = grapple_attaches = 0;
    fake_grapple_comp[OFF_GRAPPLE_COMP_FLAGS] = 0U;
    assert(peo_task_standing_arrest(created, suspect));
    assert(grapple_attaches == 1 && (fake_grapple_comp[OFF_GRAPPLE_COMP_FLAGS] & 4U) == 4U);
    assert(!peo_task_standing_arrest(created, suspect) && custody.grapple_calls == 2);
    assert(peo_ref_equal(peo_ped_grappler(suspect), created));
    assert(peo_ped_grapple_action(created) == PEO_ARREST_STANDING_ACTION);
    assert(!peo_ref_valid(peo_ped_grappler(invalid)) && !peo_ped_grapple_action(invalid));
    puts("PASS officer holster, standing grapple request block, paired actor and action readback");
    peo_ped_set_handcuffs((PeoEntityRef){0}, 1);
    peo_ped_set_handcuffs((PeoEntityRef){103, 42}, 0);
    assert(!custody.lookups);
    assert(!peo_ped_set_handcuffs(created, 0)); /* 卸铐时组件已消失 */
    custody.present = 1;
    custody.component[1] = (uintptr_t)actors[161];
    assert(!peo_ped_set_handcuffs(created, 1)); /* 槽被其他角色复用 */
    assert(custody.lookups == 2 && !custody.sets);
    custody.component[1] = (uintptr_t)actor | 15U;
    bb_clears = 0;
    assert(peo_ped_set_handcuffs(created, 1));
    assert(bb_clears == 2 && bb_cleared_keys[0] == PEO_BB_KEY_HANDS_UP_1 &&
           bb_cleared_keys[1] == PEO_BB_KEY_HANDS_UP_2);
    peo_ped_set_handcuffs(created, 0);
    assert(bb_clears == 2 && custody.lookups == 4 && custody.sets == 2);
    peo_task_go_to_entity(created, (PeoEntityRef){9, 24}, 3500, 1.25f, 2.f);
    peo_task_enter_vehicle(created, (PeoEntityRef){103, 42}, 6500, -1, 1.5f, 16);
    peo_task_gang_run_to(created, road);
    peo_veh_halt((PeoEntityRef){103, 42}, 6.f, 3);
    peo_task_veh_drive_wander(created, (PeoEntityRef){103, 42}, 14.f, 0xC002C);
    assert(custody.approaches == 1 && custody.entries == 1);
    puts("PASS handcuff component owner, missing component, approach and enter vehicle ABI");
}

static void test_call_abi(void) {
    phone.allowed = 1;
    phone.model = 0xbadc0ffe12345678ULL;
    phone.state = -1;
    assert(!peo_mobile_begin_call((PeoEntityRef){0}));
    phone.active = 1;
    assert(!peo_mobile_begin_call(created));
    phone.active = 0;
    phone.state = 7;
    assert(!peo_mobile_begin_call(created));
    phone.state = -1;
    phone.allowed = 0;
    assert(!peo_mobile_begin_call(created));
    phone.allowed = 1;
    phone.model = 0;
    assert(!peo_mobile_begin_call(created) && !phone.creates);
    phone.model = 0xbadc0ffe12345678ULL;
    assert(peo_mobile_begin_call(created) && phone.creates == 1);
    assert(peo_ui_close_all());
    puts("PASS handset gates, 64-bit phone model and ui close ABI");
}

static void test_hud(void) {
    hud.ready = 1;
    g_current_frame = NULL;
    assert(!peo_hud_show_welcome());
    peo_hud_show_text("no frame");
    g_current_frame = &frame;
    frame.now_ms = 20000;
    frame.player_valid = 0;
    assert(!peo_hud_show_welcome());
    peo_hud_show_text("loading");
    frame.player_valid = 1;
    frame.mission_suspended = 1;
    assert(!peo_hud_show_welcome());
    peo_hud_show_text("mission");
    frame.mission_suspended = 0;
    hud.ready = 0;
    assert(!peo_hud_show_welcome());
    peo_hud_show_text("HUD unavailable");
    assert(!hud.writes && !hud.shows);
    hud.ready = 1;
    frontend = NULL;
    assert(!peo_hud_show_welcome() && !hud.welcomes);
    frontend = (uint8_t *)&hud + 4;
    assert(peo_hud_is_ready() && !peo_hud_show_welcome() && !hud.welcomes);
    frontend = &hud;
    assert(peo_hud_show_welcome() && hud.welcomes == 1 && !hud.writes && !hud.shows);
    peo_hud_show_text("accepted");
    assert(hud.shows == 1 && hud.duration == 1500 && !strcmp(hud.text, "accepted"));
    peo_hud_show_text("canceled");
    assert(hud.shows == 2 && hud.duration == 1500 && !strcmp(hud.text, "canceled"));
    assert(hud.welcomes == 1);
    puts("PASS separate welcome help text and 1500ms routine feedback");
}

static void test_common_guards(void) {
    static PeoControlPage ctrl;
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    peo_config_set_defaults(&ctrl.cfg);
    g_current_frame = &frame;
    switching = 1;
    assert(!peo_mission_guard_update(0)); /* no native queries before player validation */
    frame.player_valid = 1;
    assert(peo_mission_guard_update(1));
    switching = 0;
    cutscene = 1;
    assert(peo_mission_guard_update(2100));
    cutscene = 0;
    assert(peo_mission_guard_update(4099) && !peo_mission_guard_update(4100));
    language = 0x11111U;
    update_language(10);
    assert(peo_language_chinese() && language_is_chinese(0x22222U));
    language = 0x08659ed8U;
    update_language(200);
    assert(peo_language_chinese());
    update_language(3010);
    assert(!peo_language_chinese() && language_is_chinese(9) && language_is_chinese(12));
    PeoEntityRef owner = {1,2};
    population = 0;
    assert(!peo_ped_is_ambient(created));
    population = 5;
    assert(peo_ped_is_ambient(created));
    assert(!protected_by_script(created, owner));
    population = 6;
    assert(!peo_ped_is_ambient(created));
    assert(protected_by_script(created, owner));
    population = 7;
    assert(protected_by_script(created, owner));
    remember_owned_ped(created, owner);
    assert(!peo_ped_is_ambient(created));
    assert(!protected_by_script(created, owner));
    assert(protected_by_script((PeoEntityRef){9,24}, owner));
    assert(protected_by_script(created, (PeoEntityRef){1,3}));
    scripted = 1;
    population = 5;
    assert(!peo_ped_is_ambient(created));
    assert(protected_by_script(created, owner));
    scripted = population = frame.player_valid = 0;
    peo_ctrl_page_va = 0;
    g_current_frame = NULL;
    puts("PASS switch, cutscene, cooldown, localization and script-owned actor isolation");
}

static void test_ped_handoff(void) {
    PeoEntityRef owner = {1,2}, other = {9,24};
    PeoPedSnap member = {.ref = created, .ptr = actor, .slot = 0x60001, .incident_id = 123};
    PeoPedSnap neighbor = {.ref = other, .ptr = actors[161], .slot = member.slot, .incident_id = 456};
    g_current_frame = &frame;
    frame.player_valid = 1;
    frame.player_ref = owner;
    frame.ped_count = frame.camera_extra_count = 2;
    frame.camera_extra = s_camera_extra;
    frame.peds[0] = s_camera_extra[0] = member;
    frame.peds[1] = s_camera_extra[1] = neighbor;
    population = 7;
    remember_owned_ped(created, owner);
    remember_owned_ped(other, owner);
    PeoSharedArrestSlot *session = &g_peo_shared_arrests[1];
    *session = (PeoSharedArrestSlot){.active = 1, .suspect_slot = member.slot, .suspect_ref = other};
    peo_ped_set_no_longer_needed((PeoEntityRef){0});
    assert(!ped_handoffs && !protected_by_script(created, owner));
    peo_ped_set_no_longer_needed(created);
    assert(ped_handoffs == 1 && protected_by_script(created, owner) && !protected_by_script(other, owner));
    assert(frame.ped_count == 2 && frame.camera_extra_count == 2);
    for (int i = 0; i < 2; ++i) {
        const PeoPedSnap *samples = i ? frame.camera_extra : frame.peds;
        assert(samples[0].is_dead && !samples[0].ptr && !samples[0].slot &&
               !peo_ref_valid(samples[0].ref) && samples[0].incident_id == PEO_INCIDENT_NONE);
        assert(peo_ref_equal(samples[1].ref, other) && samples[1].ptr == neighbor.ptr &&
               !samples[1].is_dead && samples[1].slot == member.slot && samples[1].incident_id == 456);
    }

    /* A matching arrest can complete the handoff. The camera and script
     * ownership exemption expire independently, even on that frame. */
    frame.peds[0] = s_camera_extra[0] = member;
    session->suspect_ref = created;
    remember_owned_ped(created, owner);
    peo_ped_set_no_longer_needed(created);
    assert(ped_handoffs == 2 && protected_by_script(created, owner));
    assert(frame.peds[0].ptr == actor && peo_ref_equal(frame.peds[0].ref, created));
    assert(frame.camera_extra[0].is_dead && !frame.camera_extra[0].ptr);
    ++session->suspect_slot;
    peo_ped_set_no_longer_needed(created);
    assert(ped_handoffs == 3 && !frame.peds[0].ptr);

    /* Real deletion must invalidate a matching session's snapshot too. */
    member.is_cop = 1;
    frame.cop_count = 1;
    frame.peds[0] = s_camera_extra[0] = member;
    *session = (PeoSharedArrestSlot){.active = 1, .cop_slot = member.slot, .cop_ref = created};
    peo_ped_set_no_longer_needed(created);
    assert(ped_handoffs == 4 && frame.peds[0].ptr == actor && frame.cop_count == 1);
    s_camera_extra[0] = member;
    remember_owned_ped(created, owner);
    peo_ent_delete(created);
    assert(!frame.cop_count && !frame.peds[0].ptr && !frame.camera_extra[0].ptr);
    assert(protected_by_script(created, owner) && !protected_by_script(other, owner));

    *session = (PeoSharedArrestSlot){0};
    g_current_frame = NULL;
    remember_owned_ped(created, owner);
    peo_ped_set_no_longer_needed(created);
    assert(ped_handoffs == 5 && protected_by_script(created, owner));
    population = 0;
    frame = (PeoFrameCtx){0};
    memset(own_peds, 0, sizeof(own_peds));
    memset(s_camera_extra, 0, sizeof(s_camera_extra));
    puts("PASS released ped snapshot, camera, ownership, exact arrest handoff and generation isolation");
}

static void test_wanted_report_args(void) {
    PeoControlPage ctrl = {0};
    peo_config_set_defaults(&ctrl.cfg);
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    assert(ctrl.cfg.crime_attach_description == 1);
    peo_raise_wanted_report(NULL, 1, 1);
    peo_raise_wanted_report(actor, 0, 0);
    assert(!wanted_args.calls);
    for (int details = 0; details <= 1; ++details) {
        ctrl.cfg.crime_attach_description = details;
        for (int seen = 0; seen <= 1; ++seen) {
            peo_raise_wanted_report(actor, 3, seen);
            assert(wanted_args.stars == 3 && wanted_args.spotted == seen && wanted_args.description == details);
        }
        peo_raise_wanted(actor, 6);
        assert(wanted_args.stars == 5 && wanted_args.spotted == 1 && wanted_args.description == details);
    }
    peo_ctrl_page_va = 0;
    peo_raise_wanted_report(actor, 1, 0);
    assert(wanted_args.calls == 7 && !wanted_args.spotted && wanted_args.description == 1);
    puts("PASS PS5 wanted arguments, civilian search, police sight and appearance description switch");
}

static void test_snapshot_identity(void) {
    const uint32_t slot = 0x60001, incident = 0x20000;
    const int32_t level = 3, score = 720;
    uintptr_t owner = (uintptr_t)actor | 7U;
    sample.enabled = 1;
    sample.position = (PeoVec3){12.f, 3.f, 5.f};
    memcpy(sample.c4a + OFF_C4A_OWNER_PED, &owner, sizeof(owner));
    memcpy(sample.c4a + OFF_C4A_WANTED_LEVEL, &level, sizeof(level));
    memcpy(sample.c4a + OFF_C4A_WANTED_SCORE, &score, sizeof(score));
    memcpy(sample.c4a + OFF_C4A_INCIDENT_HANDLE, &incident, sizeof(incident));
    ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 3;
    memcpy((uint8_t *)actor + OFF_ENTITY_SLOT, &slot, sizeof(slot));
    PeoPedSnap snap;
    assert(read_ped_snapshot(&frame, created, &snap, SNAP_FRAME, NULL, 0));
    assert(snap.wanted_level == level && snap.wanted_score == score && snap.incident_id == incident);
    assert(snap.ptr == actor && snap.slot == slot && snap.in_vehicle && snap.pos.x == 12.f);
    assert(peo_ped_snapshot_current(&snap));
    missing_ped = 1;
    assert(!peo_ped_snapshot_current(&snap) && !fake_lock_depth);
    missing_ped = 0;
    sample.replaced = 1;
    assert(!peo_ped_snapshot_current(&snap));
    sample.replaced = 0;
    ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 2;
    assert(!peo_ped_snapshot_current(&snap));
    ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 3;
    PeoPedSnap recycled = snap;
    recycled.slot ^= 0x1000000;
    assert(!peo_ped_snapshot_current(&recycled) && !fake_lock_depth);

    /* A component from a different ped must not transfer its case or signal a clear. */
    owner = (uintptr_t)actors[161];
    memcpy(sample.c4a + OFF_C4A_OWNER_PED, &owner, sizeof(owner));
    assert(!read_ped_snapshot(&frame, created, &snap, SNAP_FRAME, NULL, 0));
    assert(!snap.ptr && !snap.slot && !snap.wanted_level && !snap.wanted_score &&
           snap.incident_id == PEO_INCIDENT_NONE);
    assert(sample.components == 2);
    owner = (uintptr_t)actor;
    memcpy(sample.c4a + OFF_C4A_OWNER_PED, &owner, sizeof(owner));

    /* A native query can outlive the original ped. Reject without reading its replacement. */
    for (int fault = PED_REPLACED; fault <= PED_SLOT_CHANGED; ++fault) {
        sample.fault = (enum SnapshotFault)fault;
        assert(!read_ped_snapshot(&frame, created, &snap, SNAP_FRAME, NULL, 0));
        assert(!snap.ptr && !snap.slot && !peo_ref_valid(snap.ref) && sample.components == 2);
        assert(!fake_lock_depth);
        sample.replaced = 0;
        ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 3;
        memcpy((uint8_t *)actor + OFF_ENTITY_SLOT, &slot, sizeof(slot));
    }
    sample.fault = PED_STABLE;
    unsigned before = sample.coords;
    assert(!read_ped_snapshot(&frame, created, &snap, SNAP_REPORTED, actors[161], slot));
    ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 2;
    assert(!read_ped_snapshot(&frame, created, &snap, SNAP_SPAWN, NULL, 0));
    assert(sample.coords == before && !fake_lock_depth);
    ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 3;

    /* Dispatch officers in another script can testify without entering the
     * task roster. Cinematics and missions remain completely isolated. */
    static PeoControlPage witness_control;
    peo_config_set_defaults(&witness_control.cfg);
    peo_ctrl_page_va = (uintptr_t)&witness_control;
    PeoFrameCtx scene = {.player_ref={10, 28}, .player_valid=1};
    population = 7;
    frame_append_ped(&scene, created);
    assert(!scene.ped_count && !scene.witness_cop_count);
    fixture_cop = scripted = 1;
    frame_append_ped(&scene, created);
    assert(!scene.ped_count && !scene.witness_cop_count);
    scripted = 0;
    scene.mission_suspended = 1;
    frame_append_ped(&scene, created);
    assert(!scene.ped_count && !scene.witness_cop_count);
    scene.mission_suspended = 0;
    frame_append_ped(&scene, created);
    assert(!scene.ped_count && !scene.cop_count && scene.witness_cop_count == 1);
    assert(scene.witness_cops[0].is_cop && scene.witness_cops[0].ptr == actor);
    fixture_fallen = 1;
    frame_append_ped(&scene, created);
    assert(scene.fallen_cop_count == 1 && scene.fallen_cops[0].is_dead);
    assert(!scene.ped_count && !scene.cop_count && scene.witness_cop_count == 1 && !scene.witness_cops[0].is_dead);
    fixture_fallen = 0;
    population = 5;
    frame_append_ped(&scene, created);
    assert(scene.cop_count == 1 && scene.ped_count == 1);
    fixture_cop = population = 0;
    peo_ctrl_page_va = 0;

    /* Camera extras use the passenger's current native position for the range check. */
    s_camera_refs[0] = created;
    sample.position.x = PEO_CAMERA_RANGE + 1.f;
    camera_extras(&frame, 1);
    assert(!frame.camera_extra_count);
    sample.position.x = 12.f;
    camera_extras(&frame, 1);
    assert(frame.camera_extra_count == 1 && frame.camera_extra[0].in_vehicle &&
           frame.camera_extra[0].pos.x == 12.f && frame.camera_extra[0].incident_id == incident);
    memset(&sample, 0, sizeof(sample));
    memset(actor, 0, sizeof(actor));
    frame = (PeoFrameCtx){0};
    puts("PASS passenger coordinates, recycled ped, type, slot and law component owner isolation");
}

static void test_camera_capacity(void) {
    PedSelection law = {0}, camera = {0};
    int actors[PEO_MAX_SCANNED_PEDS + 1];
    for (int i = 0; i < PEO_MAX_SCANNED_PEDS; ++i) {
        select_nearby(&law, &actors[i], -1.f);
        select_nearby(&camera, &actors[i], 100.f + i);
    }
    int *nearest = &actors[PEO_MAX_SCANNED_PEDS];
    select_nearby(&law, nearest, 1.f);
    select_nearby(&camera, nearest, 1.f);
    assert(law.count == PEO_MAX_SCANNED_PEDS && camera.count == law.count);
    for (int i = 0; i < law.count; ++i) assert(law.items[i].ped != nearest);
    assert(camera.items[camera.count - 1].ped == nearest && camera.worst == camera.count - 2);
    puts("PASS camera retains a nearby civilian even when all law slots are reserved");
}

static void test_task_ownership(void) {
    static PeoControlPage ctrl;
    static PeoFrameCtx ctx;
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    ctrl.cfg.debug_log = 1;
    g_current_frame = &ctx;
    PeoEntityRef player = {1, 8}, ped = {7, 11}, other = {7, 12};
    ctx.peds[0] = (PeoPedSnap){.ref=ped, .slot=77};
    ctx.ped_count = 1;
    uint32_t start = UINT32_MAX - 900U;
    task_policy_begin(&g_task_policy, player, start);
    ctrl.tel.script_stage = PEO_STAGE_POLICE;
    assert(peo_task_can_issue(ped) && !g_task_policy.count);
    peo_task_stand_still(ped, 1200);
    peo_task_stand_still(ped, 1200);
    ctrl.tel.script_stage = PEO_STAGE_CALLOUTS;
    assert(!peo_task_can_issue(ped) && peo_task_can_issue(other));
    peo_task_stand_still(ped, 1200);
    peo_task_stand_still(other, 1200);
    assert(stand_tasks == 3);
    task_policy_begin(&g_task_policy, player, start); /* New frame, identical clock. */
    assert(peo_task_can_issue(ped));
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){.active=1, .cop_ref=other, .transport_driver_slot=77};
    assert(!peo_task_can_issue(ped) && !peo_task_can_issue(other));
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){0};
    peo_register_gang_member_slot(77);
    ctrl.tel.script_stage = PEO_STAGE_PURSUIT;
    assert(!peo_task_can_issue(ped));
    ctrl.tel.script_stage = PEO_STAGE_GANG;
    assert(peo_task_can_issue(ped));
    peo_unregister_gang_member_slot(77);
    peo_task_release_crew(ped);
    ctrl.tel.script_stage = PEO_STAGE_PURSUIT;
    task_policy_begin(&g_task_policy, player, start + 2999U);
    assert(!peo_task_can_issue(ped) && peo_task_can_issue(other));
    peo_task_stand_still(ped, 1200);
    assert(stand_tasks == 3);
    ctrl.tel.script_stage = PEO_STAGE_ARREST;
    assert(peo_task_can_issue(ped));
    ctrl.tel.script_stage = PEO_STAGE_PURSUIT;
    task_policy_begin(&g_task_policy, player, start + 3000U);
    assert(peo_task_can_issue(ped));
    peo_task_release_crew(ped);
    task_policy_begin(&g_task_policy, other, start + 3001U);
    assert(peo_task_can_issue(ped));
    for (unsigned i=0; i<PEO_TASK_CAP; ++i)
        assert(task_authorize((PeoEntityRef){i+100, 1}, PEO_STAGE_GANG, 1));
    assert(!peo_task_can_issue(other));
    assert(!peo_task_can_issue((PeoEntityRef){100, 1}));
    task_policy_begin(&g_task_policy, (PeoEntityRef){0}, 0);
    g_current_frame = NULL;
    peo_ctrl_page_va = 0;
    puts("PASS task ownership, native calls, generation, crew release, clock wrap and arrest priority");
}

static void test_wearables(void) {
    _Alignas(8) uint8_t meta[4][0x60] = {0};
    uint64_t rows[2][15] = {{0}}, keys[4] = {1, 2, 3, 4};
    PeoWearable kit[4];
    wear_pools[14] = (uintptr_t)wear_data;
    wear_pools[15] = sizeof(wear_data);
    uint32_t count = 4;
    memcpy(wear_data+0x160,&count,sizeof count);
    for (int i=0;i<2;i++) {
        uint64_t page_address = (uintptr_t)rows[i];
        memcpy(wear_data+0x168+i*8,&page_address,8);
    }
    for (unsigned i=0;i<4;i++) {
        uint32_t category=0x2300U+i;
        memcpy(meta[i]+0x54,&category,4);
        rows[i/3][5*(i%3)] = (uintptr_t)meta[i];
        rows[i/3][5*(i%3)+1] = (uintptr_t)&keys[i];
    }
    assert(peo_worn_items(created,kit,4)==4 && kit[3].category==0x2303 && kit[3].item_variant==4);
    assert(!peo_worn_items(created,kit,3));
    rows[1][1]=0;
    assert(!peo_worn_items(created,kit,4));
    wear_indices[15]=UINT16_MAX;
    assert(!peo_worn_items(created,kit,4) && !fake_lock_depth);
    puts("PASS wardrobe page boundary, malformed entry, missing component and lock release");
}

int main(void) {
    test_world_clock();
    test_camera_capacity();
    test_common_guards();
    test_ped_handoff();
    test_snapshot_identity();
    test_wanted_report_args();
    PeoEntityRef gunner = {19, 21}, objective = {27, 39};
    peo_task_gang_air_fire(gunner, gunner, 0);
    peo_task_gang_air_fire((PeoEntityRef){0}, objective, 1);
    peo_task_gang_air_fire(gunner, (PeoEntityRef){0}, 0);
    assert(!air_tasks);
    peo_task_gang_air_fire(gunner, objective, 0);
    peo_task_gang_air_fire(gunner, objective, 1);
    assert(air_tasks == 2);
    puts("PASS cabin gunner task arguments, empty vehicle and coordinate targets, identity guards");
    _Static_assert(sizeof(actor) > OFF_ENTITY_SLOT + 4, "actor fixture");
    ped_pool[0] = (uintptr_t)actors;
    ped_pool[1] = ((uint64_t)163 << 32) | sizeof(actor);
    ped_pool[4] = (uintptr_t)flags;
    ped_pool[5] = 1;
    for (int i = 0; i < 162; ++i) flags[i] = 1;
    ((uint8_t *)actor)[OFF_ENTITY_TYPE_BYTE] = 3;
    actor[OFF_ENTITY_MODEL_INFO / 8] = (uintptr_t)descriptor;
    frame.player_valid = 1;
    frame.player_ref = (PeoEntityRef){1, 1};
    PeoAsyncPedSpawn a = {0}, b = {0};
    PeoVec3 pos = {0};
    PeoEntityRef result = {0};
    uint32_t slot = 0x60001;
    memcpy((uint8_t *)actor + OFF_ENTITY_SLOT, &slot, sizeof(slot));
    test_wearables();
    PeoVec3 first = {0.2f, -0.1f, 0.9f};
    assert(peo_async_ped_start(&a, &frame, 7, first, -1.25f, 1, 2) == 1);
    frame.now_ms = 100;
    assert(!peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1));
    assert(!b.active && requests == 1);
    assert(peo_async_ped_poll(&a, &frame, &result, NULL) == 0);
    assert(a.active && a.spawn_sent && a.raw_handle == 42 && !peo_ref_valid(result));
    frame.now_ms += 50;
    assert(!peo_async_ped_poll(&a, &frame, &result, NULL));
    PeoPedSnap *p = &frame.peds[0];
    frame.ped_count = PEO_MAX_SCANNED_PEDS;
    assert(a.occupied[161 >> 3] & (1U << (161 & 7)));
    flags[162] = 1;
    live = created;
    /* 第 163 个角色没有进入帧快照，也能在后续帧中唯一匹配。 */
    void *claimed = NULL;
    assert(peo_async_ped_poll(&a, &frame, &result, &claimed) == 1 && claimed == actor);
    assert(peo_ref_equal(result, created) && releases == 1 && !a.active && a.extra_u8 == 2 && ped_calls == 1);
    PeoPedSnap restored = {0};
    assert(peo_read_reported_ped(&frame, created, actor, slot, &restored));
    assert(restored.ptr == actor && restored.slot == slot && peo_ref_equal(restored.ref, created));
    assert(!peo_read_reported_ped(&frame, created, actors[161], slot, &restored));
    assert(!peo_read_reported_ped(&frame, created, actor, slot + 1, &restored));
    scripted = 1;
    assert(!peo_read_reported_ped(&frame, created, actor, slot, &restored));
    scripted = 0;
    *p = (PeoPedSnap){.ref = created, .ptr = actor, .slot = slot};
    g_current_frame = &frame;
    peo_ent_delete(result);
    assert(p->is_dead && !p->ptr && !peo_ref_valid(p->ref));
    frame.now_ms = 400;
    /* 两个全新的同模、同位置行人均匹配，拒绝认领任何一个。 */
    memcpy(actors[161], actor, sizeof(actor));
    uint32_t other_slot = 0x60002;
    memcpy((uint8_t *)actors[161] + OFF_ENTITY_SLOT, &other_slot, sizeof(other_slot));
    flags[161] = flags[162] = 0;
    assert(peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1) == 1);
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL));
    flags[161] = flags[162] = 1;
    assert(peo_async_ped_poll(&b, &frame, &result, &claimed) == -1);
    assert(!peo_ref_valid(result) && !claimed && releases == 2 && !b.active);
    frame.now_ms = 800;
    assert(peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1) == 1);
    peo_async_ped_cancel(&b);
    peo_async_ped_cancel(&b);
    assert(releases == 3 && !b.active);
    frame.now_ms = 1200;
    assert(peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1) == 1);
    frame.now_ms += 5000;
    assert(peo_async_ped_poll(&b, &frame, &result, NULL) == -1 && releases == requests);
    flags[161] = 0;
    assert(peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1) == 1);
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL));
    /* 已占用槽即使引用和模型都吻合也不得认领。 */
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL));
    peo_async_ped_cancel(&b);
    assert(releases == requests);
    /* 只匹配模型低 32 位、相邻生成点和已被其他请求占用均不足以认领。 */
    for (int i = 0; i < 3; ++i) {
        frame.now_ms += 400;
        flags[162] = 0;
        PeoVec3 point = {i == 1 ? 0.8f : 0.f, 0, 0};
        uint64_t model = i == 0 ? 0x100000007ULL : 7ULL;
        assert(peo_async_ped_start(&b, &frame, model, point, 0, 4, 1) == 1);
        assert(!peo_async_ped_poll(&b, &frame, &result, NULL));
        if (i == 2) peo_register_gang_member_slot(slot);
        flags[162] = 1;
        assert(!peo_async_ped_poll(&b, &frame, &result, &claimed));
        assert(!claimed && !peo_ref_valid(result));
        if (i == 2) peo_unregister_gang_member_slot(slot);
        frame.now_ms += 4001;
        assert(peo_async_ped_poll(&b, &frame, &result, NULL) == -1 && releases == requests);
    }
    /* Only separated seats of a parked ground crew tolerate a small placement correction. */
    for (int outside = 0; outside <= 1; ++outside) {
        frame.now_ms += 500;
        flags[162] = 0;
        PeoVec3 point = {outside ? 1.2f : 0.8f, 0, 0};
        assert(peo_async_ped_start(&b, &frame, 7, point, 0, 4, 1) == 1);
        b.separated_seats = 1;
        assert(!peo_async_ped_poll(&b, &frame, &result, NULL));
        flags[162] = 1;
        assert(peo_async_ped_poll(&b, &frame, &result, &claimed) == !outside);
        assert(outside ? !claimed : claimed == actor);
        peo_async_ped_cancel(&b);
    }
    frame.now_ms += 500;
    /* 脚本未就绪或队列满时退避，受理后即使实体未出现也不重复提交。 */
    flags[162] = 0;
    ped_status = 2;
    ped_id = -1;
    unsigned before = ped_calls;
    assert(peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1) == 1);
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL) && !b.spawn_sent);
    frame.now_ms += 249;
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL) && ped_calls == before + 1);
    ped_status = 1;
    ++frame.now_ms;
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL) && ped_calls == before + 2);
    ped_status = 5;
    ped_id = 0;
    frame.now_ms += 250;
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL) && b.spawn_sent);
    frame.now_ms += 500;
    assert(!peo_async_ped_poll(&b, &frame, &result, NULL) && ped_calls == before + 3);
    peo_async_ped_cancel(&b);
    for (ped_status = 3; ped_status <= 5; ++ped_status) {
        frame.now_ms += 400;
        ped_id = ped_status == 5 ? -1 : 42;
        assert(peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1) == 1);
        assert(peo_async_ped_poll(&b, &frame, &result, NULL) < 0 && !b.active && releases == requests);
    }
    puts("PASS ped queue ABI, rejection, bounded retries, delayed results and ambiguity");
    frame.mission_suspended = 1;
    assert(peo_async_ped_start(&b, &frame, 7, pos, 0, 1, 1) < 0);
    puts("PASS creation identity, bystander rejection, timeout, cancel and snapshot");
    test_vehicle_loading();
    test_vehicle_generations();
    test_police_vehicles();
    test_camera_pool();
    test_custody_tasks();
    test_call_abi();
    test_hud();
    test_task_ownership();
    assert(fake_lock_depth == 0);
}
