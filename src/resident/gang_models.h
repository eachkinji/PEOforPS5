#pragma once
#include <stdint.h>
#include "peo_gang_factions.h"

/* Full 64-bit pedestrian keys, not the 32-bit name hashes. Source:
 * https://kerosene.gg/research/database/peds/ (1.0.2.1). Prefer regular
 * members, guards and female members. Avoid named/mission leaders.
 * PTT has no named ped in this catalogue. The cmp_goods pair in the
 * Gangs category is a candidate based on PTT's goods-store encounter,
 * not a verified faction mapping. Never copy local civilians. */
static const uint64_t g_faction_peds[][3] = {
    [PEO_FACTION_FINAL_CHAPTER] = {0xF409F72CEE49EDE6ULL, 0x760B47539CCB62EFULL, 0x1FBF3726A9B86031ULL}, /* finalchapter */
    [PEO_FACTION_KINGFISHERS]  = {0xC6781EFA67D2DAE7ULL, 0x9BF5447492AEEFE2ULL, 0xE04258F0C2377648ULL}, /* kingfishers */
    [PEO_FACTION_PTT]          = {0x7762B0CFE2AE1A4AULL, 0xDC878CBED95A646DULL, 0},                     /* cmp_goods */
    [PEO_FACTION_SAN4SAN]      = {0xBC50B64D025B33B9ULL, 0xB878414F80DF5B42ULL, 0x339426C6C267F239ULL}, /* san4san */
    [PEO_FACTION_M7]           = {0x738D7DEA1347CCC9ULL, 0x704825B738D59AD6ULL, 0xE0C62E31266A361AULL}, /* m7mara */
    [PEO_FACTION_KOLT]         = {0xBC9FF63ECE77DB3CULL, 0x575AB5E9B00466E4ULL, 0x31409CE62C250BDEULL}, /* koltandassoc */
    [PEO_FACTION_GUARDIA]      = {0x3A978560BD62CDE3ULL, 0x47A40FB31D871395ULL, 0xD507B1E6ED90A635ULL}, /* guardia */
    [PEO_FACTION_BLACK_MOTH]   = {0xB71CA950F8EADFE5ULL, 0xE3A74C7B8720055EULL, 0x9739BBF778300C33ULL}, /* polillanegra */
};
_Static_assert(sizeof(g_faction_peds) / sizeof(*g_faction_peds) == PEO_GANG_FACTION_MAX + 1,
               "missing faction ped pool");

/* Additional named variants for recognition only. The phone and spawn
 * pool keep their existing eight choices. These keys are from the same
 * 1.0.2.1 ped table as g_faction_peds. Never use a shared encounter model. */
enum {
    GROUP_CASH_CITY = PEO_GANG_FACTION_MAX + 1, GROUP_FAP, GROUP_ITALIAN_MAFIA,
    GROUP_COA_CARTEL
};
_Static_assert(GROUP_COA_CARTEL <= UINT8_MAX, "group faction must fit in a byte");

/* 只有明确属于某一帮派的完整模型键可用于识别原生角色。
 * cmp_goods 只作生成素材，PTT 必须有本人实际入队的记录。 */
static inline int gang_model_faction(uint64_t model) {
    if (!model) return 0;
    for (int faction = 1; faction <= PEO_GANG_FACTION_MAX; ++faction) {
        if (faction == PEO_FACTION_PTT) continue;
        for (unsigned i = 0; i < sizeof(g_faction_peds[0]) / sizeof(g_faction_peds[0][0]); ++i)
            if (model == g_faction_peds[faction][i]) return faction;
    }
    switch (model) {
        case 0x82CE64EDB982F29BULL: return PEO_FACTION_FINAL_CHAPTER;
        case 0x259B29E87849AFEEULL: return PEO_FACTION_KINGFISHERS;
        case 0x9F0F8592F1316C90ULL:
        case 0xAC15C475079DB8C2ULL: return PEO_FACTION_SAN4SAN;
        case 0x6EE1534010E24B98ULL:
        case 0x3A9068264B217056ULL: return PEO_FACTION_M7;
        case 0x28A737E2064ED4DCULL: return PEO_FACTION_KOLT;
        case 0xAD1E45F84BBCB6C0ULL: return PEO_FACTION_GUARDIA;
        case 0x99AAB817C549B47EULL:
        case 0xA7612A347C55134DULL:
        case 0x7905F33CCFC2E4E3ULL: return PEO_FACTION_BLACK_MOTH;
        case 0xBD770653856867A6ULL:
        case 0x724ABB11BF7F968FULL: return GROUP_CASH_CITY;
        case 0x2565FF1B35C166F7ULL:
        case 0xDB2B16EA614DF668ULL:
        case 0x206AF37D527CB3E0ULL:
        case 0x344FA2B9A6AEA164ULL: return GROUP_FAP;
        case 0x60EF4825CE79BDFEULL:
        case 0xB8728E14ED8561C8ULL:
        case 0x89EA2441B3E2733EULL: return GROUP_ITALIAN_MAFIA;
        case 0x052C28DD4E645BE0ULL: return GROUP_COA_CARTEL;
        default: return 0;
    }
}
