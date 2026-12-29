/* Drive the FruitBasket desktop event loop with real, isolated settings files. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"
#include "files.h"

#ifndef PEO_RADIO_DESKTOP
#error Radio tests require their own settings directory
#endif

static PeoRadioSettings saved(void) {
    PeoRadioSettings s;
    assert(phone_read_file(PEO_RADIO_CONFIG, &s, sizeof(s)) && peo_radio_valid(&s));
    return s;
}

int main(void) {
    remove(PEO_RADIO_CONFIG);
    remove(PEO_RADIO_STATE);
    desktop_start();
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_V036);
    const struct desktop_screen *view = desktop_screen();
    desktop_phone(1, 0, 1);
    desktop_advance(600);
    assert(strstr(view->texts[TXT_STATUS], "未连接"));
    assert(view->ints[INT_POLICE] && view->ints[INT_RADIO] && view->ints[INT_MUSIC]);
    assert(!strcmp(view->texts[TXT_HOLD], "5 秒"));
    assert(!strcmp(view->texts[TXT_SIZE], "中"));
    assert(!strcmp(view->texts[TXT_REVIEW], "中文"));
    desktop_event(EV_PREVIEW);
    assert(strstr(view->texts[TXT_STATS], "先启动"));
    desktop_event(EV_MUSIC);
    desktop_event(EV_MUSIC);  /* Button auto-repeat cannot reverse a switch. */
    assert(!view->ints[INT_MUSIC] && saved().serial == 1 && !saved().preview);
    desktop_event(EV_RADIO | PHONE_EV_LEFT);
    desktop_event(EV_POLICE);
    PeoRadioSettings s = saved();
    assert(!s.radio && !s.music && !s.police);
    desktop_event(EV_SIZE);
    assert(saved().size == 2 && !strcmp(view->texts[TXT_SIZE], "大"));
    desktop_event(EV_SUBTITLE | PHONE_EV_LEFT);
    assert(saved().language == 2 && !strcmp(view->texts[TXT_REVIEW], "原文"));
    for (int i=0; i<5; ++i) desktop_event(EV_HOLD | PHONE_EV_LEFT);
    assert(saved().hold_ms == 15000);
    desktop_event(EV_HOLD);
    assert(saved().hold_ms == 1000 && saved().serial == 11);
    desktop_phone(1, 1, 0);
    desktop_event(EV_POLICE);
    assert(!saved().police);
    desktop_phone(1, 0, 1);
    assert(!view->ints[INT_MUSIC] && !view->ints[INT_RADIO]);
    assert(!strcmp(view->texts[TXT_HOLD], "1 秒"));
    assert(!strcmp(view->texts[TXT_CARD], "详细"));
    desktop_event(EV_CARD);
    assert(saved().card_mode == PEO_CARD_COMPACT);
    desktop_event(EV_CARD | PHONE_EV_LEFT);
    assert(saved().card_mode == PEO_CARD_DETAIL);
    s = saved();
    s.version = 1;
    assert(phone_replace(PEO_RADIO_CONFIG, &s, PEO_RADIO_V1_BYTES));
    /* Reopen with a legacy file so this press is not auto-repeat. */
    desktop_phone(1, 0, 0);
    desktop_phone(1, 0, 1);
    assert(!strcmp(view->texts[TXT_CARD], "详细"));
    desktop_event(EV_CARD | PHONE_EV_LEFT);
    assert(saved().card_mode == PEO_CARD_OFF && saved().hold_ms == 1000 && !saved().music);
    assert(saved().music_position == PEO_MUSIC_RIGHT);
    s = saved();
    s.version = 2;
    assert(phone_replace(PEO_RADIO_CONFIG, &s, PEO_RADIO_V2_BYTES));
    desktop_phone(1, 0, 0);
    desktop_phone(1, 0, 1);
    assert(!strcmp(view->texts[TXT_POSITION], "右侧"));
    desktop_event(EV_POSITION | PHONE_EV_LEFT);
    assert(saved().music_position == PEO_MUSIC_BOTTOM && saved().card_mode == PEO_CARD_OFF);
    assert(!strcmp(view->texts[TXT_POSITION], "底部"));
    desktop_event(EV_POSITION);
    assert(saved().music_position == PEO_MUSIC_RIGHT);
    assert(saved().radio_position == PEO_SHOW_RIGHT);
    desktop_event(EV_PROGRAM | PHONE_EV_LEFT);
    assert(saved().radio_position == PEO_SHOW_BOTTOM && !strcmp(view->texts[TXT_PROGRAM], "字幕下方"));
    desktop_event(EV_PROGRAM);
    assert(saved().radio_position == PEO_SHOW_RIGHT);

    s = saved();
    s.version++;
    assert(phone_replace(PEO_RADIO_CONFIG, &s, sizeof(s)));
    desktop_phone(1, 0, 0);
    desktop_phone(1, 0, 1);
    desktop_event(EV_POLICE);
    assert(phone_read_file(PEO_RADIO_CONFIG, &s, sizeof(s)) && s.version > PEO_RADIO_SETTINGS_VERSION);
    assert(strstr(view->texts[TXT_STATS], "版本"));
    assert(phone_replace(PEO_RADIO_CONFIG, &s, 2));
    desktop_event(EV_MUSIC);
    assert(saved().serial == 1 && !saved().music);
    assert(remove(PEO_RADIO_CONFIG) == 0);
    puts("PASS Radio toggles, settings persistence, wraparound, disabled preview and version checks");
    return 0;
}
