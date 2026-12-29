/* 仅供游戏脚本线程使用。案件、出警轮数、近距辅助、死亡清理共用同一账本。 */
#pragma once
#include "game_api.h"

/* 每名嫌犯独立计时。只限制案件位置写回和地图移圈，目击仍逐帧记录。 */
#define LAW_POSITION_UPDATE_MS 500U

/* crime_catalog.h #055, #066. Never infer either offence from a dispatch ID. */
#define PEO_CRIME_THEFT_VEHICLE     0x43A9ECA1U
#define PEO_CRIME_DANGEROUS_DRIVING 0xAC89C840U

/* 原生上报和请求派警是两步。两者都没有警力到场的同步回执。 */
typedef enum PeoLawResult {
    PEO_LAW_REJECTED,
    PEO_LAW_SUBMITTED,
    PEO_LAW_DISPATCH_REQUESTED,
    PEO_LAW_DISPATCH_QUEUED,
    PEO_LAW_NATIVE_HANDOFF,  /* 已提交，调度由原生负责或对应 LAW 案已启用 */
    PEO_LAW_RETRY_PREPARE    /* 未受理。原证据保留到原有时限，重新核对后再试。 */
} PeoLawResult;

static inline int peo_law_same_target(PeoEntityRef ref, void *ped, uint32_t slot) {
    return ped && slot && peo_ent_exists(ref) && peo_resolve_entity_ref(&ref) == ped &&
           peo_entity_slot(ped) == slot;
}
/* 上报、加星可能同步替换组件。只读取同一实体当前的组件。 */
static inline void *peo_law_report_component(PeoEntityRef ref, void *ped, uint32_t slot) {
    if (!peo_law_same_target(ref, ped, slot) || peo_ent_is_dead(ref) ||
        peo_ped_is_fatally_injured(ref)) return NULL;
    return peo_get_c4a(slot);
}

void peo_law_restore_targets(PeoFrameCtx *ctx);
void peo_law_frame_begin(const PeoFrameCtx *ctx);
void peo_law_note_player_offense(uint32_t now_ms);
void peo_law_update_player_shield(const PeoFrameCtx *ctx);
void peo_law_release_player_shield(const PeoFrameCtx *ctx);
PeoLawResult peo_law_submit_officer(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                    uint32_t crime, int stars, int nonlethal);
PeoLawResult peo_law_submit_exchange(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos, int stars);
PeoLawResult peo_law_submit(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                            uint32_t crime, int stars, int nonlethal);
PeoLawResult peo_law_submit_accomplice(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                       uint32_t crime, int stars, int nonlethal);
PeoLawResult peo_law_submit_manual(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                   uint32_t crime, int stars, int nonlethal);
/* 证人安全计时已完成，法律组件准备前后均核对双方身份。 */
PeoLawResult peo_law_submit_witness(const PeoFrameCtx *ctx, const PeoPedSnap *suspect,
                                    const PeoPedSnap *witness, PeoVec3 pos, uint32_t crime, int stars);
/* 原案调度已提交或正在等该嫌犯的 LAW 案号时返回真。 */
int  peo_law_report(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                    uint32_t crime, int stars, int nonlethal);
int  peo_law_reinforce(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos);
int  peo_law_request_transport(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                               uint32_t incident);
void peo_law_clear(const PeoFrameCtx *ctx, PeoEntityRef ref);

/* 只有间接警情需要检查其他案件和消圈冷却。 */
int  peo_law_auto_allowed(const PeoFrameCtx *ctx, int require_no_circle);
int  peo_law_has_open_cases(void);
/* 所有自动报案共用身份检查。短暂缺样可保留已有记录，不能凭缓存提交。 */
typedef enum PeoDirectState {
    PEO_DIRECT_INVALID,
    PEO_DIRECT_MISSING,
    PEO_DIRECT_BUSY,
    PEO_DIRECT_READY
} PeoDirectState;
PeoDirectState peo_law_direct_state(const PeoFrameCtx *ctx, PeoEntityRef ref, void *actor, uint32_t slot);
int  peo_law_report_pending(PeoEntityRef ref);
/* 已受理的个人警情。地图和就近响应可提前使用，但不能据此认领原生案号。 */
typedef struct PeoLawResponse {
    PeoVec3 pos;
    uint32_t reported_ms;
    uint8_t stars, nonlethal, visible;
} PeoLawResponse;
int peo_law_response(const PeoPedSnap *p, PeoLawResponse *out);
/* 手机只读视图。保留拘捕中的原案，禁止读取未被目击的实时位置。 */
typedef struct PeoDutyCase {
    PeoVec3 last_seen;
    uint32_t reported_ms, incident, crime, dispatch_ms, last_sight_ms;
    uint8_t stars, visible, custody, dispatched, initial_only;
} PeoDutyCase;
int peo_law_duty_case(const PeoPedSnap *p, PeoDutyCase *out);
int peo_law_duty_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoPedSnap *out);
int peo_law_manual_receipt(PeoEntityRef ref, uint32_t slot, uint32_t reported_ms, uint32_t *incident);
int  peo_law_submit_busy(const PeoFrameCtx *ctx);
int  peo_law_is_accomplice(const PeoPedSnap *p);
void peo_law_note_offence(const PeoPedSnap *p);
void peo_law_confirm_carry(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars);
int  peo_law_arrest_pending(const PeoFrameCtx *ctx, PeoEntityRef ref);
int  peo_law_case_owned(PeoEntityRef ref, uint32_t incident);
int  peo_law_case_closed(PeoEntityRef ref, uint32_t incident);
/* 警方目击适用于所有案件。最后目击点的写回和清案权限仍限于 PEO 原案。 */
typedef enum PeoPoliceSight {
    PEO_SIGHT_NONE, PEO_SIGHT_NATIVE, PEO_SIGHT_NEAR, PEO_SIGHT_DIRECT, PEO_SIGHT_PLAYER
} PeoPoliceSight;
int peo_law_position_witnessed(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoPoliceSight sight);
PeoPoliceSight peo_law_sight_source(const PeoFrameCtx *ctx, const PeoPedSnap *p);
int  peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t incident);
int  peo_law_searching(PeoEntityRef ref, uint32_t incident);
PeoVec3 peo_law_search_center(const PeoPedSnap *p);
int  peo_law_witnessed_now(const PeoPedSnap *p);
void peo_law_note_sighting(const PeoPedSnap *p);
void peo_law_escalate_witnessed(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars);
/* 只用于目击到实际开火。案号和星级分帧回写时暂存本案的加星请求。 */
void peo_law_escalate_gunfire(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars, int assault_cop);
void peo_law_escalate_impact(const PeoFrameCtx *ctx, const PeoPedSnap *p);
int  peo_law_escalate_group(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars);
int  peo_law_cop_nearby(const PeoFrameCtx *ctx, const PeoPedSnap *p, float radius);
int  peo_law_cop_facing(const PeoPedSnap *cop, PeoVec3 target);
void peo_law_spot_once(const PeoFrameCtx *ctx, const PeoPedSnap *p);
static inline unsigned peo_law_patrol_quota(const PeoFrameCtx *ctx, const PeoConfig *cfg, int stars) {
    if (!cfg->pursuit_quota_boost || ctx->player_wanted_level || stars < 1 || stars > 5) return 0;
    const uint8_t quotas[] = {cfg->pursuit_quota1, cfg->pursuit_quota2, cfg->pursuit_quota3,
                              cfg->pursuit_quota4, cfg->pursuit_quota5};
    return quotas[stars - 1];
}
int peo_law_patrol_count(const PeoFrameCtx *ctx, const PeoPedSnap *suspect, PeoVec3 pos, float radius);
int  peo_law_pursuit_dispatch(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                              uint32_t incident, int initial);
void peo_law_pursuit_active(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t incident);
int peo_law_support_due(const PeoFrameCtx *ctx, const PeoPedSnap *p, uint32_t first_ms,
                         uint32_t repeat_ms, int *standby);
int  peo_law_eligible(const PeoPedSnap *p);
static inline int peo_law_has_incident(uint32_t id) {
    return id != 0U && id != PEO_INCIDENT_NONE;
}
