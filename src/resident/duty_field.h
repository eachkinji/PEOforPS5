/* 仅从游戏脚本线程调用。主案和警局范围由值班台确认，现场另核原人、原案及控制权。 */
#pragma once
#include "game_api.h"

void duty_field_reset(const PeoFrameCtx *ctx);
void duty_field_update(const PeoFrameCtx *ctx, int at_station);
int  duty_field_command(const PeoFrameCtx *ctx, int field, const PeoPedSnap *p,
                        uint32_t incident, int at_station);
int  duty_field_stage(void);
int  duty_field_owns(PeoEntityRef ref);
/* 1 警局已回读消星，2 AI 已接管，4 警告放行，5 开罚后放行，6 无罚放行。
 * 开具罚单本身仍可继续调查，不结案。结果只能领取一次。 */
int  duty_field_take_result(void);
