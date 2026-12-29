/* Same quote on the phone and at the station. This account is separate
 * from in-game money. Only the resident can debit it after delivery. */
#pragma once
#include "peo_phone.h"

enum { PEO_DUTY_START_BALANCE = 750 };

typedef struct {
    const char *name;
    uint32_t weapon;
    int rounds, price;
} PeoDutySupply;

static inline const PeoDutySupply *peo_duty_supply(int role) {
    static const PeoDutySupply patrol = {"KVGA-12", 0x62315124U, 24, 300};
    static const PeoDutySupply swat = {"PD-90", 0x78F78BADU, 60, 500};
    return role == DUTY_ROLE_PATROL ? &patrol : role == DUTY_ROLE_SWAT ? &swat : 0;
}
