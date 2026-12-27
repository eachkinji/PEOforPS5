/* Desktop runner, real SDK events with only the PEO mailbox simulated. */
#pragma once
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"
#include "peo_client.h"

static int state[PH_COUNT], sent, expected_position, expected_effects_mask;
static uint64_t session;
static PeoResult result;
static const struct desktop_screen *display;

void peo_client_init(enum PeoPhoneApp app) { assert(app == EXPECT_APP); }
void peo_client_poll(void) {}
int peo_client_online(void) { return session != 0; }
int peo_client_waiting(void) { return result == PEO_PENDING; }
uint64_t peo_client_session(void) { return session; }
int peo_client_get(int field) {
    assert((unsigned)field < PH_COUNT);
    return session ? state[field] : 0;
}
PeoResult peo_client_result(void) { return session ? result : PEO_OFFLINE; }
int peo_client_send(int field, int value) {
    assert(field == EXPECT_COMMAND && peo_phone_valid(field, value));
    assert(value == (expected_position | expected_effects_mask));
    assert(session && result != PEO_PENDING && phone_shown() == 1);
    assert(!state[PH_SUSPENDED] && !state[PH_CALLING] && state[PH_CAMERA_STATE] == PEO_CAMERA_READY);
    ++sent;
    result = PEO_PENDING;
    return 1;
}

static void blocked(int field, int value) {
    state[field] = value;
    desktop_advance(500);
    assert(display->ints[INT_BLOCKED]);
#ifdef TXT_MOUNT
    desktop_event(EV_MOUNT);
    desktop_event(EV_EFFECTS);
    assert(display->ints[INT_MOUNT] == PEO_BODYCAM_CHEST);
    assert(display->ints[INT_EFFECTS] == 1);
#endif
    desktop_event(EV_APPLY);
    assert(!sent);
    state[field] = 0;
}

#ifdef TXT_MOUNT
static void adjust(int ev, int expected, const char *label) {
    int before = sent;
    desktop_event(ev);
    assert(sent == before && display->ints[INT_MOUNT] == expected);
    assert(display->ints[INT_EFFECTS] == !expected_effects_mask);
    assert(!strcmp(display->texts[TXT_MOUNT], label));
    expected_position = expected;
}

static void check_effects(int ev, int enabled) {
    int before = sent;
    desktop_event(ev);
    assert(display->ints[INT_EFFECTS] == enabled);
    assert(display->ints[INT_MOUNT] == expected_position && sent == before);
    expected_effects_mask = enabled ? 0 : PEO_BODYCAM_FX_OFF;
}

static void check_selector(void) {
    assert(!strcmp(display->texts[TXT_MOUNT], "胸前正中"));
    assert(display->ints[INT_MOUNT] == PEO_BODYCAM_CHEST);
    assert(display->ints[INT_EFFECTS] == 1);
    check_effects(EV_EFFECTS, 0);
    check_effects(EV_EFFECTS, 0); /* A held button cannot flicker the switch. */
    check_effects(PHONE_EV_LEFT | EV_EFFECTS, 1);
    adjust(PHONE_EV_LEFT | EV_MOUNT, PEO_BODYCAM_EYES, "第一人称（双眼）");
    adjust(EV_MOUNT, PEO_BODYCAM_CHEST, "胸前正中");
    adjust(EV_MOUNT, PEO_BODYCAM_LEFT_CHEST, "左胸部");
    adjust(EV_MOUNT, PEO_BODYCAM_LEFT, "左肩部");
    adjust(PHONE_EV_LEFT | EV_MOUNT, PEO_BODYCAM_LEFT_CHEST, "左胸部");
    check_effects(EV_EFFECTS, 0);
    desktop_phone(1, 0, 0);
    desktop_event(EV_MOUNT);
    desktop_event(EV_EFFECTS);
    desktop_phone(1, 0, 1);
    desktop_advance(500);
    assert(!sent && !strcmp(display->texts[TXT_MOUNT], "左胸部"));
    assert(!display->ints[INT_EFFECTS]);
}
#endif

int main(void) {
    desktop_start();
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_V036);
    desktop_phone(1, 1, 0);
    display = desktop_screen();
    desktop_event(EV_APPLY);
    desktop_phone(1, 0, 1);
    desktop_advance(600);
    assert(strstr(display->texts[TXT_STATUS], "未连接"));
    desktop_event(EV_APPLY);
    session = 123;
    result = PEO_READY;
    desktop_advance(500);
    desktop_event(EV_APPLY); /* Just reconnected. */
    assert(!sent);
    blocked(PH_CALLING, 1);
    blocked(PH_SUSPENDED, 1);
    blocked(PH_CAMERA_STATE, PEO_CAMERA_NO_PAD);
    blocked(PH_CAMERA_STATE, PEO_CAMERA_BUSY);
    blocked(PH_CAMERA_STATE, PEO_CAMERA_ON_FOOT);

    desktop_phone(1, 0, 0);
    desktop_advance(700);
    desktop_event(EV_APPLY);
    desktop_phone(1, 0, 1);
    desktop_event(EV_APPLY);
    assert(!sent);
    desktop_advance(500);
    desktop_event(PHONE_EV_PAGE(0));
    desktop_event(PHONE_EV_TAB_R1);
    desktop_event(PHONE_EV_LEFT | EV_APPLY);
    assert(!sent && !display->ints[INT_BLOCKED]);
    if (EXPECT_APP == PH_APP_BODYCAM) {
        assert(strstr(display->texts[TXT_STATS], "0 名警员"));
        assert(strstr(display->texts[TXT_STATUS], "警员、警车和直升机"));
#ifdef TXT_MOUNT
        check_selector();
#endif
    } else assert(strstr(display->texts[TXT_STATS], "100 米"));

    /* No officers is informational. Launch can still find vehicle feeds. */
    desktop_event(EV_APPLY);
    desktop_event(EV_APPLY);
    assert(sent == 1 && strstr(display->texts[TXT_STATUS], "正在发送"));
#ifdef TXT_MOUNT
    adjust(EV_MOUNT, PEO_BODYCAM_LEFT_CHEST, "左胸部");
    check_effects(EV_EFFECTS, 0);
#endif
    desktop_advance(500);
    desktop_event(EV_APPLY);
    assert(sent == 1);
    result = PEO_ACCEPTED;
    state[PH_CAMERA_STATE] = PEO_CAMERA_BUSY;
    desktop_advance(250);
    assert(display->ints[INT_BLOCKED] && strstr(display->texts[TXT_STATUS], "12 秒内收起手机"));
#ifdef TXT_MOUNT
    adjust(PHONE_EV_LEFT | EV_MOUNT, PEO_BODYCAM_LEFT_CHEST, "左胸部");
    check_effects(PHONE_EV_LEFT | EV_EFFECTS, 0);
#endif
    desktop_advance(500);
    desktop_event(EV_APPLY);
    assert(sent == 1);
    state[PH_CAMERA_STATE] = PEO_CAMERA_READY;
    state[PH_ENGLISH] = 1;
    state[PH_CAMERA_OFFICERS] = 3;
    desktop_advance(500);
    assert(display->ints[INT_LANGUAGE] == 2 && !display->ints[INT_BLOCKED]);
    assert(strstr(display->texts[TXT_STATS], EXPECT_APP == PH_APP_FPV ? "Flight radius" : "3 officers"));
    assert(!strcmp(display->texts[TXT_STATUS], "Connected"));
#ifdef TXT_MOUNT
    assert(!strcmp(display->texts[TXT_MOUNT], "Left chest"));
    adjust(EV_MOUNT, PEO_BODYCAM_LEFT, "Left shoulder");
    check_effects(EV_EFFECTS, 1);
#endif

    desktop_event(EV_APPLY);
    assert(sent == 2);
    result = PEO_REJECTED;
    desktop_advance(300);
    assert(strstr(display->texts[TXT_STATUS], "declined"));
    desktop_advance(3000);
    assert(!strcmp(display->texts[TXT_STATUS], "Connected"));
#ifdef TXT_MOUNT
    adjust(EV_MOUNT, PEO_BODYCAM_EYES, "First person (eyes)");
    check_effects(PHONE_EV_LEFT | EV_EFFECTS, 0);
#endif
    desktop_event(EV_APPLY);
    assert(sent == 3);
    ++session;
    result = PEO_READY;
    desktop_advance(600);
    desktop_event(EV_APPLY);
    assert(sent == 3 && !display->ints[INT_BLOCKED]);
    desktop_game(700, "01.002.001");
    desktop_advance(500);
    desktop_event(EV_APPLY);
    assert(sent == 3);
    desktop_phone(1, 0, 0);
    desktop_phone(1, 0, 1);
    desktop_advance(500);
#ifdef TXT_MOUNT
    adjust(EV_MOUNT, PEO_BODYCAM_CHEST, "Center chest");
    check_effects(EV_EFFECTS, 1);
#endif
    desktop_event(EV_APPLY);
    assert(sent == 4);
#ifdef TXT_MOUNT
    puts("PASS four bodycam positions, independent lens switch, bilingual names, reopen and frozen requests");
#endif
    result = PEO_TIMEOUT;
    desktop_advance(350);
    assert(strstr(display->texts[TXT_STATUS], "timed out"));
    desktop_advance(15000);
    assert(sent == 4);
    printf("PASS %s visible confirmation, readiness, transport, phone handoff, session change and no replay\n", APP_SLUG);
    return 0;
}
