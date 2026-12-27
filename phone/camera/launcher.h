/* One camera launcher per process. Never launch from init, focus or a redraw.
 * The resident owns the camera, the pad and the wait for the phone to close. */
#pragma once
#include <stdio.h>
#include "phone.h"
#include "app_gen.h"
#include "peo_client.h"

_Static_assert((CAMERA_APP == PH_APP_FPV && CAMERA_START == PH_FPV_START) ||
               (CAMERA_APP == PH_APP_BODYCAM && CAMERA_START == PH_BODYCAM_START),
               "camera mailboxes must match their command");

static struct {
    uint64_t session, sent;
    double opened, sent_at, error_until;
    int shown, accepted, position, effects_off;
    PeoResult error;
} launch;

static const char *tr(const char *cn, const char *en) {
    return peo_client_get(PH_ENGLISH) == 1 ? en : cn;
}

#ifdef TXT_MOUNT
_Static_assert(CAMERA_APP == PH_APP_BODYCAM && PEO_BODYCAM_MOUNTS == 4,
               "Match launcher positions to the resident camera modes");
_Static_assert((PEO_BODYCAM_FX_OFF & (PEO_BODYCAM_MOUNTS - 1)) == 0,
               "Bodycam effects must not change the mount index");

static const char *mount_name(void) {
    switch (launch.position) {
        case PEO_BODYCAM_LEFT_CHEST: return tr("左胸部", "Left chest");
        case PEO_BODYCAM_LEFT: return tr("左肩部", "Left shoulder");
        case PEO_BODYCAM_EYES: return tr("第一人称（双眼）", "First person (eyes)");
        default: return tr("胸前正中", "Center chest");
    }
}
#else
_Static_assert(CAMERA_APP == PH_APP_FPV, "Bodycam needs the mount selector");
#endif

static const char *unavailable(void) {
    if (!peo_client_online()) return tr("PEO 未连接", "PEO offline");
    if (peo_client_get(PH_SUSPENDED)) return tr("请先返回自由漫游", "Return to free roam");
    if (peo_client_get(PH_CALLING)) return tr("请先结束通话", "End the call first");
    switch (peo_client_get(PH_CAMERA_STATE)) {
        case PEO_CAMERA_READY: return NULL;
        case PEO_CAMERA_ON_FOOT: return tr("请先下车并恢复行动", "Stand on foot first");
        case PEO_CAMERA_NO_PAD: return tr("请先开启手机手柄输入", "Enable phone controls first");
        default: return tr("镜头已被占用", "Camera busy");
    }
}

static void report_error(PeoResult error) {
    launch.error = error;
    launch.error_until = phone_now() + 2.5;
}

static const char *feedback(void) {
    if (phone_now() < launch.error_until) {
        switch (launch.error) {
            case PEO_BUSY: return tr("镜头繁忙，请稍后重试", "Camera busy. Try again.");
            case PEO_TIMEOUT: return tr("请求超时，请检查连接", "Request timed out");
            case PEO_REJECTED: return tr("请求未获受理", "Request declined");
            default: return tr("发送失败，请重试", "Not sent. Try again.");
        }
    }
    if (CAMERA_APP == PH_APP_BODYCAM && !peo_client_get(PH_CAMERA_OFFICERS))
        return tr("启动时会查找警员、警车和直升机", "Checking all feeds at launch");
    return tr("已连接", "Connected");
}

static void draw(void) {
    int body = CAMERA_APP == PH_APP_BODYCAM;
    const char *blocked = unavailable();
    const char *action = body ? tr("确认观看", "Watch now") : tr("确认起飞", "Take off");
    const char *status = blocked ? blocked : feedback();
    if (blocked) action = tr("暂不可用", "Unavailable");
    if (launch.sent && peo_client_online()) {
        status = tr("正在发送", "Sending");
        action = tr("等待确认", "Waiting");
        if (launch.accepted) {
            status = tr("请在 12 秒内收起手机启动", "Put the phone away within 12 s");
            action = tr("等待收起手机", "Close phone to start");
        }
    }
    phone_int(INT_LANGUAGE, peo_client_get(PH_ENGLISH) == 1 ? 2 : 0);
    phone_int(INT_BLOCKED, !!blocked || launch.sent != 0);
    phone_text(TXT_STATUS, status);
    phone_text(TXT_REVIEW, action);
#ifdef TXT_MOUNT
    phone_text(TXT_MOUNT, mount_name());
    phone_int(INT_MOUNT, launch.position);
    phone_int(INT_EFFECTS, !launch.effects_off);
#endif
    if (!peo_client_online()) phone_text(TXT_STATS, "—");
    else if (!body) phone_text(TXT_STATS, tr("飞行半径 100 米", "Flight radius 100 m"));
    else {
        char stats[80];
        int n = peo_client_get(PH_CAMERA_OFFICERS);
        snprintf(stats, sizeof stats, tr("100 米内 · %d 名警员",
                  n == 1 ? "%d officer within 100 m" : "%d officers within 100 m"), n);
        phone_text(TXT_STATS, stats);
    }
}

/* Match replies to the launch we actually sent. A stale accepted result after
 * changing games, switching apps or reconnecting never starts another camera. */
static void poll(void) {
    peo_client_poll();
    uint64_t session = peo_client_session();
    if (session != launch.session) {
        launch.session = session;
        launch.opened = phone_now();
        launch.error_until = 0;
    }
    if (!launch.sent || peo_client_waiting()) return;
    if (session == launch.sent && peo_client_result() == PEO_ACCEPTED) {
        double elapsed = phone_now() - launch.sent_at;
        if (elapsed < 12.0 && (!launch.accepted || peo_client_get(PH_CAMERA_STATE) == PEO_CAMERA_BUSY)) {
            launch.accepted = 1;
            return;
        }
    } else if (session == launch.sent) {
        report_error(peo_client_result());
    }
    launch.sent = 0;
    launch.accepted = 0;
}

void app_init(void) {
    peo_client_init(CAMERA_APP);
    draw();
}

void app_tick(double now) {
    (void)now;
    if (phone_shown() != 1 && !launch.sent) return;
    poll();
    draw();
}

void app_event(int ev) {
    if (ev == PHONE_EV_HIDDEN || ev == PHONE_EV_GAME) {
        launch.shown = 0;
        launch.error_until = 0;
        if (ev == PHONE_EV_GAME) launch.sent = launch.accepted = 0;
        return;
    }
    if (phone_shown() != 1) return;
    if (ev == PHONE_EV_SHOWN) {
        launch.shown = 1;
        launch.opened = phone_now();
        poll();
#ifdef TXT_MOUNT
    } else if (launch.shown && ((ev & ~PHONE_EV_LEFT) == EV_MOUNT ||
                                (ev & ~PHONE_EV_LEFT) == EV_EFFECTS)) {
        /* Only Apply can send. Keep both choices across reopen and freeze
         * them while the previous request is in flight or handing off. */
        poll();
        if (!launch.sent && !peo_client_waiting() && !unavailable()) {
            if ((ev & ~PHONE_EV_LEFT) == EV_EFFECTS) {
                if (!phone_repeat()) launch.effects_off = !launch.effects_off;
            } else {
                int step = PHONE_EV_IS_LEFT(ev) ? -1 : 1;
                launch.position = (launch.position + step + PEO_BODYCAM_MOUNTS) % PEO_BODYCAM_MOUNTS;
            }
        }
#endif
    } else if (ev == EV_APPLY && launch.shown && !phone_repeat()) {
        poll();
        if (phone_now() - launch.opened >= .35 && !launch.sent && !peo_client_waiting() && !unavailable()) {
            launch.error_until = 0;
            int value = 0;
#ifdef TXT_MOUNT
            value = launch.position | (launch.effects_off ? PEO_BODYCAM_FX_OFF : 0);
#endif
            if (peo_client_send(CAMERA_START, value)) {
                launch.sent = launch.session;
                launch.sent_at = phone_now();
            } else report_error(peo_client_result());
        }
    }
    draw();
}
