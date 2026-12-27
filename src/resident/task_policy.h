/* 脚本线程独占。只保存完整引用和计时，不缓存游戏指针，不调用游戏接口。 */
#pragma once
#include "game_api.h"

enum {
    PEO_TASK_CAP = PEO_MAX_SCANNED_PEDS + PEO_MAX_GANG_SLOTS + 4 * PEO_MAX_ARREST_SLOTS,
    PEO_HANDOFF_MS = 3000
};
typedef struct PeoTaskClaim {
    PeoEntityRef ped;
    uint8_t stage;
} PeoTaskClaim;
typedef struct PeoTaskRelease {
    PeoEntityRef ped;
    uint32_t ms;
} PeoTaskRelease;
typedef struct PeoTaskPolicy {
    PeoEntityRef player;
    uint32_t now, count, released;
    PeoTaskClaim claims[PEO_TASK_CAP];
    PeoTaskRelease handoff[PEO_MAX_GANG_SLOTS];
} PeoTaskPolicy;

static inline void task_policy_begin(PeoTaskPolicy *q, PeoEntityRef player, uint32_t now) {
    q->count = 0;
    if (!peo_ref_valid(player) || !peo_ref_equal(player, q->player)) q->released = 0;
    q->player = player;
    q->now = now;
    uint32_t kept = 0;
    for (uint32_t i = 0; i < q->released; ++i)
        if (now - q->handoff[i].ms < PEO_HANDOFF_MS) q->handoff[kept++] = q->handoff[i];
    q->released = kept;
}

static inline void task_policy_release(PeoTaskPolicy *q, PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    uint32_t i = 0;
    while (i < q->released && !peo_ref_equal(q->handoff[i].ped, ped)) ++i;
    if (i == PEO_MAX_GANG_SLOTS) {
        /* 极端连续收队时只淘汰最早交还记录，不覆盖本帧任务。 */
        i = 0;
        for (uint32_t j = 1; j < q->released; ++j)
            if (q->now - q->handoff[j].ms > q->now - q->handoff[i].ms) i = j;
    } else if (i == q->released) ++q->released;
    q->handoff[i] = (PeoTaskRelease){ped, q->now};
}

/* 同一模块可组合转身、站岗等动作。预检不占用指令名额。 */
static inline int task_policy_allow(PeoTaskPolicy *q, PeoEntityRef ped, uint8_t stage, int commit) {
    if (!peo_ref_valid(ped) || stage >= PEO_STAGE_COUNT) return 0;
    if (stage == PEO_STAGE_SHUTDOWN) return 1;
    if (stage != PEO_STAGE_ARREST)
        for (uint32_t i = 0; i < q->released; ++i)
            if (peo_ref_equal(ped, q->handoff[i].ped)) return 0;
    for (uint32_t i = 0; i < q->count; ++i)
        if (peo_ref_equal(ped, q->claims[i].ped)) return q->claims[i].stage == stage;
    if (q->count >= PEO_TASK_CAP) return 0;
    if (commit) q->claims[q->count++] = (PeoTaskClaim){ped, stage};
    return 1;
}
