#pragma once
#include "game_api.h"
#include "officer_status.h"

#define AI_MAX_ENGAGED 16
#define AI_RETASK_MS 1200U
#define POLICE_APPROACH_MS 1200U

typedef struct AiEngagedCop {
    PeoEntityRef cop, target;
    uint32_t task_ms, contact_ms, target_slot, incident, cop_slot;
    uint8_t backoff, targeted, redirected, confirmed, cordon;
} AiEngagedCop;

/* 路线保持和发令冷却共用上次实际下达的指令，均不代表警员仍在现场。 */
enum PoliceOrder { POLICE_RESPOND, POLICE_APPROACH, POLICE_COMBAT, POLICE_CORDON, POLICE_INTERCEPT,
                   POLICE_RELEASED };
typedef struct PatrolResponse {
    PeoEntityRef cop, target;
    uint32_t cop_slot, target_slot, reported_ms, sent_ms, matched_ms;
    PeoVec3 pos;
    uint32_t incident;
    enum PoliceOrder order;
} PatrolResponse;

typedef struct PoliceRoster {
    AiEngagedCop engaged[AI_MAX_ENGAGED];
    PatrolResponse responses[AI_MAX_ENGAGED], recent[AI_MAX_ENGAGED * 2];
} PoliceRoster;
extern PoliceRoster g_police_roster;

/* 只保存完整引用及槽位。拘捕会话、拦截路线、步警分别负责释放自己的配对。 */
OfficerStatus police_assignment_status(const PeoFrameCtx *ctx, const PeoPedSnap *cop);
void police_assignment_begin(const PeoFrameCtx *ctx);
void police_assignment_reset_foot(void);
int police_assignment_continue_approach(const PeoPedSnap *cop, const PeoPedSnap *suspect,
                                        uint32_t now, uint32_t *sent_ms);
void police_assignment_custody(int index, PeoEntityRef target, PeoEntityRef cop,
                               PeoEntityRef driver, PeoEntityRef partner);
int police_assignment_intercept(const PeoPedSnap *cop, const PeoPedSnap *partner,
                                PeoEntityRef target, uint32_t slot, uint32_t incident,
                                uint32_t now, uint32_t delay);
void police_assignment_end_intercept(void);
int police_assignment_intercepting(PeoEntityRef cop);
PeoEntityRef police_assignment_target(PeoEntityRef cop);
int police_assignment_contact(const PeoFrameCtx *ctx, const PeoPedSnap *cop,
                              const PeoPedSnap *suspect, float radius);

/* 返回当前记录，未命中时返回空位或最旧记录。读取前须复核警员引用。 */
PatrolResponse *police_assignment_last(PeoEntityRef cop, uint32_t now);
void police_assignment_engage(const AiEngagedCop *pair, uint32_t now, int cordon);
int police_assignment_ready(const PeoPedSnap *cop, PeoEntityRef target,
                            enum PoliceOrder order, uint32_t now, uint32_t delay);
