#pragma once

/* The selected profile (0 = draw at dispatch) is independent of the actual
 * faction on the current order. Gameplay tuning is local to this mod. */
enum PeoGangFaction {
    PEO_FACTION_RANDOM, PEO_FACTION_FINAL_CHAPTER, PEO_FACTION_KINGFISHERS,
    PEO_FACTION_PTT, PEO_FACTION_SAN4SAN, PEO_FACTION_M7, PEO_FACTION_KOLT,
    PEO_FACTION_GUARDIA, PEO_FACTION_BLACK_MOTH,
    PEO_GANG_FACTION_MAX = PEO_FACTION_BLACK_MOTH
};

static inline int peo_gang_faction_id(int id) {
    return (unsigned)id <= PEO_GANG_FACTION_MAX ? id : PEO_FACTION_RANDOM;
}

static inline const char *peo_gang_faction_name(int id) {
    static const char *const names[] = {
        "随机帮派", "终章摩托帮", "翠鸟帮", "PTT 青年帮", "San4San",
        "M7 帮", "寇特联帮", "加迪亚兄弟", "黑蛾帮"
    };
    _Static_assert(sizeof(names) / sizeof(names[0]) == PEO_GANG_FACTION_MAX + 1, "missing faction");
    return names[peo_gang_faction_id(id)];
}

static inline const char *peo_gang_faction_description(int id) {
    static const char *const descriptions[] = {
        "接单时抽签，增援沿用同一帮派",
        "巡航摩托 · 55 护甲 · 基础掩护 2.4 秒",
        "越野车队 · 45 护甲 · 基础掩护 4.2 秒",
        "街车与越野摩托 · 30 护甲 · 基础掩护 1.8 秒",
        "改装街车与厢车 · 50 护甲 · 基础掩护 6 秒",
        "肌肉车与面包车 · 65 护甲 · 基础掩护 9 秒",
        "皮卡与越野车 · 80 护甲 · 基础掩护 12 秒",
        "豪华 SUV · 90 护甲 · 基础掩护 18 秒",
        "重装车队 · 100 护甲 · 基础掩护 24 秒"
    };
    _Static_assert(sizeof(descriptions) / sizeof(descriptions[0]) == PEO_GANG_FACTION_MAX + 1, "missing description");
    return descriptions[peo_gang_faction_id(id)];
}
