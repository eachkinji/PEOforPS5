/* In-memory checks for independent scrolling, retargeting and animation. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "peo_hud_assets.h"
#include "duty_font_dds.h"

#define peo_memset memset
#define peo_snprintf snprintf
enum { DP_DARK, DP_GOLD, DP_MUTED, DP_MIST, DP_SNOW, DP_MINT, DP_SKY, DP_RED };
typedef struct { unsigned ready; } HudAtlasSlot;
static HudAtlasSlot dispatch_sheets[DUTY_SHEETS];
static unsigned requested, draws;
static int dispatch_ready(unsigned mask, uint32_t now) {
    (void)now;
    for (unsigned i=0; i<DUTY_SHEETS; ++i)
        if ((mask>>i)&1u) dispatch_sheets[i].ready=1;
    return 1;
}
static int hud_sheet_ready(HudAtlasSlot *s, const char *name, unsigned id, uint32_t now) {
    (void)now;
    assert(name && id>=PEO_ASSET_RADIO && id<PEO_ASSET_COUNT);
    requested|=1u<<(id-PEO_ASSET_RADIO);
    return (s->ready=1);
}
static void record_sprite(const HudAtlasSlot *s, float x, float y, float w, float h,
                          float u, float v, float du, float dv, int r, int g, int b, int a) {
    (void)r; (void)g; (void)b;
    assert(s->ready && a>0 && x>=0 && y>=0 && w>0 && h>0);
    assert(u>=0 && v>=0 && u+du<=256 && v+dv<=256);
    ++draws;
}
#include "hud_radio.h"


static void present(uint32_t ms,unsigned budget) {
    draws=0;
    assert(radio_ready(ms));
    radio_draw(budget);
    assert(draws<=budget);
}
static void independent(void) {
    uint32_t t=UINT32_MAX-500;
    PeoRadioFrame f={.channels=4,.police_count=2,.size=1,.language=1,
        .police={"警员  This is a long line with several words extending beyond the visible field.\nSecond line",
                 "调度中心  接到报案"},.intel={{.role=7,.track=100},{.role=6,.track=200}}};
    mod_hud_radio_update(&f); present(t,400);
    unsigned officer=vr_order[0],dispatch=vr_order[1];
    VrVoice *p=&voices[officer];
    assert(p->msg.role==7 && p->msg.source && p->progress==0);
    present(t+360,400);
    assert(p->progress==1 && p->overflow>0 && p->width==VR_CARD_WIDTH && p->height>32);
    assert(vr_ticker(p->overflow,1200,p->speed)==0);
    assert(vr_ticker(p->overflow,1700,p->speed)>0);
    uint32_t old=p->start;
    f.police_count=3; ++f.serial;
    f.intel[2]=f.intel[0]; strcpy(f.police[2],f.police[0]);
    f.intel[0]=(PeoRadioIntel){.role=8,.track=300};
    strcpy(f.police[0],"空中支援  空中支援已到场。");
    mod_hud_radio_update(&f);
    present(t+900,400);
    assert(vr_order[2]==officer && vr_order[1]==dispatch && p->start==old);
    assert(voices[vr_order[0]].progress==0 && p->progress==1);
    present(t+1260,400);
    assert(voices[vr_order[0]].progress==1);
    ++f.intel[2].cue;
    strcpy(f.police[2],"警员  下一条简讯。");
    mod_hud_radio_update(&f);
    present(t+1400,400);
    assert(p->changing && p->msg.source);
    present(t+1460,400);
    assert(!p->changing && !p->msg.source);
    present(t+1600,400);
    assert(p->width==300 && p->height<=40 && !p->overflow);
    f.police_count=0;
    mod_hud_radio_update(&f);
    present(t+1610,400); present(t+1760,400);
    assert(p->progress>0 && p->progress<1);
    assert(!radio_ready(t+2000) && !radio_hud.pages);
    mod_hud_radio_update(NULL);
}

static void overflow(unsigned size) {
    PeoRadioFrame f={.size=size,.channels=4,.language=1,.police_count=1,.police={"候选 警员  现场安全。\n"}};
    size_t base=strlen(f.police[0]);
    for (unsigned i=0;i<210;++i) f.police[0][base+i]=(char)('A'+i%26);
    mod_hud_radio_update(&f);
    present(100,0); present(5000,400);
    VrVoice *p=&voices[vr_order[0]];
    assert(p->start==5000 && p->msg.provisional && p->overflow>0);
    assert(strlen(p->msg.text+p->msg.source)==210);
    assert(vr_ticker(p->overflow,2400,p->speed)==p->overflow);
    for (uint32_t ms=5000;ms<8500;ms+=16) {
        if (!(ms%320)) { ++f.serial; mod_hud_radio_update(&f); }
        present(ms,400);
        assert(draws==radio_primary_cost() && p->start==5000);
    }
    mod_hud_radio_update(NULL);
}
int main(void) {
    independent();
    for (unsigned i=0;i<3;++i) overflow(i);
    puts("PASS 3 independent role plates, ticker pause, 360/300 ms reveal, cue change, wrap and budgets");
}