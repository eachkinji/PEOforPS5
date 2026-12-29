/* CPU-only timing and admission tests. No device or rendering dependencies. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

static char report[2][256];
static unsigned reports;
static void peo_logf(const char *fmt, ...) {
    va_list args;
    va_start(args,fmt);
    int n=vsnprintf(report[reports++%2],256,fmt,args);
    va_end(args);
    assert(n>0 && n<254);
}

#include "hud_frame_budget.h"

int main(void) {
    const uint32_t start=UINT32_MAX-20;
    hud_frame_begin(start,1);
    hud_frame_begin(start+33U,1);
    hud_frame_begin(start+67U,1);
    assert(hud_frames.attempts==3 && hud_frames.gap_ms==34 && !hud_frames.long_gaps);
    hud_frame_begin(start+168U,1);
    assert(hud_frames.gap_ms==101 && hud_frames.long_gaps==1);
    hud_frame_begin(start+200U,0);
    hud_frame_begin(start+27800U,1);
    assert(hud_frames.long_gaps==1 && !reports);
    hud_frames.radio=3;
    hud_frames.hidden=1;
    hud_frames.tight=1;
    hud_frames.card_low=1;
    hud_frame_begin(start+30000U,0);
    assert(reports==2 && !hud_frames.attempts);
    assert(strstr(report[0],"tries=5 ") && strstr(report[0],"over50=1 max_ms=101"));
    assert(strstr(report[1],"radio=3 hidden=1") && strstr(report[1],"voice_low=0 card_low=1"));
    hud_frame_flush();
    assert(reports==2);

    /* A one-frame dip suppresses only optional rows. During the hold a
     * larger primary gets its extra room immediately, even over wrap. */
    assert(hud_radio_budget(start,170,140,250)==170);
    assert(hud_radio_budget(start+16,400,140,250)==170);
    assert(hud_radio_budget(start+33,400,190,300)==220);
    assert(hud_radio_budget(start+119,400,140,250)==170);
    assert(hud_radio_budget(start+120,400,140,250)==400);
    assert(hud_frames.held==3);
    assert(hud_radio_budget(150,20,140,250)==20);
    assert(hud_radio_budget(167,140,140,250)==140);
    assert(hud_radio_budget(183,260,140,140)==260);
    assert(hud_radio_budget(190,260,140,250)==260);

    /* The optional dispatch panel competes with a changing case card.
     * A single available frame must not bring back a discarded layer. */
    hud_pressure_reset();
    for (unsigned k=0;k<40;k++) {
        assert(!hud_extra_fits(HUD_TRAFFIC,start+16*k,39+(k&1),40,1));
        assert(hud_extra_fits(HUD_NOTICE,start+16*k,50,50,1));
    }
    assert(!hud_extra_fits(HUD_TRAFFIC,start+783,40,40,1));
    assert(hud_extra_fits(HUD_TRAFFIC,start+784,40,40,1));
    assert(!hud_extra_fits(HUD_TRAFFIC,start+800,38,40,1));
    assert(hud_extra_fits(HUD_TRAFFIC,start+816,40,40,0));
    assert(hud_extra_fits(HUD_TRAFFIC,start+832,40,40,1));
    assert(!hud_extra_fits(HUD_PATROL,start,10,11,1));
    assert(!hud_extra_fits(HUD_PATROL,start+1,11,11,1));
    assert(hud_extra_fits(HUD_PATROL,start+161,11,11,1));

    for (unsigned avail=0;avail<=400;++avail)
        for (unsigned voice=0;voice<=170;voice+=5)
            for (unsigned card=0;card<=424;card+=8) {
                unsigned need=hud_radio_reserve(avail,voice,card);
                assert(need<=avail);
                assert(need==(avail>=voice+card ? voice+card : avail>=voice ? voice : 0));
            }
    puts("PASS HUD pressure reservation, wrap, inactive gaps and periodic frame diagnostics");
}
