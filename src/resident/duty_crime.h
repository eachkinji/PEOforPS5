/* Display and priority rules shared by the resident and the VCPD app. */
#pragma once
#include "peo_phone.h"
#include "peo_duty_text.h"
#include "vcpd_text.h"

_Static_assert(DUTY_CATALOG_LIMIT == PEO_CRIME_CATALOG_COUNT + DUTY_CATALOG_BASE, "Update duty catalogue");
static inline const char *peo_duty_crime(unsigned kind, int english) {
    if (kind >= DUTY_CALLOUT_BASE && kind < DUTY_CALLOUT_BASE + CO_COUNT)
        return peo_callouts[kind - DUTY_CALLOUT_BASE].name[!!english];
    if (kind >= DUTY_CATALOG_BASE && kind < DUTY_CATALOG_LIMIT)
        return vcpd_crime_name((uint16_t)(kind - DUTY_CATALOG_BASE), !!english);
    return duty_kind_text[kind < DUTY_CATALOG_BASE ? kind : 0][!!english];
}

/* Priority tiers refer to the fixed game crime catalogue (see crime_catalog.h). */
static inline int duty_response_tier(int kind, int stars) {
    if (kind >= DUTY_CALLOUT_BASE && kind < DUTY_CALLOUT_BASE + CO_COUNT)
        return peo_callouts[kind - DUTY_CALLOUT_BASE].risk;
    int crime = kind - DUTY_CATALOG_BASE;
    if (kind == 6 || crime == 2 || crime == 7 || crime == 9 || crime == 13 || crime == 17)
        return 2; /* Officer attacked or kidnapped */
    return kind == 2 || kind == 3 || stars >= 3 || crime == 0 || crime == 10 ||
           crime == 12 || (crime >= 29 && crime <= 32);
}
