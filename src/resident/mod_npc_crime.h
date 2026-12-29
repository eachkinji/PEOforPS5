/*
 * 模块 3：目击报警与识别辅助。交通取证、搜索显示由模块内部协调。
 */
#pragma once
#include "game_api.h"

void     mod_npc_crime_init(void);
/* 仅传入本帧有行为证据且通过 peo_law_eligible 的目标。玩家不加入警员任务或路人名单。 */
int      mod_npc_crime_duty_witness(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                    const PeoPedSnap *p, float radius);
void     mod_npc_crime_note_attack(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                                   int shooting, PeoEntityRef victim);
void     mod_npc_crime_tick(const PeoFrameCtx *ctx);
/* 仅由 LAW 在从未收到回执、也未派警的自动报案到期时调用。 */
void     mod_npc_crime_unconfirmed(PeoEntityRef ref, uint32_t slot, uint32_t reported_ms);
/* 结束当前世界，清理案件冷却和显示资源，保留会话累计上报数。 */
void     mod_npc_crime_shutdown(const PeoFrameCtx *ctx);
uint32_t mod_npc_crime_report_total(void);
/* Radio 在蓝圈更新前读取当前帧。只返回已确认的外部案件，不延用旧帧位置。 */
int      mod_npc_crime_external(const PeoFrameCtx *ctx, int index, uint8_t *stars, uint8_t *visible);
/* 正在取证或待报的当事人与证人不得被分配新的环境事件。 */
int      mod_npc_crime_participant(PeoEntityRef ref);
int      mod_npc_crime_pending(void);
void     mod_npc_crime_prioritize_testimony(const PeoFrameCtx *ctx);
