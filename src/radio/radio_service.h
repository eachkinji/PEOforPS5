#pragma once
#include "peo_radio.h"
#include "radio_live.h"

/* The application loop only hands off the newest snapshot and acknowledges
 * completed HUD frames. Database and configuration IO belong to the worker. */
int radio_service_start(RadioSession session);
int radio_service_poll(const PeoRadioBatch *batch, uint32_t acknowledged, PeoRadioFrame *frame);
void radio_service_stop(void);
