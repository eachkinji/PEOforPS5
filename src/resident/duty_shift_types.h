/* A preview carries only wardrobe and fleet choices. No actors or requests. */
#pragma once
#include <stdint.h>

enum DutyCarPlan { DUTY_CAR_AUTO, DUTY_CAR_STANIER, DUTY_CAR_RIOT, DUTY_CAR_PLANS };

static inline int duty_car_riot(int car, int tactical) {
    return car == DUTY_CAR_RIOT || (car != DUTY_CAR_STANIER && tactical);
}

typedef struct {
    uint8_t active, agency, uniform, tactical, automatic, riot, garage;
} DutyShiftView;
