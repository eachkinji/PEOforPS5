/*
 * 引擎代码补丁状态协同接口
 * 注：PS5 游戏内 .text 段为只读执行，CTaskArrestPed 三处 5 字节补丁由宿主注入器
 *     通过 ps5debug-NG 安全写入并在卸载时自动回滚，此处负责驻留侧状态感知与自检。
 */
#pragma once
#include <stdint.h>

/* 检查 CTaskArrestPed 三处 IsLocalPlayer->HasC4A 补丁是否均处于生效状态 */
int  peo_patches_arrest_active(void);

/* 核验游戏内存中的三处补丁位点实际 rel32 目标是否指向 PS5_RVA_FN_HAS_C4A */
uint8_t peo_patches_verify_in_memory(void);
