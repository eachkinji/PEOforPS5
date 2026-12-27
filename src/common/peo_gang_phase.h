#pragma once

/* Stable, read-only order progress shared by the two gang phone interfaces. */
enum PeoGangPhase {
    PEO_GANG_PHASE_IDLE, PEO_GANG_PHASE_ASSEMBLING, PEO_GANG_PHASE_DRIVING,
    PEO_GANG_PHASE_COMBAT, PEO_GANG_PHASE_RESOLVED, PEO_GANG_PHASE_LEAVING,
    PEO_GANG_PHASE_SUPPORT, PEO_GANG_PHASE_CONTROL, PEO_GANG_PHASE_BOARDING,
    PEO_GANG_PHASE_TRANSPORT, PEO_GANG_PHASE_ON_SITE, PEO_GANG_PHASE_DONE,
    PEO_GANG_PHASE_HOLDING
};

static inline const char *peo_gang_phase_name(int phase) {
    static const char *const labels[] = {
        "待命", "正在集结", "正在赶往", "正在交火",
        "目标已解决", "正在撤离", "撤离支援", "控制目标",
        "押送上车", "押送途中", "抵达现场", "订单完成",
        "正在占点"
    };
    _Static_assert(sizeof(labels) / sizeof(labels[0]) == PEO_GANG_PHASE_HOLDING + 1, "missing phase");
    return labels[(unsigned)phase <= PEO_GANG_PHASE_HOLDING ? phase : PEO_GANG_PHASE_IDLE];
}
