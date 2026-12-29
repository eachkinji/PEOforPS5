/* Link the radio owner with just the shared control page and an audio sink. */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "dispatch_radio.h"

uint64_t peo_ctrl_page_va;
static PeoControlPage ctrl;
static int playing;
static char logline[160];
static unsigned changes;
void peo_logf(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vsnprintf(logline, sizeof(logline), format, args);
    va_end(args);
    ++changes;
}

void peo_scanner_audio_apply(int active) {
    playing = active;
}

int main(void) {
    peo_ctrl_page_va = (uintptr_t)&ctrl;
    ctrl.magic = PEO_CTRL_MAGIC;
    ctrl.cfg.vcpd_enabled = ctrl.cfg.vcpd_scanner_audio = 1;
    ctrl.cfg.vcpd_scanner_mode = 99;
    dispatch_radio_init();
    assert(!dispatch_radio_mode() && !ctrl.tel.scanner_override);
    PeoFrameCtx frame = {.player_valid = 1};

    int32_t *v = ctrl.tel.phone.value;
    v[PH_DUTY_ACTIVE] = 1;
    const int states[] = { PH_DUTY_OFFER, PH_DUTY_SELECTED, PH_DUTY_EVENT_ACTIVE };
    for (int i = 0; i < 3; i++) {
        v[states[i]] = 17;
        dispatch_radio_tick(&frame, 0);
        assert(!playing); /* Stale publication after sign-out. */
        frame.player_on_duty = 1;
        dispatch_radio_tick(&frame, 0);
        assert(playing);
        dispatch_radio_set_mode(2);
        dispatch_radio_tick(&frame, 0);
        assert(!playing);
        dispatch_radio_set_mode(0);
        frame.player_on_duty = 0;
        v[states[i]] = 0;
    }
    v[PH_DUTY_ACTIVE] = 0;

    /* The VCPD tick precedes officer and civilian reports on the same frame. */
    for (int reverse = 0; reverse < 2; ++reverse) {
        frame.now_ms = reverse ? UINT32_MAX - 999U : 0;
        dispatch_radio_tick(&frame, 0);
        assert(!playing);
        dispatch_radio_report(&frame, reverse);
        dispatch_radio_report(&frame, !reverse);
        dispatch_radio_cancel_vcpd(&frame);
        assert(playing);
        frame.now_ms += 5999;
        dispatch_radio_tick(&frame, 0);
        assert(playing);
        ++frame.now_ms;
        dispatch_radio_tick(&frame, 0);
        assert(!playing);
    }

    dispatch_radio_report(&frame, 0);
    frame.now_ms += 4000;
    dispatch_radio_report(&frame, 0);
    frame.now_ms += 2000;
    dispatch_radio_tick(&frame, 0);
    assert(playing);
    dispatch_radio_set_mode(2);
    dispatch_radio_report(&frame, 1);
    assert(!playing && ctrl.tel.scanner_override == 2);
    dispatch_radio_set_mode(0);
    dispatch_radio_tick(&frame, 0);
    assert(!playing);

    ctrl.cfg.vcpd_scanner_audio = 0;
    dispatch_radio_set_mode(1);
    dispatch_radio_report(&frame, 0);
    assert(playing && ctrl.tel.scanner_override == 1);
    ctrl.cfg.vcpd_enabled = 0;
    dispatch_radio_report(&frame, 0);
    assert(!playing);
    ctrl.cfg.vcpd_enabled = ctrl.cfg.vcpd_scanner_audio = 1;
    dispatch_radio_set_mode(0);
    dispatch_radio_tick(&frame, 0);
    assert(!playing);

    dispatch_radio_report(&frame, 0);
    frame.mission_suspended = 1;
    dispatch_radio_tick(&frame, 1);
    assert(!playing);
    frame.mission_suspended = 0;
    dispatch_radio_tick(&frame, 0);
    assert(!playing);
    dispatch_radio_report(&frame, 0);
    dispatch_radio_shutdown();
    assert(!playing);
    dispatch_radio_tick(&frame, 0);
    assert(!playing);
    /* No map, no global incident, no local report. Alternate between two
     * NPCs and missing samples without dropping the channel. */
    frame.player_ref=(PeoEntityRef){1,1};
    frame.peds[0]=(PeoPedSnap){.ref={2,1},.ptr=&ctrl,.slot=2,.wanted_level=2,.incident_id=45};
    frame.peds[1]=(PeoPedSnap){.ref={3,1},.ptr=&frame,.slot=3,.wanted_level=3,.incident_id=46};
    frame.ped_count=2;
    frame.now_ms=UINT32_MAX-500;
    dispatch_radio_tick(&frame,0);
    assert(playing);
    assert(strstr(logline, "listen=1 reason=wanted_npc incidents=0"));
    unsigned opened = changes;
    frame.peds[0].is_cuffed=1;
    frame.now_ms+=7500;
    dispatch_radio_tick(&frame,0);
    assert(playing);
    frame.ped_count=0;
    frame.now_ms+=1499;
    dispatch_radio_tick(&frame,0);
    assert(playing && changes == opened);
    ++frame.now_ms;
    dispatch_radio_tick(&frame,0);
    assert(!playing && changes == opened+1 && strstr(logline, "listen=0 reason=idle"));
    frame.ped_count=2;
    dispatch_radio_tick(&frame,0);
    assert(playing);
    frame.peds[1].is_dead=1;
    ++frame.player_ref.hi;
    dispatch_radio_tick(&frame,0);
    assert(!playing);
    frame.peds[1].is_dead=0;
    dispatch_radio_set_mode(2);
    dispatch_radio_tick(&frame,0);
    assert(!playing);
    dispatch_radio_shutdown();
    puts("PASS independent dispatch radio, simultaneous reports, wrap, modes and cancellation");
}
