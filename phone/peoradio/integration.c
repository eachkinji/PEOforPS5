/* Exercise status and preview together without a game or a console. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <sys/utime.h>
#else
#include <utime.h>
#endif
#include "phone_desktop.h"
#include "app_gen.h"
#include "files.h"

#ifndef PEO_RADIO_DESKTOP
#error Radio tests require their own settings directory
#endif

int main(void) {
    PeoRadioSettings config;
    peo_radio_defaults(&config);
    config.serial = UINT32_MAX;
    config.preview = UINT32_MAX;
    assert(phone_replace(PEO_RADIO_CONFIG, &config, sizeof(config)));
    PeoRadioStatus st = {PEO_RADIO_STATUS_MAGIC, PEO_RADIO_VERSION, config.serial, PEO_RADIO_READY, 7, 43};
    assert(phone_replace(PEO_RADIO_STATE, &st, sizeof(st)));
    PeoPhoneModel m = {.magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION, .session = 1,
                       .published_us = PEO_PHONE_NOW_US()};
    m.state.value[PH_ENGLISH] = 1;
    assert(phone_replace(PEO_PHONE_MODEL, &m, sizeof(m)));
    desktop_start();
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN | PH_CAP_V036);
    desktop_phone(1, 0, 1);
    desktop_advance(550);
    const struct desktop_screen *view = desktop_screen();
    assert(view->ints[INT_LANGUAGE] == 2 && !strcmp(view->texts[TXT_STATS], "43 matches"));
    assert(!strcmp(view->texts[TXT_STATUS], "Waiting for audio"));
    desktop_event(EV_PREVIEW);
    desktop_event(EV_PREVIEW);
    assert(phone_read_file(PEO_RADIO_CONFIG, &config, sizeof(config)));
    assert(config.preview == 1 && config.serial == 1);
    desktop_advance(2200);
    assert(strstr(view->texts[TXT_STATS], "Waiting for settings"));
    st.serial = config.serial;
    st.status = PEO_RADIO_PREVIEW;
    assert(phone_replace(PEO_RADIO_STATE, &st, sizeof(st)));
    desktop_advance(550);
    assert(!strcmp(view->texts[TXT_STATUS], "Previewing subtitles"));
    desktop_event(EV_SUBTITLE);
    assert(phone_read_file(PEO_RADIO_CONFIG, &config, sizeof(config)));
    assert(config.serial == 2 && config.preview == 1 && config.language == 1);
    st.serial = config.serial;
    st.status = PEO_RADIO_MISSING;
    assert(phone_replace(PEO_RADIO_STATE, &st, sizeof(st)));
    desktop_advance(550);
    assert(!strcmp(view->texts[TXT_STATUS], "Resources missing"));
    desktop_event(EV_PREVIEW);
    assert(phone_read_file(PEO_RADIO_CONFIG, &config, sizeof(config)));
    assert(config.preview == 2 && config.serial == 3);
    st.status = PEO_RADIO_PLAYING;
    st.serial = config.serial;
    assert(phone_replace(PEO_RADIO_STATE, &st, sizeof(st)));
    desktop_advance(550);
    assert(!strcmp(view->texts[TXT_STATUS], "Showing subtitles"));
    /* The preview action notice owns the detail row for two seconds. */
    assert(strstr(view->texts[TXT_STATS], "Preview requested"));
    desktop_advance(1600);
    const char *labels[] = {"Car radio tuned", "Possible match", "Song matched",
                            "Audio source unavailable", "Audio sample delayed"};
    for (unsigned i = 0; i < sizeof(labels)/sizeof(labels[0]); ++i) {
        st.status = PEO_RADIO_STATION + i;
        assert(phone_replace(PEO_RADIO_STATE, &st, sizeof(st)));
        desktop_advance(550);
        assert(!strcmp(view->texts[TXT_STATUS], labels[i]));
        if (st.status == PEO_RADIO_CANDIDATE)
            assert(strstr(view->texts[TXT_STATS], "Candidates"));
        if (st.status == PEO_RADIO_NO_AUDIO || st.status == PEO_RADIO_SLOW)
            assert(strstr(view->texts[TXT_STATS], "Retrying"));
    }
    time_t stale = time(NULL) - 10;
#ifdef _WIN32
    struct _utimbuf old = {stale, stale};
    assert(!_utime(PEO_RADIO_STATE, &old));
#else
    struct utimbuf old = {stale, stale};
    assert(!utime(PEO_RADIO_STATE, &old));
#endif
    desktop_advance(550);
    assert(!strcmp(view->texts[TXT_STATUS], "PEO offline"));
    st.status = UINT32_MAX;
    assert(phone_replace(PEO_RADIO_STATE, &st, sizeof(st)));
    desktop_advance(550);
    assert(!strcmp(view->texts[TXT_STATUS], "PEO offline"));
    PeoPhoneModel after;
    assert(phone_read_file(PEO_PHONE_MODEL, &after, sizeof(after)) && !memcmp(&m, &after, sizeof(m)));
    assert(remove(PEO_PHONE_MODEL) == 0);
    assert(remove(PEO_RADIO_STATE) == 0);
    assert(remove(PEO_RADIO_CONFIG) == 0);
    puts("PASS Radio v1 preview counters, status freshness, English, unchanged v14 model");
    return 0;
}
