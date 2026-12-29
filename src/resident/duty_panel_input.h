/* One event per script tick. A forced close also invalidates nested pages. */
#pragma once

enum DutyPanelInput {
    DUTY_PANEL_NONE = 0,
    DUTY_PANEL_CLOSE,
    DUTY_PANEL_MENU,
    DUTY_PANEL_RADIO,
    DUTY_PANEL_BACKUP,
    DUTY_PANEL_UP,
    DUTY_PANEL_RIGHT,
    DUTY_PANEL_DOWN,
    DUTY_PANEL_LEFT,
    DUTY_PANEL_OK,
    DUTY_PANEL_BACK
};
