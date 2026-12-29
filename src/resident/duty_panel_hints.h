/* Read-only field guidance shared by the patrol HUD and VCPD phone. */
#pragma once
#include "peo_callout.h"
#include "peo_evidence.h"

static inline const char *duty_scene_hint(int id, int stage, int en) {
    if ((unsigned)id >= CO_COUNT || !id)
        return en ? "Respond to the marker" : "前往标记地点";
    if (id == CO_BAG_SNATCH)
        return en ? "Watch theft or stop circled suspect" : "观察抢包，或拦停黄圈嫌疑人查证";
    if (id == CO_DEALING)
        return en ? "Watch deal or stop circled suspect" : "观察交易，或拦停黄圈嫌疑人查证";
    if (id == CO_WRONGWAY)
        return en ? "Confirm wrong-way travel, then stop" : "先核实持续逆行再拦停";
    switch (peo_callouts[id].family) {
        case CO_CRASH:
            return en ? "Ends when the scene is clear" : "事故现场恢复安全后自动结束";
        case CO_SHOOTOUT:
            if (stage == 4) return en ? "Fire ceased / Clear when safe" : "交火已停，现场安全后自动结束";
            return en ? "Help police secure the scene" : "前往现场协助解除威胁";
        case CO_FOOT:
            return en ? "Stop suspect in the yellow circle" : "拦停黄圈内的嫌疑人并查证";
        default:
            return en ? "Stop and check the driver" : "拦停车辆并核查驾驶人";
    }
}

static inline const char *duty_subject_hint(int id, int facts, int en) {
    if ((id == CO_BAG_SNATCH || id == CO_DEALING) && (facts & DE_EXCHANGE))
        return en ? "Contact seen, check belongings" : "已目击接触，拦停核查随身物品";
    return duty_scene_hint(id, 0, en);
}
