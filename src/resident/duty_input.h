/* The pad callback publishes a sample before applying the script's mask.
 * All decisions, native calls and events remain on the script thread. */
#pragma once

enum {
    DUTY_HOLD_MS = 500U,
    DUTY_TAP_MS = 150U,
    DUTY_MENU_KEYS = PAD_ALL_NAV_MASK | PAD_BTN_TRIANGLE | PAD_BTN_SQUARE,
    DUTY_SAMPLE_KEYS = DUTY_MENU_KEYS | PAD_BTN_OPTIONS | PAD_BTN_L1 | PAD_BTN_R1 | PAD_BTN_L2 | PAD_BTN_R2,
    DUTY_PAD_VALID = 1U << 16
};
enum DutyPadSource { DUTY_RAW, DUTY_FRONTEND, DUTY_GAME };
static const char *const duty_sources[] = {"pad", "frontend", "game"};
static int g_panel_sampling;
static uint64_t g_duty_sample, g_duty_mask;

static void duty_publish_sample(uint32_t buttons, uint32_t now) {
    uint64_t sample = ((uint64_t)now << 32) | DUTY_PAD_VALID | (buttons & DUTY_SAMPLE_KEYS);
    __atomic_store_n(&g_duty_sample, sample, __ATOMIC_RELEASE);
}

static int duty_sample_fresh(uint64_t sample, uint32_t now) {
    /* A callback can run just after the script reads the game clock. */
    uint32_t stamp = (uint32_t)(sample >> 32);
    return now - stamp < 100U || stamp - now < 100U;
}

static uint32_t duty_capture_mask(uint32_t now) {
    uint64_t sample = __atomic_load_n(&g_duty_mask, __ATOMIC_ACQUIRE);
    return duty_sample_fresh(sample, now) ? (uint32_t)sample & DUTY_MENU_KEYS : 0;
}

static struct {
    PeoEntityRef player;
    uint32_t last, held, repeat_ms, start_ms, tracking;
    int pad;
    uint8_t armed, panel, open, repeat, waiting, on_duty, terminal, trigger;
} duty_input;

static uint32_t duty_menu_keys(void) {
    return duty_input.on_duty ? DUTY_MENU_KEYS : PAD_ALL_NAV_MASK;
}

static void duty_publish_mask(void) {
    uint32_t keys = duty_input.held;
    if (duty_input.open) keys |= duty_menu_keys();
    if (duty_input.waiting) keys |= PAD_BTN_RIGHT;
    uint64_t lease = ((uint64_t)duty_input.last << 32) | keys;
    __atomic_store_n(&g_duty_mask, lease, __ATOMIC_RELEASE);
}

static void duty_input_reset(const char *reason) {
    int close = duty_input.open || duty_input.panel == DUTY_PANEL_CLOSE;
    if (duty_input.open || duty_input.tracking || duty_input.panel == DUTY_PANEL_MENU)
        peo_logf("[DutyPad] blocked=%s open=%u", reason, (unsigned)duty_input.open);
    __atomic_store_n(&g_duty_mask, 0U, __ATOMIC_RELEASE);
    peo_memset(&duty_input, 0, sizeof(duty_input));
    if (close) duty_input.panel = DUTY_PANEL_CLOSE;
}

int mod_phone_ui_take_panel(void) {
    int event = duty_input.panel;
    duty_input.panel = DUTY_PANEL_NONE;
    return event;
}

void mod_phone_ui_set_panel(int open) {
    duty_input.terminal=open==2;
    if (open && !duty_input.open) vcpd_quick_suspend();
    if (!!open != duty_input.open) {
        duty_input.repeat = duty_input.tracking = duty_input.waiting = 0;
        duty_input.open = !!open;
        duty_publish_mask();
    }
}

static void duty_mask_context(void) {
    peo_pad_disable_action(0xF1301666U); /* INPUT_VEH_HEADLIGHT */
    peo_pad_disable_action(0xB73BCA77U); /* INPUT_CONTEXT */
}

/* Keep a consumed key masked through its release, including after closing.
 * Never suppress L1, the sticks, or the driver's accelerator and brake. */
static void duty_mask(uint32_t buttons) {
    if (!buttons) return;
    fpv_native_mask(buttons, 0);
    if (buttons & PAD_BTN_TRIANGLE) {
        peo_pad_disable_action(0xFEFAB9B4U); /* INPUT_VEH_EXIT */
        peo_pad_disable_action(0x7C0162C0U); /* INPUT_FRONTEND_Y */
    }
    if (buttons & PAD_BTN_SQUARE) {
        peo_pad_disable_action(PS5_INPUT_FRONTEND_X);
        peo_pad_disable_action(0x889A626FU); /* INPUT_VEH_SELECT_NEXT_WEAPON */
    }
    if (buttons & PAD_BTN_CROSS) {
        peo_pad_disable_action(PS5_INPUT_FRONTEND_ACCEPT);
        peo_pad_disable_action(0x5B3690F2U); /* INPUT_VEH_DUCK */
    }
    if (buttons & PAD_BTN_CIRCLE) peo_pad_disable_action(0xD3D76761U); /* INPUT_VEH_CIN_CAM */
    if (buttons & PAD_BTN_LEFT) peo_pad_disable_action(0x4915AC0AU); /* INPUT_VEH_RADIO_WHEEL */
    if (buttons & PAD_BTN_RIGHT) duty_mask_context();
}

static void duty_navigate(uint32_t key, uint32_t now, int on_duty) {
    switch (key) {
        case PAD_BTN_UP:       duty_input.panel = DUTY_PANEL_UP; break;
        case PAD_BTN_DOWN:     duty_input.panel = DUTY_PANEL_DOWN; break;
        case PAD_BTN_LEFT:     duty_input.panel = DUTY_PANEL_LEFT; break;
        case PAD_BTN_RIGHT:    duty_input.panel = DUTY_PANEL_RIGHT; break;
        case PAD_BTN_CROSS:    duty_input.panel = DUTY_PANEL_OK; break;
        case PAD_BTN_SQUARE:   if (on_duty) duty_input.panel = DUTY_PANEL_RADIO; break;
        case PAD_BTN_TRIANGLE: if (on_duty) duty_input.panel = DUTY_PANEL_BACKUP; break;
        default: return;
    }
    /* Repeat vertical scrolling only. Never repeat a command or a change. */
    if (key == PAD_BTN_UP || key == PAD_BTN_DOWN) {
        duty_input.repeat = 1;
        duty_input.repeat_ms = now;
    }
}

/* FruitBasket may own the pad callback. In that case use held native
 * controls, including gameplay mappings if the front end is inactive.
 * No JUST_PRESSED edge is required at a particular game frame. */
static uint32_t duty_buttons(uint32_t raw, uint32_t now, enum DutyPadSource *source) {
    uint64_t sample = __atomic_load_n(&g_duty_sample, __ATOMIC_ACQUIRE);
    if ((sample & DUTY_PAD_VALID) && duty_sample_fresh(sample, now)) {
        *source = DUTY_RAW;
        return (uint32_t)sample & DUTY_SAMPLE_KEYS;
    }
    *source = DUTY_FRONTEND;
    uint32_t buttons = fpv_native_buttons(raw);
    uint32_t keys = duty_input.open ? fpv_native_navigation() :
                    peo_pad_pressed(PS5_INPUT_FRONTEND_RIGHT) ? PAD_BTN_RIGHT : 0;
    if (keys) return buttons | keys;
    *source = DUTY_GAME;
    if (peo_pad_pressed(0xB73BCA77U) || peo_pad_pressed(0xF1301666U)) return buttons | PAD_BTN_RIGHT;
    if (duty_input.open) {
        if (peo_pad_pressed(0x4CF871D0U)) return buttons | PAD_BTN_UP;
        if (peo_pad_pressed(0x972F8D1EU)) return buttons | PAD_BTN_DOWN;
        if (peo_pad_pressed(0x4915AC0AU)) return buttons | PAD_BTN_LEFT;
    }
    return buttons;
}

static void duty_hold(uint32_t buttons, uint32_t now, enum DutyPadSource source) {
    uint32_t key = duty_input.tracking;
    uint32_t ms = now - duty_input.start_ms;
    if (buttons != key) {
        if (!buttons && key == PAD_BTN_CIRCLE)
            duty_input.panel = ms >= DUTY_HOLD_MS ? DUTY_PANEL_CLOSE : DUTY_PANEL_BACK;
        else if (duty_input.waiting)
            peo_logf("[DutyPad] blocked=%s ms=%u", buttons ? "other-key" : "released", ms);
    } else if (ms >= DUTY_HOLD_MS) {
        duty_input.panel = key == PAD_BTN_RIGHT ? DUTY_PANEL_MENU : DUTY_PANEL_CLOSE;
        duty_input.held |= key;
        peo_logf("[DutyPad] %s source=%s ms=%u", key == PAD_BTN_RIGHT ? "menu" : "close",
                 key == PAD_BTN_RIGHT ? duty_sources[source] : source == DUTY_RAW ? "pad" : "ioPad", ms);
    } else {
        if (key == PAD_BTN_RIGHT && ms >= DUTY_TAP_MS) {
            if (!duty_input.waiting)
                peo_logf("[DutyPad] waiting source=%s ms=%u", duty_sources[source], ms);
            duty_input.waiting = 1;
            /* Do not disable the only control reporting this hold. */
            if (source != DUTY_GAME) duty_mask_context();
        }
        return;
    }
    duty_input.tracking = duty_input.waiting = 0;
}

static void duty_input_tick(const PeoFrameCtx *ctx, uint32_t now, const char *blocked) {
    uint64_t fpv = __atomic_load_n(&g_fpv_command, __ATOMIC_ACQUIRE);
    if (!blocked) {
        if (ctx->player_wanted_level && !ctx->player_on_duty) blocked = "wanted";
        else if (g_quick.open || g_quick.draining) blocked = "shortcut";
        else if (mod_interact_is_calling()) blocked = "call";
        else if (g_native_fpv.owner || ((uint8_t)fpv && fpv_fresh(now, fpv))) blocked = "camera";
    }
    if (blocked) { duty_input_reset(blocked); return; }
    if (duty_input.pad && now == duty_input.last) return;
    uint32_t raw = 0;
    int pad = peo_hw_pad_primary(&raw);
    if (!pad || duty_input.pad != pad || now - duty_input.last >= PHONE_FRESH_MS ||
        !peo_ref_equal(duty_input.player, ctx->player_ref)) {
        duty_input_reset(!pad ? "disconnected" : pad != duty_input.pad ? "pad" :
                         !peo_ref_equal(duty_input.player, ctx->player_ref) ? "player" : "stale");
        if (!pad) return;
        duty_input.pad = pad;
        duty_input.player = ctx->player_ref;
    }
    duty_input.last = now;
    duty_input.on_duty = !!ctx->player_on_duty;
    enum DutyPadSource source;
    uint32_t buttons = duty_buttons(raw, now, &source);
    const uint32_t triggers = PAD_BTN_L2 | PAD_BTN_R2;
    if (!duty_input.open && !duty_input.panel && !duty_input.held && !duty_input.tracking &&
        !(buttons & PAD_BTN_RIGHT)) {
        duty_input.armed = !(buttons & ~triggers);
        return;
    }
    if (peo_mobile_get_state(ctx->player_ref) != -1 || peo_ped_is_phone_active(ctx->player_ref)) {
        duty_input_reset("phone");
        return;
    }
    if (peo_uiapp_is_running(PS5_UIAPP_HASH_CELL_CAMERA)) { duty_input_reset("cell-camera"); return; }
    if (buttons & PAD_BTN_OPTIONS) { duty_input_reset("pause"); return; }
    /* A fresh brake/aim or throttle edge releases the parked terminal.
     * Holding the brake while opening it is permitted. Never mask triggers. */
    unsigned pressed=(buttons & PAD_BTN_L2 ? 1U : 0U) | (buttons & PAD_BTN_R2 ? 2U : 0U);
    unsigned fresh=pressed & ~duty_input.trigger;
    duty_input.trigger=(uint8_t)pressed;
    if (duty_input.terminal && fresh) { duty_input_reset("driver"); return; }
    if ((buttons & triggers) && peo_ped_is_in_any_vehicle(ctx->player_ref)) buttons &= ~triggers;
    if (buttons != duty_input.held) duty_input.repeat = 0;
    duty_input.held &= buttons;
    if (duty_input.open) duty_input.held |= buttons & duty_menu_keys();
    if (!duty_input.panel) {
        if (duty_input.tracking) {
            duty_hold(buttons, now, source);
        } else if (duty_input.armed && buttons == (duty_input.open ? PAD_BTN_CIRCLE : PAD_BTN_RIGHT)) {
            duty_input.tracking = buttons;
            duty_input.start_ms = now;
        } else if (duty_input.open && buttons) {
            if (duty_input.armed) duty_navigate(buttons, now, ctx->player_on_duty);
            else if (duty_input.repeat && now - duty_input.repeat_ms >=
                     (duty_input.repeat == 1 ? 400U : 120U)) {
                duty_navigate(buttons, now, ctx->player_on_duty);
                duty_input.repeat = 2;
            }
        }
    }
    duty_input.armed = !buttons;
    duty_publish_mask();
    duty_mask(duty_input.held);
}
