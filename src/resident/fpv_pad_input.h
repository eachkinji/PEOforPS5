/* Included only by mod_phone_ui.c. The script either publishes a lease
 * for the primary pad callback, or handles the native path on its own.
 * Neither thread waits for the other, including during teardown. */
#pragma once
#include "fpv_pad.h"

enum {
    FPV_CMD_PROBE = 4U, /* passive phone handoff, command only */
    FPV_PAD_CANCEL = 1U, FPV_PAD_LOST = 2U, FPV_PAD_CONNECTED = 4U,
    FPV_PAD_FLIGHT = 8U, FPV_PAD_WATCH = 16U, FPV_PAD_NEUTRAL = 32U,
    FPV_PAD_HELD = 64U, FPV_PAD_SESSION = 256U,
    FPV_PAD_GAME = PAD_ALL_NAV_MASK | PAD_BTN_L3 | PAD_BTN_R3 | PAD_BTN_L1 |
                   PAD_BTN_R1 | PAD_BTN_L2 | PAD_BTN_R2 | PAD_BTN_SQUARE | PAD_BTN_TRIANGLE
};

/* The upper half holds game time. A 24-bit session separates pad samples
 * across phone launches and a low byte carries mode or observation flags. */
static uint64_t g_fpv_command, g_fpv_sample, g_fpv_axes;
typedef struct FpvButtons {
    uint32_t session, prev, held;
    uint8_t drain;
} FpvButtons;
static FpvButtons g_fpv_buttons;

static uint32_t fpv_session(uint64_t v) { return (uint32_t)v & ~(FPV_PAD_SESSION - 1U); }

/* Both sources use the same edge policy. Aliases count once, and simultaneous
 * conflicting directions can't jump a group and a channel in one frame. */
enum { BODY_PREV, BODY_NEXT, BODY_UP, BODY_DOWN, BODY_NO_EDGE };

static unsigned body_direction(uint32_t edge) {
    unsigned previous = !!(edge & (PAD_BTN_L1 | PAD_BTN_LEFT));
    unsigned next = !!(edge & (PAD_BTN_R1 | PAD_BTN_RIGHT));
    unsigned up = !!(edge & PAD_BTN_UP), down = !!(edge & PAD_BTN_DOWN);
    if (previous + next + up + down != 1U) return BODY_NO_EDGE;
    return up ? BODY_UP : down ? BODY_DOWN : next ? BODY_NEXT : BODY_PREV;
}

static void body_apply_edge(PeoFpvPad *out, unsigned edge) {
    out->previous = edge == BODY_PREV;
    out->next = edge == BODY_NEXT;
    out->group_previous = edge == BODY_UP;
    out->group_next = edge == BODY_DOWN;
}

/* Pad writes two bits per direction change. Keep the last 16 edges and
 * their monotonic count in one atomic word. Only the script moves the
 * read cursor. Entering a new view discards any old unconsumed presses. */
static uint64_t g_body_edges;
static uint32_t g_body_consumed;

static void body_record_edge(uint32_t edge) {
    unsigned direction = body_direction(edge);
    if (direction == BODY_NO_EDGE) return;
    uint64_t old = __atomic_load_n(&g_body_edges, __ATOMIC_RELAXED);
    uint64_t count = (old >> 32) + 1U;
    uint32_t history = ((uint32_t)old << 2) | direction;
    __atomic_store_n(&g_body_edges, (count << 32) | history, __ATOMIC_RELEASE);
}

static void body_read_edge(PeoFpvPad *out) {
    uint64_t edges = __atomic_load_n(&g_body_edges, __ATOMIC_ACQUIRE);
    uint32_t count = (uint32_t)(edges >> 32);
    uint32_t pending = count - g_body_consumed;
    if (!pending) return;
    if (pending > 16U) pending = 16U;
    body_apply_edge(out, (unsigned)(edges >> (2U * (pending - 1U))) & 3U);
    g_body_consumed = count - pending + 1U;
}

static int fpv_fresh(uint32_t now, uint64_t v) {
    uint32_t stamp = (uint32_t)(v >> 32);
    /* A pad read can be slightly newer than the start of the script frame. */
    return now - stamp < PHONE_FRESH_MS || stamp - now < 100U;
}

static int fpv_quick_busy(uint32_t now) {
    uint32_t q = __atomic_load_n(&g_quick_input, __ATOMIC_ACQUIRE);
    return (q & (VQ_MENU | VQ_DRAIN | VQ_OPEN)) &&
           now - __atomic_load_n(&g_quick_tick, __ATOMIC_RELAXED) < PHONE_FRESH_MS;
}

static int fpv_masks_shortcut(uint64_t cmd, uint32_t now) {
    if (!(uint8_t)cmd || (uint8_t)cmd == FPV_CMD_PROBE || !fpv_fresh(now, cmd)) return 0;
    if ((uint8_t)cmd >= 2) return 1;
    /* An L2 still down on return cannot arm the VCPD shortcut. */
    return g_fpv_buttons.session == fpv_session(cmd) &&
           ((g_fpv_buttons.held & PAD_BTN_L2) || (g_fpv_buttons.drain & (1U << 4)));
}

#include "fpv_pad_native.h"

static void fpv_pad_disable(void) {
    fpv_native_reset();
    uint64_t cmd = __atomic_load_n(&g_fpv_command, __ATOMIC_RELAXED);
    if ((uint8_t)cmd) __atomic_store_n(&g_fpv_command, fpv_session(cmd) + FPV_PAD_SESSION, __ATOMIC_RELEASE);
}

int peo_fpv_pad_supported(void) {
    PeoControlPage *ctrl = peo_ctrl();
    return !phone_stopping(ctrl) && ctrl->cfg.fruitbasket_enabled && ctrl->cfg.vcpd_phone_app_enabled &&
           (ctrl->camera_native_input || ctrl->orig_pad_read_state);
}

static int fpv_pad_blocked(uint32_t now_ms) {
    uint32_t ui = __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE);
    return (ui & UI_OPEN) || ((ui & UI_PHONE) && grid_fresh(read_grid(), now_ms)) ||
           mod_interact_is_calling() || fpv_quick_busy(now_ms);
}

int peo_fpv_pad_from_phone(unsigned mode, uint32_t now_ms) {
    if ((mode != 2 && mode != 3) || !peo_fpv_pad_supported() || fpv_pad_blocked(now_ms)) {
        fpv_pad_disable();
        return -1;
    }
    if (peo_ctrl()->camera_native_input) return fpv_native_from_phone(mode, now_ms);
    uint64_t cmd = __atomic_load_n(&g_fpv_command, __ATOMIC_RELAXED);
    uint64_t sample = __atomic_load_n(&g_fpv_sample, __ATOMIC_ACQUIRE);
    uint32_t session = fpv_session(cmd);
    /* Never use a stale, apparently neutral sample from before the phone
     * closed. A new session discards presses from the prior camera. */
    int ready = 0;
    if ((uint8_t)cmd != FPV_CMD_PROBE || !fpv_fresh(now_ms, cmd) ||
        (fpv_session(sample) == session && (sample & FPV_PAD_LOST))) {
        session += FPV_PAD_SESSION;
    } else if (fpv_session(sample) == session && (sample & FPV_PAD_NEUTRAL) &&
               fpv_fresh(now_ms, sample)) {
        ready = 1;
        if (mode == 3)
            g_body_consumed = (uint32_t)(__atomic_load_n(&g_body_edges, __ATOMIC_ACQUIRE) >> 32);
    }
    uint64_t next = ((uint64_t)now_ms << 32) | session | (ready ? mode : FPV_CMD_PROBE);
    __atomic_store_n(&g_fpv_command, next, __ATOMIC_RELEASE);
    return ready;
}

void peo_fpv_pad_poll(PeoFpvPad *out, unsigned mode, uint32_t now_ms) {
    if (out) *out = (PeoFpvPad){.lx = 128, .ly = 128, .rx = 128, .ry = 128};
    uint64_t cmd = __atomic_load_n(&g_fpv_command, __ATOMIC_RELAXED);
    /* An idle script tick may finish a release, never acquire a controller. */
    if (mode == 1 && !(uint8_t)cmd && !g_native_fpv.owner) return;
    if (!out || mode < 1 || mode > 3 || !peo_fpv_pad_supported() || fpv_pad_blocked(now_ms)) {
        fpv_pad_disable();
        return;
    }
    if (peo_ctrl()->camera_native_input) {
        fpv_native_poll(out, mode, now_ms);
        return;
    }
    unsigned prior = (uint8_t)cmd;
    if (!prior || prior == FPV_CMD_PROBE || (mode != 1 && mode != prior)) {
        fpv_pad_disable();
        return;
    }
    uint32_t session = fpv_session(cmd);
    uint64_t sample = __atomic_fetch_and(&g_fpv_sample, ~(uint64_t)FPV_PAD_CANCEL, __ATOMIC_ACQ_REL);
    if (!fpv_fresh(now_ms, cmd) || fpv_session(sample) != session ||
        !(sample & FPV_PAD_CONNECTED) || (sample & FPV_PAD_LOST) ||
        !fpv_fresh(now_ms, sample) || (mode == 1 && !(sample & FPV_PAD_HELD))) {
        fpv_pad_disable();
        return;
    }
    uint64_t request = ((uint64_t)now_ms << 32) | session | mode;
    __atomic_store_n(&g_fpv_command, request, __ATOMIC_RELEASE);
    if (mode == 1) return;
    out->connected = 1;
    out->cancel = !!(sample & FPV_PAD_CANCEL);
    if ((mode == 3 && (sample & FPV_PAD_WATCH)) || (mode == 2 && (sample & FPV_PAD_FLIGHT))) {
        if (mode == 3 && !out->cancel) body_read_edge(out);
        uint64_t axes = __atomic_load_n(&g_fpv_axes, __ATOMIC_ACQUIRE);
        out->lx = (uint8_t)axes;
        out->ly = (uint8_t)(axes >> 8);
        out->rx = (uint8_t)(axes >> 16);
        out->ry = (uint8_t)(axes >> 24);
        out->l2 = (uint8_t)(axes >> 32);
        out->r2 = (uint8_t)(axes >> 40);
    }
}

static void fpv_pad_lost(void) {
    uint64_t cmd = __atomic_load_n(&g_fpv_command, __ATOMIC_ACQUIRE);
    uint64_t sample = __atomic_load_n(&g_fpv_sample, __ATOMIC_RELAXED);
    if ((uint8_t)cmd && fpv_session(cmd) == fpv_session(sample) && (sample & FPV_PAD_CONNECTED))
        __atomic_store_n(&g_fpv_sample, fpv_session(cmd) | FPV_PAD_LOST, __ATOMIC_RELEASE);
}

/* Stick and trigger holds are swallowed through release after a normal
 * landing. A stopped script or a phone takeover immediately yields control. */
static uint32_t fpv_pad_capture(uint64_t cmd, uint32_t now, uint32_t cur, uint8_t *raw, int blocked) {
    unsigned mode = (uint8_t)cmd;
    if (!mode) return 0;
    uint32_t session = fpv_session(cmd);
    uint64_t old = __atomic_load_n(&g_fpv_sample, __ATOMIC_ACQUIRE);
    if (fpv_session(old) == session && (old & FPV_PAD_LOST)) return 0;
    if (blocked || !fpv_fresh(now, cmd) || fpv_quick_busy(now)) {
        fpv_pad_lost();
        return 0;
    }
    if (g_fpv_buttons.session != session) {
        peo_memset(&g_fpv_buttons, 0, sizeof(g_fpv_buttons));
        g_fpv_buttons.session = session;
    }
    if (mode == FPV_CMD_PROBE) {
        int neutral = !(cur & (FPV_PAD_GAME | PAD_BTN_OPTIONS));
        for (unsigned i = 4; i < 8; ++i)
            if (raw[i] < 110U || raw[i] > 146U) neutral = 0;
        if (raw[8] > 8 || raw[9] > 8) neutral = 0;
        g_fpv_buttons.prev = cur;
        uint64_t sample = ((uint64_t)now << 32) | session | FPV_PAD_CONNECTED |
                          (neutral ? FPV_PAD_NEUTRAL : 0U);
        __atomic_store_n(&g_fpv_sample, sample, __ATOMIC_RELEASE);
        return 0;
    }
    uint32_t prev = g_fpv_buttons.prev, edge = cur & ~prev, events = 0;
    uint64_t pending = fpv_session(old) == session ? old & FPV_PAD_CANCEL : 0U;
    g_fpv_buttons.prev = cur;
    g_fpv_buttons.held &= cur;
    if (mode == 2 || mode == 3) {
        uint32_t active = mode == 2 ? FPV_PAD_FLIGHT : FPV_PAD_WATCH;
        uint32_t stop = old & active ? edge : cur;
        if (stop & (PAD_BTN_CIRCLE | PAD_BTN_OPTIONS)) events = FPV_PAD_CANCEL;
        uint64_t axes = 0;
        for (unsigned i = 0; i < 6; ++i) axes |= (uint64_t)raw[4 + i] << (8 * i);
        __atomic_store_n(&g_fpv_axes, axes, __ATOMIC_RELEASE);
        if (mode == 3 && !events && !(pending & FPV_PAD_CANCEL)) {
            body_record_edge(edge);
        }
        g_fpv_buttons.held = cur & FPV_PAD_GAME;
        g_fpv_buttons.drain = 0x3fU;
    }
    uint64_t current = __atomic_load_n(&g_fpv_command, __ATOMIC_ACQUIRE);
    if (!(uint8_t)current || fpv_session(current) != session) return 0;
    for (unsigned i = 0; i < 6; ++i) {
        if (!(g_fpv_buttons.drain & (1U << i))) continue;
        uint8_t value = raw[4 + i];
        if (i < 4 ? (value >= 104 && value <= 152) : value <= 8) {
            g_fpv_buttons.drain &= (uint8_t)~(1U << i);
            if (mode == 1) continue;
        }
        raw[4 + i] = i < 4 ? 128 : 0;
    }
    uint64_t next = ((uint64_t)now << 32) | session | FPV_PAD_CONNECTED | events |
                    (mode == 2 ? FPV_PAD_FLIGHT : mode == 3 ? FPV_PAD_WATCH : 0U);
    if (g_fpv_buttons.held || g_fpv_buttons.drain) next |= FPV_PAD_HELD;
    /* Only the script can race with us, by consuming a pending cancel. */
    if (!__atomic_compare_exchange_n(&g_fpv_sample, &old, next | pending, 0,
                                     __ATOMIC_RELEASE, __ATOMIC_RELAXED))
        __atomic_store_n(&g_fpv_sample, next, __ATOMIC_RELEASE);
    return g_fpv_buttons.held;
}
