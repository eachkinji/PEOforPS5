/*
 * 模块 6：游戏内 3D 手机双应用（Scaleform GFx 渲染与独立手机按键）
 * 通过原厂 GFx OnAcquire (0x01B53B30) 入口跳板运行，不改动 0x0A6CAFF0，与 LeonidaLoader 共存需实机验证。
 */
#pragma once
#include "game_api.h"
#include "duty_panel_input.h"

void mod_phone_ui_init(void);
void mod_phone_ui_script_tick(const PeoFrameCtx *ctx);
/* On frames between two script updates only sample and mask panel input. */
void mod_phone_ui_panel_frame(const PeoFrameCtx *ctx, uint32_t now_ms);
/* Script thread only. Consume one DutyPanelInput and acknowledge the
 * resulting menu visibility, including after non-input state changes. */
int mod_phone_ui_take_panel(void);
void mod_phone_ui_set_panel(int open);
void mod_phone_ui_suspend(void); /* 失去玩家/脚本上下文时仅撤销输入与页面 */
void mod_phone_ui_shutdown(void);

/* 导出给宿主跳板：运行在 GFx 渲染线程（由 0x20000+0x100 跳板尾调用） */
void peo_on_gfx_acquire(void *movie_wrapper);

/* 独立 3D 手机导航按键拦截（FruitBasket 模式下放行） */
int  peo_on_pad_read_state(int handle, void *pad_data);
