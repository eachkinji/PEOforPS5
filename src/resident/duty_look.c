/* PS5 01.002.001 wardrobe adapter. All operations run on the normal game
 * script tick. ABI references: FruitBasket SDK 0.3.7 PED_LOOK_* symbols,
 * PedSwitcher collection requests, Leonida Dispatch uniform categories.
 * No saved-game wardrobe inventory, character, model or AI changes. */
#include "duty_look.h"
#include "ps5_offsets.h"
#include "ps5_natives.h"

/* FruitBasket lists image addresses. peo_nat_* expects module-relative IDs. */
enum {
    LOOK_APPLY = 0x06bacbf0U, LOOK_ALLOC = 0x06baefa0U,
    LOOK_CAPTURE = 0x06bb2990U, LOOK_REMOVE = 0x06bb1940U,
    LOOK_ADD = 0x06baf1d0U, LOOK_FREE = 0x06baeea0U,
    LOOK_COMMIT = 0x05c48470U, LOOK_COLLECTIONS = 0x0b106570U
};

/* Only named clothing slots. Never guess the meaning of a slot common to
 * both outfits, or import hair, face, head, height, skin or body parts. */
enum Garment { KEEP, UPPER, LOWER, SHOES, KIT };
static int garment(uint32_t slot) {
    switch (slot) {
        case 0x1b3e549c: case 0xb7174333: case 0x3f50f104: case 0x690ffee0:
        case 0x70d4be6a: case 0xb82d0dba: case 0xe06d30ce: case 0x34596ce1:
        case 0x1fa32872: case 0x596dbab8: case 0x908852af: case 0x96b79275:
        case 0xac82ad6b: case 0xe067789f: return UPPER;
        case 0x1d4c528a: case 0x917311a8: case 0xa0e3ab7f: return LOWER;
        case 0x777ec6ef: case 0xd7c6badd: return SHOES;
        case 0x9925c067: case 0x119f1244: case 0x7a4cdfc3: /* hat, helmet, goggles */
        case 0x485ee834: case 0xac641c9a: case 0xf8bb65be: case 0x62835de4:
        case 0xa6d134c6: case 0x44ed15bf: case 0x926e2995: case 0xca21928e:
        case 0xdae98552: case 0xcb9390d3: case 0xe193801e: case 0xeabe0032:
        case 0x3f7f3587: case 0x31f606eb: case 0xf964bfb7: case 0x5374a87e:
        case 0x25584db6: case 0x36f78b53: case 0xa0d27180: case 0xbc87a0f7:
        case 0xe6d5b700: case 0x7b420f92: return KIT;
        default: return KEEP;
    }
}

typedef struct {
    uint64_t request;
    uint32_t type;
    uint8_t reserved[108];
    uint16_t generation;
    uint8_t tail[6];
} LookRecord;
_Static_assert(sizeof(LookRecord) == 128 && __builtin_offsetof(LookRecord,generation) == 120,
               "01.002.001 outfit collection");
static const volatile LookRecord *record(const DutyLook *look) {
    if (!look->owned || (uint16_t)look->handle == UINT16_MAX) return NULL;
    const volatile LookRecord *table = (const volatile LookRecord *)(uintptr_t)PS5_VA(LOOK_COLLECTIONS);
    const volatile LookRecord *slot = &table[(uint16_t)look->handle];
    if (slot->generation != (look->handle >> 16)) return NULL;
    if (look->request && (look->request != slot->request || look->type != slot->type)) return NULL;
    return slot;
}

void duty_look_drop(DutyLook *look) {
    if (record(look)) {
        uint64_t h = look->handle;
        peo_nat_void(LOOK_FREE, &h, 1);
    }
    *look = (DutyLook){0};
}

static int reserve(DutyLook *look, PeoEntityRef owner) {
    if (look->owned || !peo_ref_valid(owner) || !peo_ref_equal(owner, peo_player_ped_id())) return 0;
    uint32_t h = peo_nat_u32(LOOK_ALLOC, NULL, 0);
    if ((uint16_t)h == UINT16_MAX) return 0;
    *look = (DutyLook){.handle=h, .owned=1};
    uint64_t a[] = {owner.lo, owner.hi, h};
    if (record(look) && peo_nat_bool(LOOK_CAPTURE, a, 3)) return 1;
    duty_look_drop(look);
    return 0;
}

/* Two zero-initialized by-value request options, each 32 bytes. Calling the
 * game routine directly keeps preparation asynchronous, with no polling loop. */
typedef struct { uint64_t fields[4]; } LookOptions;
static int submit(DutyLook *look) {
    typedef uint8_t (*Submit)(uint32_t, uint32_t, LookOptions, LookOptions);
    Submit request = (Submit)(uintptr_t)PS5_VA(LOOK_COMMIT);
    if (!record(look) || !request(look->handle, 6U, (LookOptions){0}, (LookOptions){0})) return 0;
    const volatile LookRecord *entry = record(look);
    if (!entry || !entry->request) return 0;
    look->request = entry->request;
    look->type = entry->type;
    return record(look) != NULL;
}

int duty_look_capture(DutyLook *out, PeoEntityRef owner) {
    if (!reserve(out, owner)) return 0;
    if (submit(out)) return 1;
    duty_look_drop(out);
    return 0;
}

int duty_look_ready(const DutyLook *look) {
    if (!look->request || !record(look)) return -1;
    uint64_t a[] = {look->request, look->type};
    return peo_nat_bool(NAT_MISC__HAS_OUTFIT_REQUEST_LOADED, a, 2) ? 1 : 0;
}

int duty_look_apply(const DutyLook *look, PeoEntityRef owner) {
    if (duty_look_ready(look) != 1 || !peo_ref_valid(owner) ||
        !peo_ref_equal(owner, peo_player_ped_id()) || !peo_ent_exists(owner)) return 0;
    uint64_t a[] = {owner.lo, owner.hi, look->request, look->type, 0};
    return peo_nat_bool(LOOK_APPLY, a, 5);
}

static int complete(const PeoWearable *src, int n) {
    unsigned found = 0;
    for (int i = 0; i < n; ++i)
        if ((uint32_t)src[i].item_variant) found |= 1U << garment(src[i].category);
    unsigned required = (1U<<UPPER) | (1U<<LOWER) | (1U<<SHOES);
    return (found & required) == required;
}

static int edit(DutyLook *look, const PeoWearable *items, int n, int add) {
    for (int i = 0; i < n; ++i) {
        if (!garment(items[i].category)) continue;
        uint32_t item = (uint32_t)items[i].item_variant;
        if (!item || !record(look)) return 0;
        uint64_t a[] = {look->handle, add ? items[i].item_variant : item};
        if (!peo_nat_bool(add ? LOOK_ADD : LOOK_REMOVE, a, 2)) return 0;
    }
    return 1;
}

int duty_look_tailor(DutyLook *out, PeoEntityRef owner, PeoEntityRef source) {
    PeoWearable worn[128], kit[128];
    if (!peo_ref_valid(source) || peo_ref_equal(owner, source)) return 0;
    int n = peo_worn_items(owner, worn, 128);
    int m = peo_worn_items(source, kit, 128);
    if (!n || !complete(kit, m) || !peo_ent_exists(source) || !reserve(out, owner)) return 0;
    if (edit(out, worn, n, 0) && edit(out, kit, m, 1) && submit(out)) return 1;
    duty_look_drop(out);
    return 0;
}
