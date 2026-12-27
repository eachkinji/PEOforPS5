/* 只取证。样本中的角色指针借用本轮快照，由调用者在当前帧消费。 */
#pragma once
#include "game_api.h"

#define CRIME_TRAFFIC_MAX_IMPACTS 8U

typedef struct CrimeImpact {
    const PeoPedSnap *driver;
    const PeoPedSnap *victim; /* 行人或警车内的警员，空警车为 NULL */
    PeoEntityRef vehicle, patrol;
} CrimeImpact;

void crime_traffic_reset(void);
int crime_traffic_driver(const PeoPedSnap *p, PeoEntityRef *vehicle_out);
unsigned crime_traffic_scan(const PeoFrameCtx *ctx, int watch_patrols,
                            CrimeImpact out[CRIME_TRAFFIC_MAX_IMPACTS]);
