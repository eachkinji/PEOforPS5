#pragma once

#include "peo_gang_factions.h"

/* Keep all saved 0..8 presets stable. Only the new choice follows the faction. */
enum PeoGangPreset {
    PEO_GANG_TEAM_STREET, PEO_GANG_TEAM_LIGHT, PEO_GANG_TEAM_CLOSE,
    PEO_GANG_TEAM_ASSAULT, PEO_GANG_TEAM_SUPPORT, PEO_GANG_TEAM_MARKSMAN,
    PEO_GANG_TEAM_HEAVY, PEO_GANG_TEAM_DEMOLITION, PEO_GANG_TEAM_RANDOM,
    PEO_GANG_TEAM_FACTION,
    PEO_GANG_WEAPON_DEFAULT = PEO_GANG_TEAM_FACTION,
    PEO_GANG_WEAPON_MAX = PEO_GANG_TEAM_FACTION
};

enum PeoGangRole {
    GR_MELEE, GR_PISTOL, GR_SMG, GR_SHOTGUN, GR_RIFLE, GR_MG, GR_SNIPER,
    GR_GRENADE, GR_ROCKET, GR_RANDOM
};

typedef struct PeoGangLoadout {
    const char *name;
    const char *description;
    unsigned char roles[4];
} PeoGangLoadout;

static inline int peo_gang_weapon_tier(int tier) {
    return (unsigned)tier <= PEO_GANG_WEAPON_MAX ? tier : PEO_GANG_WEAPON_DEFAULT;
}

/* The phone and the dispatcher read the same ordered roster. If a vehicle
 * has fewer seats than requested, the first N positions still apply. */
static inline const PeoGangLoadout *peo_gang_loadout(int tier) {
    static const PeoGangLoadout teams[] = {
        [PEO_GANG_TEAM_STREET] = {"街头队伍", "棒球棍、砍刀、撬棍随机分配",
            {GR_MELEE, GR_MELEE, GR_MELEE, GR_MELEE}},
        [PEO_GANG_TEAM_LIGHT] = {"轻装队伍", "手枪、冲锋枪、手枪、冲锋枪",
            {GR_PISTOL, GR_SMG, GR_PISTOL, GR_SMG}},
        [PEO_GANG_TEAM_CLOSE] = {"巷战队伍", "霰弹枪、冲锋枪、霰弹枪、手枪",
            {GR_SHOTGUN, GR_SMG, GR_SHOTGUN, GR_PISTOL}},
        [PEO_GANG_TEAM_ASSAULT] = {"突击队伍", "步枪、冲锋枪、步枪、霰弹枪",
            {GR_RIFLE, GR_SMG, GR_RIFLE, GR_SHOTGUN}},
        [PEO_GANG_TEAM_SUPPORT] = {"火力支援", "机枪、步枪、机枪、步枪",
            {GR_MG, GR_RIFLE, GR_MG, GR_RIFLE}},
        [PEO_GANG_TEAM_MARKSMAN] = {"远程支援", "狙击枪、步枪、冲锋枪、步枪",
            {GR_SNIPER, GR_RIFLE, GR_SMG, GR_RIFLE}},
        [PEO_GANG_TEAM_HEAVY] = {"重装队伍", "机枪、榴弹发射器、步枪、狙击枪",
            {GR_MG, GR_GRENADE, GR_RIFLE, GR_SNIPER}},
        [PEO_GANG_TEAM_DEMOLITION] = {"爆破队伍", "火箭发射器、步枪、冲锋枪、霰弹枪",
            {GR_ROCKET, GR_RIFLE, GR_SMG, GR_SHOTGUN}},
        [PEO_GANG_TEAM_RANDOM] = {"随机混编", "每波枪种不重复，不含爆炸物",
            {GR_RANDOM, GR_RANDOM, GR_RANDOM, GR_RANDOM}},
        [PEO_GANG_TEAM_FACTION] = {"帮派默认武装", "接单后按抽中的帮派配装",
            {GR_RANDOM, GR_RANDOM, GR_RANDOM, GR_RANDOM}}
    };
    _Static_assert(sizeof(teams) / sizeof(teams[0]) == PEO_GANG_WEAPON_MAX + 1, "missing preset");
    return &teams[peo_gang_weapon_tier(tier)];
}

/* The roster is resolved using the faction drawn once at dispatch. Before
 * that draw the phone exposes the generic description, never a guessed team. */
static inline const PeoGangLoadout *peo_gang_team_loadout(int tier, int faction) {
    static const PeoGangLoadout defaults[] = {
        [PEO_FACTION_FINAL_CHAPTER] = {"帮派默认武装", "霰弹枪、冲锋枪、霰弹枪、冲锋枪",
            {GR_SHOTGUN, GR_SMG, GR_SHOTGUN, GR_SMG}},
        [PEO_FACTION_KINGFISHERS] = {"帮派默认武装", "霰弹枪、步枪、步枪、霰弹枪",
            {GR_SHOTGUN, GR_RIFLE, GR_RIFLE, GR_SHOTGUN}},
        [PEO_FACTION_PTT] = {"帮派默认武装", "手枪、冲锋枪、手枪、冲锋枪",
            {GR_PISTOL, GR_SMG, GR_PISTOL, GR_SMG}},
        [PEO_FACTION_SAN4SAN] = {"帮派默认武装", "冲锋枪、步枪、冲锋枪、步枪",
            {GR_SMG, GR_RIFLE, GR_SMG, GR_RIFLE}},
        [PEO_FACTION_M7] = {"帮派默认武装", "步枪、霰弹枪、步枪、霰弹枪",
            {GR_RIFLE, GR_SHOTGUN, GR_RIFLE, GR_SHOTGUN}},
        [PEO_FACTION_KOLT] = {"帮派默认武装", "步枪、机枪、狙击枪、步枪",
            {GR_RIFLE, GR_MG, GR_SNIPER, GR_RIFLE}},
        [PEO_FACTION_GUARDIA] = {"帮派默认武装", "步枪、机枪、步枪、机枪",
            {GR_RIFLE, GR_MG, GR_RIFLE, GR_MG}},
        [PEO_FACTION_BLACK_MOTH] = {"帮派默认武装", "机枪、榴弹发射器、机枪、步枪",
            {GR_MG, GR_GRENADE, GR_MG, GR_RIFLE}}
    };
    _Static_assert(sizeof(defaults) / sizeof(defaults[0]) == PEO_GANG_FACTION_MAX + 1,
                   "missing faction roster");
    int id = peo_gang_faction_id(faction);
    if (peo_gang_weapon_tier(tier) == PEO_GANG_TEAM_FACTION && id) return &defaults[id];
    return peo_gang_loadout(tier);
}

static inline const char *peo_gang_weapon_name(int tier) {
    return peo_gang_loadout(tier)->name;
}

static inline const char *peo_gang_weapon_description(int tier) {
    return peo_gang_loadout(tier)->description;
}

static inline const char *peo_gang_team_member_name(int tier, int faction, int index) {
    static const char *const labels[] = {
        "近战武器", "手枪", "冲锋枪", "霰弹枪", "步枪", "机枪", "狙击枪",
        "榴弹发射器", "火箭发射器", "随机"
    };
    _Static_assert(sizeof(labels) / sizeof(labels[0]) == GR_RANDOM + 1, "missing role");
    return index >= 0 ? labels[peo_gang_team_loadout(tier, faction)->roles[(unsigned)index % 4U]] : "";
}

static inline const char *peo_gang_weapon_member_name(int tier, int index) {
    return peo_gang_team_member_name(tier, PEO_FACTION_RANDOM, index);
}

/* Before the random draw, warn if any eligible roster could issue a launcher. */
static inline int peo_gang_team_has_launcher(int tier, int faction, int size) {
    if (peo_gang_weapon_tier(tier) == PEO_GANG_TEAM_FACTION && !peo_gang_faction_id(faction))
        faction = PEO_FACTION_BLACK_MOTH;
    const PeoGangLoadout *team = peo_gang_team_loadout(tier, faction);
    for (int i = 0; i < size && i < 4; ++i)
        if (team->roles[i] == GR_GRENADE || team->roles[i] == GR_ROCKET) return 1;
    return 0;
}

static inline int peo_gang_weapon_has_launcher(int tier, int size) {
    return peo_gang_team_has_launcher(tier, PEO_FACTION_RANDOM, size);
}

static inline int peo_gang_weapon_explosive(int tier) {
    return peo_gang_weapon_has_launcher(tier, 4);
}
