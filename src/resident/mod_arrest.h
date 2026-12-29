/*
 * 模块 5：ArrestNPC（非致命制服、原生/兜底上铐、搜寻警车与押送驶离）
 */
#pragma once
#include "game_api.h"

void     mod_arrest_init(void);
/* 脚本线程在读档、任务保护、停用和退出时立即撤销威胁许可，无需 Native。 */
void     mod_arrest_invalidate_snapshot(void);
void     mod_arrest_tick(const PeoFrameCtx *ctx);
void     mod_arrest_shutdown(const PeoFrameCtx *ctx);
uint32_t mod_arrest_active_count(void);
/* 已核对嫌犯身份后使用。原生系统明确指定另一名警员时让出处理权。 */
int      mod_arrest_has_officer(uint32_t suspect_slot);
int      mod_arrest_other_officer(uint32_t suspect_slot, uint32_t cop_slot);
/* 玩家现场控制占用同一份嫌犯名额，绝不把玩家填进 AI 警员名单。 */
int      mod_arrest_field_claim(const PeoPedSnap *sus);
int      mod_arrest_field_owns(PeoEntityRef ref, uint32_t slot);
void     mod_arrest_field_status(PeoEntityRef ref, uint32_t slot, int cuffed, int aboard);
void     mod_arrest_field_release(PeoEntityRef ref, uint32_t slot);
int      mod_arrest_field_transfer(const PeoFrameCtx *ctx, const PeoPedSnap *sus);
int      peo_on_raise_threat_state(void *inc, int new_state);
int      peo_on_c4a_raise_threat(void *c4a, int new_state);
