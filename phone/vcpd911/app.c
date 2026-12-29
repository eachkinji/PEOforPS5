#include "../ui/presentation.h"
#include "vcpd_text.h"
#include <string.h>

enum { HOME, SETTINGS, END_SHIFT, DUTY, CASES, UNIT, REPORT, CHECKS, CALLOUTS, HISTORY, EQUIP, SHIFT_SETUP };
static int duty_page(void) { return (page >= DUTY && page <= HISTORY) || page == SHIFT_SETUP; }
#include "duty.h"
#include "proto.h"

/* Original phone labels. The old keyboard overlay had a different list. */
static const char *const levels[] = {
    "—", "斗殴(★)", "持械冲突(★★)", "枪击(★★★)", "暴乱(★★★★)", "恐怖袭击(★★★★★)"
};
static const char *const level_names_en[] = {
    "—", "Fight (★)", "Armed conflict (★★)", "Shooting (★★★)", "Riot (★★★★)", "Terror attack (★★★★★)"
};
static const char *const scanner_labels_en[] = {
    "Dispatch radio · Auto", "Dispatch radio · On", "Dispatch radio · Off"
};
static const char *const scanner_labels[] = {
    "监听调度电台: 自动", "监听调度电台: 开", "监听调度电台: 关"
};

static const char *level_name(void) {
    unsigned n = (unsigned)get(PH_STARS);
    return (phone_english() ? level_names_en : levels)[n <= 5 ? n : 0];
}

static void dispatch(int action) {
    static uint64_t previous_session;
    static int previous_action;
    static double previous_time;
    if (!allowed(action)) return;
    double now = phone_now();
    uint64_t current = peo_client_session();
    if (previous_session == current && previous_action == action &&
        now >= previous_time && now - previous_time < 0.65) return;
    submit(action, 0);
    if (awaiting_reply) {
        previous_time = now;
        previous_session = current;
        previous_action = action;
    }
}

static const struct {
    int event, field, slot;
} modules[] = {
    { EV_FAKE,    PH_FAKE,    0 },  /* layout.py uses ui.INT(0) for this switch */
    { EV_REPORT,  PH_REPORT,  INT_REPORT },
    { EV_AI,      PH_AI,      INT_AI },
    { EV_HIDEOUT, PH_HIDEOUT, INT_HIDEOUT },
    { EV_PURSUIT, PH_PURSUIT, INT_PURSUIT },
    { EV_ARREST,  PH_ARREST,  INT_ARREST },
};
#define MODULES (sizeof(modules) / sizeof(modules[0]))

static const char *mode(void) {
    return get(PH_DISPATCH) ? local_text("蓝圈 · 玩家 0 星", "Area search") : local_text("直接通缉玩家", "Player wanted");
}

static void reinforcement(char *buf, size_t size) {
    int n = get(PH_REINFORCE);
    if (n == 255) snprintf(buf, size, "%s", local_text("不限", "Unlimited"));
    else snprintf(buf, size, local_text("%d 轮", n == 1 ? "%d wave" : "%d waves"), n);
}

static void draw(void) {
    int online = peo_client_online();
    if (online && awaiting_reply && peo_client_result() == PEO_ACCEPTED) {
        if (sent_field == PH_CALL) {
            /* The acknowledgement starts a cancellable call. PH_CALLING
             * and PH_ANCHORS report when it is dialing and dispatched. */
            awaiting_reply = 0;
        } else if (sent_field == PH_CANCEL) {
            message(local_text("已处理撤回请求", "Withdrawal processed"));
            awaiting_reply = 0;
        } else if (sent_field == PH_STARS || sent_field == PH_SCANNER || sent_field == PH_CALLOUT_MASK ||
                   peo_duty_preference(sent_field)) {
            /* The new selection itself is the feedback for these rows. */
            awaiting_reply = 0;
        }
    }
    const char *feedback = status();
    phone_text(TXT_STATUS, feedback);
    int in_duty = duty_page();
    if (!in_duty && page != END_SHIFT && page != EQUIP) duty_view = (struct DutyView){0};
    /* Every toggle carries a language bit so no model has >32 bindings. */
    for (size_t i = 0; i < MODULES; ++i) {
        int value = online && get(modules[i].field);
        if (phone_english()) value |= 2;
        if (page == END_SHIFT && modules[i].slot == INT_ARREST) value = can_relieve();
        if (page == DUTY && modules[i].slot == INT_ARREST) {
            int inspect = online && get(PH_DUTY_ACTIVE) && !get(PH_DUTY_SELECTED) && !get(PH_DUTY_EVENT_ACTIVE);
            value = phone_english() ? 3 - inspect : inspect;
        }
        phone_int(modules[i].slot, value);
    }
    if (page == EQUIP || (review.session && supply_review())) {
        if (review.session) draw_equip();
        return;
    }
    if (page == END_SHIFT || review.session) {
        phone_text(TXT_GUARD, review.before.value[PH_DUTY_FIELD] != DUTY_F_IDLE ?
                   local_text("解除控制并下班", "Release and end shift") :
                   local_text("确认下班", "End shift"));
        return;
    }
    if (!online) {
        phone_text(TXT_STATS, feedback);
        phone_text(TXT_STARS, "—");
        phone_text(TXT_CRIME, "—");
        phone_text(TXT_WAVES, "—");
        phone_text(TXT_MODE, "—");
        phone_text(TXT_RADIO, in_duty ? "—" : local_text("监听调度电台: —", "Dispatch radio · —"));
        phone_text(TXT_GUARD, "—");
        if (in_duty) phone_text(TXT_REVIEW, "—");
        return;
    }
    if (in_duty) { draw_duty(); return; }
    char text[128];
    if (get(PH_ANCHORS) > 0)
        snprintf(text, sizeof text, local_text("%s · 活动:%d", "%s · Active %d"), level_name(), get(PH_ANCHORS));
    else
        snprintf(text, sizeof text, local_text("当前: %s", "Selected %s"), level_name());
    phone_text(TXT_STATS, !strcmp(feedback, local_text("已连接", "Connected")) ? text : feedback);
    phone_text(TXT_STARS, level_name());
    phone_text(TXT_CRIME, vcpd_crime_name((uint16_t)get(PH_CRIME), phone_english()));
    reinforcement(text, sizeof text);
    phone_text(TXT_WAVES, text);
    phone_text(TXT_MODE, mode());
    unsigned scanner = (unsigned)get(PH_SCANNER);
    phone_text(TXT_RADIO, (phone_english() ? scanner_labels_en : scanner_labels)[scanner < 3 ? scanner : 0]);
    phone_text(TXT_GUARD, get(PH_GUARD) ? local_text("开", "On") : local_text("关", "Off"));
}

static void home(int key, int delta) {
    switch (key) {
        case EV_STARS: step(PH_STARS, delta, 1, 5); break;
        case EV_CALL: dispatch(PH_CALL); break;
        case EV_CANCEL: dispatch(PH_CANCEL); break;
        case EV_RADIO: step(PH_SCANNER, delta, 0, 2); break;
        case EV_DUTY: phone_page(DUTY); break;
        case EV_OPTIONS:
        case EV_SETTINGS: phone_page(SETTINGS); break;
    }
}

static void settings(int key, int delta) {
    for (size_t i = 0; i < MODULES; ++i) {
        if (modules[i].event != key) continue;
        int field = modules[i].field;
        submit(field, !get(field));
        return;
    }
    switch (key) {
        case EV_CRIME: step(PH_CRIME, delta, 0, PEO_CRIME_CATALOG_COUNT - 1); break;
        case EV_CATEGORY:
            submit(PH_CRIME, peo_crime_next_category((uint16_t)get(PH_CRIME)));
            break;
        case EV_WAVES: {
            int n = get(PH_REINFORCE);
            if (n == 255) n = 11;
            n = (n + 12 + delta) % 12;
            submit(PH_REINFORCE, n == 11 ? 255 : n);
            break;
        }
        case EV_MODE: submit(PH_DISPATCH, !get(PH_DISPATCH)); break;
        case EV_GUARD: submit(PH_GUARD, !get(PH_GUARD)); break;
        case EV_BACK: phone_page(HOME); break;
    }
}

void app_init(void) { peo_client_init(PH_APP_VCPD); draw(); }
void app_tick(double now) {
    if (update_client()) draw();
    else peo_client_poll(); /* throttled in peo_client, including when the phone is away */
    (void)now;
}
void app_event(int ev) {
    /* A second confirm can arrive after the desk has already regained focus. */
    if ((ev == EV_APPLY || ev == EV_ABORT) && (!review.session || review.action != PH_DUTY_SET)) return;
    if (ev == EV_EQUIP_APPLY || ev == EV_EQUIP_BACK) {
        if (!review.session || !supply_review() || page != EQUIP) return;
        ev = ev == EV_EQUIP_APPLY ? EV_APPLY : EV_ABORT;
    }
    if (ev == EV_DUTY_RELIEVE) {
        if (phone_shown() == 1 && page == END_SHIFT && can_relieve() &&
            phone_now() - review.opened >= 0.35) {
            peo_client_poll();
            if (is_current()) submit(PH_DUTY_RELIEVE, review.before.value[PH_DUTY_SELECTED]);
            leave_review();
        }
    } else if (input(ev)) {
        int key = ev & ~PHONE_EV_LEFT;
        int delta = PHONE_EV_IS_LEFT(ev) ? -1 : 1;
        if (ev == PHONE_EV_TAB_R1 && page == HOME) phone_page(SETTINGS);
        else if (ev == PHONE_EV_TAB_L1 && page == SETTINGS) phone_page(HOME);
        else if (page == HOME) home(key, delta);
        else if (page == SETTINGS) settings(key, delta);
        else if (duty_page()) duty_event(key, delta);
    }
    draw();
}
