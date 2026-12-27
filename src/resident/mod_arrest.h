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
int      mod_arrest_spawn_test(const PeoFrameCtx *ctx);
uint32_t mod_arrest_active_count(void);
/* 已核对嫌犯身份后使用。原生系统明确指定另一名警员时让出处理权。 */
int      mod_arrest_has_officer(uint32_t suspect_slot);
int      mod_arrest_other_officer(uint32_t suspect_slot, uint32_t cop_slot);
int      peo_on_raise_threat_state(void *inc, int new_state);
int      peo_on_c4a_raise_threat(void *c4a, int new_state);
