/* Included by game_api.c after read_vehicle_pool(). Discovery never changes
 * AI, vehicle ownership, streaming distance or the custody search budget. */
#pragma once

enum { CAM_POOL_ROAD, CAM_POOL_AIR, CAM_POOL_OTHER, CAM_POOL_TYPES };
#define CAM_POLMAV_KEY 0x58FC7079F9A30ABAULL

/* Build 1.0.2.1 vehicle catalogue, full keys only. Police versions share the
 * base model's key with civilians. Only the dedicated Police Maverick may
 * bypass the runtime law check. Boats, planes, motorcycles, quads, fire and
 * medical vehicles have no entry even if an emergency flag is present. */
static int camera_pool_kind(uint64_t model) {
    switch (model) {
        case 0x964E35F77D2E6F77ULL: /* buzzard */
        case 0x27169B29EB40B641ULL: /* cargobob */
        case 0x785D0AEFE4DFABBBULL: /* crake */
        case 0x7261F9EAA39B720EULL: /* maverick */
        case CAM_POLMAV_KEY:
        case 0xA71A14DE62ABC578ULL: /* seasparrow */
        case 0x1B71D2901009EB57ULL: /* supervolito */
        case 0x82DB2B6C2C21A79AULL: /* swift */
        case 0x8BE72B3190F3264EULL: /* valkyrie */
        case 0xD1AC77F0E14DBC67ULL: /* volatus */
            return CAM_POOL_AIR;
        case 0x3E44C05A19E2EBBDULL: /* apc */
        case 0x090032E09079F6FEULL: /* bison1800 */
        case 0x813B4B530E463889ULL: /* brigade */
        case 0x4A107770FE63D53AULL: /* buffalo */
        case 0x006FB8715D528CAEULL: /* buffalo6 */
        case 0x96F79E5E3405B7E9ULL: /* coquette4 */
        case 0x1E4C5B339626C217ULL: /* gauntlet4 */
        case 0x1226EFAFEE3CCE80ULL: /* granger */
        case 0xEAA63C6E490A96D5ULL: /* granger3600lx */
        case 0x0969E976D376E60BULL: /* landstalker2 */
        case 0xE72C86983FEF4C16ULL: /* lowline */
        case 0xAB8A9425D879B1C4ULL: /* montagne */
        case 0x0BB9FDEFC4BDE3DBULL: /* riot */
        case 0xBF0A70C52349C98FULL: /* stanierg2 */
        case 0xC5DFEB180225A12AULL: /* tempesta */
            return CAM_POOL_ROAD;
    }

    /* Remaining vehicles_cars_*, vans, trucks, buses, Patriot 3, Stockade
     * and Ridgway. Keep the fallback list sorted for binary search. */
    static const uint64_t road[] = {
        0x01A1AE9AB2380F78ULL, 0x04183F18C5BB63B7ULL, 0x047F7E807B407545ULL, /* dominator, bus2_dmg, outlaw */
        0x071F190F26C024CCULL, 0x08B52B6B0C6D8F2CULL, 0x096412BE222F408BULL, /* moocher, chavosxs, feroci */
        0x0BC314DB3E5FF14FULL, 0x0BF60E4074345147ULL, 0x1064EA864C37F874ULL, /* sandkingxt, picador, swamp */
        0x109C27150483CB0FULL, 0x10B562DEC1E138AAULL, 0x1798B68C10F9C5D6ULL, /* dorado, dominatorbuggy, riata */
        0x17CBD2686317A450ULL, 0x17E47FD641C94862ULL, 0x1A57DBC37E9F7092ULL, /* taco, sultan, greta */
        0x218ED6596DF2B209ULL, 0x21D5061307A28EDCULL, 0x233129AD7F008CCFULL, /* marshall, journey, astron */
        0x2334AD44ED971FF4ULL, 0x23C17EE8ED35894AULL, 0x2559BA9E0E35B891ULL, /* schutzen, drafter, trotter */
        0x263BED25BE0A4AFAULL, 0x272CFEA2B47C0A26ULL, 0x2C2AED8CDC208C27ULL, /* impaler6, reclaimerclassic, blista2 */
        0x2C53994D504CB073ULL, 0x2D3AD15FD56BCBC0ULL, 0x2E0B7176D1978A5CULL, /* reclaimer, voyager, dubsta */
        0x2E5F37F8732E594FULL, 0x2F81C06CC0A606B0ULL, 0x30034415462A23E1ULL, /* mule, hustler, vigero3 */
        0x321B763D05866BADULL, 0x334A71C4C0F2E29EULL, 0x370BE17E0B6B7ED5ULL, /* cypher, primo, sugoi */
        0x37BBC46694970469ULL, 0x3907B800D6180FB1ULL, 0x3A3B70BC9FAEDEE9ULL, /* wastelander, pmp700, yosemite */
        0x3D45E1E69EC09232ULL, 0x3E06C57806FDECD2ULL, 0x3F0D910B190DB6FCULL, /* tulip, asterope2, towtruck */
        0x3FF96578A9E94CCEULL, 0x40992EE4E6B8203DULL, 0x42DC813EB4C33611ULL, /* manana, baller8, kamacho */
        0x4491DD0C59FF2889ULL, 0x449A8943A9DA8B26ULL, 0x45F41128D3E3CCE2ULL, /* sungrazer, mb210, growler */
        0x460AE9E4BC7992D1ULL, 0x4892BE1F9E76DE37ULL, 0x48AE8B3AD2BCF538ULL, /* zion2, banshee, stallion */
        0x4956E53AFB9AE09AULL, 0x49BCB0CD2D5CEE43ULL, 0x4BAA0F622BBAB2ADULL, /* sentinelclassic2, coach, xls */
        0x4C4015FEB328AF2CULL, 0x4D2A4F546914F0A4ULL, 0x4D7D198C1208432DULL, /* futo, vamos, wymankitcar */
        0x4F0A932DE35A0E73ULL, 0x4F973E5E23201EB3ULL, 0x5003005B5D442414ULL, /* ridgway, patriot3, bobcatxl */
        0x503D4B6178ED53FFULL, 0x53A3F4AE497E0C3BULL, 0x5414B212485DF7C9ULL, /* schafter3, furia, sandking_4dr */
        0x541613F9417C82BAULL, 0x5C47104599AA0B25ULL, 0x5E9E7A5F19DC7A1AULL, /* infernus2, dominatorclassic, buccaneer */
        0x6034E585C058FD02ULL, 0x606B327520962239ULL, 0x65A46D35B8A9CFADULL, /* bison4, tulip2, ganado */
        0x684A6B97B6B0AC27ULL, 0x6B51DDE796318472ULL, 0x6CA96923A869BA29ULL, /* bus2, chino, arcturus */
        0x6D2E53BDC0867BE1ULL, 0x72373068D9E0599EULL, 0x72439F02BA1A9AC3ULL, /* burrito, stanier, transgressor */
        0x72B512241F9BB986ULL, 0x72D7BF7ED381CA0CULL, 0x72FF33CB56CBAFCBULL, /* shifter, dominator9, caracara4x4 */
        0x78BDE0055076A5DEULL, 0x7BC49229355A3150ULL, 0x7D409A35DAD5745BULL, /* woodland, mambagt, phoenix */
        0x81641535832FBD74ULL, 0x81BDC927EE9C8D03ULL, 0x81C17FD1616D25F4ULL, /* tiptruck, bison, akane */
        0x879E06ECBD2569E2ULL, 0x896C98E9E590C2EBULL, 0x89A0FB6C8537830EULL, /* gresleyxt, yosemite1500, gauntlet5 */
        0x8B94586263CA99C1ULL, 0x8DB3B5E206EACA67ULL, 0x8F3AF4A6D6096AE5ULL, /* bus2_frag, emperor, bison3800 */
        0x8FDCF2BD589C7CA0ULL, 0x910B1F8191B0BE04ULL, 0x9132B1FA6B156C7CULL, /* rentalbus, jugular, emerus */
        0x9694FFEC76339500ULL, 0x96CED66C211414EDULL, 0x96E180FBD7265F71ULL, /* youga2, aleutian, yougaxl */
        0x973E6181F0D879DDULL, 0x98616824B640027AULL, 0x98DF87F7F6F8963DULL, /* tailgater2, thrax, reblagts */
        0x9F29DF31FB88898FULL, 0xA01897A6CC17886AULL, 0xA2D98D0BFF75BABBULL, /* bison900, toros, hauler */
        0xA3BA78A119B73731ULL, 0xA50F1E0137DD851FULL, 0xA6476A758597B199ULL, /* guardiantx2, montagnexl, deviant */
        0xA7F6AF9F0637077CULL, 0xA8E5B3B75595F855ULL, 0xA8F68CE7E46E0D83ULL, /* cheetah2, rubble, impaler5 */
        0xAB50F48174204E80ULL, 0xAB82B7E169E2278EULL, 0xAC66DA55BED1EB5FULL, /* carbonizzare, penumbraff, baller2 */
        0xAE4C6DB4025AB2FEULL, 0xAEBBE86DFF3FAC68ULL, 0xAFB9906D03F76A66ULL, /* bandito, crawler, minivan */
        0xB0BE6E84D970FC62ULL, 0xB1AABBE379E6C06BULL, 0xB30F87FE30CA5AC0ULL, /* parkland, benson, willard */
        0xB6D4DCD1E5ACCBE0ULL, 0xB74B3DC9EF39491EULL, 0xB9B9435DF4F32CE5ULL, /* vitello, walton, declasse500 */
        0xBCAF15C845737BDDULL, 0xBD6121AD56729DC4ULL, 0xBFB1B6CF400D352AULL, /* vivanite, stockade, mesa */
        0xC38702A78B32861BULL, 0xC5101D817A676095ULL, 0xC9B18CF6B7CCF553ULL, /* shuttle, slamvan, dominator7 */
        0xCAD62DB35E82D608ULL, 0xCECE28CC3ED61D3EULL, 0xD13C87879EDBAE35ULL, /* vectre, spritz, cometretro */
        0xD15B07BA93B816BDULL, 0xD3A19CECE719C563ULL, 0xD71B36A1BD18A62CULL, /* hermes, elegy, coquette2 */
        0xD8AD81C94214C243ULL, 0xD955DFF62D34D472ULL, 0xD97CB42A0C5CC67DULL, /* fr36, meritlx, paragon */
        0xD9B8ECE077B55D68ULL, 0xD9DFB2A33DCC6CD0ULL, 0xDA58F0E6EFC40711ULL, /* grouse, packer, animus */
        0xDDEF8843112B2F92ULL, 0xDEAC79748CD8CB2CULL, 0xDFEDAFE6AF0544CAULL, /* biff, contender, jubilee */
        0xE0E74980BEB45423ULL, 0xE10EC77986103679ULL, 0xE1548070616D0EAAULL, /* devanity, cavalcade3, bfinjection4 */
        0xE2DB600C92AC9F01ULL, 0xE35F4C932B2E9C3FULL, 0xE37CF089BDAFE9F0ULL, /* zorrusso, windsor2, neon */
        0xE5735C4129014981ULL, 0xE6D023B848F1A02CULL, 0xEAAF21F38026627DULL, /* stanier55, rebel, coquette */
        0xEBFC100021CE01E2ULL, 0xEEBAE6AD3830E800ULL, 0xEFA16C1FC306C197ULL, /* lasso, airbus, phantom3 */
        0xEFBDE46D13A6E565ULL, 0xF061C09618DF81F2ULL, 0xF1F7FF01F23FE089ULL, /* boxville, comet7, rumpo */
        0xF2126B1FE8E6E83CULL, 0xF213540D1A44A7F7ULL, 0xF2AE22B4FF884488ULL, /* raiden, penumbra, bogan */
        0xF6A2671DB763F034ULL, 0xF859BABFBA9680C7ULL, 0xF8725D4D916C3935ULL, /* allander, intruder, montagnepu */
        0xFBE64412FD712CE6ULL, 0xFC18BB001EEEAB2FULL, 0xFC18EF4CCE88602DULL, /* speedo, schafters, italirsx */
        0xFD47A5EC186F2E11ULL, 0xFD7543F31248CA3AULL, 0xFD9FB6022CD2E727ULL, /* vstr, ruiner, riataclassic */
        0xFDC2384703533C75ULL, 0xFDF0D712CD97F52CULL, /* rancher, hellion */
    };
    unsigned lo = 0, hi = sizeof road / sizeof road[0];
    while (lo < hi) {
        unsigned mid = lo + (hi - lo) / 2;
        if (road[mid] == model) return CAM_POOL_OTHER;
        if (road[mid] < model) lo = mid + 1;
        else hi = mid;
    }
    return -1;
}

/* Only called under the native lock. A slot includes the full generation. */
static uint64_t camera_pool_key(const uint8_t *v) {
    if (!peo_ptr_ok(v) || v[OFF_ENTITY_TYPE_BYTE] != 2U) return 0;
    const uint8_t *info = *(const uint8_t *const *)(v + OFF_ENTITY_MODEL_INFO);
    return peo_ptr_ok(info) ? *(const uint64_t *)(info + OFF_MODELINFO_KEY) : 0;
}

static int camera_pool_matches(const PeoCameraVehicle *v) {
    native_lock_take();
    void *entity = peo_resolve_entity_ref(&v->ref);
    int same = camera_pool_key(entity) == v->model && peo_entity_slot(entity) == v->slot;
    native_lock_drop();
    return same;
}

int peo_camera_vehicle_current(const PeoCameraVehicle *v) {
    if (!v || !v->slot || !v->model || !peo_ref_valid(v->ref)) return 0;
    int kind = camera_pool_kind(v->model);
    return kind >= 0 && (kind == CAM_POOL_AIR) == v->air &&
           peo_ent_exists(v->ref) && !peo_ent_is_dead(v->ref) && camera_pool_matches(v);
}

typedef struct CameraPoolPick {
    unsigned index;
    float distance_sq;
} CameraPoolPick;

/* Stable nearest-first ordering for both the coarse shortlist and exact 3D
 * distances. A later, closer vehicle can displace an early pool entry. */
static int camera_pool_keep(CameraPoolPick *a, int n, int cap, unsigned index, float d2) {
    if (n == cap && d2 >= a[n-1].distance_sq) return n;
    int j = n < cap ? n : cap - 1;
    while (j && a[j-1].distance_sq > d2) {
        a[j] = a[j-1];
        --j;
    }
    a[j] = (CameraPoolPick){index, d2};
    return n < cap ? n+1 : cap;
}

/* Read the complete pool but only issue references for bounded nearby
 * shortlists. Aircraft and known police chassis cannot be crowded out by
 * generic cars. All raw addresses are confined to this critical section. */
enum { CAM_ROAD_PICKS = 48, CAM_AIR_PICKS = 16, CAM_OTHER_PICKS = 16,
       CAM_POOL_PICKS = CAM_ROAD_PICKS + CAM_AIR_PICKS + CAM_OTHER_PICKS };
static float camera_pool_radius(int air) { return air ? 500.f : 180.f; }

static int camera_pool_collect(PeoVec3 center, PeoCameraVehicle *refs) {
    CameraPoolPick picks[CAM_POOL_PICKS];
    const int base[] = {0, CAM_ROAD_PICKS, CAM_ROAD_PICKS + CAM_AIR_PICKS};
    const int limit[] = {CAM_ROAD_PICKS, CAM_AIR_PICKS, CAM_OTHER_PICKS};
    int counts[CAM_POOL_TYPES] = {0};
    EntityPool pool;
    native_lock_take();
    if (!read_vehicle_pool(&pool)) {
        native_lock_drop();
        return 0;
    }
    for (uint32_t i = 0; i < pool.count; ++i) {
        if ((pool.flags[i] & pool.mask) != pool.mask) continue;
        uint8_t *obj = pool.data + (size_t)i * pool.stride;
        float dx = *(float *)(obj + 0x70) + *(int16_t *)(obj + 0x7c) * 32.f - center.x;
        float dy = *(float *)(obj + 0x74) + *(int16_t *)(obj + 0x7e) * 32.f - center.y;
        float d2 = dx*dx + dy*dy;
        float far = camera_pool_radius(1) + 4.f;
        if (!(d2 <= far*far)) continue;
        uint64_t model = camera_pool_key(obj);
        if (!model || !peo_entity_slot(obj)) continue;
        int kind = camera_pool_kind(model);
        if (kind < 0) continue;
        float range = camera_pool_radius(kind == CAM_POOL_AIR) + 4.f;
        if (d2 <= range*range)
            counts[kind] = camera_pool_keep(picks + base[kind], counts[kind], limit[kind], i, d2);
    }
    int n = 0;
    for (int kind = 0; kind < CAM_POOL_TYPES; ++kind) {
        for (int j = 0; j < counts[kind]; ++j) {
            unsigned i = picks[base[kind]+j].index;
            uint8_t *obj = pool.data + (size_t)i * pool.stride;
            PeoCameraVehicle v = {.model = camera_pool_key(obj), .slot = peo_entity_slot(obj),
                                  .air = kind == CAM_POOL_AIR};
            if (v.slot && v.model && peo_build_entity_ref(obj, &v.ref) &&
                peo_resolve_entity_ref(&v.ref) == obj) refs[n++] = v;
        }
    }
    native_lock_drop();
    return n;
}

int peo_camera_vehicles(PeoVec3 center, PeoCameraVehicle *out, int capacity) {
    if (!out || capacity <= 0 || !__builtin_isfinite(center.x) ||
        !__builtin_isfinite(center.y) || !__builtin_isfinite(center.z)) return 0;
    if (capacity > PEO_CAMERA_VEHICLES) capacity = PEO_CAMERA_VEHICLES;
    PeoCameraVehicle refs[CAM_POOL_PICKS];
    int candidates = camera_pool_collect(center, refs);
    CameraPoolPick ground[PEO_CAMERA_VEHICLES], air[CAM_AIR_PICKS];
    int ng = 0, na = 0;
    for (int i = 0; i < candidates; ++i) {
        const PeoCameraVehicle *v = refs+i;
        /* A pool entry can be recycled while other candidates are probed.
         * Check identity before the vehicle-only native and after sampling. */
        if (!peo_ent_exists(v->ref) || !camera_pool_matches(v)) continue;
        uint64_t a[] = {v->ref.lo, v->ref.hi};
        if (v->model != CAM_POLMAV_KEY &&
            !peo_nat_bool(NAT_VEHICLE__IS_LAW_ENFORCEMENT_VEHICLE, a, 2)) continue;
        if (peo_ent_is_dead(v->ref)) continue;
        float d2 = peo_dist_sq(center, peo_ent_coords(v->ref));
        float r = camera_pool_radius(v->air);
        if (!(d2 <= r*r) || !camera_pool_matches(v)) continue;
        if (v->air) na = camera_pool_keep(air, na, CAM_AIR_PICKS, i, d2);
        else ng = camera_pool_keep(ground, ng, capacity, i, d2);
    }

    /* Reserve up to four channels for aircraft. Spare places in either
     * group are available to the other, even with a small caller buffer. */
    int reserve = capacity / 2;
    if (reserve > 4) reserve = 4;
    if (reserve > na) reserve = na;
    if (ng > capacity-reserve) ng = capacity-reserve;
    if (na > capacity-ng) na = capacity-ng;
    for (int i = 0; i < ng; ++i) out[i] = refs[ground[i].index];
    for (int i = 0; i < na; ++i) out[ng+i] = refs[air[i].index];
    return ng+na;
}
