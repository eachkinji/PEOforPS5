/* The standalone HUD and the contact shortcut share one script-side event
 * consumer. The pad thread only records edges and masks navigation buttons.
 * No new input hooks are installed. */
#pragma once

enum {
    VQ_READY = 1U, VQ_MENU = 2U, VQ_DRAIN = 4U, VQ_BLOCK = 8U,
    VQ_OPEN = 1U << 16, VQ_PENDING = VQ_OPEN | PAD_ALL_NAV_MASK,
    VQ_MASK = PAD_BTN_UP | PAD_BTN_DOWN | PAD_BTN_CROSS | PAD_BTN_CIRCLE
};
static uint32_t g_quick_input;
static uint32_t g_quick_tick;
static struct {
    uint8_t started, mode, level, open, draining;
    uint32_t start_ms, refresh_ms, close_ms;
} g_quick;

static void vcpd_quick_suspend(void) {
    __atomic_store_n(&g_quick_input, 0U, __ATOMIC_RELEASE);
    g_quick.open = g_quick.draining = g_quick.mode = 0;
}

static uint32_t vcpd_quick_pad(uint32_t buttons, uint32_t edge, int l2, uint32_t now) {
    uint32_t state = __atomic_load_n(&g_quick_input, __ATOMIC_ACQUIRE);
    if (!(state & VQ_READY) ||
        now - __atomic_load_n(&g_quick_tick, __ATOMIC_RELAXED) > PHONE_FRESH_MS) return 0U;
    uint32_t event = 0U, mask = 0U;
    if (state & (VQ_MENU | VQ_DRAIN)) {
        mask = VQ_MASK;
        if (state & VQ_MENU) event = edge & buttons & VQ_MASK;
    } else if (l2 && (buttons & PAD_BTN_LEFT) && (edge & PAD_BTN_LEFT) &&
               !(buttons & ~(PAD_BTN_L2 | PAD_BTN_LEFT))) {
        event = VQ_OPEN;
        mask = PAD_BTN_LEFT;
    }
    if (event) {
        uint32_t next = state | event;
        if (!__atomic_compare_exchange_n(&g_quick_input, &state, next, 0,
                                         __ATOMIC_RELEASE, __ATOMIC_RELAXED)) return 0U;
    }
    return (state & VQ_BLOCK) ? mask : 0U;
}

static void vcpd_quick_help(uint8_t level) {
    static const char *const labels[] = {"斗殴", "持械冲突", "枪击", "暴乱", "恐怖袭击"};
    static const char *const english[] = {"Fight", "Armed conflict", "Shooting", "Riot", "Terror attack"};
    int zh = peo_language_chinese();
    char msg[144];
    peo_snprintf(msg, sizeof(msg), zh ? "VCPD  %u/5  %s    ↑↓ 选择   × 报警   ○ 返回"
                                     : "VCPD  %u/5  %s    ↑↓ Select   × Call   ○ Back",
                 (unsigned)level, (zh ? labels : english)[level - 1]);
    peo_hud_show_text(msg);
}

static void vcpd_quick_tick(const PeoFrameCtx *ctx, const PeoControlPage *ctrl, int desktop) {
    const PeoConfig *cfg = &ctrl->cfg;
    uint8_t mode = cfg->vcpd_ui_mode;
    if (mode == 1 && cfg->vcpd_gamepad_shortcuts) mode = 3;
    uint32_t now = ctx->now_ms;
    if (!g_quick.started) {
        g_quick.start_ms = now;
        g_quick.started = 1;
    }
    if (!cfg->vcpd_enabled || (mode != 2 && mode != 3) || desktop ||
        now - g_quick.start_ms < cfg->vcpd_startup_delay_ms ||
        mod_interact_is_calling() || peo_mobile_get_state(ctx->player_ref) != -1 ||
        peo_ped_is_phone_active(ctx->player_ref)) {
        vcpd_quick_suspend();
        return;
    }
    if (g_quick.mode != mode) {
        vcpd_quick_suspend();
        g_quick.mode = mode;
    }
    uint32_t event = __atomic_fetch_and(&g_quick_input, ~VQ_PENDING, __ATOMIC_ACQ_REL) & VQ_PENDING;
    if (!ctrl->orig_pad_read_state) {
        /* Without a phone renderer the existing native front-end controls
         * remain usable. Never poll these controls in default phone mode. */
        if (g_quick.open) {
            if (peo_pad_just_pressed(PS5_INPUT_FRONTEND_UP)) event |= PAD_BTN_UP;
            if (peo_pad_just_pressed(PS5_INPUT_FRONTEND_DOWN)) event |= PAD_BTN_DOWN;
            if (peo_pad_just_pressed(PS5_INPUT_FRONTEND_ACCEPT)) event |= PAD_BTN_CROSS;
            if (peo_pad_just_pressed(PS5_INPUT_FRONTEND_CANCEL)) event |= PAD_BTN_CIRCLE;
        } else if ((peo_hw_pad_buttons() & PS5_IO_PAD_BTN_L2) &&
                   peo_pad_just_pressed(PS5_INPUT_FRONTEND_LEFT)) event |= VQ_OPEN;
    }
    int send = 0;
    if (g_quick.draining) {
        if (now - g_quick.close_ms >= cfg->vcpd_close_block_grace_ms) g_quick.draining = 0;
    } else if ((event & VQ_OPEN) && !g_quick.open) {
        uint8_t level = mod_callvcpd_get_selected_stars();
        g_quick.level = (level >= 1 && level <= 5) ? level : 2;
        if (mode == 2) send = 1;
        else {
            g_quick.open = 1;
            g_quick.refresh_ms = now - 1000U;
        }
    } else if (g_quick.open && (event & (PAD_BTN_CIRCLE | PAD_BTN_CROSS))) {
        g_quick.open = 0;
        send = !(event & PAD_BTN_CIRCLE);
        if (!send) peo_hud_show_text(peo_language_chinese() ? "VCPD 已取消" : "VCPD canceled");
    } else if (g_quick.open && (event & (PAD_BTN_UP | PAD_BTN_DOWN))) {
        g_quick.level = (uint8_t)((g_quick.level + ((event & PAD_BTN_UP) ? 3U : 0U)) % 5U + 1U);
        g_quick.refresh_ms = now - 1000U;
    }
    if (g_quick.open && now - g_quick.refresh_ms >= 1000U) {
        vcpd_quick_help(g_quick.level);
        g_quick.refresh_ms = now;
    }
    if (send || (event & PAD_BTN_CIRCLE)) {
        g_quick.draining = 1;
        g_quick.close_ms = now;
    }
    if (mode == 3 && cfg->vcpd_block_controls && (g_quick.open || g_quick.draining)) {
        peo_pad_disable_action(PS5_INPUT_FRONTEND_UP);
        peo_pad_disable_action(PS5_INPUT_FRONTEND_DOWN);
        peo_pad_disable_action(PS5_INPUT_FRONTEND_ACCEPT);
        peo_pad_disable_action(PS5_INPUT_FRONTEND_CANCEL);
    }
    uint32_t flags = VQ_READY | (g_quick.open ? VQ_MENU : 0U) |
                     (g_quick.draining ? VQ_DRAIN : 0U) |
                     (cfg->vcpd_block_controls && (mode == 3 || !g_quick.draining) ? VQ_BLOCK : 0U);
    __atomic_store_n(&g_quick_tick, now, __ATOMIC_RELAXED);
    uint32_t old = __atomic_load_n(&g_quick_input, __ATOMIC_ACQUIRE);
    if ((old & ~VQ_PENDING) != flags) __atomic_store_n(&g_quick_input, flags, __ATOMIC_RELEASE);
    if (send) {
        mod_callvcpd_dispatch_crime(ctx, g_quick.level, cfg->vcpd_dispatch_mode, mod_callvcpd_get_crime_index());
    }
}
