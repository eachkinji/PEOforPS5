#pragma once
#include "peo_phone.h"

/* One instance per app process. Updated only by the FruitBasket event thread. */
typedef enum {
    PEO_OFFLINE, PEO_READY, PEO_PENDING, PEO_ACCEPTED, PEO_REJECTED,
    PEO_BUSY, PEO_TIMEOUT, PEO_ERROR
} PeoResult;

void peo_client_init(enum PeoPhoneApp app);
void peo_client_poll(void);
int peo_client_send(int field, int value);
int peo_client_online(void);
/* A transient read failure hides the snapshot but keeps the pending reply. */
int peo_client_waiting(void);
uint64_t peo_client_session(void);
int peo_client_get(int field);
PeoResult peo_client_result(void);
