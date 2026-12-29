/* Native sprite layout in a 1920 x 1080 safe frame. Build once per UI update,
 * replay only complete groups that fit in the shared 400-sprite queue. */
#pragma once
#include "duty_display.h"
#include "duty_font_dds.h"

typedef struct {
    float x,y,w,h;
    uint32_t color;
    uint16_t glyph;
    uint8_t alpha;
} DispatchQuad;

typedef struct {
    DispatchQuad quads[400];
    unsigned count, sheets;
} DispatchLayer;

static struct {
    DispatchLayer menu, focus, patrol, notice, detail, traffic;
    int visible, open, active, selected, tab, companion;
    int reduced, selectable;
    uint32_t last_short_ms;
} dispatch_draw;
static HudAtlasSlot dispatch_sheets[DUTY_SHEETS];
static const char dispatch_names[][15]={"peo_dp148a","peo_dp148b","peo_dp148c","peo_dp148d","peo_dp1493e"};
_Static_assert(DUTY_SHEETS==PEO_ASSET_RADIO-PEO_ASSET_DUTY,"Duty font pages");

enum { DP_NAVY=0x0f2137, DP_DARK=0x071425, DP_BLUE=0x409dff, DP_SKY=0x87d0ff, DP_SNOW=0xf2f7ff,
       DP_RED=0xff5765, DP_MIST=0xb1c9da, DP_MUTED=0x8397a8, DP_GOLD=0xffd178, DP_MINT=0x71e8c1 };

static void dispatch_quad(DispatchLayer *l,float x,float y,float w,float h,unsigned glyph,unsigned color,int alpha) {
    if (w<=0 || h<=0 || glyph>DUTY_GLYPHS) return;
    if (l->count>=400) { l->count=401; return; }
    l->quads[l->count++]=(DispatchQuad){x+w*.5f,y+h*.5f,w,h,color,(uint16_t)glyph,(uint8_t)alpha};
    l->sheets |= 1U << (glyph/DUTY_CELLS);
}

static unsigned dispatch_glyph(const char **s) {
    unsigned ch=(unsigned char)*(*s)++;
    if (ch==' ') return 0;
    if (ch>=128) {
        unsigned n=ch<192 || ch>=240 ? 0 : ch<224 ? 1 : 2;
        ch &= n==1 ? 31 : 15;
        while (n-- && ((unsigned char)**s & 192)==128) ch=(ch<<6) | (*(*s)++ & 63);
    }
    unsigned low=0, high=DUTY_GLYPHS;
    while (low<high) {
        unsigned mid=(low+high)/2;
        if (duty_codes[mid]<ch) low=mid+1;
        else high=mid;
    }
    return low<DUTY_GLYPHS && duty_codes[low]==ch ? low+1 : '?' - 32;
}

static float dispatch_text_fit(DispatchLayer *l,const char *s,float x,float cy,float size,
                               float width,int right,unsigned ink,int *complete) {
    unsigned glyphs[64],n=0;
    float advance=0;
    while (*s && n<64) {
        unsigned k=dispatch_glyph(&s);
        float step=k ? duty_steps[k-1] : 5;
        if ((advance+step)*size>width*19.f) {
            if (complete) *complete=0;
            break;
        }
        glyphs[n++]=k;
        advance+=step;
    }
    if (complete && *s) *complete=0;
    if (advance*size>width*16.f) size=width*16.f/advance;
    float scale=size/16.f;
    if (right) x-=advance*scale;
    for (unsigned i=0;i<n;++i) {
        unsigned k=glyphs[i];
        float dx=(k ? duty_steps[k-1] : 5)*scale;
        if (k) dispatch_quad(l,x+(dx-size)*.5f,cy-size*.5f,size,size,k,ink,255);
        x+=dx;
    }
    return advance*scale;
}

static float dispatch_text(DispatchLayer *l,const char *s,float x,float cy,float size,
                           float width,int right,unsigned ink) {
    return dispatch_text_fit(l,s,x,cy,size,width,right,ink,NULL);
}

static float dispatch_clipped(DispatchLayer *l,const char *s,float x,float cy,float size,
                              float width,int right,unsigned ink,unsigned limit) {
    char text[104];
    const char *end=s;
    for (unsigned i=0;i<limit && *end;++i) dispatch_glyph(&end);
    if (*end && end-s<100) {
        int n=(int)(end-s);
        for (int i=0;i<n;++i) text[i]=s[i];
        text[n++]='.';
        text[n++]='.';
        text[n]=0;
        s=text;
    }
    return dispatch_text(l,s,x,cy,size,width,right,ink);
}

#include "hud_dispatch_layout.h"
#include "hud_dispatch_mdt.h"
#include "hud_dispatch_shift.h"
#include "hud_dispatch_document.h"
#include "hud_dispatch_radar.h"

/* A complete selected row is cheaper than a clipped list. Keep the position,
 * value and actual terminal command together, even after scrolling. */
static void dispatch_focus(const DutyDisplay *d) {
    DispatchLayer *l=&dispatch_draw.focus;
    int at=d->index-d->start;
    /* An empty list can still show a full informational view and Back. */
    if (!d->count) { dispatch_draw.selectable=1; return; }
    if ((unsigned)at>=DUTY_WINDOW || at>=d->count || !d->row[at].name[0]) return;
    const DutyMenuLine *r=d->row+at;
    int en=d->english;
    const char *action=d->mdt.open && *d->mdt.action ? d->mdt.action : en ? "Select" : "确认";
    float x=d->mdt.open ? 446.f : 92.f, y=d->mdt.open ? 349.f : 182.f;
    int complete=1;
    /* The confirmation page stores the operation and case in the subtitle. */
    if (!d->mdt.open && *d->subtitle) {
        dispatch_quad(l,x,y,654,46,0,DP_NAVY,247);
        dispatch_text_fit(l,d->subtitle,x+21,y+23,20,612,0,DP_MIST,&complete);
        y+=46;
    }
    char page[24];
    peo_snprintf(page,sizeof(page),"%02d/%02d",d->index+1,d->total);
    dispatch_quad(l,x,y,654,104,0,DP_DARK,247);
    dispatch_quad(l,x,y,654,53,0,r->disabled ? 0x283c50 : 0x125ba8,255);
    dispatch_quad(l,x,y,5,53,0,r->disabled ? DP_MUTED : DP_GOLD,255);
    float val=dispatch_text_fit(l,r->value,x+634,y+27,22,211,1,r->disabled ? DP_MUTED : DP_GOLD,&complete);
    unsigned before=l->count;
    dispatch_text_fit(l,r->name,x+21,y+27,24,596-val,0,r->disabled ? DP_MUTED : DP_SNOW,&complete);
    if (l->count==before) { l->count=l->sheets=0; return; }
    dispatch_draw.selectable=1;
    dispatch_text(l,page,x+634,y+78,20,100,1,DP_MIST);
    if (r->disabled) {
        dispatch_text(l,en ? "Unavailable" : "当前不可用",x+21,y+78,21,370,0,DP_MUTED);
    } else {
        dispatch_text(l,"×",x+21,y+78,22,30,0,DP_SNOW);
        dispatch_text_fit(l,action,x+53,y+78,21,348,0,DP_SNOW,&complete);
    }
    dispatch_text(l,en ? "○ Back" : "○ 返回",x+425,y+78,21,100,0,DP_SNOW);
    if (!complete) l->count=l->sheets=0;
}

void mod_hud_gfx_panel(const DutyDisplay *d) {
    DispatchLayer *menu=&dispatch_draw.menu,*patrol=&dispatch_draw.patrol,*notice=&dispatch_draw.notice;
    DispatchLayer *detail=&dispatch_draw.detail,*traffic=&dispatch_draw.traffic;
    menu->count=menu->sheets=patrol->count=patrol->sheets=notice->count=notice->sheets=0;
    detail->count=detail->sheets=traffic->count=traffic->sheets=0;
    dispatch_draw.focus.count=dispatch_draw.focus.sheets=0;
    dispatch_draw.selectable=0;
    if (!d || !d->open || d->open!=dispatch_draw.open) dispatch_draw.reduced=0;
    if (d && d->open) dispatch_focus(d);
    if (!dispatch_draw.selectable) dispatch_draw.visible=0;
    if (!d || !d->open || d->open!=dispatch_draw.open || d->index!=dispatch_draw.selected ||
        d->mdt.tab!=dispatch_draw.tab) dispatch_draw.visible=0;
    dispatch_draw.open=d ? d->open : 0;
    dispatch_draw.selected=d ? d->index : 0;
    dispatch_draw.tab=d ? d->mdt.tab : 0;
    dispatch_draw.active=d && (d->active || d->open || d->notice[0]);
    dispatch_draw.companion=d && (d->shift.active || d->document_open);
    if (!d) return;
    if (d->mdt.open) {
        dispatch_mdt(menu,d,0);
        if (menu->count>322) {
            menu->count=menu->sheets=0;
            dispatch_mdt(menu,d,1);
        }
    } else {
        if (d->open) dispatch_menu(menu,d);
        if (d->shift.active) dispatch_shift(detail,d);
        else if (d->document_open) dispatch_document(detail,d);
        else if (d->radar.active) dispatch_radar(detail,d);
        if (d->active) dispatch_patrol(patrol,d);
        if (d->active && d->radio_count && !d->open) dispatch_traffic(traffic,d);
    }
    if (d->notice[0]) {
        dispatch_quad(notice,670,948,598,54,0,DP_DARK,247);
        dispatch_quad(notice,670,948,6,54,0,d->error ? DP_RED : DP_MINT,255);
        dispatch_text(notice,d->notice,693,975,22,554,0,d->error ? DP_GOLD : DP_MINT);
    }
}

int mod_hud_gfx_panel_visible(void) { return dispatch_draw.visible; }

static int dispatch_ready(unsigned pages, uint32_t now) {
    for (unsigned i=0;i<DUTY_SHEETS;++i) if ((pages>>i)&1U)
        if (!hud_sheet_ready(&dispatch_sheets[i],dispatch_names[i],PEO_ASSET_DUTY+i,now)) return 0;
    return 1;
}

static int dispatch_paint_at(const DispatchLayer *layer, unsigned *left, float offset) {
    if (!layer->count || layer->count>*left) return 0;
    for (unsigned i=0;i<layer->count;++i) {
        const DispatchQuad *q=&layer->quads[i];
        unsigned k=q->glyph, c=q->color;
        unsigned tile=k%DUTY_CELLS;
        /* record_sprite normalizes UVs against its 256-unit canvas. */
        const float cell=DUTY_SIDE*.5f;
        float u=k ? (tile%DUTY_GRID)*cell : 4.f;
        float v=k ? (tile/DUTY_GRID)*cell : 4.f, side=k ? cell : 8.f;
        record_sprite(&dispatch_sheets[k/DUTY_CELLS],q->x+offset,q->y,q->w,q->h,u,v,side,side,
                      c>>16,(c>>8)&255,c&255,q->alpha);
    }
    *left-=layer->count;
    return 1;
}

static int dispatch_paint(const DispatchLayer *layer, unsigned *left) {
    return dispatch_paint_at(layer,left,0.f);
}

static int dispatch_paint_menu(unsigned *left,uint32_t now_ms) {
    const DispatchLayer *full=&dispatch_draw.menu,*focus=&dispatch_draw.focus;
    if (!dispatch_draw.open || !dispatch_draw.selectable) return 0;
    int short_frame=full->count>*left;
    if (short_frame || (dispatch_draw.reduced && now_ms-dispatch_draw.last_short_ms<500U)) {
        if (focus->count && focus->count<=*left && focus->count<full->count &&
            dispatch_ready(focus->sheets & ~full->sheets,now_ms)) {
            if (short_frame) dispatch_draw.last_short_ms=now_ms;
            dispatch_draw.reduced=1;
            return dispatch_paint(focus,left);
        }
        if (short_frame) return 0;
    }
    dispatch_draw.reduced=0;
    return dispatch_paint(full,left);
}
