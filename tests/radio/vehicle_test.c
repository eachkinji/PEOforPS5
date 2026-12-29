/* No audio, subtitle text or external assets required. Passing a G6SB path
 * also checks metadata -> live timeline -> HUD frame against that library. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "radio_catalog.h"
#include "radio_timeline.h"

static RadioDb db;
static RadioTimeline time_line;
static PeoRadioBatch input;
static PeoRadioFrame frame;
static PeoRadioSettings settings;

static void tick(unsigned position) {
    ++input.seq;
    input.now_ms += 250;
    input.tuning.position_ms = position;
    radio_timeline_step(&time_line, &db, &settings, &input, &frame);
}

int main(int argc, char **argv) {
    PeoRadioTuning music = {0xf7aa5da0, 0x5fb57f26, 0x1fc1ff34, 0, 183140};
    PeoRadioTuning program = {0xf3992334, 0, 0, 0, 7482};
    PeoRadioEvent e;
    peo_radio_defaults(&settings);
    assert(!radio_station_name(0) && !radio_station_name(0x077e9145));
    assert(!strcmp(radio_station_name(music.station), "Vice City FM"));
    assert(radio_catalog_event(music.title, music.artist, 250, &e));
    assert(e.channel == 2 && e.stream_id == 0x045c5f28 && e.duration_ms == 183140);
    assert(e.mode == 0 && !e.stream_index && e.position_ms == 250);
    assert(!radio_catalog_event(music.title, music.artist, e.duration_ms, &e));
    assert(!radio_catalog_event(0xa5b917c7, 0x9f1e8aa6, 50, &e));
    assert(radio_program_candidate(program.station, 7482, 100, &e));
    assert(e.channel == 1 && e.stream_id == 0x007e6f88 && e.duration_ms == 7480);
    assert(!radio_program_candidate(0x1e46dd6f, 6174, 100, &e));
    assert(!radio_program_candidate(0, 7482, 100, &e));
    assert(!radio_program_candidate(program.station, 7482, 7480, &e));

    /* A missing database still allows the station name and a context
     * summary. Neither a vehicle tune nor an officer is a dispatch hit. */
    input.tuning = music;
    input.count = 1;
    input.events[0] = (PeoRadioEvent){3, 1, 0x19b67bbc, 0, 0, -1};
    tick(200);
    tick(450);
    assert(!strcmp(frame.title, "Vice City FM") && !time_line.hits);
    assert(frame.police_count == 1 && strstr(frame.police[0], "候选"));
    assert(!strstr(frame.police[0], "调度中心"));
    input.count = 0;
    settings.police = settings.radio = 0;
    tick(700);
    assert(!frame.title[0] && !frame.police_count);
    peo_radio_defaults(&settings);

    if (argc > 1) {
        assert(radio_db_open(&db, argv[1]));
        tick(100);
        assert(frame.media_channel == 1 && !time_line.hits);
        tick(350);
        assert(frame.media_channel == 2 && time_line.hits == 1);
        tick(600);
        assert(time_line.hits == 1);
        settings.radio = 0;
        tick(850);
        assert(frame.media_channel == 2 && !strstr(frame.title, "Vice City FM"));
        settings.music = 0;
        tick(1100);
        assert(!frame.media_channel);
        peo_radio_defaults(&settings);
        input.tuning.duration_ms = 7510;
        tick(100);
        tick(350);
        assert(!time_line.media.channel && time_line.hits == 1);
        input.tuning = program;
        tick(10);
        tick(260);
        assert(time_line.media.channel == 1 && time_line.media.candidate);
        assert(strstr(frame.title, "候选") && time_line.hits == 1);
        input.tuning = (PeoRadioTuning){0};
        tick(0);
        assert(!frame.media_channel && !frame.title[0] && !frame.media[0][0]);
        radio_db_close(&db);
        puts("PASS local library, song timing, program candidate, retune and independent switches");
    }
    printf("PASS vehicle catalog, ambiguity, fallback and counters, reader + timeline = %zu bytes\n",
           sizeof(db) + sizeof(time_line));
    return 0;
}
