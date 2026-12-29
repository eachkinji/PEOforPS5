#pragma once
#include "peo_ipc.h"
#include "mod_hud_gfx.h"

/* Wait for the worker's first valid settings before sampling game audio. */
static uint32_t radio_channels;
static int radio_card_live;

/* Check a single serial on the fast path. A partial update never replaces
 * the last accepted frame, nor does it keep stale captions alive. */
static int radio_next_frame(const PeoControlPage *ctrl, uint32_t seen, PeoRadioFrame *out) {
    uint32_t n = __atomic_load_n(&ctrl->captions_end, __ATOMIC_ACQUIRE);
    if (!n || seen == n || n != __atomic_load_n(&ctrl->hud.captions.serial, __ATOMIC_ACQUIRE)) return 0;
    *out = ctrl->hud.captions;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (out->serial != n || __atomic_load_n(&ctrl->hud.captions.serial, __ATOMIC_RELAXED) != n ||
        __atomic_load_n(&ctrl->captions_end, __ATOMIC_RELAXED) != n) return 0;
    return out->police_count <= 4 && out->size <= 2 && out->media_channel <= 2 && out->channels <= 7 &&
           out->language<=2 && out->card_mode<=PEO_CARD_OFF &&
           out->music_position<=PEO_MUSIC_BOTTOM && out->radio_position<=PEO_SHOW_BOTTOM &&
           out->song.active<=1;
}

static void peo_radio_display(PeoControlPage *ctrl, uint32_t now, int visible) {
    static uint32_t seen, received;
    static int showing;
    static PeoRadioFrame frame;
    int fresh = radio_next_frame(ctrl,seen,&frame);
    /* A heartbeat arriving after a long gap can immediately replace the
     * previous frame. Clearing first would reset card fades and paging. */
    if (!visible || (!fresh && (showing || radio_card_live) && now - received > 3000U)) {
        if (showing) mod_hud_radio_update(NULL);
        if (radio_card_live) mod_hud_radio_pause();
        radio_card_live=0;
        showing = 0;
    }
    if (!fresh) return;
    radio_channels = frame.channels;
    seen = frame.serial;
    if (!visible) {
        if (!(frame.channels&4U) || frame.card_mode==PEO_CARD_OFF) mod_hud_radio_intel(NULL,now);
        return;
    }
    frame.title[sizeof(frame.title)-1] = 0;
#define RADIO_TERMINATE(k) frame.song.k[sizeof(frame.song.k)-1] = 0
    RADIO_TERMINATE(title);
    RADIO_TERMINATE(artist);
    RADIO_TERMINATE(station);
    RADIO_TERMINATE(previous);
    RADIO_TERMINATE(current);
    RADIO_TERMINATE(original);
    RADIO_TERMINATE(next);
#undef RADIO_TERMINATE
    for (int i = 0; i < 2; ++i) frame.media[i][sizeof(frame.media[i])-1] = 0;
    for (int i = 0; i < 4; ++i) frame.police[i][sizeof(frame.police[i])-1] = 0;
    received = now;
    radio_card_live = ((frame.channels&4U) || frame.preview) && frame.card_mode!=PEO_CARD_OFF;
    mod_hud_radio_intel(radio_card_live ? &frame : NULL,now);
    /* An empty, healthy police channel allows the previous last line to
     * fade out. Hiding, disabling or losing the publisher is a hard clear. */
    showing = frame.preview || frame.police_count || frame.song.active || frame.title[0] || frame.media[0][0] ||
              frame.media[1][0] || (frame.channels & 4U);
    mod_hud_radio_update(showing ? &frame : NULL);
}
