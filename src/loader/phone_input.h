#pragma once

typedef enum {
    PEO_PAD_UNAVAILABLE,
    PEO_PAD_CALLBACK,
    PEO_PAD_NATIVE
} PeoPadMode;

/* 对应 ps5dbg_code_patch 的返回值。仅 2 能确认入口已变且未写入。
 * FruitBasket 自行处理应用导航，行人互动仍可使用游戏原生输入。 */
static inline PeoPadMode peo_pad_mode(int phone_apps, int result) {
    if (result == 0) return PEO_PAD_CALLBACK;
    if (phone_apps && result == 2) return PEO_PAD_NATIVE;
    return PEO_PAD_UNAVAILABLE;
}
