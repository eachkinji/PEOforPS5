/* Police duty is a view over resident-owned cases. Keep the token the player
 * saw across reordering. Never redirect a stale press to another row. */
#pragma once
#include "peo_duty_text.h"

static struct {
    uint64_t session;
    int active, selected, shift_key, random_mode;
    int token; /* 0 = first view, -1 = browse again after a stale view */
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
        case DUTY_OK: return local_text("上岗后可接案", "Go on duty to take a case");
        case DUTY_WANTED: return local_text("通缉期间无法上岗", "Wanted by police");
        case DUTY_GANG: return local_text("帮派行动尚未结束", "Gang operation active");
        case DUTY_CALL: return local_text("请先结束通话", "End the call first");
        case DUTY_PLAYER_CASE: return local_text("本人案件尚未结案", "You have an open case");
        default: return local_text("暂时无法上岗", "Duty unavailable");
    }
}

/* Duty can reuse Home's radio and summary slots. Mode is a preference,
 * independent of the player's shift. Status only describes the encounter. */
static void draw_random_crime(void) {
    static const char *const modes[][2] = {
        [PEO_RANDOM_OFF]     = {"‹  关闭  ›", "‹  Off  ›"},
        [PEO_RANDOM_OBSERVE] = {"‹  只观察  ›", "‹  Observe only  ›"},
        [PEO_RANDOM_MELEE]   = {"‹  徒手袭击  ›", "‹  Unarmed assault  ›"},
    };
    static const char *const states[][2] = {
        [PEO_RANDOM_DISABLED]  = {"左右或 × 切换，离岗也有效", "Use ‹ › or × to change, even off duty"},
        [PEO_RANDOM_WAIT]      = {"等待合适时机", "Waiting for an opportunity"},
        [PEO_RANDOM_SCAN]      = {"正在寻找合适的路人", "Looking for nearby pedestrians"},
        [PEO_RANDOM_PREPARE]   = {"正在确认目标", "Checking the target"},
        [PEO_RANDOM_ATTEMPT]   = {"正在尝试袭击", "Attempting assault"},
        [PEO_RANDOM_WITNESSED] = {"已观察到袭击", "Attack observed"},
    };
    int en = phone_english();
    duty_view.random_mode = get(PH_RANDOM_MODE);
    unsigned state = (unsigned)get(PH_RANDOM_STATUS);
    phone_text(TXT_RADIO, peo_phone_valid(PH_RANDOM_MODE, duty_view.random_mode)
                          ? modes[duty_view.random_mode][en] : "—");
    phone_text(TXT_STATS, state <= PEO_RANDOM_WITNESSED ? states[state][en] : "—");
}

static void draw_duty(void) {
    static const char *const stars[] = {"—", "★", "★★", "★★★", "★★★★", "★★★★★"};
    int en = phone_english(), count = duty_count();
    uint64_t session = peo_client_session();
    if (duty_view.session && duty_view.session != session) duty_view.token = -1;
    duty_view.session = session;
    duty_view.active = get(PH_DUTY_ACTIVE);
    duty_view.shift_key = get(PH_DUTY_KEY);
    duty_view.selected = get(PH_DUTY_SELECTED);
    if (!duty_view.active) duty_view.token = 0;
    else if (!duty_view.token && count)
        duty_view.token = duty_view.selected ? duty_view.selected : get(PH_DUTY_AT(0, DUTY_TOKEN));
    int row = duty_row(duty_view.token);
    if (row < 0 && duty_view.token > 0) duty_view.token = -1;

    draw_random_crime();
    /* These five text slots belong to Settings while duty is hidden. */
    phone_text(TXT_STARS, duty_view.active ? local_text("正在执勤 · 按 × 下班", "On duty · × End shift")
                                          : local_text("未执勤 · 按 × 上岗", "Off duty · × Start shift"));
    char line[128];
    int total = duty_view.active ? count : 0;
    if (row < 0) snprintf(line, sizeof line, "‹  — / %d  ›", total);
    else snprintf(line, sizeof line, "‹  %d / %d  ›", row + 1, total);
    phone_text(TXT_GUARD, total ? line : "—");
    if (row < 0) {
        phone_text(TXT_CRIME, !duty_view.active ? local_text("未执勤", "Off duty") :
                   count ? local_text("警情已变化", "Case changed") : local_text("暂无警情", "No active cases"));
        phone_text(TXT_WAVES, !duty_view.active ? duty_blocked() :
                   count ? local_text("请重新浏览警情", "Browse cases again") : local_text("等待新警情", "Awaiting reports"));
        phone_text(TXT_MODE, " ");
        return;
    }
    unsigned k = (unsigned)get(PH_DUTY_AT(row, DUTY_KIND));
    unsigned level = (unsigned)get(PH_DUTY_AT(row, DUTY_STARS));
    unsigned dir = (unsigned)get(PH_DUTY_AT(row, DUTY_BEARING));
    unsigned state = (unsigned)get(PH_DUTY_AT(row, DUTY_STATE));
    unsigned help = (unsigned)get(PH_DUTY_AT(row, DUTY_SUPPORT));
    snprintf(line, sizeof line, "%s%s  %s",
             duty_view.token == duty_view.selected ? local_text("主案 · ", "Primary · ") : "",
             duty_kind_text[k <= 6 ? k : 0][en], stars[level <= 5 ? level : 0]);
    phone_text(TXT_CRIME, line);
    snprintf(line, sizeof line, local_text("%s · %s  %d 米", "%s · %s  %d m"),
             duty_state_text[state <= DUTY_CUSTODY ? state : 0][en], dir < 8 ? duty_bearing_text[dir][en] : "—",
             get(PH_DUTY_AT(row, DUTY_METERS)));
    phone_text(TXT_WAVES, line);
    phone_text(TXT_MODE, duty_support_text[help <= DUTY_INITIAL ? help : 0][en]);
}

static void duty_event(int key, int delta) {
    if (key == EV_DUTY_BACK) { phone_page(HOME); return; }
    if (key != EV_DUTY_BROWSE && key != EV_DUTY_SET && key != EV_DUTY_FOCUS &&
        key != EV_DUTY_BACKUP && key != EV_DUTY_LEAVE && key != EV_RANDOM_MODE) return;
    if (peo_client_waiting()) return;
    peo_client_poll();
    if (!peo_client_online()) return;
    if (key == EV_RANDOM_MODE) {
        if (duty_view.session != peo_client_session() || duty_view.random_mode != get(PH_RANDOM_MODE) ||
            !peo_phone_valid(PH_RANDOM_MODE, duty_view.random_mode)) {
            message(local_text("状态已变化，请重试", "Status changed, retry"));
            return;
        }
        step(PH_RANDOM_MODE, delta, PEO_RANDOM_OFF, PEO_RANDOM_MELEE);
        return;
    }
    if (duty_view.session != peo_client_session() || duty_view.active != get(PH_DUTY_ACTIVE) ||
        duty_view.selected != get(PH_DUTY_SELECTED) || duty_view.shift_key != get(PH_DUTY_KEY)) {
        message(local_text("状态已变化，请重试", "Status changed, retry"));
        return;
    }
    if (!duty_view.active && (key != EV_DUTY_SET || get(PH_DUTY_REASON) != DUTY_OK)) {
        message(duty_blocked());
        return;
    }
    if (key == EV_DUTY_SET) { submit(PH_DUTY_SET, duty_view.shift_key); return; }
    int token = duty_view.token, row = duty_row(token), count = duty_count();
    if (key == EV_DUTY_BROWSE && count) {
        int next = row < 0 ? (delta > 0 ? 0 : count - 1) : (row + count + delta) % count;
        duty_view.token = get(PH_DUTY_AT(next, DUTY_TOKEN));
        return;
    }
    if (row < 0) { message(local_text("请先浏览警情", "Browse a case first")); return; }
    int state = get(PH_DUTY_AT(row, DUTY_STATE));
    if (key == EV_DUTY_FOCUS) {
        if (token == duty_view.selected) message(local_text("已是主案", "Already primary"));
        else if (state != DUTY_VISIBLE && state != DUTY_SEARCH)
            message(local_text("当前不可接案", "Case unavailable"));
        else submit(PH_DUTY_FOCUS, token);
    } else if (token != duty_view.selected) {
        message(local_text("请先选择主案", "Select the primary case"));
    } else if (key == EV_DUTY_LEAVE) {
        submit(PH_DUTY_LEAVE, token);
    } else if (state == DUTY_VISIBLE) {
        submit(PH_DUTY_BACKUP, token);
    } else {
        message(local_text("目击中才可呼援", "Need visual contact"));
    }
}
