/* An existing officer keeps their verified badge. A protagonist represents
 * the department selected at sign-in, independently of the nearest post. */
#pragma once
void mod_hud_gfx_set_duty(const PeoPhoneState *phone) {
    const int32_t *v = phone ? phone->value : NULL;
    if (!v || !v[PH_DUTY_ACTIVE]) { g_vis.duty = 0; return; }
    static const uint8_t units[] = {0, 11, 12};
    unsigned agency = (unsigned)v[PH_DUTY_AGENCY];
    g_vis.duty_badge = v[PH_DUTY_IDENTITY] >= 2 && (unsigned)v[PH_DUTY_BADGE] < 15 ?
        (uint8_t)v[PH_DUTY_BADGE] : agency < sizeof(units) ? units[agency] : 15;
    g_vis.duty = 1;
    const char *unit = g_vis.duty_badge < 15 ? bodycam_agencies[g_vis.duty_badge] : "LEO";
    peo_snprintf(g_vis.id_line, sizeof(g_vis.id_line), "%s  %s  R%d", unit,
                 v[PH_DUTY_ROLE] == DUTY_ROLE_SWAT ? "SWAT" : "PATROL", v[PH_DUTY_RANK]);
    static const char *const phase[] = {"AVAILABLE","STOP","CHECK","RESIST","HANDS UP",
                                        "CUFFED","ESCORT","TRANSPORT","HANDOVER"};
    static const char *const compass[] = {"N","NE","E","SE","S","SW","W","NW"};
    unsigned step = (unsigned)v[PH_DUTY_FIELD];
    char *line = g_vis.route_line;
    size_t capacity = sizeof(g_vis.route_line);
    if (step && step < sizeof(phase)/sizeof(*phase)) {
        peo_snprintf(line, capacity, "%s", phase[step]);
    } else if (v[PH_DUTY_OFFER]) {
        peo_snprintf(line, capacity, "HOLD RIGHT  %d S", v[PH_DUTY_SECONDS]);
    } else if (v[PH_DUTY_EVENT_ACTIVE]) {
        peo_snprintf(line, capacity, "%s  %s %d M",
                     v[PH_CALLOUT_STAGE] == 4 ? "CHECK" : "SCENE",
                     compass[v[PH_DUTY_EVENT_DIR] & 7], v[PH_DUTY_EVENT_M]);
    } else {
        peo_snprintf(line, capacity, "%s", phase[0]);
        for (int i = 0; i < v[PH_DUTY_COUNT] && i < PEO_DUTY_MAX; ++i) {
            const int32_t *row = v + PH_DUTY_AT(i, 0);
            if (!v[PH_DUTY_SELECTED] || row[DUTY_TOKEN] != v[PH_DUTY_SELECTED]) continue;
            const char *label = row[DUTY_STATE] == DUTY_SEARCH ? "LAST" :
                row[DUTY_STATE] == DUTY_INQUIRY ? "CHECK" :
                row[DUTY_STATE] == DUTY_CUSTODY ? "CUSTODY" :
                row[DUTY_STATE] == DUTY_VISIBLE ? "SIGHT" : "PENDING";
            peo_snprintf(line, capacity, "%s  %s %d M", label, compass[row[DUTY_BEARING] & 7], row[DUTY_METERS]);
            break;
        }
    }
}

static unsigned draw_duty(unsigned remaining) {
    unsigned i = g_vis.duty_badge;
    int badge = i < 15 && g_badge_sheet[i/4U].ready;
    unsigned cost = record_cost(g_vis.id_line) + record_cost(g_vis.route_line) + badge;
    if (remaining < cost) return remaining;
    float right = badge ? 1732.f : 1824.f;
    record_line(g_vis.id_line, right, 929.f, 12.f);
    record_line(g_vis.route_line, right, 955.f, 13.f);
    if (badge)
        record_sprite(&g_badge_sheet[i/4U], 1782.f, 942.f, 78.f, 78.f,
                      (i%2U)*128U, ((i/2U)%2U)*128U, 128, 128, 255,255,255,240);
    return remaining - cost;
}
