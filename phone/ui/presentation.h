/* Shared by two separately built app processes. All code runs on the SDK
 * event thread. Always render server values, including after a failed edit. */
#pragma once
#include <stdio.h>
#include "phone.h"
#include "app_gen.h"
#include "peo_client.h"

static int page;
static const char *notice;
static double notice_until;
static int awaiting_reply;
static int sent_field;
static struct {
    uint64_t session;
    int action, origin, destination;
    double opened;
    PeoPhoneState before;
} review;

static int get(int field) { return peo_client_get(field); }
static int phone_english(void) { return get(PH_ENGLISH) == 1; }
static const char *local_text(const char *cn, const char *en) { return phone_english() ? en : cn; }

static void message(const char *text) {
    notice = text;
    notice_until = phone_now() + 2.5;
}

static const char *status(void) {
    if (!peo_client_online()) return local_text("PEO 未连接", "PEO offline");
    PeoResult reply = peo_client_result();
    if (reply == PEO_PENDING) return local_text("正在发送", "Sending");
    if (awaiting_reply) {
        awaiting_reply = 0;
        switch (reply) {
            case PEO_ACCEPTED: message(local_text("PEO 已受理", "Accepted")); break;
            case PEO_REJECTED:
                if (sent_field == PH_DUTY_GARAGE) {
                    if (!get(PH_DUTY_ACTIVE)) message(local_text("请先上岗", "Go on duty first"));
                    else if (get(PH_DUTY_CAR)) message(local_text("警车状态已变，请核对", "Check vehicle status"));
                    else message(local_text("请在警局或室外停稳后重试", "Stop near a station or outdoors"));
                } else message(local_text("请求被拒绝", "Declined"));
                break;
            case PEO_BUSY: message(local_text("繁忙，请稍后再试", "Busy, try again")); break;
            case PEO_TIMEOUT: message(local_text("超时，请核实结果", "Timed out, check status")); break;
            case PEO_ERROR: message(local_text("通信异常", "Connection error")); break;
            default: break;
        }
    }
    if (notice && phone_now() < notice_until) return notice;
    if (get(PH_SUSPENDED)) return local_text("PEO 已暂停", "PEO paused");
    if (get(PH_CALLING)) return local_text("通话中", "On a call");
    return local_text("已连接", "Connected");
}

static int allowed(int field) {
    if (!peo_client_online() || peo_client_result() == PEO_PENDING) return 0;
    if (field == PH_CANCEL) return 1;
    if (field == PH_GANG_CANCEL) {
        if (get(PH_GANG_ORDER_ID) > 0) return 1;
        message(local_text("暂无可撤回的订单", "No active order"));
        return 0;
    }
    if (get(PH_SUSPENDED)) { message(local_text("PEO 已暂停", "PEO paused")); return 0; }
    if ((field <= PH_FAKE || field == PH_CALL) && !get(PH_VCPD_ENABLED)) {
        message(local_text("报警功能已关闭", "Reports disabled"));
        return 0;
    }
    if (field == PH_CALL && get(PH_CALLING)) return 0;
    return 1;
}

static void submit(int field, int value) {
    if (!allowed(field)) return;
    notice = NULL;
    awaiting_reply = peo_client_send(field, value);
    if (awaiting_reply) sent_field = field;
    if (!awaiting_reply) message(local_text("未发送，请重试", "Not sent, try again"));
}

static void step(int field, int delta, int low, int high) {
    int value = get(field) + delta;
    submit(field, value < low ? high : value > high ? low : value);
}

static void ask(int action, int next, const char *text) {
    if (!allowed(action) || review.session) return;
    notice = NULL;
    review.session = peo_client_session();
    if (!review.session) return;
    review.action = action;
    review.origin = page;
    review.destination = next;
    review.opened = phone_now();
    for (int i = 0; i < PH_COUNT; ++i) review.before.value[i] = get(i);
    phone_text(TXT_REVIEW, text);
    phone_page(next);
}

static int supply_review(void) {
    return review.action == PH_DUTY_EQUIP || review.action == PH_DUTY_BUY;
}

static int is_current(void) {
    if (peo_client_session() != review.session || !peo_client_online()) return 0;
    double age = phone_now() - review.opened;
    if (age < 0.0 || age >= 15.0) { message(local_text("确认已过期", "Confirmation expired")); return 0; }
    if (review.action == PH_GANG_CANCEL &&
        review.before.value[PH_GANG_ORDER_ID] != get(PH_GANG_ORDER_ID)) {
        message(local_text("订单已变，请重新确认", "Order changed, confirm again"));
        return 0;
    }
    if ((review.action == PH_DUTY_SET || supply_review()) && (!get(PH_DUTY_ACTIVE) ||
        review.before.value[PH_DUTY_KEY] != get(PH_DUTY_KEY) ||
        review.before.value[PH_DUTY_ROLE] != get(PH_DUTY_ROLE) ||
        review.before.value[PH_DUTY_SELECTED] != get(PH_DUTY_SELECTED) ||
        review.before.value[PH_DUTY_FIELD] != get(PH_DUTY_FIELD) ||
        review.before.value[PH_DUTY_EVENT_ACTIVE] != get(PH_DUTY_EVENT_ACTIVE))) {
        message(local_text("执勤状态已变，请重新确认", "Shift changed, confirm again"));
        return 0;
    }
    if (supply_review() && (review.before.value[PH_DUTY_POST] != get(PH_DUTY_POST) ||
        !get(PH_DUTY_POST) || (unsigned)get(PH_DUTY_POST_M) > 30)) {
        message(local_text("请步行到警局 30 米内", "Walk within 30 m of the station"));
        return 0;
    }
    if (review.action == PH_DUTY_BUY && review.before.value[PH_DUTY_PAY] != get(PH_DUTY_PAY)) {
        message(local_text("余额已变，请重新确认", "Balance changed, confirm again"));
        return 0;
    }
    return allowed(review.action);
}

static void leave_review(void) {
    review.session = 0;
    phone_text(TXT_REVIEW, " ");
    phone_page(review.origin);
}

static int update_client(void) {
    if (phone_shown() != 1 && !awaiting_reply) return 0;
    peo_client_poll();
    if (!peo_client_online() && !peo_client_waiting()) awaiting_reply = 0;
    if (review.session && !is_current()) leave_review();
    return 1;
}

/* Only page-specific inputs pass. Reject late events from pages hidden by
 * Circle, closing the phone, switching characters or losing the connection. */
static int input(int ev) {
    if (ev == PHONE_EV_HIDDEN || ev == PHONE_EV_GAME || ev == PHONE_EV_SHOWN) {
        page = 0;
        notice = NULL;
        review.session = 0;
        phone_text(TXT_REVIEW, " ");
        if (ev == PHONE_EV_SHOWN) {
            peo_client_poll();
            phone_page(0);
        }
        return 0;
    }
    if (phone_shown() != 1) return 0;
    if (ev >= PHONE_EV_PAGE(0) && ev < PHONE_EV_PAGE(16)) {
        page = ev - PHONE_EV_PAGE(0);
        if (review.session && page != review.destination) {
            review.session = 0;
            phone_text(TXT_REVIEW, " ");
        }
        return 0;
    }
    if (ev == EV_ABORT || ev == EV_APPLY) {
        if (!review.session) { phone_page(0); return 0; }
        if (page != review.destination) return 0;
        if (ev == EV_APPLY) {
            if (phone_now() - review.opened < 0.35) return 0;
            peo_client_poll();
            if (is_current()) {
                int value = review.action == PH_GANG_CANCEL ? review.before.value[PH_GANG_ORDER_ID] : 0;
                if (review.action == PH_DUTY_SET || supply_review())
                    value = review.before.value[PH_DUTY_KEY];
                submit(review.action, value);
            }
        }
        leave_review();
        return 0;
    }
    return !review.session;
}
