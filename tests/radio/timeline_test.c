#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "radio_timeline.h"

static RadioDb db;
static RadioTimeline timeline;
static PeoRadioSettings settings;
static PeoRadioBatch batch;
static PeoRadioFrame frame;
static unsigned lookups;

/* Synthetic identifiers and short placeholder strings only. */
int radio_db_lookup(RadioDb *d, const RadioQuery *q, RadioMatch *m) {
    assert(d == &db);
    ++lookups;
    memset(m, 0, sizeof(*m));
    if (!q->stream_id || (q->channel == 1 && q->stream_id == 12) ||
        (q->channel == 2 && q->stream_id == 11)) return 0;
    m->channel = q->channel;
    m->track = q->stream_id;
    m->candidate = !q->duration_ms;
    m->ambiguous = q->stream_id == 20;
    m->cue = q->position_ms / 500;
    m->start_ms = 500 * m->cue;
    m->end_ms = m->start_ms + 500;
    if (q->channel == 3) {
        m->role = 6 + q->stream_id % 3;
        strcpy(m->location, "TEST-L");
        strcpy(m->code, "TEST-C");
    } else {
        strcpy(m->title, "ITEM");
        strcpy(m->artist, "OWNER");
    }
    if (m->cue == 2) { m->cue = UINT32_MAX; return 1; }
    if (q->channel == 2) {
        if (m->cue == 1) {
            strcpy(m->lyrics.prev_zh, "ZH-A");
            strcpy(m->lyrics.prev_original, "X-A");
        }
        strcpy(m->lyrics.next_zh, "ZH-NEXT");
        strcpy(m->lyrics.next_original, "X-NEXT");
    }
    if (q->channel == 1 && q->stream_id == 21) m->role = 5;
    strcpy(m->zh, m->cue ? "ZH-B" : "ZH-A");
    strcpy(m->original, m->cue ? "X-B" : "X-A");
    return 1;
}

static PeoRadioEvent event(unsigned ch, unsigned id) {
    return (PeoRadioEvent){ch, 1, id, 2200, 10, 2};
}

static void step(void) {
    memset(&frame, 0xcd, sizeof(frame));
    radio_timeline_step(&timeline, &db, &settings, &batch, &frame);
    assert(frame.serial == 0 && !frame.preview);
}

static void media(void) {
    batch.count = 1;
    batch.events[0] = event(0, 11);
    step();
    assert(timeline.hits == 1 && frame.media_channel == 1 && lookups == 2);
    assert(!strcmp(frame.title, "ITEM / OWNER") && !strcmp(frame.media[0], "ZH-A"));
    batch.events[0].position_ms = 280;
    batch.now_ms += 270;
    step();
    assert(timeline.hits == 1 && lookups == 2);
    settings.language = 1;
    step();
    assert(!strcmp(frame.media[0], "ZH-A") && !strcmp(frame.media[1], "X-A"));
    settings.language = 2;
    step();
    assert(!strcmp(frame.media[0], "X-A") && !frame.media[1][0]);
    settings.language = 0;
    batch.events[0].position_ms = 500;
    step();
    assert(!strcmp(frame.media[0], "ZH-A") && !strcmp(frame.media[1], "ZH-B"));
    settings.radio_position = PEO_SHOW_TOP;
    step();
    assert(!strcmp(frame.media[0], "ZH-B") && !frame.media[1][0]);
    settings.radio_position = PEO_SHOW_BOTTOM;
    settings.language = 1;
    step();
    assert(!strcmp(frame.media[0], "ZH-B") && !strcmp(frame.media[1], "X-B"));
    settings.radio_position = PEO_SHOW_RIGHT;
    settings.language = 0;
    batch.events[0].position_ms = 1000;
    step();
    assert(!frame.media[0][0] && !frame.media[1][0] && frame.title[0]);
    batch.events[0] = event(0, 12);
    step();
    assert(timeline.hits == 2 && frame.media_channel == 2 && !frame.media[1][0]);
    batch.paused = 1;
    batch.count = 0;
    step();
    assert(frame.media_channel == 2 && frame.media[0][0]);
    settings.music = 0;
    step();
    assert(!frame.media_channel && !frame.title[0]);
    settings.music = 1;
    batch.paused = 0;
    batch.count = 1;
    batch.events[0] = event(0, 13);
    step();
    assert(!frame.media_channel && !frame.title[0]); /* multiple channels */
    batch.events[0] = event(1, 20);
    step();
    assert(!frame.media_channel && timeline.hits == 2);
    batch.events[0] = event(1, 0);
    step();
    assert(!frame.media_channel && !frame.title[0] && !frame.media[0][0]);
}

static void police(void) {
    ++batch.seq;
    batch.count = 5;
    batch.events[0] = event(2, 12);
    batch.events[1] = batch.events[2] = event(3, 3);
    batch.events[3] = event(3, 4);
    batch.events[4] = event(3, 5);
    step();
    assert(frame.media_channel == 2 && frame.police_count == 3 && timeline.hits == 6);
    assert(strstr(frame.police[0], "空中支援") && strstr(frame.police[1], "警员"));
    assert(strstr(frame.police[2], "调度中心") && strstr(frame.police[2], "TEST-L"));
    settings.language = 1;
    step();
    assert(strstr(frame.police[0], "X-A") && timeline.hits == 6);
    settings.language = 2;
    step();
    assert(strstr(frame.police[1], "OFFICER") && !strstr(frame.police[1], "ZH-A"));
    settings.language = 1;
    batch.count = 2;
    batch.events[0] = event(3, 6);
    batch.events[0].duration_ms = 0;
    batch.events[1] = event(3, 20);
    step();
    assert(frame.police_count == 4 && !frame.media_channel && timeline.hits == 6);
    assert(strstr(frame.police[0], "候选") && strstr(frame.police[1], "候选"));
    batch.count = 1;
    batch.events[0].duration_ms = 2200;
    step();
    assert(timeline.hits == 7 && !strstr(frame.police[1], "候选"));
    batch.count = 0;
    batch.now_ms += 200;
    step();
    batch.paused = 1;
    batch.now_ms += 20000;
    step();
    assert(frame.police_count == 4);
    batch.paused = 0;
    step();
    batch.now_ms += settings.hold_ms - 201;
    step();
    assert(frame.police_count == 4);
    ++batch.now_ms;
    step();
    assert(!frame.police_count && !frame.police[0][0]);
    batch.count = 1;
    step();
    assert(timeline.hits == 8 && frame.police_count == 1);
    settings.police = 0;
    step();
    assert(!frame.police_count && !frame.police[0][0]);
    settings.police = 1;
    step();
    assert(timeline.hits == 8 && frame.police_count == 1);
    uint32_t hits = timeline.hits;
    radio_timeline_step(&timeline, &db, &settings, NULL, &frame);
    assert(!frame.police_count && !frame.police[0][0] && timeline.hits == hits);
    batch.count = PEO_RADIO_MAX_EVENTS + 1;
    step();
    assert(!frame.police_count && !frame.media_channel);
}

static void simultaneous_media(void) {
    timeline = (RadioTimeline){0};
    peo_radio_defaults(&settings);
    batch = (PeoRadioBatch){.native_audio=1,.seq=1,.count=3,.now_ms=1000};
    batch.events[0] = event(2, 12);
    batch.events[0].position_ms = 610;
    batch.events[1] = event(1, 21);
    batch.events[2] = event(3, 3);
    batch.tuning.station = 0xf7aa5da0;
    step();
    assert(frame.media_channel == 1 && frame.police_count == 1 && timeline.hits == 3);
    assert(strstr(frame.title, "广告") && strstr(frame.title, "Vice City FM"));
    assert(!strcmp(frame.media[0], "ZH-A") && frame.song.active && frame.song.track == 12);
    assert(!strcmp(frame.song.title, "ITEM") && !strcmp(frame.song.artist, "OWNER"));
    assert(!frame.song.station[0] && frame.song.position_ms == 610 && frame.song.cue == 1);
    assert(!strcmp(frame.song.previous, "ZH-A") && !strcmp(frame.song.current, "ZH-B"));
    assert(!strcmp(frame.song.next, "ZH-NEXT") && !frame.song.original[0]);
    unsigned before = lookups;
    settings.language = 1;
    batch.events[0].position_ms = 790;
    step();
    assert(lookups == before && !strcmp(frame.song.original, "X-B"));
    settings.language = 2;
    step();
    assert(lookups == before && !strcmp(frame.song.previous, "X-A"));
    assert(!strcmp(frame.song.current, "X-B") && !strcmp(frame.song.next, "X-NEXT"));
    assert(!frame.song.original[0] && strstr(frame.title, "AD  "));
    batch.events[1] = batch.events[0];
    batch.events[0] = event(1, 21); /* input order cannot change ownership */
    step();
    assert(frame.media_channel == 1 && frame.song.position_ms == 790 && timeline.hits == 3);
    settings.music = 0;
    step();
    assert(!frame.song.active && frame.media_channel == 1 && frame.police_count == 1);
    settings.music = 1;
    batch.events[1].position_ms = 1100;
    step();
    assert(frame.song.active && frame.song.cue == UINT32_MAX && !frame.song.current[0]);
    assert(!frame.song.next[0] && !frame.song.previous[0] && frame.song.title[0]);
    batch.events[0] = event(2, 12);
    batch.count = 1;
    step();
    assert(frame.media_channel == 2 && !strcmp(frame.song.station, "Vice City FM"));
    assert(frame.song.cue == 0 && !frame.song.previous[0]);
    settings.radio = 0;
    step();
    assert(frame.song.active && !frame.song.station[0]);
    batch.ambiguous_mask = 1;
    step();
    assert(!frame.song.active && !frame.media_channel);
    batch.ambiguous_mask = 0;
    step();
    batch.now_ms += 1500;
    radio_timeline_late(&timeline, &db, &settings, &batch, &frame);
    assert(!frame.song.active && !frame.media_channel && frame.police_count);
}

static void slow_frames(void) {
    timeline = (RadioTimeline){0};
    peo_radio_defaults(&settings);
    batch = (PeoRadioBatch){ .native_audio=1, .seq=1, .count=2, .now_ms=UINT32_MAX-200 };
    batch.events[0] = event(3,4);
    batch.events[1] = event(2,12);
    step();
    assert(timeline.hits==2 && frame.police_count==1 && frame.media_channel==2);
    assert(frame.intel[0].role==7 && frame.intel[0].track==4);
    uint32_t first=timeline.police[0].last_ms;
    PeoRadioFrame good=frame;
    batch.now_ms += 578; // same observed track, slow scan, then same track again
    batch.events[0] = event(3,8); // never consume a partial response
    radio_timeline_late(&timeline,&db,&settings,&batch,&frame);
    assert(!memcmp(&good,&frame,sizeof(frame)) && timeline.hits==2);
    assert(timeline.police[0].last_ms==first);
    batch.events[0] = event(3,4);
    batch.now_ms += 333;
    ++batch.seq;
    step();
    assert(!memcmp(&good,&frame,sizeof(frame)) && timeline.hits==2);
    batch.now_ms += 1500;
    radio_timeline_late(&timeline,&db,&settings,&batch,&frame);
    assert(frame.police_count==1 && !frame.media_channel && timeline.hits==2);
    batch.now_ms += settings.hold_ms-1501;
    radio_timeline_late(&timeline,&db,&settings,&batch,&frame);
    assert(frame.police_count==1);
    ++batch.now_ms;
    radio_timeline_late(&timeline,&db,&settings,&batch,&frame);
    assert(!frame.police_count && !frame.media_channel && timeline.hits==2);
    step();
    batch.now_ms += 300;
    batch.suspended=1;
    radio_timeline_late(&timeline,&db,&settings,&batch,&frame);
    assert(!frame.police_count && !frame.media_channel);
}

static void missed_samples(void) {
    timeline=(RadioTimeline){0};
    peo_radio_defaults(&settings);
    batch=(PeoRadioBatch){.native_audio=1,.seq=1,.count=3,.now_ms=UINT32_MAX-100};
    batch.events[0]=event(1,21);
    batch.events[1]=event(2,12);
    batch.events[2]=event(3,4);
    batch.tuning.station=0xf7aa5da0;
    step();
    PeoRadioFrame good=frame;
    assert(good.song.active && good.police_count && good.media_channel==1);
    ++batch.seq;
    batch.now_ms+=125;
    batch.count=1;
    batch.events[0]=event(3,4);
    step();
    assert(!memcmp(&good,&frame,sizeof(frame)) && timeline.hits==3);
    batch.now_ms+=125;
    batch.events[1]=event(1,21);
    batch.events[2]=event(2,12);
    batch.count=3;
    step();
    assert(!memcmp(&good,&frame,sizeof(frame)) && timeline.hits==3);
    batch.now_ms+=125;
    batch.count=0;
    step();
    assert(frame.song.active);
    batch.now_ms+=175;
    step();
    assert(!frame.song.active && !timeline.media.channel && frame.police_count);
    batch.count=3;
    step();
    batch.now_ms+=100;
    batch.tuning.station=0;
    batch.count=0;
    step();
    assert(!frame.song.active && !frame.media_channel && frame.police_count);
    batch.tuning.station=0xf7aa5da0;
    batch.count=3;
    step();
    batch.tuning.station=0;
    batch.now_ms+=100;
    radio_timeline_late(&timeline,&db,&settings,&batch,&frame);
    assert(!frame.song.active && !frame.media_channel && frame.police_count);
    settings.police=0;
    radio_timeline_late(&timeline,&db,&settings,&batch,&frame);
    assert(!frame.police_count);
    puts("PASS short media dropout, active police channel, no replay, timeout and station changes");
}

static void occupied_slots(void) {
    timeline=(RadioTimeline){0};
    peo_radio_defaults(&settings);
    batch=(PeoRadioBatch){.native_audio=1,.seq=1,.count=6,.now_ms=100};
    batch.events[0]=event(3,4); // officer
    batch.events[1]=event(3,5); // aircraft
    for(unsigned i=2;i<6;++i) batch.events[i]=event(3,3*i);
    step();
    assert(frame.police_count==4);
    unsigned roles=0;
    for(unsigned i=0;i<timeline.npolice;++i) roles|=1u<<timeline.police[i].match.role;
    assert(roles==((1u<<6)|(1u<<7)|(1u<<8)));
    roles=0;
    for(unsigned i=0;i<3;++i) roles|=1u<<frame.intel[i].role;
    assert(roles==((1u<<6)|(1u<<7)|(1u<<8)));
    ++batch.seq;
    batch.now_ms+=200;
    step();
    assert(frame.police_count==4 && timeline.hits==6);
    batch.count=1;
    batch.events[0]=event(3,13);
    batch.now_ms+=100;
    step();
    assert(frame.police_count==4 && timeline.police[0].match.track==13);
}

int main(void) {
    db.file = stdin; /* stubbed lookup does not access the stream */
    peo_radio_defaults(&settings);
    media();
    police();
    simultaneous_media();
    slow_frames();
    missed_samples();
    occupied_slots();
    printf("Radio timeline tests passed, %zu bytes of timeline state\n", sizeof(timeline));
    return 0;
}
