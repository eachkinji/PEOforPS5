#pragma once

/* Read-only display values. A native action is evidence of behavior, never
 * evidence of a radio order. Keep it separate from PoliceOrder cooldowns. */
typedef enum OfficerStatus {
    OFFICER_UNKNOWN,
    OFFICER_RESPOND, OFFICER_APPROACH, OFFICER_COMBAT, OFFICER_CORDON,
    OFFICER_INTERCEPT, OFFICER_ARREST, OFFICER_ESCORT,
    OFFICER_FIGHTING, OFFICER_ARRESTING, OFFICER_FLEEING,
    OFFICER_FALLEN, OFFICER_STATUS_COUNT
} OfficerStatus;
