#pragma once
/* Private to mod_hud_gfx.c. No natives, per-frame allocation or actor queries. */
typedef struct BodycamLines {
    char time[24], device[24], unit[32], status[32];
} BodycamLines;

static void record_sprite(const HudAtlasSlot *sheet, float x, float y, float w, float h,
                          float u, float v, float du, float dv, int r, int g, int b, int alpha) {
    peo_gfx_draw_sprite_uv(sheet->dict_key, sheet->tex_hash, x/1920.f, y/1080.f, w/1920.f, h/1080.f,
                           0.f, r, g, b, alpha, u/256.f, v/256.f, (u+du)/256.f, (v+dv)/256.f);
}

/* The reference prints a fixed Leonida zone suffix. The date and time are
 * already local world fields. Never shift those hours or read host time. */
static void record_labels(BodycamLines *lines) {
    const PeoBodycamInfo *info = &g_vis.bodycam;
    const PeoWorldClock *t = &info->clock;
    if (t->year && t->month >= 1 && t->month <= 12 && t->day >= 1 && t->day <= 31 &&
        t->hour < 24 && t->minute < 60 && t->second < 60)
        peo_snprintf(lines->time, sizeof(lines->time), "%02u-%02u %02u:%02u:%02u -0500",
                     t->month, t->day, t->hour, t->minute, t->second);
    else
        peo_snprintf(lines->time, sizeof(lines->time), "----- --:--:--");
    /* The device suffix is the full current slot in hex, never a generated badge or callsign. */
    const char *device = info->feed == PEO_HUD_FEED_DASH ? "DASH" :
                         info->feed == PEO_HUD_FEED_AIR ? "AIR" : "BODY 3";
    const char *channel = info->feed == PEO_HUD_FEED_BODY ? (g_vis.bodycam_vehicle ? "CAR" : "FOOT") : device;
    peo_snprintf(lines->device, sizeof(lines->device), "%s X%08X", device, g_vis.bodycam_source);
    const char *unit = g_vis.badge < 16 ? bodycam_agencies[g_vis.badge] : "";
    peo_snprintf(lines->unit, sizeof(lines->unit), "%s%s%s %u/%u", unit, *unit ? " " : "", channel,
                 (unsigned)g_vis.bodycam_index, (unsigned)g_vis.bodycam_count);

    if (info->feed == PEO_HUD_FEED_DASH) {
        if (info->speed_kmh <= 999U)
            peo_snprintf(lines->status, sizeof(lines->status), "%u KM/H", info->speed_kmh);
        else
            peo_snprintf(lines->status, sizeof(lines->status), "--- KM/H");
        return;
    }
    if (info->feed == PEO_HUD_FEED_AIR) {
        peo_snprintf(lines->status, sizeof(lines->status), "ZOOM %u.%uX",
                     info->zoom_x10 / 10U, info->zoom_x10 % 10U);
        return;
    }

    /* Indices in tools/hud_order_font.py: 指令行动出警接近交战戒拦截拘捕押送未知撤离阵亡 */
    static const struct { unsigned char a,b; char word[10]; } labels[OFFICER_STATUS_COUNT] = {
        [OFFICER_UNKNOWN]    = {17,18,"UNKNOWN"},
        [OFFICER_RESPOND]    = { 4, 5,"RESPOND"},
        [OFFICER_APPROACH]   = { 6, 7,"APPROACH"},
        [OFFICER_COMBAT]     = { 8, 9,"ENGAGE"},
        [OFFICER_CORDON]     = { 5,10,"CORDON"},
        [OFFICER_INTERCEPT]  = {11,12,"INTERCEPT"},
        [OFFICER_ARREST]     = {13,14,"ARREST"},
        [OFFICER_ESCORT]     = {15,16,"ESCORT"},
        [OFFICER_FIGHTING]   = { 8, 9,"COMBAT"},
        [OFFICER_ARRESTING]  = {13,14,"ARREST"},
        [OFFICER_FLEEING]    = {19,20,"FLEE"},
        [OFFICER_FALLEN]     = {21,22,"DOWN"}
    };
    unsigned s = info->status;
    int action = s >= OFFICER_FIGHTING, down = s == OFFICER_FALLEN;
    const char *mic = info->speaking ? " MIC" : "";
    if (info->chinese) {
        unsigned i = 0;
        if (!down) {
            lines->status[i++] = (char)(128 + (action ? 2 : 0));
            lines->status[i++] = (char)(128 + (action ? 3 : 1));
            lines->status[i++] = ' ';
        }
        lines->status[i++] = (char)(128 + labels[s].a);
        lines->status[i++] = (char)(128 + labels[s].b);
        peo_snprintf(lines->status+i, sizeof(lines->status)-i, "%s", mic);
    } else {
        peo_snprintf(lines->status, sizeof(lines->status), "%s %s%s",
                     down ? "OFFICER" : action ? "ACTION" : "ORDER", labels[s].word, mic);
    }
}

static unsigned record_cost(const char *s) {
    unsigned count = 0;
    for (; *s; ++s) if (*s != ' ') count += 2;
    return count;
}

/* A second ink pass over the full line keeps adjacent outlines from
 * erasing strokes. No solid panels or independent colored status badges. */
static void record_ink(const char *text, float right, float y, float step, int outline) {
    unsigned n = 0;
    while (text[n]) ++n;
    for (unsigned layer = outline ? 0U : 1U; layer < 2; ++layer) {
        float x = right;
        int color = layer ? 252 : 8;
        for (unsigned j = n; j > 0; --j) {
            unsigned ch = (unsigned char)text[j-1];
            if (ch == ' ') { x -= step; continue; }
            int han = ch >= 128;
            int dot = ch == '.';
            unsigned glyph = han ? ch-128 : ch >= 'A' ? ch-'A' :
                             ch == ':' || dot ? 36U : ch == '-' ? 37U : ch == '/' ? 38U : 26U+ch-'0';
            unsigned k = glyph*2 + layer;
            float u = (k%16U)*16U, v = han ? 100U+(k/16U)*16U : (k/16U)*20U;
            float dx = han ? 27.f : dot ? step*.6f : step;
            float w = han ? 37.f : step*1.27f;
            float h = han ? 37.f : step*1.53f;
            /* Use the lower dot of the colon at the digit baseline for zoom. */
            record_sprite(&g_camera_sheet, x-dx*.5f, dot ? y+h*.35f : y, w, dot ? h*.5f : h,
                          u, dot ? v+10.f : v, 16, han ? 16 : dot ? 10 : 20,
                          color, color, color, layer ? 255 : 235);
            x -= dx;
        }
    }
}

static void record_line(const char *text, float right, float y, float step) {
    record_ink(text,right,y,step,1);
}

/* Keep the camera effect independent of the amount of text in the HUD.
 * Losing one slot to a longer unit number must not blink the whole screen.
 * Under pressure, first shed the outline, then admit complete rows only. */
static unsigned draw_bodycam(unsigned remaining,uint32_t now) {
    BodycamLines lines;
    record_labels(&lines);
    int badge = g_vis.badge < 15 && g_badge_sheet[g_vis.badge / 4U].ready;
    int fx = !!g_vis.bodycam.effects;
    unsigned cost = record_cost(lines.time) + record_cost(lines.device) +
                    record_cost(lines.unit) + record_cost(lines.status) + 1U + badge + fx;
    int outline = hud_extra_fits(HUD_CAM_OUTLINE,now,remaining,cost,1);
    if (!outline) ++hud_frames.cam_fit;
    if (!remaining) return 0;
    if (fx) {
        record_sprite(&g_camera_sheet, 960, 540, 1920, 1080, 1.5f, 149.5f, 157, 105, 255, 255, 255, 255);
        if (!--remaining) return 0;
    }
    --remaining; /* aperture */
    unsigned divisor = outline ? 1U : 2U;
    unsigned time_cost = record_cost(lines.time)/divisor;
    if (hud_extra_fits(HUD_CAM_TIME,now,remaining,time_cost,!outline)) {
        record_ink(lines.time,1706,76,19.6f,outline);
        remaining -= time_cost;
    } else if (remaining>=8U) {
        /* Both clock formats have the same eight-character time at +6. */
        lines.time[14]=0;
        record_ink(lines.time+6,1706,76,19.6f,0);
        remaining-=8;
    }
    unsigned device_cost = record_cost(lines.device)/divisor;
    if (hud_extra_fits(HUD_CAM_DEVICE,now,remaining,device_cost,!outline)) {
        record_ink(lines.device,1706,112,19.6f,outline);
        remaining -= device_cost;
    }
    record_sprite(&g_camera_sheet, 1774, 94, 98, 98, 160, 148, 96, 96, 255, 230, 35, 246);

    /* Align the enlarged badge with the aperture's right edge. Keep both
     * rows centered on its vertical axis, including while the sheet loads. */
    const float edge = 1823.f, size = 168.f, center = 936.f;
    float right = badge ? edge - size - 18.f : 1816.f;
    unsigned unit_cost = record_cost(lines.unit)/divisor, status_cost = record_cost(lines.status)/divisor;
    if (hud_extra_fits(HUD_CAM_UNIT,now,remaining,unit_cost,!outline)) {
        record_ink(lines.unit,right,center-18.f,17.5f,outline);
        remaining -= unit_cost;
    }
    if (hud_extra_fits(HUD_CAM_STATUS,now,remaining,status_cost,!outline)) {
        record_ink(lines.status,right,center+18.f,17.5f,outline);
        remaining -= status_cost;
    }
    if (badge && hud_extra_fits(HUD_CAM_BADGE,now,remaining,1,!outline)) {
        unsigned i = g_vis.badge;
        record_sprite(&g_badge_sheet[i / 4U], edge-size*.5f, center, size, size,
                      (i%2U)*128U, ((i/2U)%2U)*128U, 128, 128, 255, 255, 255, 251);
        --remaining;
    }
    return remaining;
}
