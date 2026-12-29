/* Script-thread view of the pending shift. Actual delivery is still a
 * separate, validated PH_DUTY_GARAGE command after the user clocks in. */
#pragma once
#include "duty_shift_types.h"
#include "duty_fleet.h"
#include "peo_phone.h"

static const char *dp_shift_car_name(int car, int en) {
    if (car == DUTY_CAR_STANIER) return "Stanier G2";
    if (car == DUTY_CAR_RIOT) return "Riot";
    return en ? "Auto" : "自动";
}

static void dp_shift_view(DutyShiftView *out, const int32_t *v, int role, int car, int en) {
    (void)en;
    *out = (DutyShiftView){0};
    if (!v || v[PH_DUTY_ACTIVE] || (unsigned)v[PH_DUTY_AGENCY] >= 3 ||
        (unsigned)v[PH_DUTY_UNIFORM] >= 3) return;
    if ((unsigned)car >= DUTY_CAR_PLANS) car = DUTY_CAR_AUTO;
    out->active = 1;
    out->agency = (uint8_t)v[PH_DUTY_AGENCY];
    out->uniform = (uint8_t)v[PH_DUTY_UNIFORM];
    out->tactical = role == DUTY_ROLE_SWAT;
    out->automatic = car == DUTY_CAR_AUTO;
    out->riot = (uint8_t)duty_car_riot(car, out->tactical);
    out->garage = (uint8_t)(v[PH_DUTY_CAR] & 3);
}
