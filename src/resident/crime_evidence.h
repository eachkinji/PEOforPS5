/* 仅供游戏脚本线程。按帧共享动作证据，不立案、不调度、不持有实体指针。 */
#pragma once
#include "game_api.h"

typedef struct CrimeEvidence {
    PeoEntityRef actor, victim;
    uint32_t time, slot;
    uint8_t shooting;
} CrimeEvidence;

/* 脚本帧入口。重置采样、清理互殴记录，并检查玩家和同伴先手。 */
void crime_evidence_frame(const PeoFrameCtx *ctx);
/* 只刷新缓存，不调用原生函数。同毫秒也可换帧，NULL 清空所有状态。 */
void crime_evidence_begin(const PeoFrameCtx *ctx);

/* 调用方仍须在原生查询前确认快照有效。阴性结果同样按人缓存。 */
int crime_evidence_shooting(const PeoFrameCtx *ctx, const PeoPedSnap *p);
int crime_evidence_jacking(const PeoFrameCtx *ctx, const PeoPedSnap *p);
int crime_evidence_melee_active(const PeoFrameCtx *ctx, const PeoPedSnap *p);
/* 原始近战对象只要求动作成立，供检查证人受袭和互殴先手，不当作有效犯罪。 */
PeoEntityRef crime_evidence_melee_target_raw(const PeoFrameCtx *ctx, const PeoPedSnap *p);
int crime_evidence_melee(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef *out);
int crime_evidence_defense(const PeoFrameCtx *ctx, const PeoPedSnap *p);
/* 仅返回当前开枪或有有效对象的近战。指针只在本帧、槽位未复用时有效。 */
const CrimeEvidence *crime_evidence_attack(const PeoFrameCtx *ctx, const PeoPedSnap *p);

/* 已通过报案条件的证据（包括本帧伤害补证）供路人读取，不改写原生动作。 */
int crime_evidence_note(const PeoFrameCtx *ctx, const PeoPedSnap *p, int shooting,
                        PeoEntityRef victim);
const CrimeEvidence *crime_evidence_peek(const PeoFrameCtx *ctx, const PeoPedSnap *p);
int crime_evidence_pending(void);
int crime_evidence_participant(PeoEntityRef ref);
void crime_evidence_consume(void);

/* 徒步公开持枪只认警员亲见。与订单、关系组和团伙状态无关。 */
#define CRIME_OPEN_GUN_RANGE 35.f
int crime_evidence_officer(const PeoFrameCtx *ctx, const PeoPedSnap *cop);
int crime_evidence_facing(const PeoPedSnap *observer, PeoVec3 pos);
int crime_evidence_same_space(const PeoFrameCtx *ctx, const PeoPedSnap *a, const PeoPedSnap *b);
int crime_evidence_cop_los(const PeoFrameCtx *ctx, const PeoPedSnap *cop, const PeoPedSnap *p);
int crime_evidence_gun_in_hand(const PeoFrameCtx *ctx, const PeoPedSnap *p);
