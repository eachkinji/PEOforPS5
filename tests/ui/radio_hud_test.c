/* Pure caption layout tests. All draw calls and texture requests are local. */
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
static unsigned left_count, right_count, ext_count, page_requests, allow_pages;

static int dispatch_ready(unsigned mask, uint32_t now) {
    (void)now;
    for (unsigned i=0; i<DUTY_SHEETS; ++i)
        if (mask & (1U<<i)) dispatch_sheets[i].ready=1;
    return 1;
}

static int hud_sheet_ready(HudAtlasSlot *page, const char *name, unsigned id, uint32_t now) {
    (void)now;
    assert(name && name[0] && id>=PEO_ASSET_RADIO && id<PEO_ASSET_COUNT);
    ++page_requests;
    page->submitted=1;
    page->ready=allow_pages;
    return page->ready;
}

static void record_sprite(const HudAtlasSlot *page, float x, float y, float w, float h,
                          float u, float v, float du, float dv, int r, int g, int b, int alpha) {
    (void)r; (void)g; (void)b;
    assert(page->ready && alpha>0 && alpha<=255);
    assert(u>=0 && v>=0 && du>0 && dv>0 && u+du<=256 && v+dv<=256);
    int ext=1;
    for (unsigned j=0;j<DUTY_SHEETS;++j) if (page==&dispatch_sheets[j]) ext=0;
    ext_count+=ext;
    if (x<960) {
        assert(x-w/2>=32 && x+w/2<=532 && y-h/2>=140 && y+h/2<=948);
        ++left_count;
    } else {
        int veil=(r==0x3a && g==0x3e && b==0x48);
        assert(x-w/2>=1296 && x+w/2<=(veil?1920:1888) && y-h/2>=203 && y+h/2<=780);
        if (veil) assert(alpha<=80);
        ++right_count;
    }
}

#include "hud_radio.h"
_Static_assert(VR_VEIL_TINT==0x3a3e48,"veil tint");


static void check_budget(unsigned budget) {
    left_count=right_count=ext_count=0;
    radio_draw(budget);
    assert(left_count+right_count<=budget);
    assert(!right_count || right_count==vr.layers[VR_MEDIA].cost);
    if (budget>=radio_requested_cost()) assert(left_count+right_count==radio_requested_cost());
    if (budget>=radio_primary_cost()) assert(left_count>=radio_primary_cost());
}

static void capture(FILE *file,uint32_t time) {
    if (!file) return;
    assert(fwrite(&time,4,1,file)==1);
    assert(fwrite(&vr.n,4,1,file)==1);
    assert(fwrite(vr.batch,sizeof(*vr.batch),vr.n,file)==vr.n);
}

static void check_intel(FILE *file,int assigned) {
    uint32_t start=UINT32_MAX-500;
    PeoRadioFrame f={.channels=4,.size=1,.police_count=3,.language=1,
        .police={"调度中心  各单位注意，嫌犯最后出现在沿河公路。\nAll units, last seen on River Road.",
                 "警员  已经失去目视，正在搜索。\nLost visual, checking the area.",
                 "空中支援  空中支援正在赶往现场。\nAir unit en route."},
        .intel={{.track=27,.cue=8,.role=6,.sight=PEO_LOST,.location="沿河公路",
                 .vehicle="越野车",.color="蓝色",.support={PEO_EN_ROUTE,PEO_ARRIVED},
                 .clothing={"黑色棒球帽","灰色夹克","牛仔裤"}}}};
    PeoRadioCase c={.scene=20,.count=4,.groups=1,.assigned=assigned,
        .people={{.incident=5,.slot=8,.stars=4,.visible=1,.in_vehicle=1,.crime=0x123B539F},
                 {.incident=6,.slot=9,.stars=2,.crime=0x123B539F},
                 {.incident=7,.slot=10,.stars=5,.crime=0x4CB4C3DB},{.incident=8,.slot=11,.stars=1,.crime=0xC9D0F8F3}}};
    allow_pages=1;
    mod_hud_radio_intel(&f,start);
    mod_hud_radio_update(&f);
    mod_hud_radio_case(&c,start);
    for (unsigned ms=0;ms<=5000;ms+=10) {
        if (ms%500==0) {
            mod_hud_radio_intel(&f,start+ms);
            mod_hud_radio_case(&c,start+ms);
            mod_hud_radio_update(&f);
        }
        radio_card_tick(start+ms);
        assert(radio_ready(start+ms));
        assert(card_pages && roster.stars[4]==1 && roster.active==4 && intel.updated==start);
        if (ms==0) assert(vr.batch[0].w==2 && vr.batch[0].h==2);
        if (ms==120) assert(vr.batch[0].w==2 && vr.batch[0].h>2);
        if (ms==500) assert(card.progress==1 && card.w.value==300 && card.lost);
        if (ms==2150) assert(card.transfer==.5f && intel.queued==2);
        if (ms==2300) assert(intel.deployed[0]==PEO_EN_ROUTE && intel.queued==1);
        if (ms==4600) assert(intel.deployed[1]==PEO_ARRIVED && !intel.queued &&
                             roster.rows==4 && roster.index[0]==0 && roster.index[3]==3);
        assert(vr.n<VR_CAP && radio_requested_cost()==vr.n);
        if (ms%20==0) capture(file,ms);
        check_budget(400);
        if (ms==900 || ms==2900) {
            assert(card.role==(assigned?VR_ASSIGNED:VR_LISTEN));
            unsigned needed=radio_intel_cost()+radio_primary_cost();
            assert(needed<=400);
            check_budget(needed);
            assert(left_count==needed);
            assert(radio_intel_cost()>0 && !vr_emit(VR_CARD,radio_intel_cost()-1));
            for (unsigned i=0;i<=400;++i) check_budget(i);
        }
    }
    unsigned detail=radio_intel_cost();
    c.people[3].custody=1;
    mod_hud_radio_case(&c,start+5010);
    assert(intel.cases.people[3].custody && intel.updated==start+5010);
    f.card_mode=PEO_CARD_COMPACT;
    f.police_count=1;
    f.intel[0]=(PeoRadioIntel){.role=7,.track=28,.cue=3,.sight=PEO_SEEN,.on_foot=1};
    mod_hud_radio_intel(&f,start+5100);
    mod_hud_radio_case(&c,start+5100);
    radio_card_tick(start+5100);
    assert(radio_ready(start+5100) && radio_intel_cost()<detail);
    assert(!intel.report.vehicle[0] && !intel.report.color[0] && !card.lost);
    assert(intel.report.sight==PEO_SEEN && !strcmp(intel.report.location,"沿河公路"));
    assert(intel.cases.count==4 && intel.cases.people[1].slot==9);
    f.intel[0]=(PeoRadioIntel){.role=6,.track=29,.cue=1};
    mod_hud_radio_intel(&f,start+5500);
    assert(intel.updated==start+5100);
    radio_card_tick(start+35250);
    assert(radio_ready(start+35250) && card.progress==1);
    assert(intel.report.location[0] && intel.report.clothing[0][0] && intel.report.sight==PEO_SEEN);
    radio_card_tick(start+35400);
    assert(card_pages && intel.deployed[0] && intel.deployed[1]);
    mod_hud_radio_intel(NULL,40);
    mod_hud_radio_update(NULL);
    mod_hud_radio_intel(&(PeoRadioFrame){.preview=1},42);
    radio_card_tick(442);
    assert(card_pages && intel.preview && intel.cases.count==2);
    mod_hud_radio_intel(&(PeoRadioFrame){.card_mode=PEO_CARD_OFF},443);
    assert(!card_pages && !intel.has_case && !intel.queued);
    page_requests=allow_pages=0;
    puts("PASS Veyra reveal, colors, PEO roster, phase transfer, TTL, UHD bounds and draw budgets");
}

#include "radio_roles.h"
#include "radio_ownership.h"
#include "radio_facts.h"
#include "radio_stability.h"

int main(int argc,char **argv) {
    FILE *file=argc>1?fopen(argv[1],"wb"):NULL;
    if (argc>1) assert(file);
    check_intel(file,0);
    check_intel(NULL,1);
    check_radio_facts();
    if (file) fclose(file);
    FILE *roles=argc>2?fopen(argv[2],"wb"):NULL;
    assert(argc<=2 || roles);
    check_roles(roles);
    check_case_ownership();
    check_stability();
    if (roles) fclose(roles);
    PeoRadioFrame f={0};
    mod_hud_radio_update(&f);
    assert(!radio_ready(0) && !page_requests);
    f.preview=1;
    mod_hud_radio_update(&f);
    assert(radio_hud.count==1 && radio_hud.has_media && radio_ready(1));
    assert(radio_ready(501));
    check_panel_corners(VR_MEDIA,0);
    check_panel_corners(0,0);
    check_budget(400);
    assert(left_count && right_count && !ext_count);
    allow_pages=1;
    assert(radio_ready(502));
    check_budget(400);

    PeoRadioSettings cfg;
    peo_radio_defaults(&cfg);
    cfg.preview=3;
    cfg.police=cfg.radio=cfg.music=0;
    RadioClock timer={.last_preview=cfg.preview};
    PeoRadioBatch batch={0};
    uint32_t start=UINT32_MAX-1090;
    assert(!radio_clock_step(&timer,start,&cfg,&batch) && !timer.previewing);
    ++cfg.preview;
    assert(!radio_clock_step(&timer,start,&cfg,&batch) && timer.previewing);
    for (unsigned lang=0;lang<3;++lang) {
        cfg.language=lang;
        radio_make_preview(&f,&cfg); f.language=lang;
        assert(f.preview && f.police_count==1 && f.media_channel==1);
        assert(!!f.media[1][0]==(lang==1));
        mod_hud_radio_update(NULL);
        mod_hud_radio_update(&f);
        assert(radio_ready(0) && radio_ready(550));
        check_budget(400);
        assert(left_count && right_count);
    }
    batch.seq=1;
    assert(radio_clock_step(&timer,start+1,&cfg,&batch));
    assert(radio_clock_step(&timer,start+1500,&cfg,&batch));
    assert(!radio_clock_step(&timer,start+1501,&cfg,&batch));
    assert(!radio_clock_step(&timer,start+7999,&cfg,&batch) && timer.previewing);
    batch.suspended=1;
    ++batch.seq;
    assert(!radio_clock_step(&timer,start+8000,&cfg,&batch) && !timer.previewing);
    f=(PeoRadioFrame){.size=1,.media_channel=2,.title="Morning road",
        .media={"All lanes are open.", "交通恢复正常。"},
        .police_count=9,.language=1,.police={"第一队已到场","Second unit standing by.",
                                           "第三队\nThird unit","Fourth unit"}};
    mod_hud_radio_update(NULL); mod_hud_radio_update(&f);
    assert(radio_hud.count==3 && voices[vr_order[2]].msg.source && radio_hud.channel==2);
    assert(radio_ready(3) && radio_ready(503));
    check_budget(400);
    assert(right_count && left_count);
    check_budget(radio_primary_cost());
    assert(!right_count && left_count);
    for (unsigned size=0;size<3;++size) {
        f.size=size;
        memset(f.title,'T',sizeof(f.title)-1);
        for (unsigned i=0;i<2;++i) memset(f.media[i],'W',sizeof(f.media[i])-1);
        for (unsigned i=0;i<4;++i) memset(f.police[i],'i',sizeof(f.police[i])-1);
        mod_hud_radio_update(NULL); mod_hud_radio_update(&f);
        assert(radio_ready(4) && radio_ready(504));
        assert(radio_hud.title.cell[radio_hud.title.len-1]=='.'-32);
        for (unsigned i=0;i<=400;++i) check_budget(i);
    }
    const char *s="A🙂B\xff" "C";
    assert(radio_glyph(&s)=='A'-32 && radio_glyph(&s)=='?'-32 &&
           radio_glyph(&s)=='B'-32 && radio_glyph(&s)=='?'-32 && radio_glyph(&s)=='C'-32 && !*s);
    mod_hud_radio_update(NULL);
    assert(!radio_ready(6));
    check_budget(400);
    assert(!left_count && !right_count);
    puts("PASS preview, multilingual captions, real icon sheet, 3 changeable plates, 3 sizes and bad UTF-8");
}
