/* 端到端离线测试：AI爽窥 按住 R1 分析状态机、滴滴打人 4 句原版语音通话演出与 BC7 图集格式校验。 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "hud_atlas_dds.h"
#include "mod_interact_call.c"

static PeoControlPage g_page;
uint64_t peo_ctrl_page_va;

/* Mock 状态记录 */
static int g_ui_running = 1;
static int g_ui_closed = 0;
static uint32_t g_hw_btns = 0;
static int g_player_armed = 0;
static int g_holster_calls = 0;
static int g_mobile_state = -1;
static int g_mobile_begin_calls = 0;
static int g_mobile_destroy_calls = 0;
static int g_ped_speech_playing = 0;
static int g_reject_speech;
static int g_stop_speech_calls = 0;
static int g_gang_started = 0;
static int g_kidnap_started = 0;
static int g_hold_started = 0;
static uint32_t g_disabled_action = 0;
static int g_vcpd_reported = 0;
static int g_vcpd_dispatched, g_chinese = 1;
static int32_t g_next_order_id = 10;
static int g_missing, g_unresolved, g_target_dead, g_target_cuffed, g_target_arrest, g_close_gap;
static int g_change_on_clear, g_moving, g_other_order;
static uint32_t g_target_slot = 0x60042U;
static int32_t g_accepted;

static PeoHudScanState g_last_scan_state = PEO_HUD_SCAN_NONE;
static float g_last_scan_prog = 0.0f;
static PeoHudCallState g_last_call_state = PEO_HUD_CALL_NONE;
static int g_sfx_notif_count = 0;
static int g_sfx_hangup_count = 0;
static int g_ring_started = 0;
static int g_ring_stopped = 0;
static int g_jason_lines[4];
static int g_jason_line_cnt = 0;
static int g_gang_lines[4];
static int g_gang_line_cnt = 0;
static int g_hud_text_count = 0;
static char g_last_hud_text[128];
static int g_hl_on = 0;

static _Alignas(16) uint8_t g_fake_target_ped[0x100];
static _Alignas(16) uint8_t g_fake_player_ped[0x100];
static const PeoEntityRef g_player_ref = { 0x11110001ULL, 0x22220001ULL };
static const PeoEntityRef g_target_ref = { 0x33330002ULL, 0x44440002ULL };

void *peo_memset(void *d, int v, size_t n) { return memset(d, v, n); }
void *peo_memcpy(void *d, const void *s, size_t n) { return memcpy(d, s, n); }
float peo_sqrtf(float x) { return sqrtf(x); }
int peo_snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return r;
}
void peo_logf(const char *fmt, ...) { (void)fmt; }
int peo_language_chinese(void) { return g_chinese; }

int32_t mod_gang_hit_order_id(void) { return g_other_order; }
int32_t mod_gang_hit_reserve_id(void) { return ++g_next_order_id; }
int mod_gang_hit_start_group(const PeoFrameCtx *ctx, const PeoEntityRef *targets, int n, int32_t id) {
    assert(ctx->player_valid && n == 1 && peo_ref_equal(targets[0], g_target_ref));
    assert(!g_missing && !g_unresolved && !g_target_dead);
    assert(g_target_slot == 0x60042U && id == g_next_order_id && !g_other_order);
    g_accepted = id;
    ++g_gang_started;
    return 1;
}
int mod_gang_hit_start_kidnap(const PeoFrameCtx *ctx, PeoEntityRef target, int32_t id) {
    (void)ctx; (void)target; (void)id;
    ++g_kidnap_started;
    return 1;
}
int mod_gang_hit_start_hold(const PeoFrameCtx *ctx, PeoVec3 center, int32_t id) {
    (void)ctx; (void)center; (void)id;
    ++g_hold_started;
    return 1;
}
void peo_pad_disable_action(uint32_t key) { g_disabled_action = key; }
PeoVec3 peo_ent_coords(PeoEntityRef ref) {
    (void)ref;
    return (PeoVec3){12.0f, 0.0f, 0.0f};
}
uint8_t mod_callvcpd_get_selected_stars(void) { return 2; }
uint16_t mod_callvcpd_get_crime_index(void) { return 0; }
int mod_callvcpd_report_npc(const PeoFrameCtx *ctx, PeoEntityRef t, int stars, uint16_t crime) {
    (void)ctx; (void)t; (void)stars; (void)crime;
    ++g_vcpd_reported;
    return 1;
}
int mod_callvcpd_dispatch_crime(const PeoFrameCtx *ctx, int s, int m, uint16_t c) {
    (void)ctx; (void)s; (void)m; (void)c;
    ++g_vcpd_dispatched;
    return 1;
}

void mod_hud_gfx_set_scan(PeoHudScanState s, float p, uint8_t c) {
    (void)c;
    g_last_scan_state = s;
    g_last_scan_prog = p;
}
void mod_hud_gfx_set_call(PeoHudCallState s, uint32_t ms) {
    (void)ms;
    g_last_call_state = s;
    if (s == PEO_HUD_CALL_NONE && g_change_on_clear) ++g_target_slot;
}

int mod_phone_audio_play_sfx(uint32_t h, uint32_t now_ms) {
    (void)now_ms;
    if (h == PEO_SFX_NOTIFICATION) ++g_sfx_notif_count;
    if (h == PEO_SFX_HANG_UP) ++g_sfx_hangup_count;
    return 1;
}
int mod_phone_audio_start_ring(uint32_t now_ms) { (void)now_ms; ++g_ring_started; return 1; }
void mod_phone_audio_stop_ring(void) { ++g_ring_stopped; }
int mod_phone_audio_play_jason_line(const PeoFrameCtx *ctx, int idx) {
    (void)ctx;
    assert(g_jason_line_cnt < 4);
    g_jason_lines[g_jason_line_cnt++] = idx;
    if (g_reject_speech) return 0;
    g_ped_speech_playing = 1;
    return 1;
}
int mod_phone_audio_play_gang_line(const PeoFrameCtx *ctx, uint32_t voice, int idx) {
    (void)ctx;
    assert(voice == 0x77778888U);
    assert(g_gang_line_cnt < 4);
    g_gang_lines[g_gang_line_cnt++] = idx;
    return !g_reject_speech;
}

int peo_ent_exists(PeoEntityRef r) {
    return peo_ref_equal(r, g_player_ref) || (peo_ref_equal(r, g_target_ref) && !g_missing);
}
int peo_ent_is_dead(PeoEntityRef r) { return peo_ref_equal(r, g_target_ref) && g_target_dead; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) {
    if (peo_ref_equal(*r, g_player_ref)) return g_fake_player_ped;
    if (peo_ref_equal(*r, g_target_ref) && !g_unresolved) return g_fake_target_ped;
    return NULL;
}
uint32_t peo_entity_slot(void *e) {
    if (e == g_fake_target_ped) return g_target_slot;
    if (e == g_fake_player_ped) return 0x60001U;
    return 0U;
}
int peo_is_local_player_slot(uint32_t s) { return s == 0x60001U; }
int peo_is_virtual_anchor_slot(uint32_t s) { (void)s; return 0; }
int peo_is_gang_member_slot(uint32_t s) { (void)s; return 0; }
int peo_is_suspect_in_arrest_session(uint32_t s) { return s == 0x60042U && g_target_arrest; }
int peo_ped_is_cop_fast(void *p, PeoEntityRef r) { (void)p; (void)r; return 0; }
int peo_ped_is_human(PeoEntityRef r) { (void)r; return 1; }
int peo_ped_is_cuffed(PeoEntityRef r) { return peo_ref_equal(r, g_target_ref) && g_target_cuffed; }
int peo_ped_is_being_arrested(PeoEntityRef r) { (void)r; return 0; }
int peo_ent_has_los(PeoEntityRef a, PeoEntityRef b) { (void)a; (void)b; return 1; }
int peo_photo_project(PeoEntityRef r, PeoVec3 pt, float *x, float *y) {
    (void)r; (void)pt;
    *x = 0.50f; *y = 0.50f;
    return 1;
}
void peo_ent_set_highlight(PeoEntityRef r, int en, float rr, float gg, float bb, float aa) {
    (void)r; (void)rr; (void)gg; (void)bb; (void)aa;
    g_hl_on = en;
}
void peo_hud_show_text(const char *s) {
    ++g_hud_text_count;
    snprintf(g_last_hud_text, sizeof(g_last_hud_text), "%s", s ? s : "");
}
int peo_uiapp_is_running(uint32_t h) { return h == PS5_UIAPP_HASH_CELL_CAMERA && g_ui_running; }
int peo_ui_close_all(void) { ++g_ui_closed; g_ui_running = 0; g_missing = g_close_gap; return 1; }
uint32_t peo_hw_pad_buttons(void) { return g_hw_btns; }
int peo_pad_just_pressed(uint32_t h) { (void)h; return 0; }
int peo_ped_is_phone_active(PeoEntityRef r) { (void)r; return g_mobile_state >= 0; }
int peo_ped_is_in_any_vehicle(PeoEntityRef r) { return peo_ref_equal(r, g_target_ref) && g_moving; }
int peo_ped_is_armed(PeoEntityRef r, int f) { (void)r; (void)f; return g_player_armed; }
int peo_ped_is_shooting(PeoEntityRef r) { (void)r; return 0; }
void peo_ped_holster(PeoEntityRef r) { (void)r; ++g_holster_calls; g_player_armed = 0; }
int peo_mobile_begin_call(PeoEntityRef r) { (void)r; ++g_mobile_begin_calls; g_mobile_state = 4; return 1; }
void peo_mobile_set_state(PeoEntityRef r, int s) { (void)r; g_mobile_state = s; }
int peo_mobile_get_state(PeoEntityRef r) { (void)r; return g_mobile_state; }
void peo_mobile_destroy(PeoEntityRef r) { (void)r; ++g_mobile_destroy_calls; g_mobile_state = -1; }
uint32_t peo_speech_pick_gang_voice_hash(const PeoFrameCtx *ctx, PeoEntityRef t) {
    (void)ctx; (void)t;
    return 0x77778888U;
}
int peo_speech_is_ped_playing(PeoEntityRef r) { (void)r; return g_ped_speech_playing; }
void peo_speech_stop_ped(PeoEntityRef r) { (void)r; ++g_stop_speech_calls; g_ped_speech_playing = 0; }

static PeoFrameCtx make_ctx(uint32_t now_ms) {
    PeoFrameCtx ctx;
    memset(&ctx, 0, sizeof(ctx));
    ctx.now_ms = now_ms;
    ctx.player_valid = 1;
    ctx.player_ptr = g_fake_player_ped;
    ctx.player_ref = g_player_ref;
    ctx.player_pos = (PeoVec3){ 0.0f, 0.0f, 0.0f };
    ctx.ped_count = 1;
    ctx.peds[0].ptr = g_fake_target_ped;
    ctx.peds[0].ref = g_target_ref;
    ctx.peds[0].slot = 0x60042U;
    ctx.peds[0].pos = (PeoVec3){ 12.0f, 0.0f, 0.0f };
    return ctx;
}

static void test_dds_header_and_blocks(void) {
    assert(sizeof(g_peo_hud_atlas_dds) == 65664U);
    uint32_t hdr[32];
    memcpy(hdr, g_peo_hud_atlas_dds, sizeof(hdr));
    assert(hdr[0] == 0x20534444U);
    assert(hdr[1] == 124U && hdr[2] == 0x81007U);
    assert(hdr[3] == 256U && hdr[4] == 256U && hdr[5] == 65536U && hdr[7] == 1U);
    assert(hdr[19] == 32U && hdr[20] == 4U && hdr[21] == 0x20374342U && hdr[27] == 0x1000U);
    /* 每个 BC7 块首字节低 7 位必须为 Mode-6 (0x40) */
    for (unsigned i = 0; i < 4096U; ++i) {
        assert((g_peo_hud_atlas_dds[128U + i * 16U] & 0x7FU) == 0x40U);
    }
}

static void test_hold_r1_and_4line_gang_call(void) {
    peo_ctrl_page_va = (uintptr_t)&g_page;
    peo_config_set_defaults(&g_page.cfg);
    g_page.cfg.gang_enabled = 1;
    g_fake_player_ped[OFF_ENTITY_TYPE_BYTE] = 3U;
    g_fake_target_ped[OFF_ENTITY_TYPE_BYTE] = 3U;
    mod_interact_call_init();

    /* 1. 进入 AI爽窥 并瞄准目标 -> 播提示音、亮专属准星 DETECTED */
    g_ui_running = 1;
    g_hw_btns = 0;
    PeoFrameCtx ctx = make_ctx(1000);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_DETECTED && g_hl_on == 1 && g_sfx_notif_count == 1);

    /* 2. 未分析前直接按 ×，必须忽略不下单 */
    ctx = make_ctx(1300);
    g_hw_btns = PS5_IO_PAD_BTN_CROSS;
    mod_interact_call_tick(&ctx);
    assert(!mod_interact_is_calling() && g_last_scan_state == PEO_HUD_SCAN_DETECTED);

    /* 3. 按住 R1 不放 450ms 后中途松手 -> 分析中止退回 DETECTED */
    g_hw_btns = PS5_IO_PAD_BTN_R1;
    ctx = make_ctx(1600);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_ANALYZING);
    ctx = make_ctx(2050);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_ANALYZING && g_last_scan_prog >= 0.45f && g_last_scan_prog <= 0.55f);
    g_hw_btns = 0;
    ctx = make_ctx(2100);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_DETECTED);

    /* 4. 重新按住 R1 走满 900ms -> 正式选中 SELECTED */
    g_hw_btns = PS5_IO_PAD_BTN_R1;
    ctx = make_ctx(2500);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_ANALYZING);
    ctx = make_ctx(3400);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_SELECTED && g_last_scan_prog == 1.0f);

    /* 5. 模拟玩家持枪状态按 □ 进滴滴子菜单、按 × 下单打人 -> 退出 AI爽窥、自动收枪、举手机贴耳、响铃 */
    g_player_armed = 1;
    int hud_before_call = g_hud_text_count;
    g_hw_btns = PS5_IO_PAD_BTN_SQUARE;
    ctx = make_ctx(3425);
    mod_interact_call_tick(&ctx);
    assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU);
    g_hw_btns = PS5_IO_PAD_BTN_CROSS;
    ctx = make_ctx(3450);
    mod_interact_call_tick(&ctx);
    assert(mod_interact_is_calling() && g_ui_closed == 1 && g_hl_on == 0);
    assert(g_last_scan_state == PEO_HUD_SCAN_NONE);
    assert(g_holster_calls == 1 && g_player_armed == 0);
    assert(g_ring_started == 1 && g_last_call_state == PEO_HUD_CALL_DIALING);
    assert(g_hud_text_count > hud_before_call && strstr(g_last_hud_text, "圆圈键挂断"));
    assert(!strstr(g_last_hud_text, "三角键") && !strstr(g_last_hud_text, "方块键"));
    int hud_after_dial = g_hud_text_count;
    g_hw_btns = 0;

    /* 模拟时间推进完成整个 4 句原版语音 + 挂断 + 派车 */
    uint32_t t = 3450;
    for (int step = 0; step < 300 && mod_interact_is_calling(); ++step) {
        t += 50;
        /* 杰森说话 900ms 后自动结束，验证轮询停顿衔接 */
        if (g_ped_speech_playing && (t - g_call.stage_ms) >= 900U) {
            g_ped_speech_playing = 0;
        }
        ctx = make_ctx(t);
        mod_interact_call_tick(&ctx);
    }

    assert(!mod_interact_is_calling());
    assert(g_gang_started == 1);
    assert(g_mobile_begin_calls == 1 && g_mobile_destroy_calls == 1);
    assert(g_ring_stopped >= 1 && g_sfx_hangup_count == 1);
    assert(g_last_call_state == PEO_HUD_CALL_NONE);
    /* 严格确认 2 句杰森 + 2 句帮派按顺序完整播放 */
    assert(g_jason_line_cnt == 2 && g_jason_lines[0] == 0 && g_jason_lines[1] == 1);
    assert(g_gang_line_cnt == 2 && g_gang_lines[0] == 0 && g_gang_lines[1] == 1);
    /* 确认滴滴通话全程没有弹出任何自拟中文台词字幕 */
    assert(g_hud_text_count == hud_after_dial);

    /* 6. 测试通话中途按 ○ 取消：不派车、停语音、停铃声、播挂断音、清空右下角标识 */
    g_gang_started = 0;
    g_sfx_hangup_count = 0;
    g_stop_speech_calls = 0;
    ctx = make_ctx(t + 100);
    assert(mod_interact_begin_gang_call(&ctx, g_target_ref) == 1);
    ctx = make_ctx(t + 700);
    g_hw_btns = PS5_IO_PAD_BTN_CIRCLE;
    mod_interact_call_tick(&ctx);
    assert(!mod_interact_is_calling() && g_gang_started == 0);
    assert(g_stop_speech_calls == 1 && g_sfx_hangup_count == 1 && g_last_call_state == PEO_HUD_CALL_NONE);

    /* 7. 测试 AI爽窥 选中目标后按 △ 发起滴滴绑架通话并正式派发绑架订单 */
    g_ui_running = 1;
    g_hw_btns = 0;
    g_jason_line_cnt = 0;
    g_gang_line_cnt = 0;
    t += 500;
    ctx = make_ctx(t);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_DETECTED);
    t += 300;
    g_hw_btns = PS5_IO_PAD_BTN_R1;
    ctx = make_ctx(t);
    mod_interact_call_tick(&ctx);
    t += 900;
    ctx = make_ctx(t);
    mod_interact_call_tick(&ctx);
    assert(g_last_scan_state == PEO_HUD_SCAN_SELECTED);
    g_hw_btns = PS5_IO_PAD_BTN_SQUARE;
    t += 50;
    ctx = make_ctx(t);
    mod_interact_call_tick(&ctx);
    assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU);
    g_hw_btns = PS5_IO_PAD_BTN_TRIANGLE;
    t += 50;
    ctx = make_ctx(t);
    mod_interact_call_tick(&ctx);
    assert(mod_interact_is_calling() && g_call.kind == CALL_KIND_GANG_KIDNAP);
    g_hw_btns = 0;
    for (int step = 0; step < 300 && mod_interact_is_calling(); ++step) {
        t += 50;
        if (g_ped_speech_playing && (t - g_call.stage_ms) >= 900U) g_ped_speech_playing = 0;
        ctx = make_ctx(t);
        mod_interact_call_tick(&ctx);
    }
    assert(!mod_interact_is_calling() && g_kidnap_started == 1);
    assert(g_jason_line_cnt == 2 && g_gang_line_cnt == 2);

    /* Failed lines should not animate speech, wait for the full line or
     * dispatch early. Try all four lines and finish the hang-up exactly once. */
    g_reject_speech = 1;
    g_jason_line_cnt = g_gang_line_cnt = 0;
    uint32_t start = t + 100;
    ctx = make_ctx(start);
    assert(mod_interact_begin_gang_call(&ctx, g_target_ref));
    t = start + GANG_RING_MAX_MS;
    for (int i = 0; i < 4; ++i) {
        ctx = make_ctx(t);
        mod_interact_call_tick(&ctx);
        assert(g_last_call_state == PEO_HUD_CALL_PAUSE && !g_gang_started);
        assert(g_jason_line_cnt + g_gang_line_cnt == i + 1);
        t += GANG_PAUSE_BETWEEN_MS;
    }
    ctx = make_ctx(t);
    mod_interact_call_tick(&ctx);
    assert(g_last_call_state == PEO_HUD_CALL_HANGUP && !g_gang_started);
    ctx = make_ctx(t + GANG_HANGUP_MS);
    mod_interact_call_tick(&ctx);
    assert(g_gang_started == 1 && !mod_interact_is_calling());
}

static void call_advance(PeoFrameCtx *ctx, uint32_t dt) {
    ctx->now_ms += dt;
    mod_interact_call_tick(ctx);
}

static int32_t dial_to_hangup(PeoFrameCtx *ctx) {
    g_reject_speech = 1;
    g_jason_line_cnt = g_gang_line_cnt = 0;
    assert(mod_interact_begin_gang_call(ctx, g_target_ref));
    int32_t order = mod_interact_gang_order_id();
    call_advance(ctx, GANG_RING_MAX_MS);
    for (int i = 0; i < 4; ++i) call_advance(ctx, GANG_PAUSE_BETWEEN_MS);
    assert(g_call.gang_stage == GANG_STAGE_HANGUP && g_last_call_state == PEO_HUD_CALL_HANGUP);
    return order;
}

static void test_moving_call_target(void) {
    mod_interact_call_init();
    PeoFrameCtx ctx = make_ctx(60000U);
    g_reject_speech = 1;
    g_jason_line_cnt = g_gang_line_cnt = g_hw_btns = 0;
    g_ui_running = 1;
    int before = g_gang_started;
    call_advance(&ctx, 50);
    g_hw_btns = PS5_IO_PAD_BTN_R1;
    call_advance(&ctx, 300); call_advance(&ctx, 900);
    assert(g_last_scan_state == PEO_HUD_SCAN_SELECTED);
    g_hw_btns = PS5_IO_PAD_BTN_SQUARE;
    call_advance(&ctx, 50);
    assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU);
    g_close_gap = 1;
    g_hw_btns = PS5_IO_PAD_BTN_CROSS;
    call_advance(&ctx, 50);
    int32_t order = mod_interact_gang_order_id();
    assert(order > 0 && g_call.target_missing && g_call.target.slot == 0x60042U);
    g_hw_btns = g_close_gap = 0;
    ctx.ped_count = 0; /* The driver is outside the scan, but the original reference can return. */
    g_moving = 1;
    call_advance(&ctx, 400);
    g_missing = 0; g_unresolved = 1;
    call_advance(&ctx, 500);
    assert(g_call.target_missing && g_gang_started == before);
    g_unresolved = 0;
    call_advance(&ctx, 599);
    assert(g_call.active && !g_call.target_missing && mod_interact_gang_order_id() == order);
    for (int i = 0; i < 20 && g_call.gang_stage != GANG_STAGE_HANGUP; ++i)
        call_advance(&ctx, GANG_PAUSE_BETWEEN_MS);
    assert(g_call.gang_stage == GANG_STAGE_HANGUP);
    g_missing = 1;
    int hangs = g_sfx_hangup_count;
    call_advance(&ctx, GANG_HANGUP_MS);
    assert(mod_interact_is_calling() && g_gang_started == before && mod_interact_gang_order_id() == order);
    g_missing = 0;
    call_advance(&ctx, HIT_TARGET_GRACE_MS - 1);
    call_advance(&ctx, 5000);
    assert(!mod_interact_is_calling() && g_accepted == order && g_gang_started == before + 1);
    assert(g_sfx_hangup_count == hangs);
    g_moving = 0;

    before = g_gang_started;
    for (int scenario = 0; scenario < 12; ++scenario) {
        if (scenario == 5 || scenario == 6 || scenario == 7) continue; /* 无限制扫描已允许戴手铐者、逮捕中与搭档下单 */
        ctx = make_ctx(UINT32_MAX - 4400U);
        int32_t id = dial_to_hangup(&ctx);
        g_missing = 1;
        call_advance(&ctx, GANG_HANGUP_MS);
        assert(g_call.target_missing && mod_interact_gang_order_id() == id);
        g_missing = 0;
        if (scenario == 0) g_hw_btns = PS5_IO_PAD_BTN_CIRCLE;
        if (scenario == 1) mod_interact_cancel_pending(&ctx, 1);
        if (scenario == 2) mod_interact_invalidate();
        if (scenario == 3) ++g_target_slot;
        if (scenario == 4) g_target_dead = 1;
        if (scenario == 5) g_target_cuffed = 1;
        if (scenario == 6) g_target_arrest = g_missing = 1;
        if (scenario == 7) ctx.partner_ref = g_target_ref;
        if (scenario == 8) ctx.mission_suspended = 1;
        if (scenario == 9) g_other_order = 123;
        if (scenario == 10) g_change_on_clear = 1;
        call_advance(&ctx, scenario == 11 ? HIT_TARGET_GRACE_MS : 300U);
        assert(!mod_interact_is_calling() && !mod_interact_gang_order_id() && g_gang_started == before);
        g_missing = g_target_dead = g_target_cuffed = g_target_arrest = g_other_order = g_change_on_clear = 0;
        g_hw_btns = 0; g_target_slot = 0x60042U;
        call_advance(&ctx, 8000);
        assert(g_gang_started == before);
    }
    ctx = make_ctx(80000);
    g_missing = 1;
    assert(!mod_interact_begin_gang_call(&ctx, g_target_ref));
    g_missing = 0;
    assert(mod_interact_begin_gang_kidnap(&ctx, g_target_ref));
    g_missing = 1; call_advance(&ctx, 50);
    assert(!mod_interact_is_calling());
    g_missing = 0;
    assert(mod_interact_begin_fake_police(&ctx, g_target_ref, 1, 0));
    g_unresolved = 1; call_advance(&ctx, 50); g_unresolved = 0;
    assert(!mod_interact_is_calling() && !g_vcpd_reported);

    /* 子菜单按 □ 发起 50m 占点并完成挂断派单 */
    g_ui_running = 1; g_hw_btns = 0; g_hold_started = 0; g_disabled_action = 0;
    ctx = make_ctx(90000U);
    mod_interact_call_tick(&ctx);
    g_hw_btns = PS5_IO_PAD_BTN_R1;
    call_advance(&ctx, 300); call_advance(&ctx, 900);
    assert(g_waink.stage == WAINK_STAGE_SELECTED);
    g_hw_btns = PS5_IO_PAD_BTN_SQUARE;
    call_advance(&ctx, 50);
    assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU);
    g_hw_btns = 0;
    call_advance(&ctx, 50);
    assert(g_disabled_action == PS5_INPUT_FRONTEND_CANCEL);
    g_hw_btns = PS5_IO_PAD_BTN_SQUARE;
    call_advance(&ctx, 50);
    assert(mod_interact_is_calling() && g_call.kind == CALL_KIND_GANG_HOLD);
    g_hw_btns = 0;
    call_advance(&ctx, GANG_RING_MAX_MS);
    for (int i = 0; i < 4; ++i) call_advance(&ctx, GANG_PAUSE_BETWEEN_MS);
    call_advance(&ctx, GANG_HANGUP_MS);
    assert(!mod_interact_is_calling() && g_hold_started == 1);
    puts("PASS moving call target, exact-slot recovery, hangup race, expiry, custody, hold submenu and cancellation");
}

static void test_duty_scanner(void) {
    mod_interact_call_init();
    peo_ctrl_page_va = (uintptr_t)&g_page;
    peo_config_set_defaults(&g_page.cfg);
    g_page.cfg.gang_enabled = g_page.cfg.vcpd_enabled = 1;
    g_page.cfg.vcpd_phone_app_enabled = g_page.cfg.vcpd_fake_call_enabled = 1;
    int32_t order = g_next_order_id;
    int reports = g_vcpd_reported, dispatches = g_vcpd_dispatched;
    PeoFrameCtx ctx = make_ctx(100000U);
    ctx.player_on_duty = 1;
    assert(!mod_interact_begin_gang_call(&ctx, g_target_ref));
    assert(!mod_interact_begin_gang_kidnap(&ctx, g_target_ref));
    assert(!mod_interact_begin_gang_hold(&ctx, g_target_ref, ctx.peds[0].pos));
    assert(!mod_interact_is_calling() && g_next_order_id == order);
    assert(mod_interact_begin_vcpd_call(&ctx, 1, 0, 0));
    call_advance(&ctx, CALL_VCPD_DURATION_MS);
    assert(!mod_interact_is_calling() && g_vcpd_dispatched == dispatches + 1);

    for (int cop = 1; cop >= 0; --cop) {
        mod_interact_call_init();
        g_chinese = cop;
        ctx.peds[0].is_cop = (uint8_t)cop;
        g_ui_running = 1;
        g_hw_btns = 0;
        call_advance(&ctx, 50);
        g_hw_btns = PS5_IO_PAD_BTN_R1;
        call_advance(&ctx, 300);
        call_advance(&ctx, 900);
        assert(g_hl_on && g_waink.stage == WAINK_STAGE_SELECTED);
        assert(g_waink.hl_mode == action_color(0, !cop));
        assert(strstr(g_last_hud_text, cop ? "执勤中" : "Report to VCPD"));
        assert(!strstr(g_last_hud_text, "方块键"));
        g_hw_btns = PS5_IO_PAD_BTN_SQUARE;
        call_advance(&ctx, 50);
        assert(g_waink.stage == WAINK_STAGE_SELECTED && !mod_interact_is_calling());
        assert(strstr(g_last_hud_text, cop ? "请先下班" : "Go off duty"));
        if (!cop) {
            ctx.player_on_duty = 0;
            g_hw_btns = 0;
            call_advance(&ctx, 50);
            g_hw_btns = PS5_IO_PAD_BTN_SQUARE;
            call_advance(&ctx, 50);
            assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU);
            ctx.player_on_duty = 1;
            g_hw_btns = PS5_IO_PAD_BTN_CROSS;
            call_advance(&ctx, 50); /* A stale gang confirmation must not report the target. */
            assert(!mod_interact_is_calling() && g_waink.stage == WAINK_STAGE_SELECTED);
            g_hw_btns = 0;
            call_advance(&ctx, 50);
        }
        g_hw_btns = PS5_IO_PAD_BTN_CROSS;
        call_advance(&ctx, 50);
        if (cop) {
            assert(!mod_interact_is_calling() && strstr(g_last_hud_text, "无法对警员立案"));
            assert(!strstr(g_last_hud_text, "方块键"));
        } else {
            assert(mod_interact_is_calling() && g_call.kind == CALL_KIND_FAKE_POLICE);
            call_advance(&ctx, CALL_VCPD_DURATION_MS);
            assert(!mod_interact_is_calling() && g_vcpd_reported == reports + 1);
        }
    }
    assert(g_next_order_id == order);
    g_chinese = 1;
    g_hw_btns = 0;
    ctx.player_on_duty = 0;
    assert(mod_interact_begin_gang_call(&ctx, g_target_ref));
    ctx.player_on_duty = 1;
    call_advance(&ctx, 50);
    assert(!mod_interact_is_calling() && !mod_interact_gang_order_id());
    puts("PASS duty WAiNK, civilian and officer scan, reports, gang menu transitions and pending orders");
}

int main(void) {
    test_dds_header_and_blocks();
    test_hold_r1_and_4line_gang_call();
    test_moving_call_target();
    test_duty_scanner();
    puts("PASS BC7 HUD atlas, hold-R1 WAiNK analysis, 4-line original voice gang call and cancel flow");
    return 0;
}
