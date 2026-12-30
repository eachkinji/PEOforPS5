/* 原生警情快照可能晚于实际报案。手动与自动两类来源分别计时，
 * 撤回手动呼叫时保留警员或路人刚刚提交的报案。 */
#include "dispatch_radio.h"

#define RADIO_HOLD_MS 6000U
#define RADIO_SAMPLE_GRACE_MS 1500U

typedef struct RadioHold {
    uint32_t start_ms;
    uint8_t active;
} RadioHold;

static RadioHold g_manual_hold, g_npc_hold, g_wanted_hold;
static PeoEntityRef g_owner;
static int g_scanner_request = -1;

static void reset_holds(void) {
    g_manual_hold.active = g_npc_hold.active = g_wanted_hold.active = 0;
}

uint8_t dispatch_radio_mode(void) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC) return 0;
    uint8_t mode = ctrl->cfg.vcpd_scanner_mode;
    return mode <= 2 ? mode : 0;
}

void dispatch_radio_set_mode(uint8_t mode) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC) return;
    if (mode > 2) mode = 0;
    if (mode) reset_holds();
    ctrl->cfg.vcpd_scanner_mode = mode;
    ctrl->tel.scanner_override = mode;
}

void dispatch_radio_init(void) {
    reset_holds();
    g_scanner_request = -1;
    dispatch_radio_set_mode(dispatch_radio_mode());
}

static int still_held(RadioHold *hold, uint32_t now) {
    if (hold->active && now - hold->start_ms >= RADIO_HOLD_MS) hold->active = 0;
    return hold->active;
}

/* The global incident counter can be empty while an individual is still
 * wanted. Use the existing world snapshot even with map markers disabled.
 * A brief scan gap must not toggle the game audio between two replies. */
static int wanted_scanner(const PeoFrameCtx *ctx) {
    for (int i=0; i<ctx->ped_count && i<PEO_MAX_SCANNED_PEDS; ++i) {
        const PeoPedSnap *p=&ctx->peds[i];
        if (!dispatch_radio_wanted_npc(ctx, p)) continue;
        g_wanted_hold=(RadioHold){.start_ms=ctx->now_ms,.active=1};
        return 1;
    }
    if (ctx->now_ms - g_wanted_hold.start_ms >= RADIO_SAMPLE_GRACE_MS) g_wanted_hold.active=0;
    return g_wanted_hold.active;
}

/* An open scanner is a request to listen, not proof that a line played. */
static void scanner_request(const PeoFrameCtx *ctx, int active, const char *reason) {
    if (active != g_scanner_request) {
        peo_logf("[Scanner] listen=%d reason=%s incidents=%d t=%u", active, reason,
                 (int)ctx->active_incidents, ctx->now_ms);
        g_scanner_request = active;
    }
    peo_scanner_audio_apply(active);
}

/* 各入口统一经过开关、任务和强制模式判断。仅自动模式创建保持时间。 */
static void update(const PeoFrameCtx *ctx, int has_anchor, int player, RadioHold *start) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctrl || ctrl->magic != PEO_CTRL_MAGIC) {
        reset_holds();
        return;
    }
    int enabled = ctrl->cfg.vcpd_enabled && ctx->player_valid && !ctx->mission_suspended;
    if (ctx->duty_handoff && peo_ref_valid(g_owner)) g_owner = ctx->player_ref;
    if (!peo_ref_equal(g_owner,ctx->player_ref)) {
        reset_holds();
        g_owner=ctx->player_ref;
    }
    uint8_t mode = dispatch_radio_mode();
    if (!enabled || mode || !ctrl->cfg.vcpd_scanner_audio) {
        reset_holds();
        scanner_request(ctx, enabled && mode == 1, !enabled ? "inactive" :
                        mode == 1 ? "always" : mode == 2 ? "off" : "auto_disabled");
        return;
    }
    if (start) *start = (RadioHold){.start_ms = ctx->now_ms, .active = 1};
    int manual = still_held(&g_manual_hold, ctx->now_ms);
    int npc = still_held(&g_npc_hold, ctx->now_ms);
    /* Read the same accepted assignment / offer as the HUD, including
     * phone-free shifts. The engine owns speech and scanner timing. */
    const int32_t *v = ctrl->tel.phone.value;
    int assigned = ctx->player_on_duty && v[PH_DUTY_ACTIVE] &&
        (v[PH_DUTY_OFFER] || v[PH_DUTY_SELECTED] || v[PH_DUTY_EVENT_ACTIVE]);
    int wanted = wanted_scanner(ctx);
    const char *reason = wanted ? "wanted_npc" : assigned ? "assigned" : manual ? "manual" :
                         npc ? "report" : player ? "player" : has_anchor ? "scene" :
                         ctx->active_incidents > 0 ? "incident" : NULL;
    scanner_request(ctx, reason != NULL, reason ? reason : "idle");
}

void dispatch_radio_report(const PeoFrameCtx *ctx, int from_vcpd) {
    update(ctx, 0, 0, from_vcpd ? &g_manual_hold : &g_npc_hold);
}

void dispatch_radio_player(const PeoFrameCtx *ctx) {
    /* 玩家直通缉只在请求前准备电台，下一帧起仍由原生警情决定。 */
    update(ctx, 0, 1, NULL);
}

void dispatch_radio_tick(const PeoFrameCtx *ctx, int has_anchor) {
    update(ctx, has_anchor, 0, NULL);
}

void dispatch_radio_cancel_vcpd(const PeoFrameCtx *ctx) {
    g_manual_hold.active = 0;
    dispatch_radio_tick(ctx, 0);
}

void dispatch_radio_shutdown(void) {
    reset_holds();
    g_scanner_request = -1;
    peo_scanner_audio_apply(0);
}
