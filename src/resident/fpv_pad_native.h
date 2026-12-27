/* Script thread only. When FruitBasket owns the pad callback, use the
 * game's input API. No calls to the original callback or writes to its
 * state. Actions are read before per-frame suppression, never re-enabled
 * globally. Idle ticks never read the primary pad. */
#pragma once

/* JOAATs of the game actions. Keep these axes in the PeoFpvPad order. */
static const uint32_t fpv_axes[] = {
    0x4D8FB4C1U, 0xFDA83190U, /* INPUT_MOVE_LR, INPUT_MOVE_UD */
    0xA987235FU, 0xD2047988U, /* INPUT_LOOK_LR, INPUT_LOOK_UD */
    0xF84FA74FU, 0x07CE1E61U  /* INPUT_AIM, INPUT_ATTACK */
};

static struct {
    FpvButtons buttons;
    uint32_t last;
    unsigned mode;
    int owner;
    PeoFpvPad sample;
} g_native_fpv;

static void fpv_native_reset(void) {
    if (g_native_fpv.owner) peo_memset(&g_native_fpv, 0, sizeof(g_native_fpv));
}

static uint32_t fpv_native_buttons(uint32_t hw) {
    /* L2 through Square are bits 0..7 in the game and 8..15 in ScePad. */
    return (hw & 0xffU) << 8;
}

static uint32_t fpv_native_navigation(void) {
    uint32_t mask = 0;
    if (peo_pad_pressed(PS5_INPUT_FRONTEND_LEFT)) mask |= PAD_BTN_LEFT;
    if (peo_pad_pressed(PS5_INPUT_FRONTEND_RIGHT)) mask |= PAD_BTN_RIGHT;
    if (peo_pad_pressed(PS5_INPUT_FRONTEND_UP)) mask |= PAD_BTN_UP;
    if (peo_pad_pressed(PS5_INPUT_FRONTEND_DOWN)) mask |= PAD_BTN_DOWN;
    if (peo_pad_pressed(0xD82E0BD2U)) mask |= PAD_BTN_OPTIONS; /* INPUT_FRONTEND_PAUSE */
    return mask;
}

/* Read the sticks, plus analog triggers with digital fallback. Only a
 * held axis needs to remain suppressed after a normal exit. */
static unsigned fpv_native_axes(PeoFpvPad *out, uint32_t cur) {
    uint8_t values[6];
    unsigned held = 0;
    for (unsigned i = 0; i < 6; ++i) {
        float v = peo_pad_axis(fpv_axes[i]);
        if (!(v >= -1.01f && v <= 1.01f)) v = 0.f;
        if (i < 4) {
            values[i] = v <= -1.f ? 0U : v >= 1.f ? 255U : (uint8_t)(128.5f + v * 127.f);
            if (values[i] < 110U || values[i] > 146U) held |= 1U << i;
        } else {
            values[i] = v <= 0.f ? 0U : v >= 1.f ? 255U : (uint8_t)(v * 255.f + .5f);
            if (values[i] <= 8U && (cur & (i == 4 ? PAD_BTN_L2 : PAD_BTN_R2))) values[i] = 255;
            if (values[i] > 8U) held |= 1U << i;
        }
    }
    out->lx = values[0]; out->ly = values[1];
    out->rx = values[2]; out->ry = values[3];
    out->l2 = values[4]; out->r2 = values[5];
    return held;
}

static void fpv_native_mask(uint32_t buttons, unsigned axes) {
    for (unsigned i = 0; i < 6; ++i)
        if (axes & (1U << i)) peo_pad_disable_action(fpv_axes[i]);
    if (buttons & PAD_BTN_L1) {
        peo_pad_disable_action(0xAC4BD4F1U); /* INPUT_OPEN_WHEEL_MENU */
        peo_pad_disable_action(0xB238FE0BU); /* INPUT_TOGGLE_HOLSTER */
    }
    if (buttons & PAD_BTN_R1) peo_pad_disable_action(0xDE794E3EU); /* INPUT_COVER */
    if (buttons & PAD_BTN_LEFT) peo_pad_disable_action(PS5_INPUT_FRONTEND_LEFT);
    if (buttons & PAD_BTN_RIGHT) peo_pad_disable_action(PS5_INPUT_FRONTEND_RIGHT);
    if (buttons & PAD_BTN_UP) {
        peo_pad_disable_action(PS5_INPUT_FRONTEND_UP);
        peo_pad_disable_action(0x4CF871D0U); /* INPUT_PHONE */
    }
    if (buttons & PAD_BTN_DOWN) {
        peo_pad_disable_action(PS5_INPUT_FRONTEND_DOWN);
        peo_pad_disable_action(0x972F8D1EU); /* INPUT_CHARACTER_WHEEL */
    }
    if (buttons & PAD_BTN_CIRCLE) {
        peo_pad_disable_action(PS5_INPUT_FRONTEND_CANCEL);
        peo_pad_disable_action(0xB2F377E8U); /* INPUT_MELEE_ATTACK */
        peo_pad_disable_action(0xDB096B85U); /* INPUT_DUCK */
    }
    if (buttons & PAD_BTN_TRIANGLE) peo_pad_disable_action(0xCEFD9220U); /* INPUT_ENTER */
    if (buttons & PAD_BTN_SQUARE) {
        peo_pad_disable_action(0xD9D0E1C0U); /* INPUT_JUMP */
        peo_pad_disable_action(0xE30CD707U); /* INPUT_RELOAD */
    }
    if (buttons & PAD_BTN_CROSS) peo_pad_disable_action(0x8FFC75D6U); /* INPUT_SPRINT */
}

static int fpv_native_from_phone(unsigned mode, uint32_t now) {
    uint32_t hw = 0;
    int owner = peo_hw_pad_primary(&hw);
    if (!owner) { fpv_native_reset(); return 0; }
    if (g_native_fpv.mode != FPV_CMD_PROBE || g_native_fpv.owner != owner ||
        now - g_native_fpv.last >= PHONE_FRESH_MS) {
        fpv_native_reset();
        g_native_fpv.owner = owner;
        g_native_fpv.mode = FPV_CMD_PROBE;
        g_native_fpv.last = now;
        return 0;
    }
    if (now == g_native_fpv.last) return 0;
    g_native_fpv.last = now;
    if (fpv_native_buttons(hw) || fpv_native_navigation() ||
        fpv_native_axes(&g_native_fpv.sample, 0U)) return 0;
    /* A probe within the dead zone arms input but must not send residual
     * stick drift or trigger pressure to the first live camera sample. */
    g_native_fpv.sample = (PeoFpvPad){.connected=1, .lx=128, .ly=128, .rx=128, .ry=128};
    g_native_fpv.mode = mode;
    fpv_native_mask(0, 0x3fU);
    return 1;
}

static void fpv_native_poll(PeoFpvPad *out, unsigned mode, uint32_t now) {
    unsigned prior = g_native_fpv.mode;
    FpvButtons *b = &g_native_fpv.buttons;
    if (!g_native_fpv.owner || prior == FPV_CMD_PROBE || (mode != 1 && mode != prior) ||
        (mode == 1 && !b->held && !b->drain)) {
        fpv_native_reset();
        return;
    }
    uint32_t hw = 0;
    int owner = peo_hw_pad_primary(&hw);
    if (owner != g_native_fpv.owner || now - g_native_fpv.last >= PHONE_FRESH_MS) {
        fpv_native_reset();
        return;
    }
    if (prior == mode && g_native_fpv.last == now) {
        /* Duplicate script callbacks must not replay one-shot edges or
         * resample axes after this frame's suppression. */
        *out = g_native_fpv.sample;
        out->cancel = 0;
        body_apply_edge(out, BODY_NO_EDGE);
        return;
    }
    if (mode == 1 && (prior == 2 || prior == 3) && now == g_native_fpv.last) {
        /* Cancellation and input release can happen in one script tick.
         * Keep the release mask until the next unsuppressed sample. */
        g_native_fpv.mode = 1;
        g_native_fpv.sample = *out;
        return;
    }
    g_native_fpv.mode = mode;
    g_native_fpv.last = now;
    uint32_t prev = b->prev;
    uint32_t cur = fpv_native_buttons(hw);
    if (mode == 1) {
        if (b->held & (PAD_BTN_LEFT | PAD_BTN_RIGHT | PAD_BTN_UP | PAD_BTN_DOWN))
            cur |= fpv_native_navigation();
        b->held &= cur;
        if (b->drain) b->drain &= fpv_native_axes(out, cur);
        fpv_native_mask(b->held, b->drain);
        if (!b->held && !b->drain) fpv_native_reset();
        return;
    } else {
        out->connected = 1;
        cur |= fpv_native_navigation();
        uint32_t edge = cur & ~prev;
        out->cancel = !!(edge & (PAD_BTN_CIRCLE | PAD_BTN_OPTIONS));
        if (mode == 3 && !out->cancel) body_apply_edge(out, body_direction(edge));
        b->held = cur & FPV_PAD_GAME;
        b->drain = (uint8_t)fpv_native_axes(out, cur);
        fpv_native_mask(b->held, 0x3fU);
    }
    b->prev = cur;
    g_native_fpv.sample = *out;
}
