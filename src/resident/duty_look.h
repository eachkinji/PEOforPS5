/* One owned, streamed collection. A zeroed record never owns a stage. */
#pragma once
#include "game_api.h"

typedef struct {
    uint64_t request;
    uint32_t type, handle;
    int owned;
} DutyLook;

int duty_look_capture(DutyLook *out, PeoEntityRef owner);
int duty_look_tailor(DutyLook *out, PeoEntityRef owner, PeoEntityRef source);
int duty_look_ready(const DutyLook *look); /* -1 expired, 0 streaming, 1 ready */
int duty_look_apply(const DutyLook *look, PeoEntityRef owner);
void duty_look_drop(DutyLook *look);
