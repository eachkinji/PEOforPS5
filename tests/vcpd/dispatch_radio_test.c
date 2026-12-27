/* Link the radio owner with just the shared control page and an audio sink. */
#include <assert.h>
#include <stdio.h>
#include "dispatch_radio.h"

uint64_t peo_ctrl_page_va;
static PeoControlPage ctrl;
static int playing;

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
    puts("PASS independent dispatch radio, simultaneous reports, wrap, modes and cancellation");
}
