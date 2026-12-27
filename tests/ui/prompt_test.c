/* Verify WAiNK helpers and ped native argument layouts with local fixtures. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
/* 主机端随机基址可能低于 PS5 固定基址 0x400000，测试环境放宽虚表下界至 0x10000 */
#define PS5_EBOOT_BASE 0x10000ULL
#include "game_api.h"

static uintptr_t prompt_mapped(uint32_t rva);
#undef PS5_VA
#define PS5_VA(rva) prompt_mapped(rva)
#include "game_api.c"

static int visible, requests, add_mode;
static int ui_closes, hl_calls, hl_last_enable;
static PeoEntityRef hl_last_ref;
static float hl_last_r, hl_last_g, hl_last_b, hl_last_a;
static float projection_x, projection_y;
static _Alignas(16) uint8_t fake_ui_mgr[0x40];
static uint8_t *fake_ui_mgr_ptr = fake_ui_mgr;
static _Alignas(16) uint8_t fake_ui_arr[32];
static _Alignas(16) uint8_t fake_ui_app[16];
static _Alignas(16) uint8_t fake_ui_state[0x30];
static void *fake_ui_vtable[8];
static _Alignas(16) uint8_t fake_io_pads[PS5_IO_PAD_COUNT * PS5_IO_PAD_STRIDE];

static void *fake_ui_get_state(void *app) {
    assert(app == fake_ui_app);
    return fake_ui_state;
}
static const PeoEntityRef actor = {0xAABBCCDD00112233ULL, 0x445566778899AABBULL};
static const PeoEntityRef opponent = {0x1020304050607080ULL, 0xFEDCBA9876543210ULL};
static const uint64_t model_key = 0x9876543200000000ULL;
static const uint32_t weapon_spec = 0xD1882243U;
static PeoEntityRef subject;
static int query_result, query_count;
static unsigned selections, loadouts, collection_gives, direct_adds, inf_ammo;
static uint32_t expected_weapon = 0xD1882243U;
static uint32_t expected_preset = 0x636719B7U;
static uint32_t expected_ammo = 240U;
static uint32_t fake_invalid_guid = 0xDEADBEEFU;
static uint32_t fake_owner_id = 0x33445566U;
static _Alignas(16) uint8_t fake_ped[0x100];
static _Alignas(16) uint8_t fake_cinv[0x200];
static _Alignas(16) uint64_t fake_inv_comp[8];
static _Alignas(16) uint8_t fake_wep_entry[0x40];
static void *fake_wep_entry_ptr = fake_wep_entry;
static _Alignas(16) uint8_t fake_wep_tbl[0x18];
static uint8_t *fake_wep_tbl_ptr = NULL;
static uint16_t fake_wep_cnt = 0U;

static void *prompt_resolve(const PeoEntityRef *ref) {
    assert(peo_ref_equal(*ref, actor));
    return fake_ped;
}
static void *prompt_get_inv_comp(uint32_t slot) {
    assert(slot == 0x60099U);
    return fake_inv_comp;
}
static void prompt_add_weapon(uint32_t *out_guid, void *inv_list, AddWeaponRequest *req, void *cb) {
    assert(out_guid && *out_guid == fake_invalid_guid && inv_list == fake_cinv + 0x190U);
    assert(!((uintptr_t)req & 15U) && !((uintptr_t)cb & 15U));
    assert(req->has_dynamic_list == 0U && req->equip_flag == 0U && req->equip_mode == 0U);
    assert(req->preset_hash == expected_preset && req->weapon_hash == expected_weapon);
    assert(req->owner_id == fake_owner_id && req->reason_hash == 0xBC9403C8U);
    assert(req->ammo_count == expected_ammo && req->slot_default_hash == 0xA1212100U &&
           req->overflow_action == 0U);
    assert(req->flags80[1] <= 1U);
    for (size_t i = 0; i < 0x70; ++i) assert(((const uint8_t *)cb)[i] == 0U);
    ++direct_adds;
    if (add_mode == 0) *out_guid = 0x1234U;
    else if (add_mode == 1) *out_guid = req->flags80[1] ? 0x5678U : fake_invalid_guid;
    else *out_guid = fake_invalid_guid;
}
static uint32_t fake_native_lock;
static int fake_lock_depth;
static void fake_lock_take(void *p) {
    assert(p == &fake_native_lock);
    ++fake_lock_depth;
}
static void fake_lock_drop(void *p) {
    assert(p == &fake_native_lock && fake_lock_depth > 0);
    --fake_lock_depth;
}

static uintptr_t prompt_mapped(uint32_t rva) {
    if (rva == PS5_RVA_NATIVE_LOCK) return (uintptr_t)&fake_native_lock;
    if (rva == PS5_RVA_NATIVE_LOCK_FN) return (uintptr_t)&fake_lock_take;
    if (rva == PS5_RVA_NATIVE_UNLOCK_FN) return (uintptr_t)&fake_lock_drop;
    if (rva == PS5_RVA_FN_RESOLVE) return (uintptr_t)&prompt_resolve;
    if (rva == PS5_RVA_FN_GET_INV_COMP) return (uintptr_t)&prompt_get_inv_comp;
    if (rva == PS5_RVA_FN_ADD_WEAPON) return (uintptr_t)&prompt_add_weapon;
    if (rva == PS5_RVA_INV_INVALID_GUID) return (uintptr_t)&fake_invalid_guid;
    if (rva == PS5_RVA_WEP_COLLECTION_TBL) return (uintptr_t)&fake_wep_tbl_ptr;
    if (rva == PS5_RVA_WEP_COLLECTION_CNT) return (uintptr_t)&fake_wep_cnt;
    if (rva == PS5_RVA_UI_APP_MGR) return (uintptr_t)&fake_ui_mgr_ptr;
    if (rva == PS5_RVA_IO_PADS) return (uintptr_t)fake_io_pads;
    assert(0 && "unexpected PS5_VA in prompt_test");
    return 0;
}
static struct {
    int fatal, knocked, ragdoll, stunned, in_vehicle, getting_up;
    int gone, nonhuman, shooting, melee;
    float speed;
} observed;

uint64_t peo_ctrl_page_va;
void peo_logf(const char *fmt, ...) {}
void *peo_memset(void *dst, int v, size_t n) { return memset(dst, v, n); }
void *peo_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
size_t peo_strlen(const char *s) { return strlen(s); }
uint32_t peo_joaat(const char *s) {
    if (!strcmp(s, "LOADOUT_CHEAT_BASIC_WEAPONS")) return 0xFCAFBFAAU;
    assert(!strcmp(s, "loadout"));
    return 0x066532DDU;
}
PeoVec3 peo_nat_vec3(uint32_t rva, uint64_t *args, int32_t n) {
    (void)rva; (void)args; (void)n;
    assert(0);
    return (PeoVec3){0};
}
PeoEntityRef peo_nat_ref(uint32_t rva, uint64_t *args, int32_t n) { assert(0); return (PeoEntityRef){0}; }
float peo_nat_f32(uint32_t rva, uint64_t *args, int32_t n) {
    assert(rva == NAT_ENTITY_GET_ENTITY_SPEED && n == 2);
    assert(args[0] == subject.lo && args[1] == subject.hi);
    ++query_count;
    return observed.speed;
}
uint64_t peo_nat_u64(uint32_t rva, uint64_t *args, int32_t n) { assert(0); return 0; }
uint32_t peo_nat_u32(uint32_t rva, uint64_t *args, int32_t n) {
    assert(0);
    return 0;
}
static int32_t law_id, moves, dispatch_steps;
static uint8_t report_payload[0x110];
static int report_calls;
int32_t peo_nat_i32(uint32_t rva, uint64_t *args, int32_t n) {
    if (rva == NAT_LAW__GET_WANTED_INCIDENT_FOR_PED) {
        assert(n == 4 && args[0] == actor.lo && args[1] == actor.hi && !args[2] && !args[3]);
        return law_id;
    }
    assert(0 && "unexpected i32 native");
    return -1;
}
int peo_nat_bool(uint32_t rva, uint64_t *args, int32_t n) {
    if (rva == NAT_UIAPPS__CLOSE_ALL_UIAPPS) {
        assert(!args && !n);
        ++ui_closes;
        return 1;
    }
    if (rva == NAT_GRAPHICS_GET_SCREEN_COORD_FROM_WORLD_COORD) {
        assert(n == 4 && args[0] == peo_pack_xy(1.25f,-2.5f) && args[1] == peo_pack_z(7.f));
        assert(args[2] && args[3] && args[2] != args[3]);
        *(float *)(uintptr_t)args[2] = projection_x;
        *(float *)(uintptr_t)args[3] = projection_y;
        ++requests;
        return 1;
    }
    if (rva == NAT_ENTITY_IS_ENTITY_ON_SCREEN || rva == NAT_MOBILE__IS_CELL_CAM_ACTIVE_FOR_PED) {
        assert(n == 2 && args[0] == actor.lo && args[1] == actor.hi);
        return rva == NAT_ENTITY_IS_ENTITY_ON_SCREEN ? visible : 0;
    }
    ++query_count;
    if (rva == NAT_STREAMING_IS_MODEL_A_PED) {
        assert(n == 1 && args[0] == model_key);
        return query_result;
    }
    assert(n >= 2 && args[0] == subject.lo && args[1] == subject.hi);
    switch (rva) {
        case NAT_WEAPON_HAS_PED_GOT_WEAPON:
            assert(n == 5 && (args[2] == weapon_spec || args[2] == 0x5875B5DCU) && args[3] == 0 && args[4] == 0);
            return query_result;
        case NAT_PED_IS_PED_IN_COMBAT:
            assert(n == 4 && args[2] == opponent.lo && args[3] == opponent.hi);
            return query_result;
        case NAT_PED_IS_PED_FATALLY_INJURED: assert(n == 2); return observed.fatal;
        case NAT_ENTITY_DOES_ENTITY_EXIST: assert(n == 2); return !observed.gone;
        case NAT_PED_IS_PED_HUMAN: assert(n == 2 && !observed.gone); return !observed.nonhuman;
        case NAT_PED_IS_PED_SHOOTING: assert(n == 2); return observed.shooting;
        case NAT_PED_IS_PED_IN_MELEE_COMBAT: assert(n == 2); return observed.melee;
        case NAT_PED_WAS_PED_KNOCKED_OUT: assert(n == 2); return observed.knocked;
        case NAT_PED_IS_PED_RAGDOLL: assert(n == 2); return observed.ragdoll;
        case NAT_PED_IS_PED_BEING_STUNNED:
            assert(n == 3 && args[2] == 0);
            return observed.stunned;
        case NAT_PED_IS_PED_IN_ANY_VEHICLE:
            assert(n == 5 && args[2] == 0 && args[3] == 0 && args[4] == 0);
            return observed.in_vehicle;
        case NAT_TASK_IS_PED_GETTING_UP: assert(n == 2); return observed.getting_up;
        default: assert(0 && "unexpected ped native"); return 0;
    }
}
static unsigned getup_requests;
void peo_nat_void(uint32_t rva, uint64_t *args, int32_t n) {
    if (rva == NAT_TASK__GIVE_PED_GETUP_OVERRIDE) {
        assert(n == 6 && args[0] == actor.lo && args[1] == actor.hi);
        assert(!args[2] && !args[3] && !args[4] && args[5] == peo_f2u(0.125f));
        ++getup_requests;
        return;
    }
    if (rva == NAT_LAW__SET_CRIME_INCIDENT_DISPATCH_ALLOWED ||
        rva == NAT_LAW__SET_CRIME_INCIDENT_DISPATCH_DELAY ||
        rva == NAT_LAW__SET_INCIDENT_DISPATCH_ENABLED) {
        assert(n == 2 && args[0] == (uint32_t)law_id);
        assert(args[1] == (uint64_t)(rva != NAT_LAW__SET_CRIME_INCIDENT_DISPATCH_DELAY));
        dispatch_steps |= rva == NAT_LAW__SET_INCIDENT_DISPATCH_ENABLED ? 4 :
                          rva == NAT_LAW__SET_CRIME_INCIDENT_DISPATCH_DELAY ? 2 : 1;
        return;
    }
    if (rva == NAT_LAW_REPORT_CRIME) {
        assert(n == 1 && args[0] && !(args[0] & 15U));
        memcpy(report_payload, (const void *)(uintptr_t)args[0], sizeof(report_payload));
        ++report_calls;
        return;
    }
    if (rva == NAT_LAW__SET_INCIDENT_LAST_SEEN_COORDS) {
        assert(n == 3 && args[0] == 718 && args[1] == peo_pack_xy(4.f, -5.f) && args[2] == peo_pack_z(6.f));
        ++moves;
        return;
    }
    if (rva == NAT_WEAPON__SET_PED_INFINITE_AMMO_ALL) {
        assert(n == 3 && args[0] == actor.lo && args[1] == actor.hi && args[2] == 1ULL);
        ++inf_ammo;
        return;
    }
    if (rva == NAT_WEAPON_SET_CURRENT_PED_WEAPON) {
        assert(n == 8 && args[0] == actor.lo && args[1] == actor.hi);
        assert((args[2] == weapon_spec || args[2] == 0x5875B5DCU) && args[3] == 1);
        assert(!args[4] && !args[5] && args[6] == 1ULL && !args[7]);
        ++selections;
        return;
    }
    if (rva == NAT_WEAPON__GIVE_WEAPON_COLLECTION_TO_PED) {
        assert(n == 4 && args[0] == actor.lo && args[1] == actor.hi && args[3] == 0x066532DDU);
        if (args[2] == 0x08171D92U) {
            assert(*(const uint32_t *)(fake_wep_entry + 0x18U) == expected_weapon);
            assert(*(const uint32_t *)(fake_wep_entry + 0x1CU) == expected_preset);
            assert(*(const uint32_t *)(fake_wep_entry + 0x20U) == 0U);
            assert(*(const uint32_t *)(fake_wep_entry + 0x24U) == expected_ammo);
            assert(*(const uint32_t *)(fake_wep_entry + 0x28U) == 0U);
            ++collection_gives;
        } else {
            assert(args[2] == 0xFCAFBFAAU);
            ++loadouts;
        }
        return;
    }
    if (rva == NAT_GRAPHICS__SET_HIGHLIGHT_FOR_ENTITY) {
        assert(n == 5);
        hl_last_ref.lo = args[0];
        hl_last_ref.hi = args[1];
        hl_last_enable = (int)args[2];
        hl_last_r = peo_u2f((uint32_t)(args[3] & 0xFFFFFFFFU));
        hl_last_g = peo_u2f((uint32_t)(args[3] >> 32));
        hl_last_b = peo_u2f((uint32_t)(args[4] & 0xFFFFFFFFU));
        hl_last_a = peo_u2f((uint32_t)(args[4] >> 32));
        ++hl_calls;
        return;
    }
    assert(0 && "unexpected void native");
}

static void test_waink_primitives(void) {
    assert(!peo_cell_cam_active((PeoEntityRef){0}) && !peo_cell_cam_active(actor));
    assert(peo_ui_close_all() && ui_closes == 1);
    float x = 0.f, y = 0.f;
    PeoVec3 p = {1.25f,-2.5f,7.f};
    assert(!peo_photo_project(actor,p,&x,&y) && !requests);
    visible = 1;
    projection_x = 1.1f;
    assert(!peo_photo_project(actor,p,&x,&y));
    projection_x = .4f;
    projection_y = .7f;
    assert(peo_photo_project(actor,p,&x,&y) && x == .4f && y == .7f && requests == 2);

    /* 验证实体轮廓高亮参数打包 */
    peo_ent_set_highlight((PeoEntityRef){0}, 1, 1.f, 0.f, 0.f, 1.f);
    assert(hl_calls == 0);
    peo_ent_set_highlight(actor, 1, 1.0f, 0.45f, 0.0f, 1.0f);
    assert(hl_calls == 1 && hl_last_enable == 1 && peo_ref_equal(hl_last_ref, actor));
    assert(hl_last_r == 1.0f && hl_last_g == 0.45f && hl_last_b == 0.0f && hl_last_a == 1.0f);
    peo_ent_set_highlight(actor, 0, 0.0f, 0.0f, 0.0f, 0.0f);
    assert(hl_calls == 2 && hl_last_enable == 0);

    /* 验证 UIApp 运行态读取（0x85F484DE 且 st==2） */
    memset(fake_ui_mgr, 0, sizeof(fake_ui_mgr));
    memset(fake_ui_arr, 0, sizeof(fake_ui_arr));
    memset(fake_ui_app, 0, sizeof(fake_ui_app));
    memset(fake_ui_state, 0, sizeof(fake_ui_state));
    memset(fake_ui_vtable, 0, sizeof(fake_ui_vtable));
    fake_ui_vtable[0x38U / 8U] = (void *)&fake_ui_get_state;
    *(void **)fake_ui_app = fake_ui_vtable;
    *(uint32_t *)(fake_ui_arr + 0U) = PS5_UIAPP_HASH_CELLPHONE;
    *(void **)(fake_ui_arr + 8U) = fake_ui_app;
    *(uint32_t *)(fake_ui_arr + 16U) = PS5_UIAPP_HASH_CELL_CAMERA;
    *(void **)(fake_ui_arr + 24U) = fake_ui_app;
    *(void **)(fake_ui_mgr + 0x20U) = fake_ui_arr;
    *(uint16_t *)(fake_ui_mgr + 0x28U) = 2U;
    fake_ui_state[0x22U] = 1U;
    assert(!peo_uiapp_is_running(0U));
    assert(!peo_uiapp_is_running(PS5_UIAPP_HASH_CELL_CAMERA));
    fake_ui_state[0x22U] = 2U;
    assert(peo_uiapp_is_running(PS5_UIAPP_HASH_CELL_CAMERA));
    assert(!peo_uiapp_is_running(0x11223344U));
    *(uint16_t *)(fake_ui_mgr + 0x28U) = 0x401U;
    assert(!peo_uiapp_is_running(PS5_UIAPP_HASH_CELL_CAMERA));

    /* 验证免钩子 ioPad 物理手柄多槽汇总读取 */
    memset(fake_io_pads, 0, sizeof(fake_io_pads));
    *(uint32_t *)(fake_io_pads + PS5_IO_PAD_OFF_BUTTONS) = PS5_IO_PAD_BTN_CROSS; /* 未连接槽忽略 */
    assert(peo_hw_pad_buttons() == 0U);
    fake_io_pads[PS5_IO_PAD_OFF_CONNECTED] = 1U;
    assert(peo_hw_pad_buttons() == PS5_IO_PAD_BTN_CROSS);
    fake_io_pads[PS5_IO_PAD_STRIDE + PS5_IO_PAD_OFF_CONNECTED] = 1U;
    *(uint32_t *)(fake_io_pads + PS5_IO_PAD_STRIDE + PS5_IO_PAD_OFF_BUTTONS) = PS5_IO_PAD_BTN_SQUARE;
    assert(peo_hw_pad_buttons() == (PS5_IO_PAD_BTN_CROSS | PS5_IO_PAD_BTN_SQUARE));
}

/* Compare the entire REPORT_CRIME payload, including reserved fields. */
static void check_crime_payload(PeoEntityRef suspect, PeoVec3 pos, uint32_t crime) {
    uint8_t expected[0x110] = {0};
    uint32_t mode = 2U;
    memcpy(expected + 0x18, &pos, sizeof(pos));
    memcpy(expected + 0x28, &crime, sizeof(crime));
    memcpy(expected + 0x2C, &suspect, sizeof(suspect));
    memcpy(expected + 0x8C, &mode, sizeof(mode));
    expected[0x92] = expected[0x97] = expected[0x9A] = expected[0x9D] = 1;
    assert(memcmp(report_payload, expected, sizeof(expected)) == 0);
}

static void test_crime_reports(void) {
    const PeoEntityRef none = {0};
    const PeoVec3 pos = {14.25f, -17.5f, 2.75f};
    const uint32_t crime = PEO_CRIME_ASSAULT_MELEE;
    peo_submit_report_crime(none, pos, crime);
    assert(!report_calls);
    peo_submit_report_crime(opponent, pos, crime);
    check_crime_payload(opponent, pos, crime);
    assert(report_calls == 1);
    peo_submit_report_crime(actor, (PeoVec3){0}, PEO_CRIME_DISCHARGE_GUN);
    check_crime_payload(actor, (PeoVec3){0}, PEO_CRIME_DISCHARGE_GUN);
    assert(report_calls == 2);
    law_id = -1;
    int32_t used = 10;
    assert(!peo_law_request_case_dispatch(actor, -1, &used) && !dispatch_steps && used == -1);
    law_id = 0;
    assert(peo_law_request_case_dispatch(actor, -1, &used) && dispatch_steps == 7 && used == 0);
    law_id = 718;
    dispatch_steps = 0;
    assert(!peo_law_request_case_dispatch(actor, 0, &used) && !dispatch_steps && used == -1);
    assert(peo_law_request_case_dispatch(actor, 718, &used) && dispatch_steps == 7 && used == 718);
    puts("PASS full direct report layout, suspect identity and original case dispatch");
}

static void test_ped_queries(void) {
    const PeoEntityRef none = {0};
    PeoVec3 pos = {4.f, -5.f, 6.f};
    law_id = -1;
    assert(!peo_law_update_position(actor, pos, 718) && !moves);
    law_id = 718;
    assert(!peo_law_update_position(none, pos, -1) && !moves);
    assert(!peo_law_update_position(actor, (PeoVec3){0, 0, -999}, -1) && !moves);
    assert(!peo_law_update_position(actor, pos, 0) && !moves);
    assert(peo_law_update_position(actor, pos, 718) && moves == 1);
    subject = actor;
    query_count = 0;
    assert(!peo_ped_has_weapon(none, weapon_spec) && !peo_ped_has_weapon(actor, 0));
    assert(!peo_model_is_ped(0));
    assert(!peo_ped_in_combat_with(none, opponent) && !peo_ped_in_combat_with(actor, none));
    assert(query_count == 0);
    for (query_result = 0; query_result <= 1; ++query_result) {
        assert(peo_ped_has_weapon(actor, weapon_spec) == query_result);
        assert(peo_model_is_ped(model_key) == query_result);
        assert(peo_ped_in_combat_with(actor, opponent) == query_result);
    }
    assert(query_count == 6);
    peo_weapon_select(none, weapon_spec);
    peo_weapon_select(actor, 0);
    peo_weapon_give_basic_loadout(none);
    assert(!selections && !loadouts && !collection_gives && !direct_adds && !inf_ammo);
    peo_weapon_select(actor, weapon_spec);
    assert(selections == 1);
    /* 验证主路径：与 LeonidaLoader 保镖一致的 0x08171D92 单项集合改写（+0x1C=preset_hash）与现场还原 */
    memset(fake_ped, 0, sizeof(fake_ped));
    memset(fake_cinv, 0, sizeof(fake_cinv));
    fake_ped[OFF_ENTITY_TYPE_BYTE] = 3U;
    *(uint32_t *)(fake_ped + OFF_ENTITY_SLOT) = 0x60099U;
    *(uint32_t *)(fake_cinv + 8U) = fake_owner_id;
    fake_inv_comp[3] = (uint64_t)(uintptr_t)fake_cinv;

    memset(fake_wep_entry, 0xA5, sizeof(fake_wep_entry));
    *(uint64_t *)fake_wep_entry = PS5_VA_WEP_ENTRY_VTABLE;
    memset(fake_wep_tbl, 0, sizeof(fake_wep_tbl));
    *(uint32_t *)(fake_wep_tbl + 0x00U) = 0x08171D92U;
    *(void **)(fake_wep_tbl + 0x08U) = &fake_wep_entry_ptr;
    *(uint16_t *)(fake_wep_tbl + 0x10U) = 1U;
    fake_wep_tbl_ptr = fake_wep_tbl;
    fake_wep_cnt = 1U;

    query_result = 0; /* 模拟异步入队当帧尚未落地，HAS_PED_GOT_WEAPON 仍为 0 */
    expected_weapon = weapon_spec;
    expected_preset = 0x636719B7U;
    expected_ammo = 240U;
    assert(peo_weapon_give_to_ped(actor, weapon_spec, 240) == 1);
    assert(collection_gives == 1 && direct_adds == 0 && selections == 2 && inf_ammo == 1);
    for (size_t i = 0x18U; i < 0x2CU; ++i) assert(fake_wep_entry[i] == 0xA5U);

    /* 验证备选路径：集合表不可用时回退 0x03914BF0 直发，补齐 preset_hash/owner_id/reason_hash 与绕限重试 */
    fake_wep_cnt = 0U;
    add_mode = 0;
    assert(peo_weapon_give_to_ped(actor, weapon_spec, 240) == 1);
    assert(collection_gives == 1 && direct_adds == 1 && selections == 3 && inf_ammo == 2);
    add_mode = 1; /* 首轮限额拒返回 invalid_guid，二轮 flags80[1]=1 绕限受理 */
    assert(peo_weapon_give_to_ped(actor, weapon_spec, 240) == 1);
    assert(direct_adds == 3 && selections == 4 && inf_ammo == 3);
    add_mode = 0;
    expected_weapon = 0x5875B5DCU;
    expected_preset = 0x25DF60B3U;
    expected_ammo = 120U;
    peo_weapon_give_basic_loadout(actor);
    assert(direct_adds == 4 && selections == 5 && inf_ammo == 4 && loadouts == 0);
    add_mode = 2; /* 两轮均返回 invalid_guid 时才回退基础集合包 */
    peo_weapon_give_basic_loadout(actor);
    assert(direct_adds == 6 && selections == 5 && inf_ammo == 4 && loadouts == 1);
}

static int down_at(uint32_t now) {
    PeoFrameCtx ctx = {.player_valid = 1, .player_ref = opponent, .now_ms = now};
    return peo_ped_incapacitated(&ctx, subject);
}

static void test_incapacitation(void) {
    reset_down_samples();
    subject = actor;
    query_count = 0;
    PeoFrameCtx ctx = {0};
    assert(!peo_ped_incapacitated(NULL, actor));
    assert(!peo_ped_incapacitated(&ctx, actor));
    ctx.player_valid = ctx.mission_suspended = 1;
    assert(!peo_ped_incapacitated(&ctx, actor));
    ctx.mission_suspended = 0;
    assert(!peo_ped_incapacitated(&ctx, (PeoEntityRef){0}));
    ctx.player_ref = actor;
    ctx.partner_ref = opponent;
    assert(!peo_ped_incapacitated(&ctx, actor) && !peo_ped_incapacitated(&ctx, opponent));
    assert(!query_count);
    observed.gone = 1;
    assert(!down_at(1) && query_count == 1);
    observed.gone = 0;
    observed.nonhuman = 1;
    assert(!down_at(2) && query_count == 3);
    observed.nonhuman = 0;

    observed.fatal = 1;
    assert(down_at(9));
    observed.fatal = 0;
    observed.knocked = 1;
    assert(!down_at(10) && !down_at(1509));
    assert(down_at(1510));
    int reads = query_count;
    assert(down_at(1510) && query_count == reads); /* another observer in the same frame */

    observed.getting_up = 1;
    assert(!down_at(1511));
    observed.getting_up = 0;
    assert(!down_at(1600) && !down_at(3000));
    observed.speed = 0.6f;
    assert(!down_at(3100)); /* motion breaks the uninterrupted KO interval */
    observed.speed = 0.59f;
    assert(!down_at(3200) && !down_at(4699) && down_at(4700));
    observed.in_vehicle = 1;
    assert(!down_at(4701));
    observed.in_vehicle = 0;
    observed.speed = 0;
    observed.knocked = 0;

    observed.ragdoll = 1;
    assert(!down_at(5000) && !down_at(6500) && !down_at(8000));
    assert(!down_at(8999) && down_at(9000));
    observed.ragdoll = 0;
    assert(!down_at(9001));
    observed.stunned = 1;
    assert(!down_at(9100) && !down_at(10600));
    observed.stunned = 0;
    assert(!down_at(10601));
    /* Standing still is insufficient. A normal fall does not backdate a later KO. */
    for (uint32_t t = 11000; t < 18000; t += 250) assert(!down_at(t));
    observed.ragdoll = 1;
    assert(!down_at(18000) && !down_at(19500));
    observed.knocked = 1;
    assert(!down_at(19600) && !down_at(21099) && down_at(21100));
    observed.ragdoll = 0;
    observed.shooting = 1;
    assert(!down_at(21101) && !down_at(22601));
    observed.shooting = 0;
    observed.melee = 1;
    assert(!down_at(22602) && !down_at(24102));
    observed.melee = 0;
    assert(!down_at(24103) && !down_at(25503));
    observed.gone = 1;
    assert(!down_at(25504));
    observed.gone = 0;
    assert(!down_at(25700) && down_at(27200));
    observed.knocked = 0;
    observed.stunned = 1;
    reset_down_samples();
    assert(!down_at(28000));
    PeoFrameCtx recent = {.player_valid = 1, .now_ms = 28000};
    assert(peo_ped_down_recovery(&recent, subject) == PEO_RECOVERY_STUN);
    /* The electrical effect can end before the ragdoll. Neither a long fall nor
     * another electrical pulse at the old deadline is evidence of a death. */
    observed.ragdoll = observed.knocked = 1;
    observed.stunned = 0;
    for (uint32_t t = 29000; t < 36000; t += 1000) {
        recent.now_ms = t;
        assert(!down_at(t) && peo_ped_down_recovery(&recent, subject) == PEO_RECOVERY_STUN);
    }
    observed.stunned = 1;
    recent.now_ms = 36000;
    assert(!down_at(36000) && peo_ped_down_recovery(&recent, subject) == PEO_RECOVERY_STUN);
    observed.fatal = 1;
    assert(down_at(36001));
    observed.fatal = 0;
    observed.stunned = observed.ragdoll = observed.knocked = 0;
    assert(!down_at(36002));
    reset_down_samples();

    /* A gap of 1500 ms is continuous, but a missing sample beyond it restarts even a confirmed KO. */
    observed.knocked = 1;
    assert(!down_at(11000) && !down_at(12501) && down_at(14001));
    assert(!down_at(15502) && down_at(17002));
    ++subject.hi; /* same low slot, new generation */
    assert(!down_at(17002) && !down_at(18501) && down_at(18502));
    ++subject.lo;
    assert(!down_at(18502));

    reset_down_samples();
    assert(!down_at(UINT32_MAX - 999U) && !down_at(499) && down_at(500));
    reset_down_samples();
    assert(!down_at(UINT32_MAX - 999U) && !down_at(501) && down_at(2001));
}

static void test_arrest_recovery(void) {
    static PeoControlPage ctrl;
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    ctrl.cfg.arrest_enabled = 1;
    ctrl.tel.script_stage = PEO_STAGE_ARREST;
    task_policy_begin(&g_task_policy, opponent, 1000);
    assert(!peo_task_request_getup((PeoEntityRef){0}) && !getup_requests);
    assert(peo_task_request_getup(actor) && getup_requests == 1);
    ctrl.tel.script_stage = PEO_STAGE_IDLE;
    PeoFrameCtx ctx = {.player_valid=1, .player_ref=opponent, .ped_count=1};
    subject = actor;
    PeoPedSnap *p = &ctx.peds[0];
    *p = (PeoPedSnap){.ref=actor, .wanted_level=1, .slot=0x206010A, .incident_id=0x20000};
    reset_down_samples();
    memset(&observed, 0, sizeof observed);
    observed.knocked = 1; /* Knockout without an electrical flag or a nearby officer. */
    for (uint32_t t = 0; t <= 16000; t += 50) {
        ctx.now_ms = 351542 + t;
        assert(!peo_ped_incapacitated(&ctx, subject));
        assert(peo_ped_down_recovery(&ctx, subject) == PEO_RECOVERY_KO);
        if (t == 1500) {
            ctx.now_ms += 38;
            assert(!peo_ped_incapacitated(&ctx, subject));
        }
    }
    observed.knocked = 0;
    observed.ragdoll = 1;
    ctx.now_ms += 50;
    assert(!peo_ped_incapacitated(&ctx, subject));
    assert(peo_ped_down_recovery(&ctx, subject) == PEO_RECOVERY_FALL);
    observed.ragdoll = 0;
    ctx.now_ms += 50;
    assert(!peo_ped_incapacitated(&ctx, subject));
    assert(!peo_ped_down_recovery(&ctx, subject));
    observed.fatal = 1;
    ctx.now_ms += 50;
    assert(peo_ped_incapacitated(&ctx, subject));
    assert(!peo_ped_down_recovery(&ctx, subject));
    observed.fatal = 0;
    observed.knocked = 1;
    for (int i = 0; i < 5; ++i) {
        reset_down_samples();
        p->ref = actor;
        p->wanted_level = i == 0 ? 2 : 1;
        p->is_cop = i == 1;
        if (i == 2) ++p->ref.hi;
        p->in_vehicle = i == 3;
        ctrl.cfg.arrest_enabled = i != 4;
        ctx.now_ms += 50;
        assert(!peo_ped_incapacitated(&ctx, subject));
        assert(!peo_ped_down_recovery(&ctx, subject));
        ctx.now_ms += 1500;
        assert(peo_ped_incapacitated(&ctx, subject));
    }
    peo_ctrl_page_va = 0;
    puts("PASS one-star KO, prolonged recovery, fatal damage and role isolation");
}

int main(void) {
    test_waink_primitives();
    test_crime_reports();
    test_ped_queries();
    test_incapacitation();
    test_arrest_recovery();
    assert(fake_lock_depth == 0);
    puts("PASS WAiNK UIApp/ioPad/highlight primitives, projection, ped query arguments, KO and ragdoll timing");
    return 0;
}
