#pragma once
#include "peo_radio.h"
#include <string.h>

/* Use the host clock for a preview and source expiry. Playback and police
 * hold times run on the game clock, which can pause or roll back. */
typedef struct RadioClock {
    uint32_t last_batch, received, last_preview, preview_at;
    int previewing;
} RadioClock;

static inline int radio_clock_step(RadioClock *clock, uint32_t now,
                                   const PeoRadioSettings *cfg, const PeoRadioBatch *batch) {
    if (clock->last_preview != cfg->preview) {
        clock->last_preview = cfg->preview;
        clock->preview_at = now;
        clock->previewing = 1;
    }
    if (now - clock->preview_at >= 8000U) clock->previewing = 0;
    if (clock->last_batch != batch->seq) {
        clock->last_batch = batch->seq;
        clock->received = now;
    }
    return batch->seq && now - clock->received < 1500U && !batch->suspended &&
           batch->count <= PEO_RADIO_MAX_EVENTS;
}

static inline void radio_make_preview(PeoRadioFrame *out, const PeoRadioSettings *cfg) {
    memset(out, 0, sizeof(*out));
    out->size = cfg->size;
    out->preview = 1;
    out->police_count = 1;
    out->media_channel = 1;
    strcpy(out->title, cfg->language == 2 ? "RADIO  /  PREVIEW" : "电台预览  /  RADIO");
    strcpy(out->media[0], cfg->language == 2 ? "River Road has reopened." : "沿河公路已恢复通行。");
    if (cfg->language == 1) strcpy(out->media[1], "River Road has reopened.");
    strcpy(out->police[0], cfg->language == 2 ? "DISPATCH PREVIEW  /  Units, resume patrol." :
           cfg->language == 1 ? "警频预览  各单位恢复巡逻。\nDISPATCH PREVIEW  Units, resume patrol." :
           "警频预览  /  调度中心\n各单位恢复巡逻。");
}
