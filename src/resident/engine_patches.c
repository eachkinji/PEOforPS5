/*
 * 引擎代码补丁状态读取实现
 *
 * 注意：PS5 eboot.bin .text 代码段为 XOM 只执行不可读页（PF_X=1），
 * 驻留模块严禁在用户态直接读取代码段地址，否则会立刻触发硬件页错误崩溃；
 * 补丁字节已由宿主在注入阶段通过 ps5debug-NG 内核态校验并写入 ctrl->tel.arrest_patches_applied。
 */
#include "engine_patches.h"
#include "crt_mini.h"

uint8_t peo_patches_verify_in_memory(void) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC) return 0;
    return ctrl->tel.arrest_patches_applied;
}

int peo_patches_arrest_active(void) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC) return 0;
    if (!ctrl->cfg.arrest_patch_is_local) return 0;
    return (ctrl->tel.arrest_patches_applied == 3) ? 1 : 0;
}
