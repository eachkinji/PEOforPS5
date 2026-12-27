/* Exercise the actual app, mailbox and camera controller on the SDK desktop.
 * Only game entities, the game camera and the physical controller are simulated. */
#include <stdint.h>
#include "phone_desktop.h"
#include "app_gen.h"
#define PEO_TEST_CAMERA_APP
#include "fpv/fpv_test.c"

#define PEO_PHONE_DIR "."
static uint64_t clock_us = 100000000;
#define PEO_PHONE_NOW_US() clock_us
#include "phone_files.c"
#include "../phone/common/peo_client.c"

#ifdef TEST_BODYCAM
enum { BODY = 1, COMMAND = PH_BODYCAM_START };
#else
enum { BODY = 0, COMMAND = PH_FPV_START };
#endif

static unsigned requests;
static int send_request(int field, int value, void *unused) {
    assert(field == COMMAND && value == (BODY ? (PEO_BODYCAM_LEFT_CHEST | PEO_BODYCAM_FX_OFF) : 0));
    ++requests;
    return mod_fpv_phone_request(&frame, BODY, value) ? 200 : 409;
}
static int snapshot(PeoPhoneState *out, void *unused) {
    *out = (PeoPhoneState){.value = {[PH_STARS] = 1, [PH_GANG_SIZE] = 3, [PH_GANG_HOLD_RADIUS] = 15}};
    mod_fpv_phone_publish(&frame, out);
    return 1;
}
static void advance(int ms) {
    for (int i = 0; i < ms; i += 50) {
        clock_us += 50000;
        tick(50);
        peo_phone_files_poll(send_request, snapshot, NULL);
        desktop_advance(50);
    }
}

int main(void) {
    reset();
    phone = 1;
    handset = PEO_PHONE_APP;
    cop(71, 15, 0);
    cop(23, 4, 1);
    peo_phone_files_init();
    desktop_start();
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_V036);
    desktop_phone(1, 0, 1);
    advance(1000);
    assert(peo_client_online() && !requests && !created && !mod_fpv_active());
    assert(peo_client_get(PH_CAMERA_OFFICERS) == 2);
#ifdef TEST_BODYCAM
    assert(desktop_screen()->ints[INT_MOUNT] == PEO_BODYCAM_CHEST);
    desktop_event(EV_MOUNT);
    advance(250);
    assert(desktop_screen()->ints[INT_MOUNT] == PEO_BODYCAM_LEFT_CHEST && !requests);
    assert(desktop_screen()->ints[INT_EFFECTS] == 1);
    desktop_event(EV_EFFECTS);
    advance(250);
    assert(desktop_screen()->ints[INT_EFFECTS] == 0 && !requests);
#endif
    desktop_event(EV_APPLY);
    desktop_event(EV_APPLY);
    advance(600);
    assert(requests == 1 && peo_client_result() == PEO_ACCEPTED && !created && !attempts);
    assert(strstr(desktop_screen()->texts[TXT_STATUS], "12"));
    desktop_phone(0, 0, 0);
    phone = 0;
    handset = -1;
    acquired = 0;
    advance(500);
    assert(!created && attempts && !pad_mode);
    acquired = 1;
    advance(200);
    assert(created == 1 && valid && pad_mode == 2 + BODY);
    visible = 1;
    game_cam = 0;
    advance(150);
    if (BODY) {
        assert(feed == PEO_HUD_BODYCAM_ACTIVE && officer == 23);
        assert(!shown.effects && shown.mount == PEO_BODYCAM_LEFT_CHEST && fabsf(camera_pos.x - 3.9f) < .01f);
        pad.next = 1;
        advance(50);
        assert(officer == 71 && created == 1 && mounted_bone);
        make_vehicle(300,0,8.f);
        make_vehicle(312,1,27.f);
        pad.group_next = 1;
        advance(50);
        assert(shown.feed == PEO_HUD_FEED_DASH && !mounted_bone && !shown.effects && officer == 300);
        pad.group_next = 1;
        advance(50);
        pad.r2 = 255;
        advance(200);
        assert(shown.feed == PEO_HUD_FEED_AIR && officer == 312 && shown.zoom_x10 > 10);
        pad.r2 = 0;
        pad.group_next = 1;
        advance(50);
        assert(shown.feed == PEO_HUD_FEED_BODY && officer == 71 && mounted_bone && created == 1);
        assert(!shown.effects && shown.mount == PEO_BODYCAM_LEFT_CHEST);
    } else {
        assert(item == PEO_HUD_FPV_FLIGHT);
        pad.r2 = 255;
        advance(150);
        assert(camera_pos.z > initial.z && probes > 0);
    }
    pad.cancel = 1;
    advance(500);
    assert(restored == 1 && !mod_fpv_active() && !item && !feed);
    phone = 1;
    handset = PEO_PHONE_APP;
    desktop_phone(1, 0, 1);
    advance(1000);
    assert(requests == 1 && created == 1 && !desktop_screen()->ints[INT_BLOCKED]);
    peo_phone_files_stop();
    puts(BODY ? "PASS phone -> officer, dashcam, air zoom, retained mount and return" : "PASS phone -> FPV, flight and return");
    return 0;
}
