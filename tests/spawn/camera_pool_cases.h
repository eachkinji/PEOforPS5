/* In-memory vehicle pool, independent of the custody and spawn fixtures. */
enum { FLEET_SIZE = 144 };
static struct {
    int enabled, swap_during_coords;
    unsigned builds, law_calls, coords;
    uint64_t objects[FLEET_SIZE][32], info[FLEET_SIZE][15];
    uint32_t flags[FLEET_SIZE];
    PeoVec3 pos[FLEET_SIZE];
    unsigned char law[FLEET_SIZE], dead[FLEET_SIZE];
} fleet;

static void fleet_reset(void) {
    memset(&fleet, 0, sizeof fleet);
    fleet.enabled = 1;
    fleet.swap_during_coords = -1;
    veh_pool[0] = (uintptr_t)fleet.objects;
    veh_pool[1] = ((uint64_t)FLEET_SIZE << 32) | sizeof(fleet.objects[0]);
    veh_pool[4] = (uintptr_t)fleet.flags;
    veh_pool[5] = 0x1ffff;
}

static void fleet_add(unsigned i, uint64_t key, int law, float x, float z) {
    assert(i < FLEET_SIZE);
    uint8_t *obj = (uint8_t *)fleet.objects[i];
    uint32_t slot = 0x85040000U | i;
    int16_t cell = (int16_t)(x / 32.f);
    float local = x - cell*32.f;
    memcpy(obj+0x70, &local, sizeof local);
    memcpy(obj+0x7c, &cell, sizeof cell);
    memcpy(obj+OFF_ENTITY_SLOT, &slot, sizeof slot);
    obj[OFF_ENTITY_TYPE_BYTE] = 2;
    fleet.objects[i][OFF_ENTITY_MODEL_INFO/8] = (uintptr_t)fleet.info[i];
    fleet.info[i][OFF_MODELINFO_KEY/8] = key;
    fleet.flags[i] = 0x1ffffU;
    fleet.law[i] = law;
    fleet.pos[i] = (PeoVec3){x, 0.f, z};
}

static void fleet_build(void *p, PeoEntityRef *ref) {
    uintptr_t diff = (uintptr_t)p - (uintptr_t)fleet.objects;
    unsigned i = (unsigned)(diff / sizeof fleet.objects[0]);
    assert(fake_lock_depth == 1 && i < FLEET_SIZE && p == fleet.objects[i] && fleet.flags[i]);
    *ref = (PeoEntityRef){1U+i, 0xF00D01234567ULL};
    ++fleet.builds;
}

static void *fleet_resolve(PeoEntityRef ref) {
    assert(fake_lock_depth == 1);
    if (!ref.lo || ref.lo > FLEET_SIZE || ref.hi != 0xF00D01234567ULL || !fleet.flags[ref.lo-1U])
        return NULL;
    return fleet.objects[ref.lo-1U];
}

static int fleet_bool(uint32_t rva, uint64_t *args, int32_t n) {
    assert(!fake_lock_depth && args && n >= 2 && args[0] && args[0] <= FLEET_SIZE);
    unsigned i = (unsigned)args[0]-1U;
    if (rva == NAT_ENTITY_DOES_ENTITY_EXIST)
        return args[1] == 0xF00D01234567ULL && fleet.flags[i];
    if (rva == NAT_ENTITY_IS_ENTITY_DEAD) {
        assert(n == 3);
        return fleet.dead[i];
    }
    assert(rva == NAT_VEHICLE__IS_LAW_ENFORCEMENT_VEHICLE && n == 2);
    ++fleet.law_calls;
    return fleet.law[i];
}

static PeoVec3 fleet_coords(uint64_t *args, int32_t n) {
    assert(!fake_lock_depth && n == 3 && args[0] && args[0] <= FLEET_SIZE);
    int i = (int)args[0]-1;
    if (i == fleet.swap_during_coords)
        ((uint8_t *)fleet.objects[i])[OFF_ENTITY_SLOT+3] ^= 0x40;
    ++fleet.coords;
    return fleet.pos[i];
}

static void test_camera_pool(void) {
    const uint64_t stanier = 0xBF0A70C52349C98FULL, polmav = 0x58FC7079F9A30ABAULL;
    const uint64_t buzzard = 0x964E35F77D2E6F77ULL, crake = 0x785D0AEFE4DFABBBULL;
    const uint64_t excluded[] = {
        0x4788466D317AC90CULL, 0x12AD0BECCB5DE87CULL, /* Police boat, coastguard */
        0x6C0088BE0B1440A1ULL, 0x9E726DFFC8D22DECULL, /* Plane, motorcycle */
        0x4B82320CC5293143ULL, 0xFDA9BEA1D416F987ULL, /* Verus, Blast */
        0x3B0670BEA7102573ULL, 0x9F174535F0776A5BULL, /* Ambulance, firetruck */
        0x00000000F9A30ABAULL, 0x000000002349C98FULL /* Only the low halves match. */
    };
    PeoVec3 center = {0};
    PeoCameraVehicle out[PEO_CAMERA_VEHICLES+1] = {0};
    fleet_reset();
    for (unsigned i = 0; i < sizeof excluded / sizeof excluded[0]; ++i)
        fleet_add(i, excluded[i], 1, 10, 0);
    fleet_add(20, polmav, 0, 506, 0);
    fleet_add(21, stanier, 1, -187, 0);
    fleet_add(22, polmav, 1, 0, 0);
    ((uint8_t *)fleet.objects[22])[OFF_ENTITY_TYPE_BYTE] = 3;
    fleet_add(23, stanier, 1, 1, 0);
    fleet.objects[23][OFF_ENTITY_MODEL_INFO/8] = 0;
    assert(!peo_camera_vehicles(center, NULL, 2) && !peo_camera_vehicles(center, out, 0));
    assert(!peo_camera_vehicles(center, out, 2) && !fleet.builds && !fleet.law_calls);
    fleet_add(30, stanier, 1, -180, 0);
    fleet_add(31, stanier, 0, 50, 0);
    fleet_add(32, car_key, 1, -45, 0); /* Burrito with a law flag */
    fleet_add(33, stanier, 1, 30, 180);
    fleet_add(34, stanier, 1, 25, 0);
    fleet.dead[34] = 1;
    fleet_add(35, polmav, 0, 300, 400);
    fleet_add(36, polmav, 0, 300, 401);
    fleet_add(37, buzzard, 0, 0, 30);
    fleet_add(38, buzzard, 1, 0, 80);
    fleet_add(39, crake, 1, 0, 100);
    fleet_add(40, stanier, 1, 12, 0);
    fleet.swap_during_coords = 40;
    assert(peo_camera_vehicles(center, out, 32) == 5 && fleet.law_calls == 9);
    assert(out[0].model == car_key && out[1].model == stanier && !out[0].air && !out[1].air);
    assert(out[2].air && out[2].model == buzzard && out[3].model == crake);
    assert(out[4].air && out[4].model == polmav && out[4].slot == 0x85040023U);

    /* A selected channel has no range gate, but every part of its identity matters. */
    PeoCameraVehicle v = out[4];
    unsigned reads = fleet.coords;
    fleet.pos[35].x = 1200.f;
    assert(peo_camera_vehicle_current(&v) && fleet.coords == reads && fleet.law_calls == 9);
    assert(!peo_camera_vehicle_current(NULL));
    v.ref.hi ^= 1ULL << 48;
    assert(!peo_camera_vehicle_current(&v));
    v = out[4];
    v.air = 0;
    assert(!peo_camera_vehicle_current(&v));
    v = out[4];
    v.slot ^= 1U << 29;
    assert(!peo_camera_vehicle_current(&v));
    v = out[4];
    fleet.dead[35] = 1;
    assert(!peo_camera_vehicle_current(&v));
    fleet.dead[35] = 0;
    fleet.info[35][OFF_MODELINFO_KEY/8] ^= 1ULL << 57;
    assert(!peo_camera_vehicle_current(&v));
    fleet.info[35][OFF_MODELINFO_KEY/8] = polmav;
    ((uint8_t *)fleet.objects[35])[OFF_ENTITY_TYPE_BYTE] = 3;
    assert(!peo_camera_vehicle_current(&v));

    /* Full ground section, aircraft near the end, and closer vehicles at later indices. */
    fleet_reset();
    for (unsigned i = 0; i < 110; ++i) fleet_add(i, stanier, 1, 110.f-i, 0);
    for (unsigned i = 120; i < 127; ++i) fleet_add(i, polmav, 0, 100.f, 300.f-i);
    assert(peo_camera_vehicles(center, out, 100) == 32 && !out[32].slot);
    assert(fleet.builds == 48+7 && out[0].ref.lo == 110 && out[27].ref.lo == 83);
    assert(!out[27].air && out[28].air && out[28].ref.lo == 127 && out[31].ref.lo == 124);
    assert(peo_camera_vehicles(center, out, 2) == 2 && !out[0].air && out[1].air);
    memset(fleet.flags, 0, 110*sizeof fleet.flags[0]);
    assert(peo_camera_vehicles(center, out, 32) == 7 && out[6].air);
    veh_pool[5] = 0;
    assert(!peo_camera_vehicles(center, out, 32) && !fake_lock_depth);
    fleet.enabled = 0;
    puts("PASS camera vehicle models, independent air shortlist, bounds, exact slots, death and native-call reuse");
}
