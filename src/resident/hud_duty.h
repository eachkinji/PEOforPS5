/* 执勤状态同步至无线电执勤卡（最外层顶部横条与右下角徽章已移除）。 */
#pragma once
#include "duty_crime.h"

void mod_hud_gfx_set_duty_takeover(int switching, uint32_t officer_seq) {
    g_vis.duty_switching = switching ? 1U : 0U;
    g_vis.duty_officer_seq = officer_seq;
    if (g_vis.duty) vr_set_duty_card(1, g_vis.duty_switching, g_vis.duty_en,
                                     g_vis.duty_unit, g_vis.duty_status, g_vis.duty_target);
}

void mod_hud_gfx_set_duty(const PeoPhoneState *phone) {
    const int32_t *v = phone ? phone->value : NULL;
    if (!v || !v[PH_DUTY_ACTIVE]) {
        g_vis.duty = 0;
        g_vis.duty_switching = 0;
        g_vis.duty_unit[0] = g_vis.duty_status[0] = g_vis.duty_target[0] = 0;
        vr_set_duty_card(0, 0, 0, "", "", "");
        return;
    }
    static const uint8_t units[] = {0, 11, 12};
    unsigned agency = (unsigned)v[PH_DUTY_AGENCY];
    g_vis.duty_badge = v[PH_DUTY_IDENTITY] >= 2 && (unsigned)v[PH_DUTY_BADGE] < 15 ?
        (uint8_t)v[PH_DUTY_BADGE] : agency < sizeof(units) ? units[agency] : 15;
    g_vis.duty = 1;
    int en = !peo_language_chinese();
    g_vis.duty_en = (uint8_t)en;
    const char *unit = g_vis.duty_badge < 15 ? bodycam_agencies[g_vis.duty_badge] : "LEO";
    const char *role = v[PH_DUTY_ROLE] == DUTY_ROLE_SWAT ? (en ? "SWAT" : "特警")
                                                          : (en ? "Patrol" : "巡警");
    if (g_vis.duty_officer_seq)
        peo_snprintf(g_vis.duty_unit, sizeof(g_vis.duty_unit), "%s %s #%u",
                     unit, role, (unsigned)g_vis.duty_officer_seq);
    else
        peo_snprintf(g_vis.duty_unit, sizeof(g_vis.duty_unit), "%s %s R%d",
                     unit, role, v[PH_DUTY_RANK]);
    peo_snprintf(g_vis.id_line, sizeof(g_vis.id_line), "%s  %s  R%d", unit,
                 v[PH_DUTY_ROLE] == DUTY_ROLE_SWAT ? "SWAT" : "PATROL", v[PH_DUTY_RANK]);

    static const char *const phase[][2] = {
        {"自动调度待命", "Auto dispatch"}, {"正在拦停", "Stopping"}, {"盘查中", "Stopped"},
        {"嫌疑人反抗", "Resisting"}, {"嫌疑人投降", "Surrendered"}, {"已上铐", "Cuffed"},
        {"押送中", "Escorting"}, {"押送至警车", "In cruiser"}, {"移交中", "Handover"}
    };
    unsigned step = (unsigned)v[PH_DUTY_FIELD];
    g_vis.duty_target[0] = 0;

    if (g_vis.duty_switching) {
        peo_snprintf(g_vis.duty_target, sizeof(g_vis.duty_target), "%s",
                     en ? "Switching Officer" : "切换执勤警员");
        peo_snprintf(g_vis.duty_status, sizeof(g_vis.duty_status), "%s",
                     en ? "Taking control" : "镜头接入中");
        peo_snprintf(g_vis.route_line, sizeof(g_vis.route_line), "SWITCHING");
        vr_set_duty_card(1, 1, en, g_vis.duty_unit, g_vis.duty_status, g_vis.duty_target);
        return;
    }

    if (step && step < sizeof(phase)/sizeof(*phase)) {
        peo_snprintf(g_vis.duty_status, sizeof(g_vis.duty_status), "%s", phase[step][en]);
        peo_snprintf(g_vis.route_line, sizeof(g_vis.route_line), "%s", phase[step][1]);
        vr_set_duty_card(1, 0, en, g_vis.duty_unit, g_vis.duty_status, g_vis.duty_target);
        return;
    }

    if (v[PH_DUTY_EVENT_ACTIVE]) {
        const char *dir = duty_bearing_text[v[PH_DUTY_EVENT_DIR] & 7][en];
        peo_snprintf(g_vis.duty_target, sizeof(g_vis.duty_target), "%s",
                     v[PH_DUTY_EVENT] == 4 ? peo_duty_crime(DUTY_CALLOUT_BASE + v[PH_CALLOUT_ID], en)
                                           : (en ? "Patrol Zone" : "巡逻区域"));
        peo_snprintf(g_vis.duty_status, sizeof(g_vis.duty_status), en ? "Scene %s %dm" : "前往 %s %d米",
                     dir, v[PH_DUTY_EVENT_M]);
        peo_snprintf(g_vis.route_line, sizeof(g_vis.route_line), "SCENE %dM", v[PH_DUTY_EVENT_M]);
        vr_set_duty_card(1, 0, en, g_vis.duty_unit, g_vis.duty_status, g_vis.duty_target);
        return;
    }

    peo_snprintf(g_vis.duty_status, sizeof(g_vis.duty_status), "%s", phase[0][en]);
    peo_snprintf(g_vis.route_line, sizeof(g_vis.route_line), "AVAILABLE");
    for (int i = 0; i < v[PH_DUTY_COUNT] && i < PEO_DUTY_MAX; ++i) {
        const int32_t *row = v + PH_DUTY_AT(i, 0);
        if (!v[PH_DUTY_SELECTED] || row[DUTY_TOKEN] != v[PH_DUTY_SELECTED]) continue;
        const char *dir = duty_bearing_text[row[DUTY_BEARING] & 7][en];
        const char *st_txt = row[DUTY_STATE] == DUTY_SEARCH ? (en ? "Search" : "搜捕") :
                             row[DUTY_STATE] == DUTY_INQUIRY ? (en ? "Check" : "核查") :
                             row[DUTY_STATE] == DUTY_CUSTODY ? (en ? "Custody" : "已控") :
                             row[DUTY_STATE] == DUTY_VISIBLE ? (en ? "Pursuit" : "追缉") :
                             (en ? "Dispatch" : "派单");
        peo_snprintf(g_vis.duty_target, sizeof(g_vis.duty_target), "%s",
                     peo_duty_crime(row[DUTY_KIND], en));
        peo_snprintf(g_vis.duty_status, sizeof(g_vis.duty_status),
                     en ? "%s %s %dm" : "%s %s %d米", st_txt, dir, row[DUTY_METERS]);
        peo_snprintf(g_vis.route_line, sizeof(g_vis.route_line), "%s %dM", st_txt, row[DUTY_METERS]);
        break;
    }
    vr_set_duty_card(1, 0, en, g_vis.duty_unit, g_vis.duty_status, g_vis.duty_target);
}
