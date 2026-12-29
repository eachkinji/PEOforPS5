/* The preview shares the panel's 400 native sprites. Count each quad and
 * each non-space glyph conservatively, including both HUD languages. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "duty_panel_shift.h"
#include "duty_display.h"

typedef struct { unsigned count; } DispatchLayer;
enum { DP_GOLD=1, DP_MIST=2, DP_SNOW=3 };

static void dispatch_quad(DispatchLayer *l,float x,float y,float w,float h,
                          unsigned glyph,unsigned ink,int alpha) {
    assert(x>=752 && y>=126 && w>0 && h>0 && x+w<=1804 && y+h<=900);
    assert(!glyph && alpha>0 && alpha<=255);
    ++l->count;
}
static float dispatch_text(DispatchLayer *l,const char *s,float x,float y,float size,
                           float width,int right,unsigned ink) {
    assert(s && *s && size>0 && width>0 && y>=126 && y<=900);
    assert((right ? x-width : x)>=752 && (right ? x : x+width)<=1804);
    while (*s) {
        if (*s!=' ' && ((unsigned char)*s & 192)!=128) ++l->count;
        ++s;
    }
    return width;
}
#include "hud_dispatch_shift.h"

int main(void) {
    DutyDisplay d={0};
    int32_t v[PH_COUNT]={0};
    unsigned peak=0;
    for (int en=0;en<2;++en)
    for (int role=DUTY_ROLE_PATROL;role<=DUTY_ROLE_SWAT;++role)
    for (int g=0;g<4;++g)
    for (int car=0;car<DUTY_CAR_PLANS;++car)
    for (int i=0;i<9;++i) {
        v[PH_DUTY_AGENCY]=i/3;
        v[PH_DUTY_UNIFORM]=i%3;
        v[PH_DUTY_CAR]=g;
        d.english=en;
        dp_shift_view(&d.shift,v,role,car,en);
        assert(d.shift.garage==g && d.shift.active && *dp_shift_car_name(car,en));
        DispatchLayer l={0};
        dispatch_shift(&l,&d);
        if (l.count>peak) peak=l.count;
        assert(l.count>0);
    }
    v[PH_DUTY_ACTIVE]=1;
    dp_shift_view(&d.shift,v,DUTY_ROLE_PATROL,0,0);
    assert(!d.shift.active);
    v[PH_DUTY_ACTIVE]=0;
    v[PH_DUTY_AGENCY]=-1;
    dp_shift_view(&d.shift,v,DUTY_ROLE_PATROL,0,0);
    assert(!d.shift.active);
    DispatchLayer l={0};
    dispatch_shift(&l,&d);
    assert(l.count==0 && peak<=155);
    printf("PASS 432 shift preview layouts, bilingual bounds and inactive guard. Peak %u sprites\n",peak);
}
