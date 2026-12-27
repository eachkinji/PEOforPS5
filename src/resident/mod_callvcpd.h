/*
 * 模块 1：callVCPD（手柄与网页双端 911 报警、虚拟隐身锚点蓝圈、2D 调度电台控制）
 */
#pragma once
#include "game_api.h"

void mod_callvcpd_init(void);
void mod_callvcpd_tick(const PeoFrameCtx *ctx);
int  mod_callvcpd_dispatch(const PeoFrameCtx *ctx, int stars, int dispatch_mode);
int  mod_callvcpd_dispatch_crime(const PeoFrameCtx *ctx, int stars, int dispatch_mode, uint16_t crime_idx);
int  mod_callvcpd_report_npc(const PeoFrameCtx *ctx, PeoEntityRef target_ref, int stars, uint16_t crime_idx);
void mod_callvcpd_cancel_all(const PeoFrameCtx *ctx);
void     mod_callvcpd_set_scanner_override(uint8_t mode); /* 0=自动, 1=强制开, 2=强制关 */
uint8_t  mod_callvcpd_get_scanner_override(void);
uint8_t  mod_callvcpd_get_selected_stars(void);
void     mod_callvcpd_set_selected_stars(uint8_t stars);
uint16_t mod_callvcpd_get_crime_index(void);
void     mod_callvcpd_set_crime_index(uint16_t idx);
void     mod_callvcpd_shutdown(const PeoFrameCtx *ctx);
uint32_t mod_callvcpd_active_anchor_count(void);
PeoEntityRef mod_callvcpd_anchor_at(unsigned index, PeoVec3 *center);
