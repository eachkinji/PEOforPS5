/* 自动报案唯一入口。暴露事实和受理结果，不保存证人快照或分配警员。 */
#pragma once
#include "law_events.h"

#define CRIME_REPORT_CAPACITY 16
#define CRIME_REPORT_TTL_MS 4000U

typedef enum CrimeSource {
    CR_CIVILIAN, CR_OFFICER, CR_DUTY, CR_OFFICER_HIT, CR_CROSSFIRE, CR_OPEN_GUN, CR_EXCHANGE, CR_ACCOMPLICE
} CrimeSource;

typedef struct CrimeReport {
    CrimeSource source;
    PeoVec3 scene;
    PeoEntityRef victim; /* 已确认时才填，跨帧仅用于诊断 */
    uint32_t crime, seen_ms, observer_slot;
    uint32_t group_scene; /* 仅共犯线索需要，不能用原生案号代替 */
    int stars;
    uint8_t nonlethal, player_melee, field_check, observed_driving;
    /* 路人安全计时、抢车及驶离条件由原证词持有，忙时留在那里复核。 */
    uint8_t testimony;
} CrimeReport;

typedef struct CrimeDecision {
    PeoLawResult result;
    int deferred; /* 未送入 LAW，不能记为已提交或派警排队 */
} CrimeDecision;

void crime_reports_reset(void);
int crime_reports_pending(void);
int crime_reports_direct_pending(const PeoPedSnap *actor);
/* 仅在等待本人行为的有力证据时跳过同一人的路人取证。 */
int crime_reports_offence_pending(const PeoPedSnap *actor);
void crime_reports_prioritize_testimony(PeoEntityRef ref, uint32_t slot);
/* 汇总本帧警情后再按人提交，允许新枪击升级队列中的旧近战。 */
void crime_reports_begin(const PeoFrameCtx *ctx, const PeoConfig *cfg, int allow_player_melee);
CrimeDecision crime_reports_offer(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                   const PeoPedSnap *actor, CrimeReport report,
                                   const PeoPedSnap *witness);
void crime_reports_flush(const PeoFrameCtx *ctx, const PeoConfig *cfg);
