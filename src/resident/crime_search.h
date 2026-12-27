/* NPC 搜索显示。观察结果与当前帧 peds 下标一一对应，传入后立即消费。 */
#pragma once
#include "game_api.h"

typedef enum CrimeContactState {
    CRIME_CONTACT_SKIP,       /* 无需读取显示槽 */
    CRIME_CONTACT_HIDE,       /* 已结案、失能或不应显示 */
    CRIME_CONTACT_PENDING,    /* LAW 已受理，等个人案号。显示临时圈，暂不计入人数 */
    CRIME_CONTACT_OWNED,      /* PEO 已确认的个人案件 */
    CRIME_CONTACT_EXTERNAL    /* 原生案件，保留首次快照作为起点 */
} CrimeContactState;

typedef struct CrimeContact {
    PeoVec3 pos;              /* 自有案使用 LAW 保存的初报点或最后目击点 */
    uint32_t reported_ms;     /* 不由新目击刷新，0 也是有效时间 */
    uint8_t state, stars, seen; /* 确认案的 stars 来自原生快照 */
} CrimeContact;

void crime_search_reset(int remove_handles);
int  crime_search_tracks(uint32_t slot); /* 包括已计入人数、未分配到蓝圈的 NPC */
void crime_search_update(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                         const CrimeContact *contacts);
