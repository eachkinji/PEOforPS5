/* 退出后仍保留最后一次有效采样。仅读 PEO 自身遥测，不在游戏线程做文件 IO。 */
#pragma once
#include <stddef.h>
#include "peo_ipc.h"

_Static_assert(offsetof(PeoTelemetry, active_blue_circles) == 20, "keep telemetry v8 offsets");
/* 采样需要覆盖 script_stage 及其后的两个实体槽位，止于状态字符串之前。 */
enum { PEO_SCRIPT_SAMPLE_BYTES = offsetof(PeoTelemetry, last_status_msg) };
_Static_assert(offsetof(PeoTelemetry, sample_other) + sizeof(uint32_t) == PEO_SCRIPT_SAMPLE_BYTES,
               "read both script subject slots without the status string or phone state");

typedef struct PeoScriptSample {
    uint32_t tick, game_ms, observations;
    uint8_t stage;
    uint32_t actor, other;
} PeoScriptSample;

static inline const char *peo_stage_name(unsigned stage) {
    static const char *const names[] = {
        "idle", "hud", "snapshot", "law", "world", "phone", "gang", "arrest",
        "police", "callouts", "crime", "map", "pursuit", "status", "shutdown",
        "contacts", "traffic", "witness", "report",
        "witness_scan", "witness_check", "witness_case", "intercept",
        "witness_pick", "witness_los", "witness_safe", "officer_report",
        "witness_damage", "witness_nearby", "witness_space", "cop_los", "witness_facing", "fpv", "bodycam", "duty"
    };
    _Static_assert(sizeof(names) / sizeof(*names) == PEO_STAGE_COUNT, "script stage names");
    return stage < PEO_STAGE_COUNT ? names[stage] : "unknown";
}

static inline void peo_sample_script(PeoScriptSample *s, const PeoTelemetry *tel) {
    uint8_t stage = tel->script_stage;
    if (tel->resident_alive != 1 || stage >= PEO_STAGE_COUNT) return;
    uint32_t actor = 0, other = 0;
    switch (stage) {
        case PEO_STAGE_WITNESS: case PEO_STAGE_REPORT:
        case PEO_STAGE_WITNESS_SCAN: case PEO_STAGE_WITNESS_CHECK: case PEO_STAGE_WITNESS_CASE:
        case PEO_STAGE_WITNESS_PICK: case PEO_STAGE_WITNESS_LOS: case PEO_STAGE_WITNESS_SAFE:
        case PEO_STAGE_WITNESS_SPACE: case PEO_STAGE_WITNESS_FACING: case PEO_STAGE_COP_LOS:
        case PEO_STAGE_OFFICER_REPORT: case PEO_STAGE_WITNESS_DAMAGE: case PEO_STAGE_WITNESS_NEARBY:
            actor = tel->sample_actor;
            other = tel->sample_other;
            break;
    }
    if (s->observations && s->tick == tel->tick_count && s->stage == stage &&
        s->actor == actor && s->other == other) {
        ++s->observations;
    } else {
        *s = (PeoScriptSample){tel->tick_count, tel->game_time_ms, 1U, stage, actor, other};
    }
}
