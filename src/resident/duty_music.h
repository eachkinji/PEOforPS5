#pragma once
#include "game_api.h"
#include "peo_ipc.h"

enum PeoDutyMusicState {
    DUTY_MUSIC_OFF    = 0,
    DUTY_MUSIC_LOW    = 1, /* 1-2 星目击追捕 */
    DUTY_MUSIC_HIGH   = 2, /* 3-5 星目击或活跃交火 */
    DUTY_MUSIC_SEARCH = 3  /* 失视搜寻缓冲 */
};

void    duty_music_init(void);
void    duty_music_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg);
void    duty_music_invalidate(void);
void    duty_music_shutdown(void);
uint8_t duty_music_state(void);
uint8_t duty_music_stars(void);
