/* Read-only catalogue, field notebook and duty log. All state changes
 * still go through the resident, including checks for provisional cases. */
#pragma once
#include "peo_evidence.h"

#include "duty_panel_hints.h"

static const char *scene_hint(void) {
    return duty_scene_hint(duty_view.callout, get(PH_CALLOUT_STAGE), phone_english());
}

static void draw_callout_status(void) {
    int en = phone_english(), id = duty_view.callout;
    unsigned stage = (unsigned)get(PH_CALLOUT_STAGE);
    if (!id || stage < 2 || stage > 4) {
        phone_text(TXT_RADIO, duty_view.mask ? local_text("随机警情 · 等候警情", "Callouts · Awaiting calls") :
                                                local_text("随机警情 · 已关闭", "Callouts · Off"));
        return;
    }
    int scene = peo_callouts[id].family == CO_CRASH || peo_callouts[id].family == CO_SHOOTOUT;
    const char *status = stage == 4 ? local_text("清场中", "Clearing scene") :
                         stage == 3 ? local_text("已立案", "Case opened") :
                         scene ? local_text("现场处置", "Active scene") : local_text("待核实", "Unconfirmed");
    char line[128];
    snprintf(line, sizeof line, "%s · %s", peo_callouts[id].name[en], status);
    phone_text(TXT_RADIO, line);
}

static const struct CalloutCategory {
    int event, slot;
    const char *name[2];
} categories[] = {
    [CO_VEHICLE] = {EV_CALLOUT_VEHICLE, TXT_STARS, {"车辆", "Vehicle"}},
    [CO_FOOT] = {EV_CALLOUT_FOOT, TXT_GUARD, {"徒步", "On foot"}},
    [CO_CRASH] = {EV_CALLOUT_CRASH, TXT_MODE, {"事故", "Collision"}},
    [CO_SHOOTOUT] = {EV_CALLOUT_SHOOTOUT, TXT_RADIO, {"交火", "Shootout"}},
};
#define CATEGORY_COUNT (sizeof categories / sizeof categories[0])

static void draw_callouts(void) {
    if (!duty_view.catalogue) duty_view.catalogue = duty_view.callout ? duty_view.callout : 1;
    int id = duty_view.catalogue, en = phone_english();
    const PeoCalloutDef *record = &peo_callouts[id];
    char line[96];
    snprintf(line, sizeof line, "%02d / %d   ·   %s%s", id, CO_COUNT - 1, categories[record->family].name[en],
             record->risk ? local_text(" · 高风险", " · High risk") : "");
    phone_text(TXT_REVIEW, line);
    phone_text(TXT_CRIME, record->name[en]);
    phone_text(TXT_WAVES, duty_scene_hint(id, 0, en));
    phone_text(TXT_STATS, duty_view.mask ? local_text("关闭全部随机警情", "Turn all callouts off")
                                       : local_text("开启全部随机警情", "Turn all callouts on"));
    for (unsigned i = 0; i < CATEGORY_COUNT; ++i) {
        snprintf(line, sizeof line, "%s   ·   %s", categories[i].name[en],
                 duty_view.mask & (1 << i) ? local_text("已开启", "On") : local_text("已关闭", "Off"));
        phone_text(categories[i].slot, line);
    }
}

static void callout_event(int key, int delta) {
    if (key == EV_CALLOUT_BROWSE) {
        int n = CO_COUNT - 1;
        duty_view.catalogue = (duty_view.catalogue - 1 + n + delta) % n + 1;
    } else if (key == EV_CALLOUT_SWITCH) {
        submit(PH_CALLOUT_MASK, duty_view.mask ? 0 : (1 << CATEGORY_COUNT) - 1);
    } else {
        for (unsigned i = 0; i < CATEGORY_COUNT; ++i)
            if (categories[i].event == key) {
                submit(PH_CALLOUT_MASK, duty_view.mask ^ (1 << i));
                break;
            }
    }
}

static const char *verdict(unsigned result) {
    static const char *const entries[][2] = {
        {"未裁决", "No ruling"}, {"通过", "Upheld"}, {"部分撤销", "Partly dismissed"}, {"驳回", "Dismissed"}
    };
    return entries[result < sizeof entries / sizeof entries[0] ? result : 0][phone_english()];
}

static int log_count(void) {
    unsigned count = (unsigned)get(PH_DUTY_HISTORY_COUNT);
    return count <= PEO_DUTY_HISTORY_MAX ? (int)count : 0;
}

static void draw_log(void) {
    static const char *const outcomes[][2] = {
        {"—", "—"}, {"警局收押", "Booked"}, {"警员接管", "Officer handover"},
        {"巡逻完成", "Patrol complete"}, {"警告放行", "Warning"}, {"处罚放行", "Ticket issued"},
        {"放行", "Released"}, {"协助处置", "Assisted"}, {"中断", "Interrupted"}, {"现场处置", "Scene secured"}, {"现场自行结束", "Cleared before arrival"}
    };
    int count = log_count(), en = phone_english();
    if (duty_view.log >= count) duty_view.log = 0;
    int i = duty_view.log;
    phone_text(TXT_REVIEW, local_text("执勤记录", "Duty log"));
    if (!count) {
        phone_text(TXT_CRIME, local_text("暂无记录", "No records"));
        phone_text(TXT_WAVES, "—");
        phone_text(TXT_GUARD, "—");
        phone_text(TXT_STATS, " ");
        return;
    }
    unsigned result = (unsigned)get(PH_DUTY_LOG(i, DUTY_LOG_OUTCOME));
    int xp = get(PH_DUTY_LOG(i, DUTY_LOG_XP));
    char line[96];
    phone_text(TXT_CRIME, result == 3 ? local_text("巡逻任务", "Patrol") :
                            peo_duty_crime((unsigned)get(PH_DUTY_LOG(i, DUTY_LOG_KIND)), en));
    snprintf(line, sizeof line, "%s  ·  %+d XP",
             outcomes[result < sizeof outcomes / sizeof outcomes[0] ? result : 0][en], xp);
    phone_text(TXT_WAVES, line);
    snprintf(line, sizeof line, "‹  %d / %d  ›", i + 1, count);
    phone_text(TXT_GUARD, line);
    snprintf(line, sizeof line, local_text("裁决 · %s", "Ruling · %s"), verdict(get(PH_DUTY_LOG(i, DUTY_LOG_VERDICT))));
    phone_text(TXT_STATS, line);
}

static const struct CheckAction {
    int event, field, flag;
    const char *name[2];
} checks[] = {
    {EV_DUTY_ID, PH_DUTY_ID, DE_ID, {"身份", "ID"}},
    {EV_DUTY_LICENSE, PH_DUTY_LICENSE, DE_LICENSE, {"驾照", "License"}},
    {EV_DUTY_PLATE, PH_DUTY_PLATE, DE_PLATE, {"车牌", "Plate"}},
    {EV_DUTY_BREATH, PH_DUTY_BREATH, DE_BREATH, {"酒测", "Breath"}},
    {EV_DUTY_DRUG, PH_DUTY_DRUG, DE_DRUG, {"毒检", "Drug"}},
    {EV_DUTY_SEARCH, PH_DUTY_SEARCH, DE_SEARCH, {"搜查", "Search"}},
};
#define CHECK_COUNT (sizeof checks / sizeof checks[0])

/* Keep long combinations legible without clipping a multibyte label. */
static void findings(int slot, const char *title, int flags) {
    static const struct Finding { int flag; const char *name[2]; } kinds[] = {
        {DE_CASE, {"在案", "Case"}}, {DE_WARRANT, {"在逃", "Warrant"}}, {DE_NO_LICENSE, {"无照", "Unlicensed"}},
        {DE_STOLEN, {"失窃车", "Stolen car"}}, {DE_DUI, {"酒驾", "DUI"}}, {DE_DRUG_DRIVING, {"毒驾", "Drug driving"}},
        {DE_CONTRABAND, {"违禁品", "Contraband"}}, {DE_FLIGHT, {"拒捕", "Flight"}}, {DE_TRAFFIC, {"违章", "Traffic"}},
        {DE_DISORDER, {"扰序", "Disorder"}}, {DE_WEAPON, {"持械", "Weapon"}},
        {DE_TAKING, {"财物失窃", "Theft"}}, {DE_EXCHANGE, {"双方接触", "Contact"}},
    };
    char line[128];
    int count = 0;
    int n = snprintf(line, sizeof line, "%s", title);
    for (unsigned i = 0; i < sizeof kinds / sizeof kinds[0]; ++i)
        if (flags & kinds[i].flag && ++count <= 3)
            n += snprintf(line + n, sizeof line - n, " · %s", kinds[i].name[phone_english()]);
    if (!count) snprintf(line + n, sizeof line - n, " · —");
    else if (count > 3) snprintf(line + n, sizeof line - n, "  +%d", count - 3);
    phone_text(slot, line);
}

static void draw_checks(void) {
    int row = duty_row(duty_view.token);
    if (row < 0 || duty_view.token != duty_view.selected) {
        phone_text(TXT_REVIEW, local_text("盘查与处置", "Checks"));
        phone_text(TXT_CRIME, local_text("此案已结束或变更", "Case closed or changed"));
        phone_text(TXT_WAVES, local_text("请返回警情处置", "Return to Cases"));
        phone_text(TXT_GUARD, "—");
        phone_text(TXT_MODE, "—");
        phone_text(TXT_RADIO, "—");
        phone_text(TXT_STATS, " ");
        return;
    }
    int mask = duty_view.checks, en = phone_english(), done = 0;
    char line[128] = {0};
    int n = 0;
    for (unsigned i = 0; i < CHECK_COUNT; ++i) {
        if (!(mask & checks[i].flag)) continue;
        n += snprintf(line + n, sizeof line - n, "%s%s", done++ ? " · " : "", checks[i].name[en]);
    }
    phone_text(TXT_WAVES, done ? line : local_text("尚未盘查", "No checks yet"));
    snprintf(line, sizeof line, local_text("已查 %d 项 · 紧张度 %d / 100", "%d checks · Stress %d / 100"),
             done, get(PH_DUTY_PROFILE));
    phone_text(TXT_REVIEW, line);
    phone_text(TXT_CRIME, peo_duty_crime(get(PH_DUTY_AT(row, DUTY_KIND)), en));
    findings(TXT_GUARD, local_text("已核实", "Verified"), get(PH_DUTY_FACTS));
    findings(TXT_MODE, local_text("证据", "Evidence"), duty_view.evidence);
    findings(TXT_RADIO, local_text("指控", "Charges"), get(PH_DUTY_CHARGES));
    const char *next = mask & DE_ARRESTABLE ? local_text("已有刑事证据 · 返回警情处置拘捕", "Evidence for arrest · Return to Cases") :
                       mask & DE_UNRESOLVED ? local_text("关键证据未核验 · 放行将被驳回", "Missing evidence · Release will be rejected") :
                       mask & DE_TICKETED ? local_text("已开罚单 · 核查完成后放行", "Ticket issued · Release when done") :
                       mask & DE_CITABLE ? local_text("可开罚单或警告放行", "Ticket or warn and release") :
                       !(mask & DE_ID) ? local_text("请先核查身份", "Check ID first") :
                       local_text("继续盘查或放行", "Continue checks or release");
    phone_text(TXT_STATS, next);
}

static void checks_event(int key) {
    int field = key == EV_DUTY_TICKET ? PH_DUTY_TICKET : key == EV_DUTY_WARN ? PH_DUTY_WARN :
                key == EV_DUTY_RELEASE ? PH_DUTY_RELEASE : -1;
    for (unsigned i = 0; i < CHECK_COUNT; ++i)
        if (key == checks[i].event) field = checks[i].field;
    if (field < 0) return;
    int token = duty_view.token, row = duty_row(token);
    if (!duty_view.active || row < 0 || token != duty_view.selected ||
        duty_view.phase != get(PH_DUTY_FIELD) || duty_view.checks != get(PH_DUTY_TESTS) ||
        duty_view.evidence != get(PH_DUTY_EVIDENCE)) {
        message(local_text("状态已变化，请重试", "Status changed, retry"));
        return;
    }
    int state = get(PH_DUTY_AT(row, DUTY_STATE));
    if (state != DUTY_VISIBLE && state != DUTY_INQUIRY && duty_view.phase == DUTY_F_IDLE)
        message(local_text("请先找到嫌疑人", "Find the suspect first"));
    else if (field == PH_DUTY_LICENSE && !(duty_view.checks & DE_DRIVER))
        message(local_text("仅适用于驾驶员", "Drivers only"));
    else if ((field == PH_DUTY_TICKET || field == PH_DUTY_WARN) && !(duty_view.checks & DE_CITABLE))
        message(local_text("尚不符合处罚条件", "Not eligible for citation"));
    else submit(field, token);
}
