/* The resident owns all assignments. Only the pre-shift role choice and
 * the browsing cursor are local. Recheck what was shown after polling. */
#pragma once
#include "duty_crime.h"
#include "peo_callout.h"
#include "peo_duty_account.h"

static struct DutyView {
    uint64_t session;
    int active, selected, shift_key;
    int post, pinned, swat, car, buddy, phase;
    int agency, uniform, dress;
    int offer, event, patrol;
    int mask, callout, catalogue, log, checks, evidence;
    int token; /* 0 = no row, -1 = explicit browse needed after a stale view */
} duty_view;

static int duty_count(void) {
    unsigned count = (unsigned)get(PH_DUTY_COUNT);
    return count <= PEO_DUTY_MAX ? (int)count : 0;
}

static int duty_row(int token) {
    if (token > 0)
        for (int i = 0, n = duty_count(); i < n; ++i)
            if (get(PH_DUTY_AT(i, DUTY_TOKEN)) == token) return i;
    return -1;
}

static const char *duty_blocked(void) {
    switch (get(PH_DUTY_REASON)) {
        case DUTY_OK: return local_text("已到警局 · 选择警种后上岗", "At station · Choose a role to sign in");
        case DUTY_WANTED: return local_text("通缉期间无法上岗", "Wanted by police");
        case DUTY_GANG: return local_text("帮派行动尚未结束", "Gang operation active");
        case DUTY_CALL: return local_text("请先结束通话", "End the call first");
        case DUTY_PLAYER_CASE: return local_text("本人案件尚未结案", "You have an open case");
        case DUTY_STATION: return local_text("请到警局 30 米内上岗", "Sign in within 30 m of a station");
        case DUTY_SUSPENDED: return local_text("停职中 · 详见执勤报告", "Suspended · Check your report");
        default: return local_text("暂时无法上岗", "Duty unavailable");
    }
}

static int can_relieve(void) {
    int phase = review.before.value[PH_DUTY_FIELD];
    return review.session && review.action == PH_DUTY_SET && review.before.value[PH_DUTY_SELECTED] > 0 &&
           phase >= DUTY_F_CUFFED && phase <= DUTY_F_IN_CAR;
}

#include "desk.h"

static const char *direction(unsigned dir) {
    return dir < 8 ? duty_bearing_text[dir][phone_english()] : "—";
}

static const char *patrol_title(void) {
    switch (duty_view.event) {
        case 1: return local_text("到达巡逻点", "Reach patrol point");
        case 2: return local_text("下车徒步巡逻 8 秒", "On foot · 8 s");
        case 3: return local_text("停车观察 · 停稳 15 秒", "Stay still · 15 s");
        case 4: return duty_view.callout ? peo_callouts[duty_view.callout].name[phone_english()] : NULL;
        default: return NULL;
    }
}

static void draw_patrol(void) {
    char line[96];
    phone_text(TXT_CRIME, patrol_title());
    const char *target = duty_view.event == 4 ? local_text("现场", "Scene") : local_text("目标 22 米内", "Within 22 m");
    snprintf(line, sizeof line, local_text("%s · %s  %d 米", "%s · %s  %d m"),
             target, direction(get(PH_DUTY_EVENT_DIR)), get(PH_DUTY_EVENT_M));
    phone_text(TXT_WAVES, line);
}

static void draw_case(int row) {
    static const char *const stars[] = {"—", "★", "★★", "★★★", "★★★★", "★★★★★"};
    unsigned k = (unsigned)get(PH_DUTY_AT(row, DUTY_KIND));
    unsigned level = (unsigned)get(PH_DUTY_AT(row, DUTY_STARS));
    unsigned state = (unsigned)get(PH_DUTY_AT(row, DUTY_STATE));
    int primary = get(PH_DUTY_AT(row, DUTY_TOKEN)) == duty_view.selected;
    char line[128];
    snprintf(line, sizeof line, "%s%s%s%s", primary ? local_text("主案 · ", "Primary · ") : "",
             peo_duty_crime(k, phone_english()), (level && level <= 5) ? "  " : "",
             (level && level <= 5) ? stars[level] : "");
    phone_text(TXT_CRIME, line);
    snprintf(line, sizeof line, local_text("%s · %s  %d 米", "%s · %s  %d m"),
             state == DUTY_INQUIRY ? local_text("待核实", "Unconfirmed") : duty_state_text[state <= DUTY_CUSTODY ? state : 0][phone_english()],
             direction(get(PH_DUTY_AT(row, DUTY_BEARING))), get(PH_DUTY_AT(row, DUTY_METERS)));
    phone_text(TXT_WAVES, line);
    if (primary && state == DUTY_SEARCH) {
        snprintf(line, sizeof line, local_text("距上次目击 %d 秒 · 前往最后目击点搜索", "Last sighting %d s ago · Search the area"), get(PH_DUTY_AGE));
        phone_text(page == CASES ? TXT_RADIO : TXT_STATS, line);
    } else if (primary && !duty_view.phase && (state == DUTY_INQUIRY || state == DUTY_VISIBLE) &&
               k > DUTY_CALLOUT_BASE && k < DUTY_CALLOUT_BASE + CO_COUNT) {
        phone_text(page == CASES ? TXT_RADIO : TXT_STATS,
                   duty_subject_hint(k - DUTY_CALLOUT_BASE, get(PH_DUTY_FACTS), phone_english()));
    }
}

static const char *role_name(void) {
    return duty_view.swat ? local_text("特警", "SWAT") : local_text("巡警", "Patrol");
}

static void duty_changed(void) {
    message(local_text("状态已变化，请重试", "Status changed, retry"));
}

#include "shift_setup.h"

static void draw_shift(void) {
    char line[128];
    draw_callout_status();
    phone_text(TXT_STATS, !duty_view.active ? local_text("选择最近警局可切换地图标记", "Select Station to toggle its map marker") :
               duty_view.event == 4 ? scene_hint() :
               duty_view.offer ? local_text("选择接受或拒绝派单", "Accept or decline this call") :
               duty_view.patrol ? local_text("前往地图标记点", "Proceed to the map marker") :
               duty_view.selected ? local_text("打开警情处置以盘查或拘捕", "Open Cases to investigate or arrest") :
               local_text("等待调度或浏览警情", "Await dispatch or browse cases"));
    const char *station = peo_duty_station_name(duty_view.post, phone_english());
    const char *pin = duty_view.pinned ? local_text("取消标记", "Unmark") : local_text("标记", "Mark");
    snprintf(line, sizeof line, local_text("%s · %s  %s %d 米", "%s · %s  %s %d m"), pin, station,
             direction(get(PH_DUTY_POST_DIR)), get(PH_DUTY_POST_M));
    phone_text(TXT_MODE, duty_view.post ? line : "—");
    snprintf(line, sizeof line, "‹  %s  ›", role_name());
    phone_text(TXT_GUARD, duty_view.active ? role_name() : line);
    if (duty_view.active)
        snprintf(line, sizeof line, local_text("%s · %s · 按 × 下班", "%s · %s · × End shift"),
                 agency_code(), dress_status());
    phone_text(TXT_STARS, duty_view.active ? line : duty_view.dress >= 4 ? dress_status() :
               local_text("未执勤 · 按 × 上岗", "Off duty · × Start shift"));
    if (!duty_view.active) {
        snprintf(line, sizeof line, local_text("警局签到 · %s · %s", "Sign in · %s · %s"), agency_code(), uniform_name());
        phone_text(TXT_REVIEW, line);
        phone_text(TXT_CRIME, station);
        phone_text(TXT_WAVES, duty_view.dress >= 4 ?
                   local_text("服装恢复后可再次上岗", "Wait for restoration before signing in") : duty_blocked());
    } else if (duty_view.offer) {
        snprintf(line, sizeof line, local_text("接警倒计时 · %d 秒", "Dispatch · %d s left"), get(PH_DUTY_SECONDS));
        phone_text(TXT_REVIEW, line);
        if (patrol_title()) draw_patrol();
        else draw_case(duty_row(duty_view.offer));
    } else if (duty_view.patrol && patrol_title()) {
        phone_text(TXT_REVIEW, local_text("任务进行中 · 警情处置可退出", "On assignment · Leave in Cases"));
        draw_patrol();
    } else if (duty_row(duty_view.selected) >= 0) {
        phone_text(TXT_REVIEW, local_text("执勤中 · 打开警情处置", "On duty · Open Cases"));
        draw_case(duty_row(duty_view.selected));
    } else {
        phone_text(TXT_REVIEW, local_text("正在执勤 · 调度台", "On duty · Dispatch"));
        snprintf(line, sizeof line, local_text("%d 起警情", "Active cases · %d"), duty_count());
        phone_text(TXT_CRIME, duty_count() ? line : local_text("暂无警情", "No active cases"));
        phone_text(TXT_WAVES, duty_count() ? local_text("可手动选择主案", "Open Cases to take a call")
                                            : local_text("等待新派单", "Waiting for dispatch"));
    }
}

static const char *field_status(int state) {
    if (duty_view.token != duty_view.selected) return local_text("选择主案后可执法", "Select a primary case first");
    switch (duty_view.phase) {
        case DUTY_F_STOPPING: return local_text("正在拦停嫌疑人", "Stop in progress");
        case DUTY_F_STOPPED: return local_text("已拦停 · 打开盘查与处置", "Stopped · Open Checks");
        case DUTY_F_RESIST: return local_text("嫌疑人正在反抗", "Suspect resisting");
        case DUTY_F_HANDS_UP: return state == DUTY_INQUIRY ? local_text("已举手 · 请先核实案情", "Hands up · Investigate before cuffing") :
                                     local_text("已举手投降 · 2.25 米内上铐", "Surrendered · Cuff within 2.25 m");
        case DUTY_F_CUFFED: return local_text("已上铐 · 可押送或移交", "Cuffed · Escort or hand over");
        case DUTY_F_FOLLOW: return local_text("步行押送中 · 驾驶警车并停稳等候", "Escorting · Wait in a parked police car");
        case DUTY_F_IN_CAR: return local_text("嫌疑人已上车 · 前往警局", "Suspect in car · Go to a station");
        case DUTY_F_TRANSFER: return local_text("正在移交嫌疑人", "Handing over suspect");
        default: return state == DUTY_INQUIRY ? local_text("先拦停并盘查，核实后再处置", "Stop and investigate the report") :
                        state == DUTY_VISIBLE ? local_text("35 米内拦停 · 15 米内命令投降", "Stop within 35 m · Surrender within 15 m")
                                              : local_text("请先找到嫌疑人", "Find the suspect first");
    }
}

static void draw_cases(void) {
    int count = duty_view.active ? duty_count() : 0;
    int patrol = duty_view.patrol && patrol_title();
    /* A live patrol has its own row. Leaving it must never release a
     * different case, even when a new report arrives at the same instant. */
    if (!duty_view.token && !patrol && count)
        duty_view.token = duty_view.selected ? duty_view.selected : get(PH_DUTY_AT(0, DUTY_TOKEN));
    int row = duty_row(duty_view.token);
    if (row < 0 && duty_view.token > 0) duty_view.token = -1;
    char line[80];
    if (duty_view.token < 0) snprintf(line, sizeof line, "‹  — / %d  ›", count + patrol);
    else snprintf(line, sizeof line, "‹  %d / %d  ›", row + 1 + patrol, count + patrol);
    phone_text(TXT_GUARD, count + patrol ? line : "—");
    phone_text(TXT_RADIO, local_text("退出关注后，警方继续办案。", "Police continue after you leave the case."));
    if (!duty_view.token && patrol) {
        draw_patrol();
        phone_text(TXT_MODE, duty_view.event == 4 ? local_text("现场处置", "On scene") : local_text("正在巡逻", "On patrol"));
        phone_text(TXT_RADIO, duty_view.event == 4 ? scene_hint() : local_text("前往地图标记点", "Proceed to the map marker"));
        phone_text(TXT_STATS, duty_view.event == 4 ?
                   local_text("退出关注后，警方继续处置。", "Police continue after you leave.") :
                   local_text("退出关注可结束巡逻", "Leave case to end patrol"));
    } else if (row < 0) {
        phone_text(TXT_CRIME, !duty_view.active ? local_text("未执勤", "Off duty") :
                   count ? local_text("警情已变化", "Case changed") : local_text("暂无警情", "No active cases"));
        phone_text(TXT_WAVES, !duty_view.active ? duty_blocked() :
                   count ? local_text("请重新浏览警情", "Browse cases again") : local_text("等待新警情", "Awaiting reports"));
        phone_text(TXT_MODE, local_text("警情处置", "Cases"));
        phone_text(TXT_STATS, local_text("选择主案后可执法", "Select a primary case first"));
    } else {
        draw_case(row);
        unsigned help = (unsigned)get(PH_DUTY_AT(row, DUTY_SUPPORT));
        int state = get(PH_DUTY_AT(row, DUTY_STATE));
        phone_text(TXT_MODE, state == DUTY_INQUIRY ? local_text("调查中 · 尚未立案", "Inquiry · No charges yet") :
                   duty_support_text[help <= DUTY_INITIAL ? help : 0][phone_english()]);
        phone_text(TXT_STATS, field_status(state));
    }
}

static void draw_unit(void) {
    static const char *const identities[][2] = {
        {"身份未确认", "Unverified"}, {"便衣执勤", "Plainclothes"},
        {"警员模型", "Officer model"}, {"原生识别为警员", "Recognized by game"}
    };
    static const char *const cars[][2] = {
        {"请在室外停稳后领车", "Stop outside to request a car"}, {"正在准备警车 · × 取消", "Preparing car · × Cancel"},
        {"警车已就绪", "Patrol car ready"}, {"正在归还警车", "Returning patrol car"}
    };
    static const char *const buddies[][2] = {
        {"请在室外停稳后呼叫", "Stop outside to request a partner"}, {"搭档正在赶来 · × 取消", "Partner en route · × Cancel"},
        {"搭档已就位", "Partner ready"}, {"搭档正在离队", "Partner leaving"}
    };
    int en = phone_english();
    char line[128];
    snprintf(line, sizeof line, "%s · %s", agency_code(), dress_status());
    phone_text(TXT_REVIEW, duty_view.active || duty_view.dress ? line : local_text("未执勤", "Off duty"));
    unsigned id = (unsigned)get(PH_DUTY_IDENTITY);
    snprintf(line, sizeof line, "%s · %s", role_name(), id == 1 && duty_view.dress == 2 ?
             local_text("主角身份", "Protagonist") : identities[id <= 3 ? id : 0][en]);
    phone_text(TXT_CRIME, duty_view.active ? line : local_text("请先上岗", "Sign in first"));
    snprintf(line, sizeof line, local_text("%s · %s  %d 米", "%s · %s  %d m"),
             peo_duty_station_name(duty_view.post, en), direction(get(PH_DUTY_POST_DIR)), get(PH_DUTY_POST_M));
    phone_text(TXT_WAVES, duty_view.post ? line : "—");
    phone_text(TXT_MODE, (unsigned)duty_view.car <= DUTY_UNIT_RETURNING ? cars[duty_view.car][en] : "—");
    phone_text(TXT_GUARD, (unsigned)duty_view.buddy <= DUTY_UNIT_RETURNING ? buddies[duty_view.buddy][en] : "—");
    phone_text(TXT_RADIO, local_text("警局领装 · 免费配枪", "Station equipment · Free"));
    phone_text(TXT_STARS, local_text("巡警 K17 · 特警 Duke 556 · 每班一次", "Patrol K17 · SWAT Duke 556 · Once per shift"));
    const PeoDutySupply *item = peo_duty_supply(get(PH_DUTY_ROLE));
    if (duty_view.active && item) {
        snprintf(line, sizeof line, local_text("购置 %s  $%d · 余额 $%d", "Buy %s  $%d · Funds $%d"),
                 item->name, item->price, get(PH_DUTY_PAY));
        phone_text(TXT_STATS, line);
    } else phone_text(TXT_STATS, local_text("购置装备 · 请先上岗", "Buy equipment · Sign in first"));
}

static void draw_equip(void) {
    int role = review.before.value[PH_DUTY_ROLE];
    const PeoDutySupply *item = peo_duty_supply(role);
    if (review.action == PH_DUTY_BUY && item) {
        char line[96];
        snprintf(line, sizeof line, "%s  ·  $%d", item->name, item->price);
        phone_text(TXT_CRIME, line);
        snprintf(line, sizeof line, local_text("余额 $%d · 确认入包后扣款", "Funds $%d · Pay on delivery"),
                 review.before.value[PH_DUTY_PAY]);
        phone_text(TXT_WAVES, line);
        snprintf(line, sizeof line, local_text("确认购买  $%d", "Confirm purchase  $%d"), item->price);
        phone_text(TXT_RADIO, line);
    } else {
        phone_text(TXT_CRIME, role == DUTY_ROLE_SWAT ? "Duke 556" : "K17");
        phone_text(TXT_WAVES, local_text("警局 30 米内步行领取", "Collect on foot within 30 m of a station"));
        phone_text(TXT_RADIO, local_text("确认领取", "Confirm pickup"));
    }
    phone_text(TXT_MODE, local_text("放入个人背包，下班后保留。", "Added to your inventory. You keep it after duty."));
    phone_text(TXT_GUARD, local_text("已持有这把枪时不会重复发放。", "No duplicate if you already own this weapon."));
    phone_text(TXT_STATS, local_text("15 秒内未确认或收起手机将取消。", "Close the phone or wait 15 seconds to cancel."));
}

static void request_equip(int buy) {
    int role = get(PH_DUTY_ROLE);
    const PeoDutySupply *item = peo_duty_supply(role);
    if (!duty_view.active) message(local_text("请先上岗", "Go on duty first"));
    else if (duty_view.shift_key < 2 || role != (duty_view.swat ? DUTY_ROLE_SWAT : DUTY_ROLE_PATROL) ||
             duty_view.post != get(PH_DUTY_POST)) message(local_text("状态已变化，请重试", "Status changed, retry"));
    else if (duty_view.selected || duty_view.patrol || get(PH_DUTY_FIELD) != DUTY_F_IDLE)
        message(local_text("请先结束当前任务", "Finish the current assignment first"));
    else if (!duty_view.post || (unsigned)get(PH_DUTY_POST_M) > 30)
        message(local_text("请步行到警局 30 米内", "Walk within 30 m of the station"));
    else if (buy && (!item || get(PH_DUTY_PAY) < item->price))
        message(local_text("执勤余额不足", "Insufficient duty funds"));
    else if (buy) ask(PH_DUTY_BUY, EQUIP, local_text("执勤账户 · 购置装备", "Duty funds · Purchase"));
    else ask(PH_DUTY_EQUIP, EQUIP, duty_view.swat ?
             local_text("特警 · 每班限领一次", "SWAT · Once per shift") :
             local_text("巡警 · 每班限领一次", "Patrol · Once per shift"));
}

static void draw_report(void) {
    static const char *const ranks[][2] = {
        {"—", "—"}, {"见习警员", "Cadet"}, {"一级警员", "Officer I"},
        {"二级警员", "Officer II"}, {"三级警员", "Officer III"},
        {"资深警员", "Senior Officer"}, {"警长助理", "Corporal"},
        {"警长", "Sergeant"}, {"警督", "Lieutenant"}, {"警监", "Captain"},
    };
    char line[96];
    phone_text(TXT_REVIEW, local_text("警员档案", "Officer record"));
    unsigned rank = (unsigned)get(PH_DUTY_RANK);
    if (rank >= sizeof ranks / sizeof ranks[0]) rank = 0;
    snprintf(line, sizeof line, "%s · %u / 9", ranks[rank][phone_english()], rank);
    phone_text(TXT_CRIME, rank ? line : "—");
    snprintf(line, sizeof line, local_text("经验 %d XP · 声誉 %d / 100", "%d XP · Reputation %d / 100"),
             get(PH_DUTY_XP), get(PH_DUTY_REP));
    phone_text(TXT_WAVES, line);
    snprintf(line, sizeof line, "%d", get(PH_DUTY_TAKEN));
    phone_text(TXT_STARS, line);
    snprintf(line, sizeof line, "%d", get(PH_DUTY_BOOKED));
    phone_text(TXT_GUARD, line);
    snprintf(line, sizeof line, "%d", get(PH_DUTY_RESOLVED));
    phone_text(TXT_RADIO, line);
    snprintf(line, sizeof line, "$%d", get(PH_DUTY_PAY));
    phone_text(TXT_MODE, line);
    int seconds = get(PH_DUTY_SUSPEND);
    snprintf(line, sizeof line, local_text("停职剩余 %d 秒", "Suspension · %d s left"), seconds);
    phone_text(TXT_STATS, seconds > 0 ? line : local_text("执勤资格正常", "In good standing"));
}

static void draw_duty(void) {
    uint64_t session = peo_client_session();
    if (duty_view.session && duty_view.session != session) {
        duty_view = (struct DutyView){0};
        if (page == CASES) duty_view.token = -1;
    }
    duty_view.session = session;
    duty_view.active = get(PH_DUTY_ACTIVE);
    duty_view.shift_key = get(PH_DUTY_KEY);
    duty_view.selected = get(PH_DUTY_SELECTED);
    duty_view.post = get(PH_DUTY_POST);
    duty_view.pinned = get(PH_DUTY_PINNED);
    duty_view.agency = get(PH_DUTY_AGENCY);
    duty_view.uniform = get(PH_DUTY_UNIFORM);
    duty_view.dress = get(PH_DUTY_DRESS);
    duty_view.car = get(PH_DUTY_CAR);
    duty_view.buddy = get(PH_DUTY_BUDDY);
    duty_view.phase = get(PH_DUTY_FIELD);
    duty_view.checks = get(PH_DUTY_TESTS);
    duty_view.evidence = get(PH_DUTY_EVIDENCE);
    duty_view.mask = get(PH_CALLOUT_MASK);
    unsigned id = (unsigned)get(PH_CALLOUT_ID);
    duty_view.callout = id < CO_COUNT ? (int)id : 0;
    duty_view.event = get(PH_DUTY_EVENT);
    duty_view.patrol = get(PH_DUTY_EVENT_ACTIVE);
    duty_view.offer = get(PH_DUTY_OFFER);
    if (get(PH_DUTY_SECONDS) <= 0 || (!patrol_title() && duty_row(duty_view.offer) < 0)) duty_view.offer = 0;
    if (duty_view.active) duty_view.swat = get(PH_DUTY_ROLE) == DUTY_ROLE_SWAT;
    if ((page != CASES && page != CHECKS) || !duty_view.active) duty_view.token = 0;
    switch (page) {
        case DUTY: draw_shift(); break;
        case SHIFT_SETUP: draw_setup(); break;
        case CASES: draw_cases(); break;
        case UNIT: draw_unit(); break;
        case REPORT: draw_report(); break;
        case CHECKS: draw_checks(); break;
        case CALLOUTS: draw_callouts(); break;
        case HISTORY: draw_log(); break;
    }
}

static void shift_event(int key) {
    switch (key) {
        case EV_DUTY_INSPECT:
            if (duty_view.active && !duty_view.selected && !duty_view.patrol && duty_view.shift_key >= 2)
                submit(PH_DUTY_INSPECT, duty_view.shift_key);
            break;
        case EV_DUTY_PIN:
            if (!duty_view.post || duty_view.post != get(PH_DUTY_POST) ||
                duty_view.pinned != get(PH_DUTY_PINNED) || duty_view.shift_key < 2) duty_changed();
            else submit(PH_DUTY_PIN, duty_view.shift_key);
            break;
        case EV_DUTY_ROLE:
            if (duty_view.active) message(local_text("下班后可更换警种", "End shift to change role"));
            else duty_view.swat = !duty_view.swat;
            break;
        case EV_DUTY_SET:
            if (!duty_view.active && (!same_setup() || duty_view.dress != get(PH_DUTY_DRESS))) duty_changed();
            else if (!duty_view.active && duty_view.dress >= 4) message(dress_status());
            else if (!duty_view.active && get(PH_DUTY_REASON) != DUTY_OK) message(duty_blocked());
            else if (duty_view.shift_key < 2 || (duty_view.shift_key & 1) == duty_view.active) duty_changed();
            else if (!duty_view.active) submit(duty_view.swat ? PH_DUTY_SWAT : PH_DUTY_SET, duty_view.shift_key);
            else if (duty_view.phase != get(PH_DUTY_FIELD)) duty_changed();
            else if (duty_view.phase == DUTY_F_TRANSFER) message(local_text("请等待移交完成", "Handover in progress"));
            else ask(PH_DUTY_SET, END_SHIFT, duty_view.phase >= DUTY_F_CUFFED ?
                     local_text("嫌疑人已上铐。~n~可先移交，或解除控制后下班。", "Suspect in custody.~n~Choose handover or release.") :
                     local_text("确认结束本次执勤？~n~将归还警车并遣返搭档。", "End this shift?~n~Your car and partner will be released."));
            break;
        case EV_DUTY_ACCEPT:
        case EV_DUTY_DECLINE:
            if (!duty_view.active || !duty_view.offer || duty_view.offer != get(PH_DUTY_OFFER) ||
                duty_view.event != get(PH_DUTY_EVENT) || get(PH_DUTY_SECONDS) <= 0 ||
                (duty_view.event == 4 && duty_view.callout != get(PH_CALLOUT_ID)) ||
                (!patrol_title() && duty_row(duty_view.offer) < 0))
                message(local_text("暂无有效派单", "No current offer"));
            else submit(key == EV_DUTY_ACCEPT ? PH_DUTY_ACCEPT : PH_DUTY_DECLINE, duty_view.offer);
            break;
    }
}

static int field_command(int key) {
    switch (key) {
        case EV_DUTY_STOP: return PH_DUTY_STOP;
        case EV_DUTY_SURRENDER: return PH_DUTY_SURRENDER;
        case EV_DUTY_CUFF: return PH_DUTY_CUFF;
        case EV_DUTY_ESCORT: return PH_DUTY_ESCORT;
        case EV_DUTY_HANDOVER: return PH_DUTY_HANDOVER;
        default: return -1;
    }
}

static void case_event(int key, int delta) {
    int field = field_command(key);
    if (key != EV_DUTY_BROWSE && key != EV_DUTY_FOCUS && key != EV_DUTY_BACKUP &&
        key != EV_DUTY_LEAVE && key != EV_DUTY_CHECKS && field < 0) return;
    if (!duty_view.active) { message(local_text("请先上岗", "Go on duty first")); return; }
    int token = duty_view.token, row = duty_row(token);
    int patrol = duty_view.patrol && patrol_title(), count = duty_count() + patrol;
    if (key == EV_DUTY_BROWSE && count) {
        int current = row >= 0 ? row + patrol : !token && patrol ? 0 : -1;
        int next = current < 0 ? (delta > 0 ? 0 : count - 1) : (current + count + delta) % count;
        duty_view.token = next < patrol ? 0 : get(PH_DUTY_AT(next - patrol, DUTY_TOKEN));
        return;
    }
    if (key == EV_DUTY_LEAVE && !token && patrol) {
        submit(PH_DUTY_LEAVE, duty_view.patrol);
        return;
    }
    if (row < 0) { message(local_text("请先浏览警情", "Browse a case first")); return; }
    int state = get(PH_DUTY_AT(row, DUTY_STATE));
    if (key == EV_DUTY_FOCUS) {
        if (token == duty_view.selected) message(local_text("已是主案", "Already primary"));
        else if (state != DUTY_VISIBLE && state != DUTY_SEARCH && state != DUTY_INQUIRY)
            message(local_text("当前不可接案", "Case unavailable"));
        else submit(PH_DUTY_FOCUS, token);
    } else if (token != duty_view.selected) {
        message(local_text("请先选择主案", "Select the primary case"));
    } else if (key == EV_DUTY_LEAVE) {
        submit(PH_DUTY_LEAVE, token);
    } else if (key == EV_DUTY_CHECKS) {
        phone_page(CHECKS);
    } else if (field >= 0 && duty_view.phase != get(PH_DUTY_FIELD)) {
        duty_changed();
    } else if (field == PH_DUTY_CUFF && state == DUTY_INQUIRY) {
        message(local_text("请先核实案情", "Investigate first"));
    } else if (state == DUTY_VISIBLE || (field >= 0 && (state == DUTY_INQUIRY || duty_view.phase != DUTY_F_IDLE))) {
        submit(field >= 0 ? field : PH_DUTY_BACKUP, token);
    } else if (state == DUTY_INQUIRY) {
        message(local_text("待核实警情不能呼援", "Unconfirmed report"));
    } else {
        message(local_text("请先找到嫌疑人", "Find the suspect first"));
    }
}

static void duty_event(int key, int delta) {
    if (page == DUTY) {
        if (key == EV_DUTY_BACK) { phone_page(HOME); return; }
        if (key == EV_DUTY_SETUP) { phone_page(SHIFT_SETUP); return; }
        if (key == EV_DUTY_CASES) { phone_page(CASES); return; }
        if (key == EV_DUTY_UNIT) { phone_page(UNIT); return; }
        if (key == EV_DUTY_REPORT) { phone_page(REPORT); return; }
        if (key == EV_DUTY_CALLOUTS) { phone_page(CALLOUTS); return; }
    }
    if (page == REPORT && key == EV_DUTY_HISTORY) { duty_view.log = 0; phone_page(HISTORY); return; }
    if (page == CHECKS && key == EV_CHECKS_BACK) { phone_page(CASES); return; }
    if (page == HISTORY && key == EV_LOG_BACK) { phone_page(REPORT); return; }
    if ((page == SHIFT_SETUP && key == EV_SETUP_BACK) ||
        (page == CASES && key == EV_CASES_BACK) || (page == UNIT && key == EV_UNIT_BACK) ||
        (page == CALLOUTS && key == EV_CALLOUT_BACK) ||
        (page == REPORT && key == EV_REPORT_BACK)) { phone_page(DUTY); return; }
    if (peo_client_waiting()) return;
    peo_client_poll();
    if (!peo_client_online()) return;
    if (duty_view.session != peo_client_session()) { duty_changed(); return; }
    if (page == CALLOUTS) {
        if (duty_view.mask != get(PH_CALLOUT_MASK)) duty_changed();
        else callout_event(key, delta);
        return;
    }
    if (page == HISTORY && key == EV_LOG_BROWSE) {
        int count = log_count();
        if (count) duty_view.log = (duty_view.log + count + delta) % count;
        return;
    }
    if (duty_view.active != get(PH_DUTY_ACTIVE) || duty_view.selected != get(PH_DUTY_SELECTED) ||
        duty_view.patrol != get(PH_DUTY_EVENT_ACTIVE) || duty_view.shift_key != get(PH_DUTY_KEY)) {
        duty_changed();
        return;
    }
    if (page == DUTY) shift_event(key);
    else if (page == SHIFT_SETUP) setup_event(key, delta);
    else if (page == CASES) case_event(key, delta);
    else if (page == CHECKS) checks_event(key);
    else if (page == UNIT && (key == EV_DUTY_EQUIP || key == EV_DUTY_BUY)) request_equip(key == EV_DUTY_BUY);
    else if (page == UNIT && (key == EV_DUTY_GARAGE || key == EV_DUTY_PARTNER)) {
        int car = key == EV_DUTY_GARAGE;
        int previous = car ? duty_view.car : duty_view.buddy;
        if (!duty_view.active) message(local_text("请先上岗", "Go on duty first"));
        else if (previous != get(car ? PH_DUTY_CAR : PH_DUTY_BUDDY) || duty_view.shift_key < 2) duty_changed();
        else if ((unsigned)previous >= DUTY_UNIT_RETURNING)
            message(local_text("正在处理，请稍候", "Please wait"));
        else submit(car ? PH_DUTY_GARAGE : PH_DUTY_PARTNER, duty_view.shift_key);
    }
}
