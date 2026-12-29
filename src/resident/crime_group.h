/* 已核验的同帮派成员可共享团伙现场。报案、写星及出警仍由各自入口负责。 */
#pragma once
#include "game_api.h"

void crime_group_reset(void);
void crime_group_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg);
/* 只读取已复核的现场成员，不执行原生查询。 */
uint32_t crime_group_scene(const PeoPedSnap *p);
uint32_t crime_group_radio(const PeoPedSnap *p, uint8_t *faction);
