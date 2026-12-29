/* Host-only UI and interaction tests. No game process, movie or native code. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "game_api.h"

static uintptr_t fake_gfx(uint32_t rva);
#undef PS5_VA
#define PS5_VA(rva) fake_gfx(rva)
#include "mod_phone_ui.c"
#include "mod_interact_call.c"
#include "phone_input.h"

static PeoControlPage page;
static PeoFrameCtx frame;
static PeoEntityRef target = {2, 1};
static int armed, phone, phone_state, report_count, dispatch_count, gang_count;
static int gang_phase, gang_cancel_count, exiting_only;
static int holster_delayed, holster_count;
static int deferred, phone_creates, phone_destroys, blocked, cancel_edge;
static int pad_fail, false_detach, detached, released;
static unsigned native_pad_reads;
static uint8_t ped[OFF_ENTITY_TYPE_BYTE + 1U], player;
static uint8_t crowd_ped[OFF_ENTITY_TYPE_BYTE + 1U];
static uint32_t target_slot = 2;
uint64_t peo_ctrl_page_va;

static uint8_t fake_set(void *iface, void *obj, const char *key, const GfxVal *val, int a, int b) {
    assert(!strcmp(key, "visible") && !val->data);
    return 1;
}
static uint8_t fake_invoke(void *iface, void *obj, GfxVal *out, const char *method, const GfxVal *args, uint32_t n) {
    assert(!strcmp(method, "removeChild") && n == 1U);
    if (false_detach) return 0;
    ++detached;
    return 1;
}
static void fake_release(GfxVal *val, void *data) {
    assert(detached == 2);
    ++released;
}
static uintptr_t fake_gfx(uint32_t rva) {
    switch (rva) {
        case PS5_RVA_GFX_SET_MEMBER: return (uintptr_t)fake_set;
        case PS5_RVA_GFX_INVOKE: return (uintptr_t)fake_invoke;
        case PS5_RVA_GFX_OBJ_RELEASE: return (uintptr_t)fake_release;
        default: assert(0 && "no GFx allocation or rendering during shutdown"); return 0;
    }
}

void *peo_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
void *peo_memset(void *dst, int v, size_t n) { return memset(dst, v, n); }
size_t peo_strlen(const char *s) { return strlen(s); }
size_t peo_strlcpy(char *dst, const char *src, size_t n) { return (size_t)snprintf(dst, n, "%s", src); }
int peo_snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int rc = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return rc;
}
float peo_fabsf(float v) { return v < 0 ? -v : v; }
float peo_sqrtf(float v) { return __builtin_sqrtf(v); }
uint32_t peo_game_time_ms(void) { return frame.now_ms; }
void peo_logf(const char *fmt, ...) {}
static int chinese = 1;
int peo_language_chinese(void) { return chinese; }
static int hud_count;
static char hud_text[192];
void peo_hud_show_text(const char *s) {
    ++hud_count;
    snprintf(hud_text, sizeof(hud_text), "%s", s);
}
int peo_ent_exists(PeoEntityRef ref) { assert(frame.player_valid); return !!ref.lo; }
int peo_ent_is_dead(PeoEntityRef ref) { return ref.lo == 9; }
int peo_ped_is_armed(PeoEntityRef ref, int flags) { assert(flags == 7); return armed; }
static uint32_t native_down, native_edge, disabled;
static int primary_slot;
static unsigned axis_reads, action_masked, primary_reads;
static float native_axes[6];
float peo_pad_axis(uint32_t axis) {
    for (unsigned i = 0; i < 6; ++i) {
        if (axis != fpv_axes[i]) continue;
        ++axis_reads;
        return native_axes[i];
    }
    assert(0);
    return 0;
}
int peo_pad_pressed(uint32_t key) { ++native_pad_reads; return native_down == key; }
int peo_pad_just_pressed(uint32_t key) {
    ++native_pad_reads;
    return key == native_edge || (cancel_edge && key == PS5_INPUT_FRONTEND_CANCEL);
}
void peo_pad_disable_action(uint32_t key) {
    disabled = key;
    for (unsigned i = 0; i < 6; ++i)
        if (key == fpv_axes[i]) action_masked |= 1U << i;
    if (key == PS5_INPUT_FRONTEND_CANCEL) action_masked |= 64U;
    if (key == PS5_INPUT_FRONTEND_RIGHT) action_masked |= 128U;
    if (key == PS5_INPUT_FRONTEND_UP) action_masked |= 256U;
    if (key == PS5_INPUT_FRONTEND_DOWN) action_masked |= 512U;
    if (key == 0x4CF871D0U) action_masked |= 1024U;
    if (key == 0x972F8D1EU) action_masked |= 2048U;
    if (key == PS5_INPUT_FRONTEND_ACCEPT) action_masked |= 4096U;
    if (key == 0xCEFD9220U) action_masked |= 8192U;
    if (key == 0xFEFAB9B4U) action_masked |= 16384U;
    if (key == 0xAC4BD4F1U) action_masked |= 32768U;
    if (key == 0x8FFC75D6U) action_masked |= 65536U;
}
int peo_ped_is_phone_active(PeoEntityRef ref) { return phone && phone_state != 9 && phone_state != 13 && phone_state != 14; }
int peo_mobile_begin_call(PeoEntityRef ref) {
    if (phone || blocked) return 0;
    ++phone_creates;
    if (!deferred) { phone = 1; phone_state = 4; }
    return 1;
}
void peo_mobile_set_state(PeoEntityRef ref, int state) {
    assert(frame.player_valid);
    assert(phone && (state == 7 || state == 8 || state == 3 || state == 4 || state == 9));
    phone_state = state;
}
int peo_mobile_get_state(PeoEntityRef ref) { assert(frame.player_valid); return phone ? phone_state : -1; }
void peo_mobile_destroy(PeoEntityRef ref) { assert(phone && phone_state == 8); ++phone_destroys; phone = 0; phone_state = -1; }
static int in_vehicle;
int peo_ped_is_in_any_vehicle(PeoEntityRef ref) { return in_vehicle; }
int peo_ped_is_shooting(PeoEntityRef ref) { return 0; }
void peo_ped_holster(PeoEntityRef ref) { (void)ref; ++holster_count; if (!holster_delayed) armed = 0; }
uint32_t peo_speech_pick_gang_voice_hash(const PeoFrameCtx *ctx, PeoEntityRef t) { (void)ctx; (void)t; return 0x11223344U; }
int peo_speech_is_ped_playing(PeoEntityRef ref) { (void)ref; return 0; }
void peo_speech_stop_ped(PeoEntityRef ref) { (void)ref; }
void mod_hud_gfx_set_scan(PeoHudScanState s, float p, uint8_t c) { (void)s; (void)p; (void)c; }
void mod_hud_gfx_set_call(PeoHudCallState s, uint32_t ms) { (void)s; (void)ms; }
int mod_phone_audio_play_sfx(uint32_t h, uint32_t ms) { (void)h; (void)ms; return 1; }
int mod_phone_audio_start_ring(uint32_t ms) { (void)ms; return 1; }
void mod_phone_audio_stop_ring(void) {}
int mod_phone_audio_play_jason_line(const PeoFrameCtx *ctx, int idx) { (void)ctx; (void)idx; return 1; }
int mod_phone_audio_play_gang_line(const PeoFrameCtx *ctx, uint32_t v, int idx) { (void)ctx; (void)v; (void)idx; return 1; }
static int ui_closes, waink_running, hl_on_calls, hl_off_calls, hl_last_enable;
static PeoEntityRef hl_last_ref;
static float hl_last_r, hl_last_g, hl_last_b;
static uint32_t hw_buttons;
static float proj_x = 0.5f, proj_y = 0.5f;
int peo_cell_cam_active(PeoEntityRef ped) { return 0; }
int peo_ui_close_all(void) { ++ui_closes; waink_running = 0; return 1; }
int peo_uiapp_is_running(uint32_t app_hash) { return app_hash == PS5_UIAPP_HASH_CELL_CAMERA && waink_running; }
uint32_t peo_hw_pad_buttons(void) { return hw_buttons; }
int peo_hw_pad_primary(uint32_t *buttons) {
    ++primary_reads;
    *buttons = primary_slot ? hw_buttons : 0;
    return primary_slot;
}
void peo_ent_set_highlight(PeoEntityRef ref, int enable, float r, float g, float b, float a) {
    assert(frame.player_valid);
    (void)a;
    hl_last_ref = ref;
    hl_last_enable = enable;
    hl_last_r = r;
    hl_last_g = g;
    hl_last_b = b;
    if (enable) ++hl_on_calls;
    else ++hl_off_calls;
}
int peo_photo_project(PeoEntityRef ref, PeoVec3 point, float *x, float *y) {
    (void)point;
    if (ref.lo == 3) { *x = *y = 0.5f; return 1; }
    *x = proj_x;
    *y = proj_y;
    return proj_x >= 0.0f;
}
int peo_is_virtual_anchor_slot(uint32_t slot) { return 0; }
int peo_is_gang_member_slot(uint32_t slot) { return 0; }
int peo_is_local_player_slot(uint32_t slot) { return 0; }
int peo_is_suspect_in_arrest_session(uint32_t slot) { return 0; }
int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) { return 1; }
int peo_ped_is_cop_fast(void *obj, PeoEntityRef ref) { return ref.lo == 4; }
int peo_ped_is_cuffed(PeoEntityRef ref) { return 0; }
int peo_ped_is_being_arrested(PeoEntityRef ref) { return 0; }
int peo_ped_is_human(PeoEntityRef ref) { return 1; }
void *peo_resolve_entity_ref(const PeoEntityRef *ref) { assert(frame.player_valid); return ref->lo == 3 ? crowd_ped : ped; }
uint32_t peo_entity_slot(void *ent) { return ent == crowd_ped ? 3 : target_slot; }

int mod_callvcpd_report_npc(const PeoFrameCtx *ctx, PeoEntityRef ref, int stars, uint16_t crime) { return ++report_count; }
int mod_callvcpd_dispatch_crime(const PeoFrameCtx *ctx, int stars, int mode, uint16_t crime) {
    assert(stars == 2 && mode == 1 && crime == 0);
    return ++dispatch_count;
}
static int32_t serial, accepted_order_id;
int32_t mod_gang_hit_reserve_id(void) { return ++serial; }
int mod_gang_hit_start_group(const PeoFrameCtx *ctx, const PeoEntityRef *refs, int count, int32_t pending_id) {
    assert(count == 1 && refs && peo_ref_equal(refs[0], target));
    accepted_order_id = pending_id;
    return ++gang_count;
}
static int hold_count;
int mod_gang_hit_start_kidnap(const PeoFrameCtx *ctx, PeoEntityRef ref, int32_t pending_id) {
    assert(peo_ref_equal(ref, target));
    accepted_order_id = pending_id;
    return ++gang_count;
}
int mod_gang_hit_start_hold(const PeoFrameCtx *ctx, PeoVec3 center, int32_t pending_id) {
    (void)ctx; (void)center;
    accepted_order_id = pending_id;
    return ++hold_count;
}
PeoVec3 peo_ent_coords(PeoEntityRef ref) {
    (void)ref;
    return (PeoVec3){10.0f, 0.0f, 0.0f};
}
uint8_t mod_callvcpd_get_selected_stars(void) { return 2; }
uint8_t mod_callvcpd_get_scanner_override(void) { return page.tel.scanner_override; }
uint16_t mod_callvcpd_get_crime_index(void) { return 0; }
uint32_t mod_callvcpd_active_anchor_count(void) { return 0; }
uint32_t mod_pursuit_active_count(void) { return 0; }
uint32_t mod_arrest_active_count(void) { return 0; }
int mod_gang_hit_order_phase(void) { return gang_phase; }
int mod_gang_hit_faction(void) { return PEO_FACTION_BLACK_MOTH; }
int32_t mod_gang_hit_order_id(void) { return gang_phase > PEO_GANG_PHASE_IDLE && gang_phase < PEO_GANG_PHASE_DONE ? 42 : 0; }
int mod_gang_hit_is_active(void) { return exiting_only || mod_gang_hit_order_id() != 0; }
uint32_t mod_gang_hit_active_members(void) { return mod_gang_hit_is_active() ? 5 : 0; }
uint32_t mod_gang_hit_current_wave(void) { return mod_gang_hit_is_active() ? 2 : 0; }
void mod_callvcpd_set_selected_stars(uint8_t stars) {}
void mod_callvcpd_set_scanner_override(uint8_t mode) { page.tel.scanner_override = mode; }
void mod_callvcpd_set_crime_index(uint16_t idx) {}
void mod_arrest_invalidate_snapshot(void) {}
void mod_callvcpd_cancel_all(const PeoFrameCtx *ctx) {}
void mod_gang_hit_cancel_all(const PeoFrameCtx *ctx) { ++gang_cancel_count; gang_phase = PEO_GANG_PHASE_IDLE; }

static int fake_pad(int h, void *raw) { return pad_fail; }
static uint32_t press_full(uint32_t buttons, uint8_t rx, uint8_t ry, uint8_t l2, uint8_t r2,
                           uint8_t *out_raw) {
    uint8_t raw[16] = {0};
    memcpy(raw, &buttons, sizeof(buttons));
    raw[4] = raw[5] = 128;
    raw[6] = rx;
    raw[7] = ry;
    raw[8] = l2;
    raw[9] = r2;
    assert(peo_on_pad_read_state(0, raw) == pad_fail);
    if (out_raw) memcpy(out_raw, raw, sizeof(raw));
    memcpy(&buttons, raw, sizeof(buttons));
    return buttons;
}
static uint32_t press_with_trigger(uint32_t buttons, uint8_t trigger) {
    uint8_t out[16];
    uint32_t res = press_full(buttons, 128, 128, trigger, 0, out);
    assert(out[8] == trigger);
    return res;
}
static uint32_t press(uint32_t buttons) {
    return press_with_trigger(buttons, 0);
}

static PeoFpvPad fpv_read(unsigned mode) {
    PeoFpvPad result;
    peo_fpv_pad_poll(&result, mode, frame.now_ms);
    return result;
}

static void camera_open(unsigned mode) {
    assert(!peo_fpv_pad_from_phone(mode, frame.now_ms));
    press(0);
    assert(peo_fpv_pad_from_phone(mode, frame.now_ms) == 1);
    PeoFpvPad p = fpv_read(mode);
    assert(p.connected && !p.cancel && !p.previous && !p.next);
    assert(!p.group_previous && !p.group_next);
    assert(p.lx == 128 && p.ly == 128 && p.rx == 128 && p.ry == 128 && !p.l2 && !p.r2);
}

static void test_camera_idle(void) {
    const uint32_t l = PAD_BTN_L1, r = PAD_BTN_R1, t = PAD_BTN_TRIANGLE, s = PAD_BTN_SQUARE;
    const uint32_t sequence[] = {0, l, l|r, l|t, t, 0, l, l|r, l|s, 0, l|r, l|r|t, 0, l|r, l|s, 0};
    assert(!peo_fpv_pad_supported() && peo_fpv_pad_from_phone(2, frame.now_ms) < 0);
    const unsigned reads = primary_reads + axis_reads + native_pad_reads;
    const uint64_t old_sample = g_fpv_sample;
    for (int path = 0; path < 3; ++path) {
        page.cfg.fruitbasket_enabled = path != 0;
        page.camera_native_input = path == 2;
        primary_slot = 1;
        for (unsigned i = 0; i < sizeof(sequence) / sizeof(*sequence); ++i) {
            uint32_t cur = sequence[i];
            hw_buttons = cur >> 8;
            uint8_t raw[16];
            assert(press_full(cur, 11, 219, 0, 0, raw) == cur);
            assert(raw[6] == 11 && raw[7] == 219);
            assert(!fpv_read(1).connected && !(uint8_t)g_fpv_command && !g_native_fpv.owner);
        }
        assert(!fpv_read(2).connected && !fpv_read(3).connected);
        assert(!(uint8_t)g_fpv_command && !g_native_fpv.owner && g_fpv_sample == old_sample);
        assert(reads == primary_reads + axis_reads + native_pad_reads && !action_masked);
    }
    primary_slot = 0;
    page.camera_native_input = 0;
    puts("PASS wheel combinations untouched, no idle pad reads or camera acquisition on either path");
}

static void test_fpv_pad(void) {
    const uint32_t t = PAD_BTN_TRIANGLE, c = PAD_BTN_CIRCLE;
    const unsigned reads = native_pad_reads;
    uint32_t saved_time = frame.now_ms;
    uint8_t raw[16], other[16] = {0};
    PeoFpvPad p;
    camera_open(2);

    /* The second pad cannot steer, abort or take over the primary flight. */
    memcpy(other, &c, sizeof(c));
    assert(!peo_on_pad_read_state(1, other) && other[1] == (c >> 8));
    assert(!fpv_read(2).cancel);
    g_quick_input = VQ_READY | VQ_BLOCK;
    g_quick_tick = frame.now_ms;
    uint32_t combo = PAD_BTN_L2 | PAD_BTN_LEFT;
    assert(!press_full(combo, 19, 241, 245, 103, raw));
    assert(!(g_quick_input & VQ_OPEN));
    assert(raw[4] == 128 && raw[5] == 128 && raw[6] == 128 && raw[7] == 128 && !raw[8] && !raw[9]);
    p = fpv_read(2);
    assert(p.connected && p.rx == 19 && p.ry == 241 && p.l2 == 245 && p.r2 == 103);
    raw[4] = 0;
    raw[5] = 255;
    assert(!peo_on_pad_read_state(0, raw) && raw[4] == 128 && raw[5] == 128);
    p = fpv_read(2);
    assert(p.lx == 0 && p.ly == 255);
    assert(!press_full(c | PAD_BTN_R2, 128, 128, 0, 255, raw));
    assert(fpv_read(2).cancel);
    assert(!press_full(c | PAD_BTN_R2, 128, 128, 0, 255, raw));
    assert(!fpv_read(2).cancel && !fpv_read(1).cancel);
    assert(!press_full(c | PAD_BTN_R2, 128, 128, 0, 255, raw) && !raw[9]);
    press(0);
    assert(press(c) == c);
    press(0);
    assert(!(press(combo) & PAD_BTN_LEFT) && (g_quick_input & VQ_OPEN));
    assert(!fpv_read(1).connected);
    vcpd_quick_suspend();
    camera_open(2);
    assert(press(PAD_BTN_OPTIONS | t) == PAD_BTN_OPTIONS && fpv_read(2).cancel);
    assert(!fpv_read(0).connected && press(t) == t);
    camera_open(2);
    pad_fail = -1;
    assert(press(c) == c);
    pad_fail = 0;
    press(0);
    p = fpv_read(2);
    assert(!p.connected && p.lx == 128 && p.rx == 128);
    camera_open(2);
    fpv_read(0);
    press(0);
    assert(!fpv_read(2).connected); /* Suspension requires another phone request. */
    camera_open(2);
    frame.now_ms += PHONE_FRESH_MS;
    assert(press(c) == c && !fpv_read(2).connected);
    frame.now_ms = UINT32_MAX - 15U;
    camera_open(2);
    frame.now_ms += 40U;
    assert(fpv_read(2).connected);
    frame.now_ms += 250U;
    assert(fpv_read(2).connected);
    frame.now_ms += 250U;
    assert(!fpv_read(2).connected); /* script alive, controller timed out */
    frame.now_ms = saved_time;
    reset_input(UI_PHONE);
    camera_open(2);
    HomeGridInfo grid = {.found=1, .home_visible=1, .tile_count=8, .cols=4, .slot1_idx=8, .focus_idx=5};
    publish_grid(&grid, frame.now_ms);
    assert(press(c) == c && !fpv_read(2).connected);
    mod_phone_ui_suspend();
    uint64_t orig = page.orig_pad_read_state;
    page.orig_pad_read_state = 0;
    assert(!fpv_read(1).connected);
    page.orig_pad_read_state = orig;
    assert(!fpv_read(0).connected && native_pad_reads == reads);
    puts("PASS FPV phone handoff, both sticks, triggers, owner, held inputs, quick menu, phone, expiry and wrap");
}

static void test_body_pad(void) {
    uint32_t l = PAD_BTN_L1, r = PAD_BTN_R1, c = PAD_BTN_CIRCLE;
    const unsigned reads = native_pad_reads;
    PeoFpvPad p;
    camera_open(3);
    assert(!press(c));
    press(0);
    assert(fpv_read(3).cancel);
    fpv_read(1);
    assert(!(uint8_t)g_fpv_command);
    camera_open(3);
    /* Preserve input order and repeated taps between two script frames. */
    uint32_t taps[] = {r, r, PAD_BTN_DOWN, PAD_BTN_LEFT, l, PAD_BTN_UP, PAD_BTN_RIGHT, l, r};
    for (unsigned i = 0; i < sizeof(taps)/sizeof(*taps); ++i) {
        assert(!press(taps[i]) && !press(taps[i]));
        press(0);
    }
    for (unsigned i = 0; i < sizeof(taps)/sizeof(*taps); ++i) {
        p = fpv_read(3);
        assert(p.connected && p.next == (taps[i] == r || taps[i] == PAD_BTN_RIGHT));
        assert(p.previous == (taps[i] == l || taps[i] == PAD_BTN_LEFT));
        assert(p.group_previous == (taps[i] == PAD_BTN_UP) && p.group_next == (taps[i] == PAD_BTN_DOWN));
    }
    assert(!press(l | r));
    p = fpv_read(3);
    assert(!p.next && !p.previous);
    press(0);
    assert(!press(PAD_BTN_UP | PAD_BTN_LEFT));
    p = fpv_read(3);
    assert(!p.next && !p.previous && !p.group_previous && !p.group_next);
    press(0);
    /* Overflow keeps the most recent edges in order, even at counter wrap. */
    g_body_consumed = UINT32_MAX - 4U;
    g_body_edges = (uint64_t)g_body_consumed << 32;
    for (int i = 0; i < 19; ++i) {
        assert(!press(i % 2 ? PAD_BTN_UP : PAD_BTN_DOWN));
        press(0);
    }
    for (int i = 3; i < 19; ++i) {
        p = fpv_read(3);
        assert(!p.next && !p.previous && p.group_previous == i % 2 && p.group_next != i % 2);
    }
    p = fpv_read(3);
    assert(!p.next && !p.previous && !p.group_previous && !p.group_next);
    g_quick_input = VQ_READY | VQ_BLOCK;
    g_quick_tick = frame.now_ms;
    uint8_t raw[16];
    assert(!press_full(PAD_BTN_L2 | PAD_BTN_LEFT, 10, 246, 255, 118, raw));
    p = fpv_read(3);
    assert(p.previous && !(g_quick_input & VQ_OPEN));
    assert(p.rx == 10 && p.ry == 246 && p.l2 == 255 && p.r2 == 118);
    assert(raw[6] == 128 && raw[7] == 128 && !raw[8] && !raw[9]);
    assert(!press(PAD_BTN_UP));
    assert(!press_full(c | l, 10, 246, 255, 118, raw));
    p = fpv_read(3);
    assert(p.cancel && !p.next && !p.previous && !p.group_previous && !p.group_next);
    fpv_read(1);
    assert(!press_full(c | l, 10, 246, 255, 118, raw));
    assert(raw[6] == 128 && raw[7] == 128 && !raw[8] && !raw[9]);
    assert(press_full(PAD_BTN_LEFT, 128, 128, 255, 0, raw) == PAD_BTN_LEFT);
    assert(!(g_quick_input & VQ_OPEN) && !raw[8]);
    press(0);
    assert(press(c) == c);
    press(0);
    assert(!(press(PAD_BTN_L2 | PAD_BTN_LEFT) & PAD_BTN_LEFT) && (g_quick_input & VQ_OPEN));
    assert(!fpv_read(1).connected);
    vcpd_quick_suspend();
    fpv_read(1);
    camera_open(3); /* no queued directions from the previous view */
    press(0);
    p = fpv_read(3);
    assert(!p.group_previous && !p.group_next && !p.next && !p.previous);
    assert(press(PAD_BTN_OPTIONS | r) == PAD_BTN_OPTIONS);
    assert(fpv_read(3).cancel);
    fpv_read(1);
    camera_open(3);
    press(l);
    pad_fail = -1;
    assert(press(c) == c);
    pad_fail = 0;
    p = fpv_read(3);
    assert(!p.connected && !p.previous && !p.next);
    mod_phone_ui_suspend();
    assert(native_pad_reads == reads);
    puts("PASS body camera phone launch, cancellation, ordered changes, exit, shortcuts and disconnect");
}

static void test_camera_handoff(void) {
    uint8_t raw[16];
    uint32_t held = PAD_BTN_CROSS | PAD_BTN_CIRCLE | PAD_BTN_R1;
    uint64_t saved = page.orig_pad_read_state;
    page.cfg.fruitbasket_enabled = 1;
    assert(peo_fpv_pad_supported());
    assert(peo_fpv_pad_from_phone(1, frame.now_ms) < 0);
    fpv_read(1);
    camera_open(2);
    fpv_read(0);
    press(0); /* a stale sample cannot arm the next session */
    assert(!peo_fpv_pad_from_phone(3, frame.now_ms));
    assert(press(held) == held && !peo_fpv_pad_from_phone(3, frame.now_ms));
    assert(!press_full(0, 255, 0, 245, 123, raw));
    assert(raw[6] == 255 && !raw[7] && raw[8] == 245 && raw[9] == 123);
    assert(!peo_fpv_pad_from_phone(3, frame.now_ms));
    press(0);
    assert(peo_fpv_pad_from_phone(3, frame.now_ms) == 1);
    assert(fpv_read(3).connected);
    assert(!press(PAD_BTN_R1));
    PeoFpvPad p = fpv_read(3);
    assert(p.next && !p.previous && !p.cancel);
    assert(!press(PAD_BTN_CIRCLE) && fpv_read(3).cancel);
    fpv_read(0);
    assert(!peo_fpv_pad_from_phone(2, frame.now_ms));
    press(0);
    pad_fail = -1; press(0); pad_fail = 0;
    assert(!peo_fpv_pad_from_phone(2, frame.now_ms));
    press(0);
    assert(peo_fpv_pad_from_phone(2, frame.now_ms) == 1);
    assert(!press_full(0, 22, 43, 96, 93, raw));
    p = fpv_read(2);
    assert(p.connected && p.rx == 22 && p.ry == 43 && p.l2 == 96 && p.r2 == 93);
    fpv_read(0);
    page.orig_pad_read_state = 0;
    assert(!peo_fpv_pad_supported() && peo_fpv_pad_from_phone(3, frame.now_ms) < 0);
    page.orig_pad_read_state = saved;
    page.cfg.fruitbasket_enabled = 0;
    mod_phone_ui_suspend();
    puts("PASS camera phone handoff, passive neutral wait, stale sample, held confirm and disconnect");
}

static PeoFpvPad native_read(unsigned mode, uint32_t buttons) {
    frame.now_ms += 16;
    hw_buttons = buttons;
    action_masked = 0;
    return fpv_read(mode);
}

static void test_camera_native(void) {
    uint64_t saved = page.orig_pad_read_state;
    uint32_t saved_time = frame.now_ms;
    page.cfg.fruitbasket_enabled = 1;
    page.camera_native_input = 1;
    /* Some builds retain the original function pointer even when the
     * callback was skipped. Neither case may await a callback sample. */
    assert(peo_fpv_pad_supported());
    page.orig_pad_read_state = 0;
    assert(peo_fpv_pad_supported());
    page.cfg.vcpd_phone_app_enabled = 0;
    assert(!peo_fpv_pad_supported());
    page.cfg.vcpd_phone_app_enabled = 1;
    assert(!peo_fpv_pad_from_phone(2, frame.now_ms)); /* no pad */
    primary_slot = 1;
    frame.now_ms = UINT32_MAX - 18U;
    hw_buttons = PS5_IO_PAD_BTN_CROSS | PS5_IO_PAD_BTN_CIRCLE;
    assert(!peo_fpv_pad_from_phone(2, frame.now_ms));
    frame.now_ms += 16;
    assert(!peo_fpv_pad_from_phone(2, frame.now_ms) && !action_masked);
    hw_buttons = 0;
    frame.now_ms += 16;
    native_axes[3] = -.72f;
    assert(!peo_fpv_pad_from_phone(2, frame.now_ms) && !action_masked);
    native_axes[3] = 0;
    assert(!peo_fpv_pad_from_phone(2, frame.now_ms)); /* same game frame */
    frame.now_ms += 16;
    assert(peo_fpv_pad_from_phone(2, frame.now_ms) == 1 && action_masked == 63);
    assert(fpv_read(2).connected);
    native_axes[0] = -1.f; native_axes[1] = 1.f;
    native_axes[2] = .5f; native_axes[3] = -.5f;
    native_axes[4] = .25f;
    PeoFpvPad p = native_read(2, PS5_IO_PAD_BTN_R2);
    assert(p.lx == 0 && p.ly == 255 && p.rx == 192 && p.ry == 65);
    assert(p.l2 == 64 && p.r2 == 255 && action_masked == 63);
    unsigned reads = axis_reads;
    memset(native_axes, 0, sizeof(native_axes));
    assert(fpv_read(2).lx == 0 && reads == axis_reads);
    p = native_read(2, PS5_IO_PAD_BTN_CIRCLE | PS5_IO_PAD_BTN_R2);
    assert(p.cancel && (action_masked & 64U) && !fpv_read(2).cancel);
    fpv_read(1);
    p = native_read(1, PS5_IO_PAD_BTN_CIRCLE | PS5_IO_PAD_BTN_R2);
    assert(!p.cancel && !p.connected && action_masked == (64U | 32U));
    native_read(1, 0);
    assert(!action_masked);
    reads = primary_reads + native_pad_reads + axis_reads;
    native_read(1, PS5_IO_PAD_BTN_L1 | PS5_IO_PAD_BTN_R1);
    assert(!action_masked && primary_reads + native_pad_reads + axis_reads == reads);
    hw_buttons = 0;
    page.orig_pad_read_state = saved;
    assert(!peo_fpv_pad_from_phone(3, frame.now_ms));
    frame.now_ms += 16;
    native_down = PS5_INPUT_FRONTEND_RIGHT;
    assert(!peo_fpv_pad_from_phone(3, frame.now_ms) && !action_masked);
    native_down = PS5_INPUT_FRONTEND_UP;
    frame.now_ms += 16;
    assert(!peo_fpv_pad_from_phone(3, frame.now_ms) && !action_masked);
    native_down = 0;
    frame.now_ms += 16;
    native_axes[2] = .06f;
    native_axes[5] = .01f;
    assert(peo_fpv_pad_from_phone(3, frame.now_ms) == 1);
    p = fpv_read(3);
    assert(p.connected && p.rx == 128 && p.ry == 128 && !p.r2);
    memset(native_axes, 0, sizeof(native_axes));
    assert(native_read(3, PS5_IO_PAD_BTN_R1).next);
    assert(!fpv_read(3).next && !native_read(3, PS5_IO_PAD_BTN_R1).next);
    assert(native_read(3, PS5_IO_PAD_BTN_L1).previous);
    native_down = PS5_INPUT_FRONTEND_RIGHT;
    assert(native_read(3, 0).next && (action_masked & 128U));
    native_down = PS5_INPUT_FRONTEND_LEFT;
    assert(native_read(3, 0).previous);
    native_down = PS5_INPUT_FRONTEND_UP;
    native_axes[2] = .5f; native_axes[3] = -1.f; native_axes[4] = .25f;
    p = native_read(3, PS5_IO_PAD_BTN_R2);
    assert(p.group_previous && !p.group_next && !p.next && !p.previous);
    assert(p.rx == 192 && p.ry == 0 && p.l2 == 64 && p.r2 == 255);
    assert(action_masked == (63U | 256U | 1024U));
    memset(native_axes, 0, sizeof(native_axes));
    p = fpv_read(3);
    assert(!p.group_previous && !p.group_next && p.rx == 192);
    assert(!native_read(3, 0).group_previous);
    native_down = PS5_INPUT_FRONTEND_DOWN;
    p = native_read(3, 0);
    assert(p.group_next && !p.group_previous && !p.next && !p.previous);
    assert(action_masked == (63U | 512U | 2048U));
    native_down = PS5_INPUT_FRONTEND_UP;
    p = native_read(3, PS5_IO_PAD_BTN_R1);
    assert(!p.group_previous && !p.group_next && !p.next && !p.previous);
    native_down = 0;
    primary_slot = 2;
    assert(!native_read(3, 0).connected && !action_masked);
    assert(!native_read(3, 0).connected); /* no reacquisition without the phone */
    assert(!peo_fpv_pad_from_phone(3, frame.now_ms));
    frame.now_ms += 16;
    assert(peo_fpv_pad_from_phone(3, frame.now_ms) == 1);
    assert(fpv_read(3).connected);
    native_down = PS5_INPUT_FRONTEND_UP;
    p = native_read(3, PS5_IO_PAD_BTN_CIRCLE);
    assert(p.cancel && !p.group_previous);
    fpv_read(1);
    native_read(1, 0);
    assert(action_masked == (256U | 1024U));
    native_down = 0;
    native_read(1, 0);
    assert(!action_masked && !g_native_fpv.owner);
    assert(!peo_fpv_pad_from_phone(3, frame.now_ms));
    frame.now_ms += 16;
    assert(peo_fpv_pad_from_phone(3, frame.now_ms) == 1);
    primary_slot = 0;
    assert(!native_read(3, 0).connected && !action_masked);
    page.camera_native_input = 0;
    page.cfg.fruitbasket_enabled = 0;
    frame.now_ms = saved_time;
    mod_phone_ui_suspend();
    puts("PASS native camera acquisition, axes, same-tick dedup, controls, held exit and pad ownership");
}

static void test_grid(void) {
    PhoneGrid grid = {0, 8, 4, 8, 4};
    for (int i = 0; i < 4; ++i) {
        grid.focus = 4 + i;
        assert(adjacent_tile(grid, PAD_BTN_DOWN) == (i < 2 ? i + 1U : 0U));
    }
    grid.slot1 = 9;
    for (int i = 0; i < 4; ++i) {
        grid.focus = 4 + i;
        assert(adjacent_tile(grid, PAD_BTN_DOWN) == (i == 1 || i == 2 ? (unsigned)i : 0U));
    }
    grid.count = grid.slot1 = 7;
    grid.focus = 6;
    assert(adjacent_tile(grid, PAD_BTN_RIGHT) == 1);
    grid.focus = 4;
    assert(adjacent_tile(grid, PAD_BTN_DOWN) == 2);
    grid.focus = -1;
    assert(!adjacent_tile(grid, PAD_BTN_DOWN));
}

static void test_pages(void) {
    mod_phone_ui_script_tick(&frame);
    HomeGridInfo grid = {.found=1, .home_visible=1, .tile_count=8, .cols=4, .slot1_idx=8, .focus_idx=5};
    publish_grid(&grid, frame.now_ms);
    press(0);
    assert(!press(PAD_BTN_DOWN));
    assert((g_ui & UI_FOCUS_MASK) == 2U);
    press(0);
    assert(!press(PAD_BTN_CROSS));
    assert(!g_ph.app_open);
    mod_phone_ui_script_tick(&frame);
    assert(g_ph.app_open && g_display.page == 2 && g_display.row_count == 8);
    assert(g_display.title_buf[0] && strstr(g_display.rows_buf[7], "撤回"));
    press(0);
    press(PAD_BTN_DOWN);
    mod_phone_ui_script_tick(&frame);
    assert(g_display.cursor == 1);
    g_ph.page = 0;
    g_ph.cursor = 6;
    int before = hud_count;
    page.cfg.vcpd_scanner_audio = 0;
    handle_app_event(PEO_UI_EVT_RIGHT, &frame, &page.cfg);
    assert(!page.cfg.vcpd_scanner_audio && page.tel.scanner_override == 1 &&
           strstr(g_ph.rows_buf[6], "开") && hud_count == before);
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, &page.cfg);
    assert(page.tel.scanner_override == 2 && strstr(g_ph.rows_buf[6], "关"));
    handle_app_event(PEO_UI_EVT_RIGHT, &frame, &page.cfg);
    assert(!page.tel.scanner_override && strstr(g_ph.rows_buf[6], "自动"));
    chinese = 0;
    handle_app_event(PEO_UI_EVT_LEFT, &frame, &page.cfg);
    assert(page.tel.scanner_override == 2 && strstr(g_ph.rows_buf[6], "Off"));
    assert(strstr(g_ph.rows_buf[1], "Murder"));
    chinese = 1; page.tel.scanner_override = 0;
    page.cfg.vcpd_scanner_audio = 1;
    page.cfg.arrest_enabled = 0;
    page.cfg.arrest_nonlethal_force = 1;
    page.threat_hooks_ready = 0;
    g_ph.page = 1;
    g_ph.cursor = 5;
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, &page.cfg);
    assert(!page.cfg.arrest_enabled);
    page.threat_hooks_ready = 1;
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, &page.cfg);
    assert(page.cfg.arrest_enabled);
    uint32_t old = g_ui;
    phone_push_evt(old, PEO_UI_EVT_ACCEPT);
    frame.mission_suspended = 1;
    mod_phone_ui_script_tick(&frame);
    assert(press(PAD_BTN_CROSS) == PAD_BTN_CROSS);
    assert(!g_ph.app_open);
    frame.mission_suspended = 0;
    mod_phone_ui_script_tick(&frame);
    phone_push_evt(old, PEO_UI_EVT_OPEN);
    assert(phone_pop_evt(g_ui) == PEO_UI_EVT_NONE);
    for (int i = 0; i <= PHONE_EVT_RING_SIZE; ++i) phone_push_evt(g_ui, PEO_UI_EVT_DOWN);
    for (int i = 0; i < PHONE_EVT_RING_SIZE; ++i) assert(phone_pop_evt(g_ui) == PEO_UI_EVT_DOWN);
    assert(!phone_pop_evt(g_ui));
}

static void test_gang_weapon_page(void) {
    static const char *const names[] = {
        "街头队伍", "轻装队伍", "巷战队伍", "突击队伍", "火力支援",
        "远程支援", "重装队伍", "爆破队伍", "随机混编", "帮派默认武装"
    };
    static const uint8_t keys[] = {PEO_UI_EVT_LEFT, PEO_UI_EVT_RIGHT, PEO_UI_EVT_ACCEPT};
    const int tiers = sizeof(names) / sizeof(names[0]);
    PeoConfig cfg = page.cfg;
    cfg.gang_weapon_tier = 0;
    cfg.gang_wave_size = 3;
    handle_app_event(PEO_UI_EVT_GANG, &frame, &cfg);
    for (int i = 0; i < 3; ++i) handle_app_event(PEO_UI_EVT_DOWN, &frame, &cfg);
    assert(g_ph.app_open && g_ph.page == 2 && g_ph.cursor == 3);
    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); ++k) {
        for (int step = 1; step <= tiers; ++step) {
            int expected = keys[k] == PEO_UI_EVT_LEFT ? tiers - step : step % tiers;
            handle_app_event(keys[k], &frame, &cfg);
            publish_page();
            assert(cfg.gang_weapon_tier == expected);
            assert(g_display.app_open && g_display.cursor == 3);
            assert(strstr(g_display.rows_buf[3], names[expected]));
            assert(strstr(g_display.hint_buf, peo_gang_weapon_description(expected)));
            assert(!!strstr(g_display.hint_buf, "误伤") == (expected == 6 || expected == 7 || expected == 9));
            assert(!!strstr(g_display.hint_buf, "不含爆炸物") == (expected == 8));
        }
    }
    handle_app_event(PEO_UI_EVT_LEFT, &frame, &cfg);
    handle_app_event(PEO_UI_EVT_DOWN, &frame, &cfg);
    assert(g_ph.cursor == 4 && !strstr(g_ph.hint_buf, "不含爆炸物"));
    handle_app_event(PEO_UI_EVT_UP, &frame, &cfg);
    for (int tier = PEO_GANG_TEAM_HEAVY; tier <= PEO_GANG_TEAM_DEMOLITION; ++tier) {
        cfg.gang_weapon_tier = tier;
        cfg.gang_wave_size = 1;
        rebuild_page_text(&frame, &cfg);
        assert(strstr(g_ph.hint_buf, peo_gang_weapon_member_name(tier, 0)));
        assert(!!strstr(g_ph.hint_buf, "误伤") == (tier == PEO_GANG_TEAM_DEMOLITION));
        g_ph.cursor = 1;
        handle_app_event(PEO_UI_EVT_RIGHT, &frame, &cfg);
        assert(cfg.gang_wave_size == 2 && strstr(g_ph.hint_buf, "取前2件") && strstr(g_ph.hint_buf, "误伤"));
        g_ph.cursor = 6;
        rebuild_page_text(&frame, &cfg);
        assert(strstr(g_ph.hint_buf, "误伤"));
        g_ph.cursor = 3;
    }
    cfg.gang_weapon_tier = PEO_GANG_TEAM_FACTION;
    for (int f = 0; f <= PEO_GANG_FACTION_MAX; ++f) {
        cfg.gang_faction = f;
        for (int size = 1; size <= 4; ++size) {
            cfg.gang_wave_size = size;
            g_ph.cursor = 6;
            rebuild_page_text(&frame, &cfg);
            assert(strstr(g_ph.hint_buf, peo_gang_team_loadout(PEO_GANG_TEAM_FACTION, f)->description));
            assert(!!strstr(g_ph.hint_buf, "误伤") == (size >= 2 && (!f || f == PEO_FACTION_BLACK_MOTH)));
            if (!f) assert(!strstr(g_ph.hint_buf, "取前"));
            if (f && size == 1) assert(strstr(g_ph.hint_buf,
                                        peo_gang_team_member_name(PEO_GANG_TEAM_FACTION, f, 0)));
        }
    }
    g_ph.cursor = 3;
    /* Invalid saved values display the default and step from that visible choice. */
    for (size_t k = 0; k < sizeof(keys) / sizeof(keys[0]); ++k) {
        cfg.gang_weapon_tier = UINT8_MAX;
        rebuild_page_text(&frame, &cfg);
        assert(strstr(g_ph.rows_buf[3], names[PEO_GANG_TEAM_FACTION]));
        handle_app_event(keys[k], &frame, &cfg);
        assert(cfg.gang_weapon_tier == (keys[k] == PEO_UI_EVT_LEFT ? 8 : 0));
    }
    assert(cfg.gang_vehicle_style == page.cfg.gang_vehicle_style && !gang_count);
    handle_app_event(PEO_UI_EVT_CANCEL, &frame, &cfg);
    publish_page();
    assert(!g_display.app_open);
}

static void test_gang_factions(void) {
    PeoConfig cfg = page.cfg;
    cfg.gang_faction = cfg.gang_vehicle_style = 0;
    handle_app_event(PEO_UI_EVT_GANG, &frame, &cfg);
    for (int n = 0; n < 4; ++n) handle_app_event(PEO_UI_EVT_DOWN, &frame, &cfg);
    assert(strstr(g_ph.rows_buf[4], "随机帮派") && strstr(g_ph.rows_buf[5], "帮派默认"));
    for (int n = 1; n <= PEO_GANG_FACTION_MAX; ++n) {
        handle_app_event(PEO_UI_EVT_RIGHT, &frame, &cfg);
        assert(cfg.gang_faction == n && strstr(g_ph.rows_buf[4], peo_gang_faction_name(n)));
        assert(!strcmp(g_ph.hint_buf, peo_gang_faction_description(n)));
        assert(strstr(g_ph.sub_buf, peo_gang_team_loadout(PEO_GANG_TEAM_FACTION, n)->description));
    }
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, &cfg);
    assert(!cfg.gang_faction && strstr(g_ph.hint_buf, "增援"));
    handle_app_event(PEO_UI_EVT_LEFT, &frame, &cfg);
    assert(cfg.gang_faction == PEO_GANG_FACTION_MAX);
    handle_app_event(PEO_UI_EVT_DOWN, &frame, &cfg);
    handle_app_event(PEO_UI_EVT_RIGHT, &frame, &cfg);
    assert(cfg.gang_faction == PEO_GANG_FACTION_MAX && cfg.gang_vehicle_style == 1);
    assert(strstr(g_ph.rows_buf[5], "面包车") && cfg.gang_weapon_tier == page.cfg.gang_weapon_tier);
    handle_app_event(PEO_UI_EVT_LEFT, &frame, &cfg);
    assert(!cfg.gang_air_support && !cfg.gang_vehicle_style);
    handle_app_event(PEO_UI_EVT_LEFT, &frame, &cfg);
    assert(cfg.gang_air_support && !cfg.gang_vehicle_style && strstr(g_ph.rows_buf[5], "默认+空中火力"));
    assert(strstr(g_ph.hint_buf, "加迪亚兄弟或黑蛾帮") && strstr(g_ph.hint_buf, "误伤"));
    assert(strstr(g_ph.sub_buf, "AI爽窥") && !strstr(g_ph.sub_buf, "未实机验证"));
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, &cfg);
    assert(!cfg.gang_air_support && !cfg.gang_vehicle_style);
    assert(!strstr(g_ph.sub_buf, "枪手") && strstr(g_ph.hint_buf, "实验"));
    handle_app_event(PEO_UI_EVT_CANCEL, &frame, &cfg);
    publish_page();
}

static void test_gang_phases(void) {
    PeoConfig cfg = page.cfg;
    cfg.gang_enabled = 1;
    handle_app_event(PEO_UI_EVT_GANG, &frame, &cfg);
    assert(strstr(g_ph.sub_buf, "AI爽窥") && strstr(g_ph.sub_buf, "R1"));
    assert(strstr(g_ph.rows_buf[6], "占点范围"));
    assert(strstr(g_ph.hint_buf, "调整") && !strstr(g_ph.hint_buf, "呼叫"));
    for (gang_phase = PEO_GANG_PHASE_ASSEMBLING; gang_phase < PEO_GANG_PHASE_DONE; ++gang_phase) {
        rebuild_page_text(&frame, &cfg);
        publish_page();
        assert(strstr(g_display.sub_buf, peo_gang_phase_name(gang_phase)));
        assert(strstr(g_display.sub_buf, "第2波  5人") && strstr(g_display.rows_buf[6], "占点范围"));
        assert(strstr(g_display.title_buf, peo_gang_faction_name(PEO_FACTION_BLACK_MOTH)));
    }
    gang_phase = PEO_GANG_PHASE_SUPPORT;
    g_ph.cursor = 6;
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, &cfg);
    assert(g_ph.app_open && !mod_interact_is_calling() && !gang_count && cfg.gang_hold_radius == 25U);
    handle_app_event(PEO_UI_EVT_DOWN, &frame, &cfg);
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, &cfg);
    assert(gang_cancel_count == 1 && strstr(g_ph.sub_buf, "AI爽窥"));
    gang_phase = PEO_GANG_PHASE_DONE;
    exiting_only = 1;
    rebuild_page_text(&frame, &cfg);
    assert(!strcmp(g_ph.sub_buf, "订单完成") && strstr(g_ph.rows_buf[6], "占点范围"));
    assert(!strstr(g_ph.title_buf, peo_gang_faction_name(PEO_FACTION_BLACK_MOTH)));
    exiting_only = 0;
    cfg.gang_enabled = 0;
    rebuild_page_text(&frame, &cfg);
    assert(!strcmp(g_ph.sub_buf, "帮派支援已关闭"));
    gang_phase = PEO_GANG_PHASE_IDLE;
    handle_app_event(PEO_UI_EVT_CANCEL, &frame, &cfg);
    publish_page();
}

static void test_standalone_direct_vcpd(void) {
    PeoConfig *cfg = &page.cfg;
    assert(!cfg->fruitbasket_enabled);
    cfg->vcpd_enabled = cfg->gang_enabled = cfg->vcpd_fake_call_enabled = 1;
    /* 独立手机 VCPD 主页行 3 直接发起普通报警，不弹出旧拍照子页。 */
    cfg->vcpd_fake_call_enabled = 0;
    handle_app_event(PEO_UI_EVT_OPEN, &frame, cfg);
    assert(g_ph.page == 0 && g_ph.app_open && strstr(g_ph.rows_buf[3], "普通报警"));
    for (unsigned i = 0; i < 3; ++i) handle_app_event(PEO_UI_EVT_DOWN, &frame, cfg);
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, cfg);
    publish_page();
    assert(!g_ph.app_open && mod_interact_is_calling());
    assert(g_call.kind == CALL_KIND_VCPD_APP && phone);
    mod_interact_cancel_pending(&frame, 0);
    assert(!phone && !dispatch_count);
    cfg->vcpd_fake_call_enabled = 1;

    /* 独立手机滴滴打人行 6 可循环调整占点范围（5..30 米）。 */
    handle_app_event(PEO_UI_EVT_GANG, &frame, cfg);
    g_ph.cursor = 6;
    cfg->gang_hold_radius = 20U;
    handle_app_event(PEO_UI_EVT_ACCEPT, &frame, cfg);
    assert(g_ph.app_open && g_ph.page == 2 && cfg->gang_hold_radius == 25U);
    handle_app_event(PEO_UI_EVT_RIGHT, &frame, cfg);
    assert(cfg->gang_hold_radius == 30U);
    handle_app_event(PEO_UI_EVT_RIGHT, &frame, cfg);
    assert(cfg->gang_hold_radius == 5U);
    handle_app_event(PEO_UI_EVT_LEFT, &frame, cfg);
    assert(cfg->gang_hold_radius == 30U);
    cfg->gang_hold_radius = 20U;
    handle_app_event(PEO_UI_EVT_CANCEL, &frame, cfg);
    publish_page();
    puts("PASS standalone direct VCPD call and WAiNK guidance without legacy camera pages");
}

static void test_vcpd_shortcut(void) {
    int before = dispatch_count;
    uint32_t combo = PAD_BTN_L2 | PAD_BTN_LEFT;
    phone = 0;
    page.cfg.vcpd_ui_mode = 3;
    page.cfg.vcpd_startup_delay_ms = 10000;
    mod_phone_ui_script_tick(&frame);
    press(0);
    assert(press(combo) == combo);
    frame.now_ms += 10000;
    mod_phone_ui_script_tick(&frame);
    press(0);
    assert(press(PAD_BTN_LEFT) == PAD_BTN_LEFT);
    press(0);
    assert(!(press(combo) & PAD_BTN_LEFT));
    mod_phone_ui_script_tick(&frame);
    assert(g_quick.open && g_quick.level == 2 && strstr(hud_text, "持械"));
    press(0); assert(!press(PAD_BTN_UP));
    mod_phone_ui_script_tick(&frame);
    assert(g_quick.level == 1);
    press(0); press(PAD_BTN_UP);
    mod_phone_ui_script_tick(&frame);
    assert(g_quick.level == 5);
    press(0); press(PAD_BTN_CIRCLE);
    mod_phone_ui_script_tick(&frame);
    assert(!g_quick.open && dispatch_count == before);
    press(0); assert(!press(PAD_BTN_CROSS));
    frame.now_ms += 300;
    mod_phone_ui_script_tick(&frame);
    press(0); assert(press(PAD_BTN_CROSS) == PAD_BTN_CROSS);
    chinese = 0;
    press(0); press(combo);
    mod_phone_ui_script_tick(&frame);
    assert(g_quick.open && strstr(hud_text, "Armed conflict"));
    press(0); press(PAD_BTN_CROSS);
    mod_phone_ui_script_tick(&frame);
    assert(!g_quick.open && dispatch_count == before + 1);
    chinese = 1;
    page.cfg.vcpd_ui_mode = 2;
    mod_phone_ui_script_tick(&frame);
    press(0); press(combo);
    mod_phone_ui_script_tick(&frame);
    mod_phone_ui_script_tick(&frame);
    assert(!g_quick.open && dispatch_count == before + 2);
    press(0); assert(press(PAD_BTN_CROSS) == PAD_BTN_CROSS);
    const int phone_modes[] = {4, PEO_PHONE_APP, PEO_PHONE_PHOTO, PEO_PHONE_SELFIE};
    for (unsigned i = 0; i < sizeof(phone_modes) / sizeof(*phone_modes); ++i) {
        phone = 1; phone_state = phone_modes[i];
        mod_phone_ui_script_tick(&frame);
        press(0); assert(press(combo) == combo);
        mod_phone_ui_script_tick(&frame);
        assert(dispatch_count == before + 2);
    }
    phone = 0;
    frame.mission_suspended = 1;
    mod_phone_ui_script_tick(&frame);
    press(0); assert(press(combo) == combo);
    frame.mission_suspended = 0;
    dispatch_count = before;
    page.cfg.vcpd_ui_mode = 1;
    page.cfg.vcpd_startup_delay_ms = 0;
    mod_phone_ui_script_tick(&frame);
    puts("PASS VCPD shortcut, HUD levels, mode exclusivity, input grace, phone and mission guards");
}

static int panel_press(uint32_t buttons, uint32_t direction) {
    hw_buttons = buttons;
    native_down = direction;
    native_edge = 0; /* Front-end edge may have passed before the script runs. */
    frame.now_ms += 50;
    mod_phone_ui_script_tick(&frame);
    int event = mod_phone_ui_take_panel();
    assert(mod_phone_ui_take_panel() == DUTY_PANEL_NONE);
    return event;
}

static int panel_hold(uint32_t buttons, uint32_t direction) {
    for (int i = 0; i < 10; ++i) assert(!panel_press(buttons, direction));
    return panel_press(buttons, direction);
}

static void test_duty_shortcuts(void) {
    const uint32_t right = PS5_INPUT_FRONTEND_RIGHT, l1 = PS5_IO_PAD_BTN_L1;
    int saved_slot = primary_slot;
    primary_slot = 1;
    phone = 0; phone_state = -1;
    page.cfg.vcpd_phone_app_enabled = 0;
    assert(!panel_hold(0, right)); /* no inherited hold on connection */
    assert(!panel_press(0, 0));
    action_masked = 0;
    assert(!panel_press(0, right) && !panel_press(0, right) && !panel_press(0, 0));
    assert(!action_masked); /* ordinary taps still reach the game */
    frame.player_on_duty = 1;
    const uint32_t old[] = {PS5_IO_PAD_BTN_TRIANGLE, PS5_IO_PAD_BTN_CROSS,
                            PS5_IO_PAD_BTN_CIRCLE, PS5_IO_PAD_BTN_SQUARE};
    for (unsigned i = 0; i < sizeof(old) / sizeof(old[0]); ++i) {
        assert(!panel_press(l1 | old[i], 0) && !panel_press(0, 0));
        assert(!panel_press(old[i], 0) && !panel_press(0, 0));
    }
    assert(!panel_hold(l1, right) && !panel_hold(0, right)); /* release both to rearm */
    assert(!panel_press(0, 0) && !action_masked);
    assert(!panel_hold(PS5_IO_PAD_BTN_R2, right)); /* aiming/shooting on foot */
    assert(!panel_press(0, 0));
    assert(!panel_press(0, right) && !panel_press(PS5_IO_PAD_BTN_CROSS, right));
    assert(!panel_hold(0, right) && !panel_press(0, 0)); /* another key cancels */
    waink_running = 1;
    assert(!panel_hold(0, right));
    waink_running = 0;
    assert(!panel_hold(0, right) && !panel_press(0, 0));
    phone = 1; phone_state = PEO_PHONE_APP;
    assert(!panel_hold(0, right));
    phone = 0; phone_state = -1;
    assert(!panel_press(0, 0));
    g_native_fpv.owner = 1;
    g_native_fpv.mode = 3;
    assert(!panel_hold(0, right));
    fpv_native_reset();
    assert(!panel_press(0, 0));
    g_fpv_command = ((uint64_t)frame.now_ms << 32) | 2U;
    assert(!panel_press(0, right));
    fpv_pad_disable();
    assert(!panel_hold(0, right) && !panel_press(0, 0));
    assert(!panel_press(0, right));
    primary_slot = 2;
    assert(!panel_hold(0, right) && !panel_press(0, 0));
    frame.mission_suspended = 1;
    assert(!panel_press(0, right));
    frame.mission_suspended = 0;
    assert(!panel_hold(0, right) && !panel_press(0, 0));
    frame.player_on_duty = 0;
    frame.player_wanted_level = 1;
    assert(!panel_hold(0, right));
    frame.player_wanted_level = 0;
    assert(!panel_press(0, 0));
    frame.now_ms += PHONE_FRESH_MS;
    assert(!panel_hold(0, right) && !panel_press(0, 0));
    primary_slot = saved_slot;
    page.cfg.vcpd_phone_app_enabled = 1;
    mod_phone_ui_script_tick(&frame);
    puts("PASS standalone duty hold, L1 passthrough, phone, WAiNK, FPV and ownership guards");
}

static void test_duty_panel(void) {
    const uint32_t right = PS5_INPUT_FRONTEND_RIGHT, accept = PS5_IO_PAD_BTN_CROSS,
                   back = PS5_IO_PAD_BTN_CIRCLE, gas = PS5_IO_PAD_BTN_R2;
    int saved_slot = primary_slot;
    primary_slot = 1;
    page.cfg.vcpd_phone_app_enabled = 0;
    frame.now_ms = UINT32_MAX - 300U;
    assert(!panel_press(0, 0));
    action_masked = 0;
    assert(panel_hold(0, right) == DUTY_PANEL_MENU); /* off shift, clock wrap */
    assert((action_masked & 128U) && !(action_masked & 32768U));
    mod_phone_ui_set_panel(1);
    assert(!panel_hold(0, right) && !panel_press(0, 0)); /* opener cannot change page */
    action_masked = 0;
    assert(!panel_press(PS5_IO_PAD_BTN_TRIANGLE, 0) && !panel_press(0, 0));
    assert(!panel_press(PS5_IO_PAD_BTN_SQUARE, 0) && !panel_press(0, 0) && !action_masked);
    assert(panel_press(0, PS5_INPUT_FRONTEND_DOWN) == DUTY_PANEL_DOWN);
    assert((action_masked & 2560U) == 2560U);
    for (int i = 0; i < 7; ++i) assert(!panel_press(0, PS5_INPUT_FRONTEND_DOWN));
    assert(panel_press(0, PS5_INPUT_FRONTEND_DOWN) == DUTY_PANEL_DOWN);
    assert(!panel_press(0, 0));
    assert(panel_press(0, PS5_INPUT_FRONTEND_UP) == DUTY_PANEL_UP && !panel_press(0, 0));
    assert((action_masked & 1280U) == 1280U);
    assert(panel_press(0, PS5_INPUT_FRONTEND_LEFT) == DUTY_PANEL_LEFT && !panel_press(0, 0));
    assert(panel_press(0, right) == DUTY_PANEL_RIGHT && !panel_press(0, 0));
    assert(panel_press(accept, 0) == DUTY_PANEL_OK);
    assert(!panel_hold(accept, 0) && !panel_press(0, 0));
    assert(!panel_press(back, 0) && panel_press(0, 0) == DUTY_PANEL_BACK);
    frame.player_on_duty = 1;
    frame.player_wanted_level = 1; /* momentary game wanted state cannot drop an active officer */
    assert(panel_press(PS5_IO_PAD_BTN_SQUARE, 0) == DUTY_PANEL_RADIO);
    assert(!panel_hold(PS5_IO_PAD_BTN_SQUARE, 0) && !panel_press(0, 0));
    assert(panel_press(PS5_IO_PAD_BTN_TRIANGLE, 0) == DUTY_PANEL_BACKUP);
    assert((action_masked & (8192U|16384U)) == (8192U|16384U));
    assert(!panel_hold(PS5_IO_PAD_BTN_TRIANGLE, 0) && !panel_press(0, 0));
    assert(!panel_press(accept | back, 0) && !panel_press(back, 0) && !panel_press(0, 0));
    assert(panel_hold(back, 0) == DUTY_PANEL_CLOSE);
    mod_phone_ui_set_panel(0);
    action_masked = 0;
    assert(!panel_press(back, 0) && (action_masked & 64U));
    assert(!panel_press(0, 0));
    frame.player_wanted_level = 0;
    in_vehicle = 1;
    assert(!panel_press(gas, 0));
    action_masked = 0;
    assert(panel_hold(gas, 0xF1301666U) == DUTY_PANEL_MENU); /* gameplay fallback */
    mod_phone_ui_set_panel(1);
    assert(!panel_press(gas, 0));
    assert(panel_press(gas, 0x4CF871D0U) == DUTY_PANEL_UP);
    assert(!panel_press(gas, 0) && panel_press(gas | accept, 0) == DUTY_PANEL_OK);
    assert(!(action_masked & 63U)); /* no throttle, brake or steering capture */
    mod_phone_ui_set_panel(2);
    assert(!panel_press(gas, 0)); /* holding a trigger before opening the terminal is safe */
    assert(!panel_press(0, 0));
    assert(panel_press(gas, 0)==DUTY_PANEL_CLOSE); /* throttle exits, with no input capture */
    mod_phone_ui_set_panel(0);
    assert(!panel_press(0, 0));
    assert(panel_hold(0,right)==DUTY_PANEL_MENU);
    mod_phone_ui_set_panel(2);
    assert(!panel_press(0,0));
    assert(panel_press(PS5_IO_PAD_BTN_L2,0)==DUTY_PANEL_CLOSE);
    mod_phone_ui_set_panel(0);
    assert(!panel_press(0,0));
    assert(panel_hold(0,right)==DUTY_PANEL_MENU);
    mod_phone_ui_set_panel(1);
    assert(!panel_press(0,0));
    assert(panel_press(0, 0xD82E0BD2U) == DUTY_PANEL_CLOSE); /* pause */
    mod_phone_ui_set_panel(0);
    in_vehicle = 0;
    assert(!panel_press(0, 0));

    /* With the standalone callback, navigation works without any active
     * front-end controls. The left stick is never a menu input. */
    assert(press(PAD_BTN_RIGHT) == PAD_BTN_RIGHT && !panel_press(0, 0));
    assert(!press(0) && !panel_press(0, 0));
    for (int i = 0; i <= 10; ++i) {
        assert(press(PAD_BTN_RIGHT) == (i < 4 ? PAD_BTN_RIGHT : 0));
        assert(panel_press(0, 0) == (i == 10 ? DUTY_PANEL_MENU : DUTY_PANEL_NONE));
    }
    mod_phone_ui_set_panel(1);
    assert(!press(0) && !panel_press(0, 0));
    uint8_t stick[16] = { [4]=255, [5]=128, [6]=128, [7]=128 };
    assert(!peo_on_pad_read_state(0, stick) && stick[4] == 255 && !panel_press(0, 0));
    assert(press(PAD_BTN_L1 | PAD_BTN_R2) == (PAD_BTN_L1 | PAD_BTN_R2) && !panel_press(0, 0));
    assert(!press(0) && !panel_press(0, 0));
    assert(!press(PAD_BTN_DOWN) && panel_press(0, 0) == DUTY_PANEL_DOWN);
    assert(!press(0) && !panel_press(0, 0));
    assert(!press(PAD_BTN_TRIANGLE) && panel_press(0, 0) == DUTY_PANEL_BACKUP);
    assert(!press(0) && !panel_press(0, 0));
    /* If the script stops sampling, the callback relinquishes every key
     * without waiting for a second command or a valid player snapshot. */
    frame.now_ms += 100U;
    assert(press(PAD_BTN_CROSS) == PAD_BTN_CROSS && !press(0));
    assert(!panel_press(0, 0));
    /* Press and release between 50ms snapshots. Keep the command, not the key. */
    assert(!press(PAD_BTN_CROSS));
    action_masked = 0;
    mod_phone_ui_panel_frame(&frame, frame.now_ms + 15);
    assert((action_masked & (4096U|65536U)) == (4096U|65536U));
    assert(!press(0));
    mod_phone_ui_panel_frame(&frame, frame.now_ms + 30);
    assert(panel_press(0, 0) == DUTY_PANEL_OK);
    assert(!press(PAD_BTN_CROSS));
    mod_phone_ui_panel_frame(&frame, frame.now_ms + 15);
    phone = 1; phone_state = PEO_PHONE_APP;
    assert(panel_press(0, 0) == DUTY_PANEL_CLOSE); /* cancel stale confirmation */
    assert(press(PAD_BTN_CROSS) == PAD_BTN_CROSS && !press(0));
    mod_phone_ui_set_panel(0);
    phone = 0; phone_state = -1;
    assert(!panel_hold(0, right) && !panel_press(0, 0));
    assert(panel_hold(0, 0xB73BCA77U) == DUTY_PANEL_MENU);
    mod_phone_ui_set_panel(1);
    primary_slot = 2;
    assert(panel_press(accept, 0) == DUTY_PANEL_CLOSE);
    mod_phone_ui_set_panel(0);
    assert(!panel_press(0, 0));
    assert(panel_hold(0, right) == DUTY_PANEL_MENU);
    mod_phone_ui_set_panel(1);
    frame.mission_suspended = 1;
    assert(panel_press(0, 0) == DUTY_PANEL_CLOSE);
    mod_phone_ui_set_panel(0);
    unsigned reads = primary_reads;
    mod_phone_ui_panel_frame(&frame, frame.now_ms + 15);
    assert(primary_reads == reads);
    frame.mission_suspended = frame.player_on_duty = 0;
    page.cfg.vcpd_phone_app_enabled = 1;
    primary_slot = saved_slot;
    assert(!panel_press(0, 0));
    puts("PASS physical and native duty menu, radio, backup, repeats, masks and cancellation");
}

static void test_fruitbasket(void) {
    /* A stale desktop snapshot must not trap navigation after changing UI ownership. */
    HomeGridInfo grid = {.found=1, .home_visible=1, .tile_count=8, .cols=4, .slot1_idx=8, .focus_idx=5};
    publish_grid(&grid, frame.now_ms);
    handle_app_event(PEO_UI_EVT_OPEN, &frame, &page.cfg);
    publish_page();
    assert(g_ui & UI_OPEN);
    page.cfg.fruitbasket_enabled = 1;
    mod_phone_ui_script_tick(&frame);
    assert(!(g_ui & (UI_PHONE | UI_OPEN | UI_FOCUS_MASK)));
    assert(!page.tel.phone_gfx_ready && !page.tel.phone_app_open && !g_ph.app_open);
    publish_grid(&grid, frame.now_ms);
    press(0);
    assert(press(PAD_BTN_DOWN) == PAD_BTN_DOWN);
    assert(press(PAD_BTN_CROSS) == PAD_BTN_CROSS);
    assert(press(PAD_BTN_CIRCLE) == PAD_BTN_CIRCLE);
    const uint32_t vanilla = 0x100U | PAD_BTN_LEFT | PAD_BTN_RIGHT | PAD_BTN_CROSS | PAD_BTN_SQUARE;
    unsigned reads = native_pad_reads;
    for (int i = 0; i < 50; ++i) {
        assert(press_with_trigger(vanilla, 255) == vanilla);
        mod_interact_call_tick(&frame);
        assert(press_with_trigger(vanilla & ~0x100U, 32) == (vanilla & ~0x100U));
        assert(press(0) == 0);
        mod_interact_call_tick(&frame);
        frame.now_ms += 50;
    }
    assert(reads == native_pad_reads && !mod_interact_is_calling());
    mod_phone_ui_script_tick(&frame);
    assert(!g_ph.app_open && !page.tel.phone_gfx_ready);
    puts("PASS 50 unmodified vanilla focus cycles and original controls in FruitBasket mode");
}

static void call_step(uint32_t ms) {
    frame.now_ms += ms;
    mod_interact_call_tick(&frame);
}

static void advance_gang_call(void) {
    for (int i = 0; i < 240 && mod_interact_is_calling(); ++i) {
        call_step(100);
    }
}

static void test_waink_scanner(void) {
    assert(peo_pad_mode(1, 0) == PEO_PAD_CALLBACK && peo_pad_mode(0, 0) == PEO_PAD_CALLBACK);
    assert(peo_pad_mode(0, 2) == PEO_PAD_UNAVAILABLE);
    assert(peo_pad_mode(1, -1) == PEO_PAD_UNAVAILABLE && peo_pad_mode(1, 1) == PEO_PAD_UNAVAILABLE);
    assert(peo_pad_mode(1, 2) == PEO_PAD_NATIVE);

    page.cfg.vcpd_enabled = page.cfg.vcpd_fake_call_enabled = page.cfg.gang_enabled = 1;
    gang_phase = PEO_GANG_PHASE_IDLE;
    frame.peds[0].wanted_level = 0;
    phone = 0;
    phone_state = -1;
    ui_closes = hl_on_calls = hl_off_calls = 0;
    hw_buttons = 0U;
    proj_x = proj_y = 0.5f;

    /* 进入 AI爽窥 瞄准即进入青白侦测态并提示按住 R1；进入前 220ms 吸收残留按键。 */
    waink_running = 1;
    hw_buttons = PS5_IO_PAD_BTN_CROSS;
    call_step(50);
    assert(g_waink.active && g_waink.hl_on && hl_on_calls == 1 && hl_last_enable == 1);
    assert(g_waink.stage == WAINK_STAGE_DETECTED && hl_last_r == 0.45f && hl_last_g == 0.90f && hl_last_b == 1.0f);
    assert(strstr(hud_text, "R1") && strstr(hud_text, "0.9秒"));
    assert(!mod_interact_is_calling());
    hw_buttons = 0U;
    call_step(100);
    hw_buttons = PS5_IO_PAD_BTN_CROSS;
    call_step(50); /* 未分析且在保护窗内，忽略 */
    assert(!mod_interact_is_calling() && g_waink.hl_on);

    /* 滞回粘性验证：偏移 0.13 > 新锁阈值 0.115 但 < 保持阈值 0.165 仍保持高亮；超出 0.165 立即熄灭。 */
    hw_buttons = 0U;
    proj_y = 0.63f;
    call_step(100);
    assert(g_waink.hl_on && hl_off_calls == 0);
    proj_y = 0.68f;
    call_step(50);
    assert(!g_waink.hl_on && hl_off_calls == 1 && hl_last_enable == 0);
    proj_y = 0.63f;
    call_step(50);
    assert(!g_waink.hl_on);
    proj_y = 0.50f;
    call_step(50);
    assert(g_waink.hl_on && hl_on_calls == 2 && g_waink.stage == WAINK_STAGE_DETECTED);

    /* 按住 R1 走满 900ms 才进入 SELECTED 翠绿锁框：一级按 × 举报 VCPD，按 □ 进滴滴子菜单。 */
    hw_buttons = PS5_IO_PAD_BTN_R1;
    call_step(50);
    assert(g_waink.stage == WAINK_STAGE_ANALYZING);
    call_step(900);
    assert(g_waink.stage == WAINK_STAGE_SELECTED && hl_last_r == 0.25f && hl_last_g == 0.96f);
    assert(strstr(hud_text, "叉键VCPD举报") && strstr(hud_text, "方块键滴滴打人"));
    hw_buttons = PS5_IO_PAD_BTN_CROSS;
    call_step(50);
    assert(!g_waink.active && !g_waink.hl_on && hl_off_calls == 2 && ui_closes == 1);
    assert(mod_interact_is_calling() && g_call.kind == CALL_KIND_FAKE_POLICE && phone);
    mod_interact_cancel_pending(&frame, 0);
    assert(!mod_interact_is_calling() && !phone);

    /* 重进 AI爽窥 -> 按住 R1 分析完成 -> 按 □ 进入滴滴子菜单 -> 按 ○ 返回一级 -> 再按 □ -> 按 × 确认滴滴打人。 */
    hw_buttons = 0U;
    waink_running = 1;
    call_step(50);
    assert(g_waink.active && g_waink.hl_on && g_waink.stage == WAINK_STAGE_DETECTED);
    call_step(250);
    hw_buttons = PS5_IO_PAD_BTN_R1;
    call_step(50);
    call_step(900);
    assert(g_waink.stage == WAINK_STAGE_SELECTED);
    hw_buttons = PS5_IO_PAD_BTN_SQUARE;
    call_step(50);
    assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU && strstr(hud_text, "滴滴子菜单"));
    disabled = 0U;
    hw_buttons = PS5_IO_PAD_BTN_CIRCLE;
    call_step(50);
    assert(disabled == PS5_INPUT_FRONTEND_CANCEL && g_waink.active && g_waink.stage == WAINK_STAGE_SELECTED);
    hw_buttons = PS5_IO_PAD_BTN_SQUARE;
    call_step(50);
    assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU);
    hw_buttons = PS5_IO_PAD_BTN_CROSS;
    call_step(50);
    assert(!g_waink.active && !g_waink.hl_on && ui_closes == 2);
    assert(mod_interact_is_calling() && g_call.kind == CALL_KIND_GANG_HIT && phone);
    mod_interact_cancel_pending(&frame, 1);
    assert(!mod_interact_is_calling() && !phone);

    /* 目标已通缉时分析选中后按 × 拒绝举报且切为仅滴滴亮红色；订单进行中时按 □ 拒绝。 */
    hw_buttons = 0U;
    waink_running = 1;
    frame.peds[0].wanted_level = 2;
    call_step(50);
    call_step(250);
    hw_buttons = PS5_IO_PAD_BTN_R1;
    call_step(50);
    call_step(900);
    assert(g_waink.stage == WAINK_STAGE_SELECTED && hl_last_r == 1.0f && hl_last_g == 0.24f);
    assert(strstr(hud_text, "方块键滴滴打人") && !strstr(hud_text, "叉键VCPD举报"));
    hw_buttons = PS5_IO_PAD_BTN_CROSS;
    call_step(50);
    assert(!mod_interact_is_calling() && strstr(hud_text, "已被通缉"));
    hw_buttons = 0U;
    gang_phase = PEO_GANG_PHASE_DRIVING;
    call_step(50);
    assert(g_waink.hl_on && hl_last_r == 0.65f);
    assert(!strstr(hud_text, "叉键") && !strstr(hud_text, "三角键") && !strstr(hud_text, "方块键"));
    hw_buttons = PS5_IO_PAD_BTN_SQUARE;
    call_step(50);
    assert(!mod_interact_is_calling() && strstr(hud_text, "尚未结束"));

    /* 退出 AI爽窥 或 卸载 必须熄灭高亮，绝不泄漏实体轮廓光。 */
    hw_buttons = 0U;
    waink_running = 0;
    call_step(50);
    assert(!g_waink.active && !g_waink.hl_on && hl_last_enable == 0);

    frame.peds[0].wanted_level = 0;
    gang_phase = PEO_GANG_PHASE_IDLE;
    waink_running = 1;
    frame.peds[0].is_cop = 1;
    call_step(50);
    assert(g_waink.hl_on);
    call_step(250);
    hw_buttons = PS5_IO_PAD_BTN_R1;
    call_step(50);
    call_step(900);
    assert(g_waink.stage == WAINK_STAGE_SELECTED && !strstr(hud_text, "叉键VCPD举报"));
    hw_buttons = PS5_IO_PAD_BTN_CROSS;
    call_step(50);
    assert(!mod_interact_is_calling() && strstr(hud_text, "警员"));
    /* 离开锁定区时换到中间的平民，不把已完成的分析或确认键转给新目标。 */
    frame.ped_count = 2;
    crowd_ped[OFF_ENTITY_TYPE_BYTE] = 3;
    frame.peds[1] = frame.peds[0];
    frame.peds[1].ref = (PeoEntityRef){3, 1};
    frame.peds[1].slot = 3;
    frame.peds[1].is_cop = 0;
    frame.peds[1].ptr = crowd_ped;
    hw_buttons = 0;
    proj_y = .64f;
    call_step(50);
    assert(g_waink.hl_slot == 3 && g_waink.stage == WAINK_STAGE_DETECTED);
    assert(!mod_interact_is_calling());
    frame.peds[0].is_cop = 0;
    frame.ped_count = 1;
    proj_y = .5f;
    int off_before = hl_off_calls;
    mod_interact_call_shutdown(&frame);
    assert(!g_waink.active && !g_waink.hl_on && hl_off_calls == off_before + 1);
    waink_running = 0;
    puts("PASS WAiNK scanner hold-R1 analysis, hysteresis, enter guard, Cross/Square dispatch, guards and cleanup");
}

static void test_stable_selection(void) {
    frame.ped_count = 1;
    waink_running = exiting_only = 1;
    gang_phase = PEO_GANG_PHASE_DONE;
    hw_buttons = 0;
    proj_x = proj_y = 0.5f;
    call_step(50);
    assert(g_waink.hl_slot == 2 && mod_gang_hit_is_active() && !mod_gang_hit_order_id());
    frame.ped_count = 2;
    crowd_ped[OFF_ENTITY_TYPE_BYTE] = 3;
    frame.peds[1] = frame.peds[0];
    frame.peds[1].ref = (PeoEntityRef){3, 1};
    frame.peds[1].slot = 3;
    frame.peds[1].ptr = crowd_ped;
    int clears = hl_off_calls;
    proj_y = 0.53f;
    call_step(240);
    assert(g_waink.hl_slot == 2 && hl_off_calls == clears);
    hw_buttons = PS5_IO_PAD_BTN_R1;
    call_step(50);
    proj_y = 0.60f;
    call_step(900);
    assert(g_waink.hl_slot == 2 && g_waink.stage == WAINK_STAGE_SELECTED && hl_off_calls == clears);
    assert(strstr(hud_text, "方块键滴滴打人"));
    proj_x = -1.f;
    hw_buttons = PS5_IO_PAD_BTN_SQUARE;
    call_step(100);
    assert(g_waink.stage == WAINK_STAGE_SELECTED && g_waink.hl_slot == 2 && hl_off_calls == clears && !mod_interact_is_calling());
    proj_x = 0.5f;
    call_step(50);
    assert(g_waink.hl_slot == 2 && !mod_interact_is_calling());
    hw_buttons = 0;
    call_step(50);
    hw_buttons = PS5_IO_PAD_BTN_SQUARE;
    call_step(50);
    assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU);
    armed = holster_delayed = 1;
    int before = holster_count;
    hw_buttons = PS5_IO_PAD_BTN_TRIANGLE;
    call_step(50);
    assert(g_call.kind == CALL_KIND_GANG_KIDNAP && peo_ref_equal(g_call.target.ref, target));
    assert(strstr(hud_text, "滴滴绑架拨号中") && strstr(hud_text, "圆圈键挂断"));
    call_step(200);
    call_step(200);
    assert(holster_count == before + 1 && !phone);
    armed = holster_delayed = 0;
    call_step(200);
    assert(phone && holster_count == before + 1);
    mod_interact_cancel_pending(&frame, 1);
    assert(!phone);

    hw_buttons = 0;
    exiting_only = 0;
    gang_phase = PEO_GANG_PHASE_IDLE;
    frame.ped_count = 1;
    proj_x = proj_y = 0.5f;
    waink_running = 1;
    call_step(50);
    assert(g_waink.hl_on);
    proj_x = -1.f;
    call_step(151);
    assert(!g_waink.hl_on && !mod_interact_is_calling());
    proj_x = 0.5f;
    waink_running = 0;
    call_step(50);
    puts("PASS stable target in crowds, missing projection, button labels, completed order and delayed holster");
}

static void test_calls(void) {
    page.cfg.gang_enabled = page.cfg.vcpd_fake_call_enabled = 1;
    assert(!phone && !mod_interact_is_calling());
    int closed = phone_destroys, created = phone_creates;
    frame.now_ms = UINT32_MAX - 400U;
    assert(mod_interact_begin_vcpd_call(&frame, 2, 0, 1));
    assert(phone && phone_state == 4);
    mod_interact_cancel_pending(&frame, 1);
    assert(mod_interact_is_calling());
    mod_interact_cancel_pending(&frame, 0);
    call_step(CALL_VCPD_DURATION_MS);
    assert(!mod_interact_is_calling() && !dispatch_count && !phone && phone_destroys == ++closed);

    assert(mod_interact_begin_vcpd_call(&frame, 2, 0, 1));
    mod_interact_invalidate();
    assert(!mod_interact_is_calling() && phone);
    call_step(100);
    assert(!phone && phone_destroys == ++closed);
    call_step(CALL_VCPD_DURATION_MS);
    assert(!dispatch_count);
    assert(mod_interact_begin_vcpd_call(&frame, 2, 0, 1));
    frame.player_ref.hi++;
    call_step(CALL_VCPD_DURATION_MS);
    assert(!dispatch_count && phone && phone_destroys == closed);
    phone = 0;
    assert(mod_interact_begin_fake_police(&frame, target, 2, 0));
    page.cfg.vcpd_fake_call_enabled = 0;
    call_step(CALL_VCPD_DURATION_MS);
    assert(!report_count && !phone && phone_destroys == ++closed);
    page.cfg.vcpd_fake_call_enabled = 1;
    assert(mod_interact_begin_vcpd_call(&frame, 2, 0, 1));
    call_step(CALL_VCPD_DURATION_MS);
    call_step(1);
    assert(dispatch_count == 1 && !phone && phone_creates == created+5 && phone_destroys == ++closed);

    /* Same-frame CREATE need not expose the task. State 5 can precede the ear. */
    frame.now_ms = UINT32_MAX - 300U;
    deferred = 1;
    assert(mod_interact_begin_fake_police(&frame, target, 2, 0));
    assert(strstr(hud_text, "正在拨打 911 举报"));
    call_step(310);
    assert(!phone && !g_call.at_ear);
    phone = 1;
    phone_state = 5;
    call_step(100);
    assert(phone_state == 7 && !g_call.at_ear);
    call_step(16);
    assert(g_call.at_ear);
    call_step(CALL_VCPD_DURATION_MS - 427);
    assert(!report_count && phone);
    call_step(1);
    call_step(1);
    assert(report_count == 1 && !phone && phone_destroys == ++closed);
    /* Even a canceled CREATE may complete later. */
    assert(mod_interact_begin_gang_call(&frame, target));
    mod_interact_cancel_pending(&frame, 1);
    call_step(160);
    phone = 1; phone_state = 4;
    call_step(100);
    assert(!phone && phone_destroys == ++closed && !gang_count);
    deferred = 0;

    /* Do not borrow a vanilla call, even if its state looks like our own. */
    created = phone_creates;
    phone = 1; phone_state = 7;
    assert(mod_interact_begin_gang_call(&frame, target));
    int32_t first = mod_interact_gang_order_id();
    assert(first > 0);
    mod_interact_app_handset(&frame);
    advance_gang_call();
    assert(accepted_order_id == first && !mod_interact_gang_order_id() && gang_count == 1);
    assert(phone && phone_creates == created && phone_destroys == closed);
    /* An explicit app call can use the displayed handset. Restore the page, not destroy. */
    phone_state = 3;
    assert(mod_interact_begin_gang_call(&frame, target));
    mod_interact_app_handset(&frame);
    call_step(300);
    assert(phone_state == 7);
    call_step(150);
    assert(g_call.at_ear);
    cancel_edge = 1;
    call_step(10);
    cancel_edge = 0;
    assert(phone && phone_state == 3 && phone_destroys == closed);
    assert(!mod_interact_is_calling() && gang_count == 1 && !strcmp(hud_text, "已挂断"));
    phone = 0;
    /* A game takeover permanently revokes ownership for this call. */
    assert(mod_interact_begin_fake_police(&frame, target, 2, 0));
    phone_state = 12;
    call_step(380);
    assert(phone_state == 12);
    phone_state = 7;
    call_step(CALL_VCPD_DURATION_MS);
    assert(report_count == 2 && phone && phone_creates == created+1 && phone_destroys == closed);
    phone = 0;

    blocked = 1;
    assert(mod_interact_begin_gang_call(&frame, target));
    advance_gang_call();
    assert(accepted_order_id > first && !mod_interact_gang_order_id());
    assert(gang_count == 2 && !phone && phone_destroys == closed);
    blocked = 0;
    assert(mod_interact_begin_gang_call(&frame, target));
    cancel_edge = 1;
    call_step(450);
    assert(mod_interact_is_calling() && phone);
    call_step(1);
    cancel_edge = 0;
    advance_gang_call();
    assert(!mod_interact_gang_order_id() && gang_count == 2 && !phone && phone_destroys == ++closed);
    assert(mod_interact_begin_gang_call(&frame, target));
    ped[OFF_ENTITY_TYPE_BYTE] = 0;
    call_step(100);
    ped[OFF_ENTITY_TYPE_BYTE] = 3;
    assert(!mod_interact_is_calling() && !phone && gang_count == 2);
    assert(!strcmp(hud_text, "目标已失效"));
    assert(mod_interact_begin_vcpd_call(&frame, 2, 0, 1));
    assert(strstr(hud_text, "正在拨打 911 呼叫 VCPD"));
    cancel_edge = 1;
    call_step(451);
    cancel_edge = 0;
    assert(!mod_interact_is_calling() && !phone && dispatch_count == 1);
    assert(!strcmp(hud_text, "已挂断电话，取消本次呼叫"));
}

static void interrupt_interaction(void) {
    frame.player_valid = 0;
    mod_interact_invalidate();
    call_step(50);
    assert(!mod_interact_is_calling() && !mod_interact_gang_order_id() && !g_waink.hl_on);
    frame.now_ms += 50;
    frame.player_valid = 1;
}

static void test_interaction_recovery(void) {
    int stops = hl_off_calls, closed = phone_destroys;
    int orders = gang_count, calls = dispatch_count;
    hw_buttons = 0;
    frame.now_ms = UINT32_MAX - 80U;
    for (int scenario = 0; scenario < 3; ++scenario) {
        waink_running = 1;
        call_step(50);
        assert(g_waink.hl_on && hl_last_enable);
        waink_running = 0;
        interrupt_interaction();
        assert(hl_off_calls == stops);
        if (scenario == 1) ++target_slot;
        if (scenario == 2) ++frame.player_ref.hi;
        mod_interact_call_shutdown(&frame);
        if (scenario == 0) ++stops;
        assert(hl_off_calls == stops);
        target_slot = 2;
        if (scenario == 2) --frame.player_ref.hi;
        call_step(50);
        assert(hl_off_calls == stops && !g_waink.active);
    }

    /* Owned handset, player swap, script takeover, recycled player and long load. */
    for (int scenario = 0; scenario < 5; ++scenario) {
        assert(mod_interact_begin_gang_kidnap(&frame, target));
        call_step(300);
        call_step(50);
        assert(g_call.at_ear && phone_state == 7 && mod_interact_gang_order_id());
        interrupt_interaction();
        assert(phone && phone_state == 7 && phone_destroys == closed);
        if (scenario == 1) ++frame.player_ref.hi;
        if (scenario == 2) phone_state = PEO_PHONE_PHOTO;
        if (scenario == 3) frame.player_ptr = ped;
        if (scenario == 4) frame.now_ms += PHONE_RAISE_MS;
        mod_interact_call_shutdown(&frame);
        if (!scenario) {
            ++closed;
            assert(!phone);
        } else {
            assert(phone && phone_state == (scenario == 2 ? PEO_PHONE_PHOTO : 7));
            if (scenario == 1) --frame.player_ref.hi;
            frame.player_ptr = &player;
            phone_state = 7;
        }
        call_step(50);
        assert(phone_destroys == closed && !mod_interact_is_calling());
        phone = 0;
    }

    /* A borrowed app handset returns to its page. It is never destroyed. */
    phone = 1;
    phone_state = PEO_PHONE_APP;
    assert(mod_interact_begin_vcpd_call(&frame, 2, 0, 1));
    mod_interact_app_handset(&frame);
    call_step(300);
    call_step(50);
    assert(g_call.at_ear && phone_state == 7);
    interrupt_interaction();
    mod_interact_call_shutdown(&frame);
    assert(phone && phone_state == PEO_PHONE_APP && phone_destroys == closed);
    phone = 0;

    /* An outstanding CREATE can finish after recovery, even if the user
     * canceled just before the HUD disappeared. The deadline never restarts. */
    deferred = 1;
    for (int scenario = 0; scenario < 3; ++scenario) {
        assert(mod_interact_begin_gang_call(&frame, target));
        if (scenario == 1) mod_interact_cancel_pending(&frame, 1);
        interrupt_interaction();
        mod_interact_call_shutdown(&frame);
        assert(!phone && phone_destroys == closed);
        phone = 1;
        phone_state = 5;
        call_step(scenario == 2 ? PHONE_RAISE_MS - 100U : 50U);
        if (scenario != 2) ++closed;
        assert(phone == (scenario == 2) && phone_destroys == closed);
        assert(!peo_ref_valid(g_late.owner));
        phone = 0;
    }
    assert(mod_interact_begin_gang_call(&frame, target));
    call_step(PHONE_RAISE_MS - 100U);
    interrupt_interaction();
    phone = 1;
    phone_state = 4;
    mod_interact_call_shutdown(&frame);
    assert(phone && phone_destroys == closed && !peo_ref_valid(g_late.owner));
    phone = 0;
    deferred = 0;
    call_step(20000);
    assert(!mod_interact_is_calling() && gang_count == orders && dispatch_count == calls);
    puts("PASS interrupted scans, owned and borrowed handsets, takeover and deferred cleanup");
}

static void test_shutdown(void) {
    GfxVal linked = { .vtype=0x40, .data=0x11000, .obj_iface=0x12000, .p_next=0x13000, .p_prev=0x14000 };
    g_gfx.root = g_gfx.app_sprite = g_gfx.tile_sprite = linked;
    g_gfx.bound_movie = g_gfx.bound_iface = &frame;
    g_gfx.app_attached = g_gfx.tile_attached = 1;
    page.shutdown_req = 1;
    mod_phone_ui_shutdown();
    assert(!page.gfx_cleanup_done);
    assert(press(PAD_BTN_DOWN | PAD_BTN_LEFT) == (PAD_BTN_DOWN | PAD_BTN_LEFT));
    false_detach = 1;
    peo_on_gfx_acquire(NULL);
    assert(!page.gfx_cleanup_done && !released);
    false_detach = 0;
    peo_on_gfx_acquire(NULL);
    assert(page.gfx_cleanup_done && detached == 2 && released == 3);
    assert(!g_gfx.bound_movie);
    peo_on_gfx_acquire(NULL);
    assert(detached == 2 && released == 3);
    page.gfx_cleanup_done = 0;
    mod_phone_ui_shutdown();
    assert(page.gfx_cleanup_done);
}

int main(void) {
    page.magic = PEO_CTRL_MAGIC;
    page.version = PEO_CTRL_VERSION;
    peo_config_set_defaults(&page.cfg);
    page.cfg.fruitbasket_enabled = 0; /* Exercise standalone mode first. */
    page.orig_pad_read_state = (uint64_t)(uintptr_t)fake_pad;
    peo_ctrl_page_va = (uint64_t)(uintptr_t)&page;
    frame.player_valid = 1;
    frame.player_ptr = &player;
    frame.player_ref.lo = 1;
    frame.now_ms = 1000;
    frame.ped_count = 1;
    frame.peds[0].ref = target;
    frame.peds[0].ptr = ped;
    frame.peds[0].slot = 2;
    frame.peds[0].pos.y = 2;
    ped[OFF_ENTITY_TYPE_BYTE] = 3;
    mod_phone_ui_init();
    mod_interact_call_init();
    test_camera_idle();
    test_fpv_pad();
    test_body_pad();
    test_camera_handoff();
    test_camera_native();
    test_grid();
    test_pages();
    test_gang_weapon_page();
    test_gang_factions();
    test_gang_phases();
    test_standalone_direct_vcpd();
    test_fruitbasket();
    test_vcpd_shortcut();
    test_duty_shortcuts();
    test_duty_panel();
    test_waink_scanner();
    test_stable_selection();
    test_calls();
    test_interaction_recovery();
    page.cfg.fruitbasket_enabled = 0;
    mod_phone_ui_script_tick(&frame);
    assert(g_ui & UI_PHONE);
    test_shutdown();
    puts("UI grid, page snapshots, WAiNK scanner, calls and teardown passed");
    return 0;
}
