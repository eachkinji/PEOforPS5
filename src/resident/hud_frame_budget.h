/* HUD submissions are not display refreshes. Count only distinct drawing
 * opportunities while a HUD is requested. No per-frame strings or I/O. */
#pragma once

typedef struct HudFrameStats {
    uint32_t start, last, gap_ms;
    unsigned active, attempts, sent, no_queue, atlas, long_gaps;
    unsigned radio, hidden, loading, tight, voice_low, card_low, menu_low, held;
    unsigned radio_sent, voice_missed, card_missed, reduced, queue_changed, short_submit;
    unsigned menu_frames, menu_drawn, menu_fit, cam_frames, cam_drawn, cam_fit;
    unsigned pre_rotate, no_commit;
} HudFrameStats;

static HudFrameStats hud_frames;
static struct {
    uint32_t since;
    unsigned active, extra;
} hud_pressure;

static void hud_frame_flush(void) {
    const HudFrameStats *f=&hud_frames;
    if (!f->attempts) return;
    peo_logf("[HudFrame] t=%u tries=%u sent=%u no_q=%u atlas=%u over50=%u max_ms=%u",
             f->last,f->attempts,f->sent,f->no_queue,f->atlas,f->long_gaps,f->gap_ms);
    if (f->menu_frames || f->cam_frames || f->pre_rotate || f->no_commit)
        peo_logf("[HudFrame] t=%u menu=%u menu_drawn=%u menu_fit=%u cam=%u cam_drawn=%u cam_fit=%u pre_rot=%u empty=%u",
                 f->last,f->menu_frames,f->menu_drawn,f->menu_fit,f->cam_frames,f->cam_drawn,f->cam_fit,
                 f->pre_rotate,f->no_commit);
    if (f->radio || f->menu_low)
        peo_logf("[HudFrame] t=%u radio=%u hidden=%u font=%u tight=%u voice_low=%u card_low=%u menu_low=%u held=%u drawn=%u v_miss=%u c_miss=%u fit=%u rotated=%u short=%u",
                 f->last,f->radio,f->hidden,f->loading,f->tight,f->voice_low,f->card_low,f->menu_low,f->held,
                 f->radio_sent,f->voice_missed,f->card_missed,f->reduced,f->queue_changed,f->short_submit);
    hud_frames=(HudFrameStats){0};
}

/* Optional duty overlays must earn a continuous window of space before
 * reappearing after a budget miss. One alternating digit or a moving line
 * should not toggle a whole plate every frame. */
enum { HUD_NOTICE, HUD_PATROL, HUD_DETAIL, HUD_TRAFFIC, HUD_PATROL_BADGE,
       HUD_CAM_OUTLINE, HUD_CAM_TIME, HUD_CAM_DEVICE, HUD_CAM_UNIT, HUD_CAM_STATUS,
       HUD_CAM_BADGE, HUD_EXTRA_COUNT };
typedef struct HudExtraGate { uint32_t start; unsigned waiting, recovering; } HudExtraGate;
static HudExtraGate hud_extra[HUD_EXTRA_COUNT];

static void hud_pressure_reset(void) {
    hud_pressure.active=0;
    for (unsigned i=0;i<HUD_EXTRA_COUNT;++i) hud_extra[i]=(HudExtraGate){0};
}

static int hud_extra_fits(unsigned which,uint32_t now,unsigned left,unsigned cost,int sharing) {
    HudExtraGate *g=&hud_extra[which];
    if (!sharing || !cost) {
        *g=(HudExtraGate){0};
        return cost<=left;
    }
    if (cost>left) {
        g->waiting=1;
        g->recovering=0;
        return 0;
    }
    if (!g->waiting) return 1;
    if (!g->recovering) { g->start=now; g->recovering=1; }
    if (now-g->start<160U) return 0;
    *g=(HudExtraGate){0};
    return 1;
}

static void hud_frame_begin(uint32_t now,int active) {
    HudFrameStats *f=&hud_frames;
    if (f->active && active) {
        uint32_t gap=now-f->last;
        if (gap<=INT32_MAX) {
            f->long_gaps+=gap>50U;
            if (gap>f->gap_ms) f->gap_ms=gap;
        }
    }
    if (f->attempts && now-f->start>=30000U) hud_frame_flush();
    f->active=!!active;
    if (!active) return;
    if (!f->attempts) f->start=now;
    f->last=now;
    ++f->attempts;
}

/* Preserve a complete primary line and, when both fit, its case card.
 * Never let ambient traffic, a badge or a varying clock push the primary
 * line out of an otherwise sufficient frame. */
static unsigned hud_radio_reserve(unsigned available,unsigned voice,unsigned intel) {
    if (voice>available) return 0;
    return voice+(intel<=available-voice ? intel : 0U);
}

/* If a secondary lane just lost the space it needs, a single frame of
 * extra room shouldn't flash it back on. The primary voice and case card
 * are exempt even when their animated geometry changes mid-transition. */
static unsigned hud_radio_budget(uint32_t now,unsigned left,unsigned primary,unsigned requested) {
    if (requested<=primary) {
        hud_pressure.active=0;
        return left;
    }
    unsigned spare=left>primary ? left-primary : 0;
    if (hud_pressure.active && now-hud_pressure.since>=120U) hud_pressure.active=0;
    if (left<requested && (!hud_pressure.active || spare<=hud_pressure.extra)) {
        hud_pressure.active=1;
        hud_pressure.since=now;
        hud_pressure.extra=spare;
    }
    if (hud_pressure.active && spare>hud_pressure.extra && requested>primary+hud_pressure.extra) {
        ++hud_frames.held;
        return primary+hud_pressure.extra;
    }
    return left;
}
