/* PoliceChannelOverlay.qml uses a 1920x1080 design plane. Keep all motion
 * fractional until draw, then snap to a half unit (one pixel at UHD).
 * Store complete layers before reserving their exact sprite counts. */
#pragma once

enum { VR_MAIN=0xffffff, VR_META=0xc4c4c4, VR_HINT=0xb5b9c0, VR_LOST=0x999999,
       VR_CHANNELS=3, VR_CARD=3, VR_MEDIA=4, VR_OTHER=5, VR_SONG=6, VR_LAYERS=7, VR_CAP=600 };
/* The only rounded surfaces are the police and now-playing panels.
 * Design units are 1080p pixels. All rows, chips and tags are square. */
enum { VR_PANEL_RADIUS=16, VR_CARD_WIDTH=300, VR_SURFACE=0x0e0e0e, VR_VEIL_TINT=0x3a3e48 };
enum { VR_AIM=109, VR_RECEIVE, VR_SHIELD, VR_STAR, VR_LEFT, VR_RIGHT, VR_ROOF, VR_GLINT };
_Static_assert(DUTY_GLYPHS < (DUTY_SHEETS-1)*DUTY_CELLS+VR_AIM,"Radio symbols overlap text");
typedef struct {
    float x,y,w,h,u,v,du,dv;
    unsigned color;
    uint16_t page,alpha;
} VrQuad;
typedef struct { unsigned begin, cost; } VrLayer;
static struct {
    VrQuad batch[VR_CAP];
    VrLayer layers[VR_LAYERS];
    float l,t,r,b;
    unsigned n,layer,pages,lead;
    unsigned title_start,title_end,primary_end[VR_CHANNELS],sight;
    float bounds;
    uint32_t now;
} vr;
/* Actual sprite submissions are distinct from layout and budget requests. */
static unsigned radio_sent_count, radio_sent_mask;

static float vr_min(float a,float b) { return a<b?a:b; }
static float vr_max(float a,float b) { return a>b?a:b; }
static float vr_sat(float x) { return vr_max(0.f,vr_min(x,1.f)); }
static float vr_out(float x) { x=1-vr_sat(x); return 1-x*x*x; }
static float vr_pulse(float t,float start,float span) {
    float f=(t-start)/span;
    if (f<=0 || f>=1) return 0;
    f=f<.34f?f/.34f:(1-f)/.66f;
    return f*f*(3-2*f);
}
static float vr_pixel(float x) { return .5f*(int)(2*x+.5f); }
static float vr_height(float h,float p) { return 2+(h-2)*vr_out((p-.14f)/.22f); }
static float vr_width(float w,float p) {
    float t=vr_sat((p-.36f)/.64f), a=1-t;
    return 2+(w-2)*(t<.5f?4*t*t*t:1-4*a*a*a);
}
typedef struct { float value, velocity; } VrMotion;

static float vr_spring(VrMotion *m,float to,unsigned dt,int snap) {
    if (snap || dt>=500U) { *m=(VrMotion){to,0}; return to; }
    /* Critically damped, omega = 28. Repeated squaring avoids libm. */
    float t=.001f*dt, a=1.f/(1.f+28.f*t/4096.f);
    for (unsigned i=0;i<12;++i) a*=a;
    float d=m->value-to, v=m->velocity+28.f*d;
    m->value=to+(d+v*t)*a;
    m->velocity=(m->velocity-28.f*v*t)*a;
    if (m->value-to<.01f && m->value-to>-.01f && m->velocity<.1f && m->velocity>-.1f)
        *m=(VrMotion){to,0};
    return m->value;
}
static void vr_begin(unsigned layer,float x,float y,float w,float h) {
    vr.l=x; vr.r=x+w; vr.t=y; vr.b=y+h;
    vr.layer=layer;
    vr.layers[layer]=(VrLayer){vr.n,0};
}
static void vr_quad(unsigned sheet,float x,float y,float w,float h,float u,float v,
                    float du,float dv,unsigned c,int alpha) {
    if (alpha<=0 || w<=0 || h<=0 || x>=vr.r || y>=vr.b || x+w<=vr.l || y+h<=vr.t) return;
    float a=vr_max(x,vr.l), b=vr_max(y,vr.t), r=vr_min(x+w,vr.r), s=vr_min(y+h,vr.b);
    float left=vr_pixel(a),top=vr_pixel(b),right=vr_pixel(r),bottom=vr_pixel(s);
    if (left>=right || top>=bottom) return;
    ++vr.layers[vr.layer].cost;
    if (vr.n>=VR_CAP) { vr.layers[vr.layer].cost=VR_CAP+1; return; }
    vr.pages |= 1U<<sheet;
    vr.batch[vr.n++]=(VrQuad){(left+right)*.5f,(top+bottom)*.5f,right-left,bottom-top,
        u+(a-x)*du/w,v+(b-y)*dv/h,du*(r-a)/w,dv*(s-b)/h,c,(uint16_t)sheet,(uint16_t)(alpha>255?255:alpha)};
}

static void vr_rect(float x,float y,float w,float h,unsigned c,int a) {
    vr_quad(0,x,y,w,h,4,4,8,8,c,a);
}
static void vr_icon(unsigned icon,float x,float y,float w,float h,unsigned c,int a) {
    unsigned tile=icon<24?120+icon:117+icon-24;
    float inset=icon>=14?.25f:0;
    vr_quad(DUTY_SHEETS-1,x,y,w,h,(tile%12)*21+inset,(tile/12)*21+inset,21-2*inset,21-2*inset,c,a);
}
static void vr_symbol(unsigned tile,float x,float y,float w,float h,unsigned color,int a) {
    vr_quad(DUTY_SHEETS-1,x,y,w,h,(tile%12)*21+.25f,(tile/12)*21+.25f,20.5f,20.5f,color,a);
}
/* 2-axis feathered grey-translucent veil anchored to the screen bezel (as in
 * Veyra RadioLyricsOverlay.qml) so neither sky nor street reveals a box edge. */
static void vr_veil_edge(int right_side,float y,float h,float w,int alpha) {
    if (w<=0 || h<=0 || alpha<=0) return;
    vr_symbol(right_side?VR_RIGHT:VR_LEFT,right_side?1920.f-w:0.f,y,w,h,VR_VEIL_TINT,alpha);
}
/* Support notifications, speaker captions and secondary incidents share
 * the same square silhouette, including during their reveal. */
static void vr_strip(float x,float y,float w,float h,unsigned accent,int alpha) {
    if (w<4 || h<4) { vr_rect(x,y,w,h,VR_MAIN,56); return; }
    vr_rect(x,y,w,h,VR_SURFACE,164);
    if (alpha) vr_rect(x,y,3,h,accent,alpha);
}
/* The police surface uses only the four filled quarter-circles. */
static void vr_surface(float x,float y,float w,float h) {
    if (w<=2.1f || h<=2.1f) { vr_rect(x,y,w,h,VR_SURFACE,179); return; }
    float r=vr_min(VR_PANEL_RADIUS,.5f*vr_min(w,h));
    vr_rect(x+r,y,w-2*r,h,VR_SURFACE,179);
    vr_rect(x,y+r,r,h-2*r,VR_SURFACE,179);
    vr_rect(x+w-r,y+r,r,h-2*r,VR_SURFACE,179);
    for (unsigned i=0;i<4;++i)
        vr_icon(i,x+((i==1||i==2)?w-r:0),y+(i>=2?h-r:0),r,r,VR_SURFACE,179);
}
static void vr_glyph(unsigned g,float x,float y,float px,unsigned c,int alpha) {
    if (!g) return;
    int extra=g>DUTY_GLYPHS;
    unsigned tile=extra?(g-DUTY_GLYPHS-1)%RADIO_CELLS:g%DUTY_CELLS;
    unsigned grid=extra?RADIO_GRID:DUTY_GRID, unit=(extra?RADIO_SIDE:DUTY_SIDE)/2;
    vr_quad(radio_page(g),x-px*.5f,y-px*.5f,px,px,(tile%grid)*unit+.25f,(tile/grid)*unit+.25f,unit-.5f,unit-.5f,c,alpha);
}
static float vr_text_width(const char *s,float size) {
    unsigned width=0;
    while (*s && *s!='\n') width+=radio_advance(radio_glyph(&s));
    return width*(size/16);
}
static float vr_ticker(float overflow,uint32_t elapsed,float speed) {
    if (overflow<=0 || elapsed<1200) return 0;
    unsigned period=3000+(unsigned)(1000*overflow/speed+.999f);
    float t=(float)(elapsed%period)-1200;
    return vr_min(overflow,vr_max(0,t*speed*.001f));
}
/* Separate scissors for the animated frame and for each text field. */
static void vr_text(const char *s,float x,float y,float w,float size,unsigned c,int alpha,
                    int align,uint32_t age,float speed) {
    if (!s || !*s || w<=0 || alpha<=0) return;
    float width=vr_text_width(s,size),left=vr.l,right=vr.r;
    vr.l=vr_max(left,x); vr.r=vr_min(right,x+w);
    if (width>w) x-=vr_ticker(width-w,age,speed);
    else if (align) x+=(w-width)*(align==1?.5f:1.f);
    while (*s && *s!='\n' && x<vr.r) {
        unsigned g=radio_glyph(&s);
        float dx=radio_advance(g)*size/16.f;
        if (x+dx>vr.l) vr_glyph(g,x+dx*.5f,y,size,c,alpha);
        x+=dx;
    }
    vr.l=left; vr.r=right;
}

static unsigned vr_emit(unsigned layer,unsigned left) {
    const VrLayer *l=&vr.layers[layer];
    if (!l->cost || l->cost>left || l->begin+l->cost>vr.n) return 0;
    unsigned sent=0;
    for (unsigned i=0;i<l->cost;++i) {
        const VrQuad *q=&vr.batch[l->begin+i];
        unsigned page=q->page;
        HudAtlasSlot *sheet=page<DUTY_SHEETS ? &dispatch_sheets[page] : &radio_sheets[page-DUTY_SHEETS];
        if (!sheet->ready) {
            /* Never substitute punctuation for missing corners or badges. */
            if (page==DUTY_SHEETS-1 && (q->v>=210 || (q->v>=189 && q->u>=21))) continue;
            unsigned tile='?'-32;
            record_sprite(&dispatch_sheets[0],q->x,q->y,q->w,q->h,
                          (tile%DUTY_GRID)*21,(tile/DUTY_GRID)*21,21,21,
                          q->color>>16,(q->color>>8)&255,q->color&255,q->alpha);
        } else record_sprite(sheet,q->x,q->y,q->w,q->h,q->u,q->v,q->du,q->dv,
                           q->color>>16,(q->color>>8)&255,q->color&255,q->alpha);
        ++sent;
    }
    radio_sent_count+=sent;
    if (sent) radio_sent_mask|=1U<<layer;
    return sent;
}
