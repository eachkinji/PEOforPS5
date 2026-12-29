#pragma once
#include "radio_db.h"
#include <string.h>

/* Short descriptions of speech contexts that may postdate a user's G6SB
 * database. These are summaries, never a reconstruction of spoken words. */
static int radio_context_summary(uint32_t key, RadioMatch *out) {
    static const struct { uint32_t id, role; const char *zh, *en; } labels[] = {
        {0x01081322u, 7, "搜寻被盗卡车", "Searching for a stolen truck"},
        {0x0278A938u, 7, "搜寻被盗摩托车", "Searching for a stolen bike"},
        {0x0588397Fu, 7, "前往搜寻涉案车辆", "Vehicle search underway"},
        {0x06998CFFu, 7, "尚未发现涉案车辆", "Vehicle not located"},
        {0x0A776291u, 7, "请求提供车辆特征", "Vehicle description requested"},
        {0x1934A7F1u, 7, "结束车辆搜寻", "Vehicle search ending"},
        {0x1E10893Fu, 7, "尚未发现涉案轿车", "Car not located"},
        {0x01DEE5F2u, 8, "请求更新嫌疑人位置", "Request for suspect location"},
        {0x041A2F08u, 8, "已收到嫌疑人位置", "Suspect location received"},
        {0x04AEB1A5u, 8, "跟丢女性嫌疑人", "Female suspect out of sight"},
        {0x0593E398u, 7, "前往加油站抢劫现场", "Responding to gas station robbery"},
        {0x06D3742Du, 7, "前往餐厅抢劫现场", "Responding to restaurant robbery"},
        {0x080B8947u, 7, "前往枪击现场", "Responding to active shooter"},
        {0x09436817u, 7, "前往电器店抢劫现场", "Responding to electronics store robbery"},
        {0x098B9756u, 8, "询问是否看见目标", "Checking visual contact"},
        {0x09911885u, 7, "前往酒吧抢劫现场", "Responding to bar robbery"},
        {0x0A0555C3u, 7, "前往武器店抢劫现场", "Responding to gun shop robbery"},
        {0x0AF78CD1u, 8, "无法跟上目标", "Unable to keep pace"},
        {0x0C966899u, 8, "跟丢男性嫌疑人", "Male suspect out of sight"},
        {0x0CED02ACu, 8, "失去目标视野", "Visual contact lost"},
        {0x0D215973u, 7, "前往车库抢劫现场", "Responding to garage robbery"},
        {0x0D3D0A3Du, 7, "前往餐厅抢劫现场", "Responding to restaurant robbery"},
        {0x0DFF4FE7u, 7, "前往食品店抢劫现场", "Responding to deli robbery"},
        {0x0EA82B4Eu, 8, "请求用探照灯跟踪目标", "Spotlight requested"},
        {0x10DD929Du, 7, "前往快餐店抢劫现场", "Responding to fast food robbery"},
        {0x112212E2u, 7, "前往正在发生的抢劫现场", "Responding to robbery in progress"},
        {0x13F86BBDu, 8, "保持探照灯照射", "Keeping spotlight on target"},
        {0x1471BADFu, 7, "从东侧赶往现场", "Approaching from the east"},
        {0x14D0044Bu, 7, "从北侧赶往现场", "Approaching from the north"},
        {0x1566CC1Eu, 7, "从南侧赶往现场", "Approaching from the south"},
        {0x19E5D15Du, 8, "跟丢嫌疑人", "Suspect out of sight"},
        {0x1BA23515u, 7, "从西侧赶往现场", "Approaching from the west"},
        {0x1D1E8101u, 7, "前往餐厅抢劫现场", "Responding to restaurant robbery"},
        {0x1D2E710Bu, 7, "前往仓库抢劫现场", "Responding to warehouse robbery"},
        {0x19B67BBCu, 7, "赶往现场，涉及男性嫌疑人", "Responding to report of a male suspect"},
    };
    for (unsigned i = 0; i < sizeof(labels) / sizeof(labels[0]); ++i) {
        if (labels[i].id != key) continue;
        *out = (RadioMatch){.track = key | 0x80000000u, .role = labels[i].role,
                           .channel = 3, .candidate = 1};
        strcpy(out->zh, labels[i].zh);
        strcpy(out->original, labels[i].en);
        return 1;
    }
    return 0;
}
