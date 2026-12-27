#pragma once
#include <stdint.h>

typedef struct PeoFpvPad {
    uint8_t cancel, connected;
    uint8_t lx, ly, rx, ry, l2, r2;
    uint8_t previous, next;
    uint8_t group_previous, group_next;
} PeoFpvPad;

/* Script thread. 0 releases input, 1 drains held controls after exit, 2 steers,
 * 3 switches camera groups and channels, with right stick and zoom axes.
 * One direction edge per poll, in order. */
void peo_fpv_pad_poll(PeoFpvPad *out, unsigned mode, uint32_t now_ms);

/* Script thread. Availability can be queried with the handset open.
 * Once it closes, call from_phone(2 or 3) until 1 (acquired), -1 (blocked)
 * or the caller's deadline. 0 only observes input. Abort with poll(0). */
int peo_fpv_pad_supported(void);
int peo_fpv_pad_from_phone(unsigned mode, uint32_t now_ms);
