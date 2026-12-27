/* The SDK desktop runner exercises real page transitions and C callbacks.
 * Only the PEO transport is simulated, with explicit acknowledgements. */
#pragma once
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "phone_desktop.h"
#include "app_gen.h"
#include "peo_client.h"

static const struct desktop_screen *screen;
static int sent, field, value;
static enum PeoPhoneApp registered;
static PeoResult result;
static uint64_t session;
static int state[PH_COUNT] = {
    [PH_STARS] = 2, [PH_CRIME] = 1, [PH_DISPATCH] = 1, [PH_VCPD_ENABLED] = 1,
    [PH_GANG_ENABLED] = 1, [PH_GANG_SIZE] = 3, [PH_GANG_WEAPON] = PEO_GANG_WEAPON_DEFAULT,
    [PH_GANG_HOLD_RADIUS] = 20,
};

void peo_client_init(enum PeoPhoneApp app) { registered = app; }
void peo_client_poll(void) {}
int peo_client_online(void) { return session != 0; }
int peo_client_waiting(void) { return session && result == PEO_PENDING; }
uint64_t peo_client_session(void) { return session; }
int peo_client_get(int idx) { assert((unsigned)idx < PH_COUNT); return session ? state[idx] : 0; }
PeoResult peo_client_result(void) { return session ? result : PEO_OFFLINE; }
int peo_client_send(int cmd, int next) {
    assert(session && result != PEO_PENDING && peo_phone_valid(cmd, next));
    assert((registered == PH_APP_GANG) == (cmd >= PH_GANG_ENABLED && cmd < PH_VCPD_ENABLED));
    sent++;
    field = cmd;
    value = next;
    result = PEO_PENDING;
    return 1;
}

static void start(enum PeoPhoneApp app) {
    desktop_start();
    assert(registered == app);
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN);
    desktop_phone(1, 0, 1);
    screen = desktop_screen();
    assert(strstr(screen->texts[TXT_STATUS], "未连接"));
    desktop_event(EV_CANCEL);
    desktop_event(EV_APPLY);
    desktop_advance(1000);
    assert(!sent && !screen->page);
    session = 101;
    result = PEO_READY;
    desktop_advance(250);
    assert(!strcmp(screen->texts[TXT_STATUS], "已连接"));
}

static void ack(PeoResult code) {
    assert(result == PEO_PENDING);
    if (code == PEO_ACCEPTED && field != PH_GANG_CANCEL) state[field] = value;
    result = code;
    desktop_advance(250);
}

static void change(int event, int cmd, int expected) {
    int before = sent;
    desktop_event(event);
    assert(sent == before + 1 && field == cmd && value == expected);
    assert(strstr(screen->texts[TXT_STATUS], "发送"));
    desktop_event(event);
    assert(sent == before + 1);
    ack(PEO_ACCEPTED);
}

static void enter(int event, int destination) {
    int before = sent;
    desktop_event(event);
    desktop_advance(0);
    assert(sent == before && screen->page == destination);
}

static void action(int event, int destination, int cmd) {
    int origin = screen->page, before = sent;
    enter(event, destination);
    assert(strlen(screen->texts[TXT_REVIEW]) > 1);
    desktop_event(EV_APPLY);
    assert(sent == before);  /* initial double press */
    desktop_advance(500);
    desktop_event(EV_APPLY);
    assert(sent == before + 1 && field == cmd);
    assert(value == (cmd == PH_GANG_CANCEL ? state[PH_GANG_ORDER_ID] : 0));
    ack(PEO_ACCEPTED);
    assert(screen->page == origin);
}
