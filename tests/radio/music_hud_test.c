/* Synthetic strings, HUD clock and atlas only. No game assets or playback. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "peo_radio.h"
#include "radio_clock.h"
#include "peo_hud_assets.h"
#include "duty_font_dds.h"

#define PEO_HUD_ATLAS_DDS_SIZE 65664
#define PEO_HUD_RETRY_COOLDOWN_MS 3000U
#define peo_memset memset
#define peo_snprintf snprintf
enum { DP_DARK, DP_GOLD, DP_MUTED, DP_MIST, DP_SNOW, DP_MINT, DP_SKY, DP_RED };
typedef struct { unsigned ready, submitted; uint32_t last_try_ms; } HudAtlasSlot;
static HudAtlasSlot dispatch_sheets[DUTY_SHEETS];
static unsigned submitted;
static int dispatch_ready(unsigned mask,uint32_t now) {
    for (unsigned i=0;i<DUTY_SHEETS;++i)
        if (mask & (1U<<i)) dispatch_sheets[i].ready=1;
    return 1;
}
static int hud_sheet_ready(HudAtlasSlot *page,const char *name,unsigned id,uint32_t now) {
    assert(id>=PEO_ASSET_RADIO && id<PEO_ASSET_COUNT);
    page->ready=1;
    return 1;
}
static void record_sprite(const HudAtlasSlot *page,float x,float y,float w,float h,
                          float u,float v,float du,float dv,int r,int g,int b,int alpha) {
    assert(page->ready && alpha>0 && alpha<=255);
    assert(x>=w*.5f && x+w*.5f<=1920 && y>=h*.5f && y+h*.5f<=1080);
    assert(u>=0 && v>=0 && du>0 && dv>0 && u+du<=256 && v+dv<=256);
    ++submitted;
}
#include "hud_radio.h"

static PeoRadioFrame sample(void) {
    return (PeoRadioFrame){.channels=2,.media_channel=2,.size=1,.title="LEGACY",
        .song={.active=1,.track=4,.cue=1,.start_ms=500,.end_ms=2500,.position_ms=510,
            .title="TEST-ITEM",.artist="TEST-ARTIST",.station="TEST-STATION",
            .previous="PREV",.current="ACTIVE",.original="测试",.next="NEXT"}};
}

static const VrQuad *find_color(unsigned color) {
    VrLayer l=vr.layers[VR_SONG];
    for (unsigned i=0;i<l.cost;++i)
        if (vr.batch[l.begin+i].color==color) return &vr.batch[l.begin+i];
    return NULL;
}
static void check_positions(void) {
    for (unsigned pos=0;pos<4;++pos) for (unsigned size=0;size<3;++size) {
        PeoRadioFrame f=sample();
        f.music_position=pos;
        f.size=size;
        mod_hud_radio_update(&f);
        assert(radio_ready(1000));
        unsigned n=vr.layers[VR_SONG].cost;
        assert(!vr.layers[VR_MEDIA].cost && n>0 && n<400);
        const VrQuad *veil=find_color(VR_VEIL_TINT);
        assert(veil && veil->alpha<=80 && !find_color(0x141418));
        const VrQuad *current=find_color(0xfafafa);
        assert(current);
        if (pos==PEO_MUSIC_RIGHT) assert(current->x>=1528 && current->x<1888);
        if (pos==PEO_MUSIC_LEFT) assert(current->x>=32 && current->x<392);
        if (pos==PEO_MUSIC_TOP) assert(current->y>=65 && current->y<238);
        if (pos==PEO_MUSIC_BOTTOM) assert(current->y>=942 && current->y<1026);
        submitted=0;
        radio_draw(n-1);
        assert(!submitted); /* No orphaned title or lyric on a full queue. */
        radio_draw(n);
        assert(submitted==n);
        memset(f.song.current,'A',sizeof(f.song.current)); /* missing terminator */
        f.song.position_ms=1400;
        mod_hud_radio_update(&f);
        assert(radio_ready(1310) && vr_music.song.current[319]==0);
        assert(find_color(0xfafafa));
        radio_draw(400);
        f.song.cue=UINT32_MAX;
        f.song.current[0]=f.song.original[0]=f.song.previous[0]=f.song.next[0]=0;
        mod_hud_radio_update(&f);
        assert(radio_ready(1540) && !find_color(0xfafafa) && find_color(0xc4c4c8));
        mod_hud_radio_update(NULL);
        assert(!radio_ready(1590));
    }
}

static void check_animation(void) {
    PeoRadioFrame f=sample();
    uint32_t now=UINT32_MAX-100;
    mod_hud_radio_update(&f);
    assert(radio_ready(now));
    float y=find_color(0xfafafa)->y, bar=find_color(0xc4c4c8)->h;
    f.song.position_ms+=180;
    mod_hud_radio_update(&f);
    assert(radio_ready(now+180) && find_color(0xc4c4c8)->h!=bar);
    assert(find_color(0xfafafa)->y==y);
    f.song.position_ms=2480; /* last observation before the cue boundary */
    mod_hud_radio_update(&f);
    f.song.cue++;
    f.song.position_ms=f.song.start_ms=2500;
    f.song.end_ms=4500;
    mod_hud_radio_update(&f);
    assert(radio_ready(now+200));
    float incoming=find_color(0xfafafa)->y;
    assert(incoming>y);
    mod_hud_radio_update(&f); /* heartbeat must not restart the scroll */
    assert(radio_ready(now+350));
    float mid=find_color(0xfafafa)->y;
    assert(y<mid && mid<incoming);
    assert(radio_ready(now+500) && find_color(0xfafafa)->y==y);
    f.song.track++;
    mod_hud_radio_update(&f);
    assert(radio_ready(now+520) && find_color(0xfafafa)->y==y);
    mod_hud_radio_update(NULL);
}

static void check_program_bands(void) {
    for (unsigned band=PEO_SHOW_TOP;band<=PEO_SHOW_BOTTOM;++band)
        for (unsigned music=PEO_MUSIC_RIGHT;music<=PEO_MUSIC_BOTTOM;++music) {
            PeoRadioFrame f=sample();
            f.channels=3; f.media_channel=1; f.size=2; f.language=1;
            f.radio_position=band; f.music_position=music;
            strcpy(f.title,"TEST-FM");
            memset(f.media[0],'W',sizeof(f.media[0])-1);
            strcpy(f.media[1],"TEST-SOURCE");
            mod_hud_radio_update(&f);
            assert(radio_ready(1000));
            int top=band==PEO_SHOW_TOP;
            int overlap=music==(top?PEO_MUSIC_TOP:PEO_MUSIC_BOTTOM);
            const VrLayer *program=&vr.layers[VR_MEDIA];
            assert(program->cost && !!vr.layers[VR_SONG].cost==!overlap);
            unsigned prefix=0,secondary=0;
            for (unsigned i=0;i<program->cost;++i) {
                const VrQuad *q=&vr.batch[program->begin+i];
                assert(q->y-.5f*q->h>=(top?86:942) && q->y+.5f*q->h<=(top?212:1026));
                prefix+=q->color==0xf38dbd;
                secondary+=q->color==0xe5e5e5;
            }
            assert(prefix && secondary && radio_requested_cost()<=400);
            submitted=0; radio_draw(400);
            assert(submitted==radio_requested_cost());
            f.song.cue=2;
            f.song.position_ms=900;
            mod_hud_radio_update(&f);
            assert(radio_ready(1200) && vr_music.song.cue==2);
            /* The station label alone must not keep suppressing the song. */
            f.media[0][0]=f.media[1][0]=0;
            mod_hud_radio_update(&f);
            assert(radio_ready(1600) && !vr.layers[VR_MEDIA].cost && vr.layers[VR_SONG].cost);
            assert(vr_music.song.cue==2 && !vr_music.new_cue);
            mod_hud_radio_update(NULL);
        }
    PeoRadioFrame f={.channels=1,.media_channel=1,.radio_position=PEO_SHOW_TOP,
        .media={"TEST-TOP","TEST-SOURCE"},.language=2,.size=2};
    mod_hud_radio_update(&f);
    vr.n=vr.pages=0;
    vr_begin(VR_CARD,32,140,500,100);
    vr_rect(32,140,500,100,VR_MAIN,255);
    vr_media();
    assert(vr.layers[VR_MEDIA].cost && vr.l>=540);
    mod_hud_radio_update(NULL);
}

static void check_bottom_transition(void) {
    PeoRadioFrame f=sample();
    f.music_position=PEO_MUSIC_BOTTOM;
    memset(f.song.previous,'P',sizeof(f.song.previous)-1);
    memset(f.song.current,'C',sizeof(f.song.current)-1);
    memset(f.song.next,'N',sizeof(f.song.next)-1);
    f.song.original[0]=0;
    mod_hud_radio_update(&f);
    assert(radio_ready(500));
    f.song.cue++;
    f.song.position_ms+=200;
    mod_hud_radio_update(&f);
    for (uint32_t now=700;now<=1100;now+=10) {
        assert(radio_ready(now));
        float left=1920,right=0;
        for (unsigned i=0;i<vr.n;++i) if (vr.batch[i].color==0xfafafa) {
            left=vr_min(left,vr.batch[i].x-vr.batch[i].w*.5f);
            right=vr_max(right,vr.batch[i].x+vr.batch[i].w*.5f);
        }
        assert(left<right);
        for (unsigned i=0;i<vr.n;++i) if (vr.batch[i].color==0xe5e5e5) {
            const VrQuad *q=&vr.batch[i];
            assert(q->x+q->w*.5f<=left || q->x-q->w*.5f>=right);
        }
    }
    mod_hud_radio_update(NULL);
}

static void check_coexistence(void) {
    PeoRadioFrame f=sample();
    f.channels=7; f.media_channel=1; f.police_count=1;
    strcpy(f.title,"TEST-FM");
    strcpy(f.media[0],"TEST-PROGRAM");
    strcpy(f.police[0],"警员  TEST-PATROL");
    mod_hud_radio_update(&f);
    assert(radio_ready(1000) && radio_ready(1400));
    unsigned n=radio_requested_cost(), song=vr.layers[VR_SONG].cost;
    assert(vr.layers[0].cost && vr.layers[VR_MEDIA].cost && song && n<=400);
    float program_end=0;
    for (unsigned i=0;i<vr.layers[VR_MEDIA].cost;++i) {
        const VrQuad *q=&vr.batch[vr.layers[VR_MEDIA].begin+i];
        program_end=vr_max(program_end,q->y+.5f*q->h);
    }
    for (unsigned i=0;i<song;++i) {
        const VrQuad *q=&vr.batch[vr.layers[VR_SONG].begin+i];
        assert(q->y-.5f*q->h>program_end);
    }
    submitted=0; radio_draw(n-1);
    assert(submitted==n-song);
    submitted=0; radio_draw(400);
    assert(submitted==n);
    printf("PASS radio, officer, and song: %u sprites of 400 (%u for music)\n",n,song);
    f.music_position=PEO_MUSIC_LEFT;
    mod_hud_radio_update(&f);
    assert(radio_ready(1600));
    /* A tall case group leaves no room on the selected side. */
    vr.n=0;
    vr_begin(VR_CARD,32,140,500,720);
    vr_rect(32,140,500,720,VR_MAIN,255);
    vr_music_draw();
    assert(find_color(0xfafafa)->x>1528);
    mod_hud_radio_update(NULL);
}

static void check_media_and_song_animations(void) {
    PeoRadioFrame f=sample();
    f.channels=3; f.media_channel=1;
    strcpy(f.title,"VICE-FM");
    strcpy(f.media[0],"FIRST-LINE");
    mod_hud_radio_update(&f);
    assert(radio_ready(2000));
    assert(vr_media_anim.opacity>0.f && vr_media_anim.opacity<1.f);
    assert(vr_music.opacity>0.f && vr_music.opacity<1.f);
    float eq0=find_color(0xc4c4c8)->h;
    f.song.position_ms+=45; /* Intra-180ms 60 FPS smooth EQ interpolation */
    mod_hud_radio_update(&f);
    assert(radio_ready(2300));
    assert(vr_media_anim.opacity==1.f && vr_music.opacity==1.f);
    assert(find_color(0xc4c4c8)->h!=eq0);
    float pushed_y=vr_music.y_pos.value;
    assert(pushed_y>367.f);
    uint32_t enter0=vr_media_anim.enter_ms;
    strcpy(f.media[0],"SECOND-LINE");
    mod_hud_radio_update(&f);
    assert(radio_ready(2400));
    assert(vr_media_anim.enter_ms==enter0 && vr_media_anim.cue_ms==2400);
    /* Clear radio speech: VR_MEDIA fades out smoothly, VR_SONG springs upward to 367. */
    f.title[0]=f.media[0][0]=0;
    mod_hud_radio_update(&f);
    assert(radio_ready(2500));
    assert(vr_media_anim.opacity>0.f && vr_media_anim.opacity<1.f && vr.layers[VR_MEDIA].cost);
    assert(radio_ready(2700));
    assert(!vr_media_anim.shown && !vr.layers[VR_MEDIA].cost);
    assert(vr_music.y_pos.value<pushed_y && vr_music.y_pos.value>367.f);
    assert(radio_ready(3100));
    assert(vr_music.y_pos.value==367.f);
    /* Stop song: VR_SONG fades out smoothly over 240 ms instead of hard-cutting. */
    f.song.active=0;
    mod_hud_radio_update(&f);
    assert(radio_ready(3200));
    assert(vr_music.opacity>0.f && vr_music.opacity<1.f && vr.layers[VR_SONG].cost);
    assert(!radio_ready(3450) && !vr_music.shown && !radio_hud.pages);
    mod_hud_radio_update(NULL);
}

int main(void) {
    check_positions();
    check_animation();
    check_bottom_transition();
    check_program_bands();
    check_coexistence();
    check_media_and_song_animations();
    return 0;
}
