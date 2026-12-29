/* Safe-frame overlays. All coordinates are local to the screen, including
 * the contact card. No ped projection, marker or actor label is needed. */
#pragma once

static unsigned dispatch_ink(const DutyDisplay *d) {
    if (d->danger>=2 || d->mode==DM_CHASE) return DP_RED;
    if (d->offer || d->mode==DM_SEARCH || d->mode==DM_STOP) return DP_GOLD;
    if (d->mode==DM_CUSTODY || d->mode==DM_SCENE) return DP_SKY;
    return d->busy ? DP_MUTED : DP_MINT;
}

static void dispatch_mark(DispatchLayer *l,float x,float y) {
    dispatch_quad(l,x,y,42,30,0,DP_GOLD,255);
    dispatch_quad(l,x+4,y+30,34,6,0,DP_GOLD,255);
    dispatch_quad(l,x+10,y+36,22,5,0,DP_GOLD,255);
    dispatch_quad(l,x+16,y+41,10,5,0,DP_GOLD,255);
    dispatch_quad(l,x+5,y+5,32,21,0,DP_NAVY,255);
    dispatch_quad(l,x+11,y+26,20,5,0,DP_NAVY,255);
    dispatch_quad(l,x+18,y+8,6,16,0,DP_GOLD,255);
    dispatch_quad(l,x+12,y+13,18,5,0,DP_GOLD,255);
}

/* The section follows the first visible entry even after scrolling. */
static int dispatch_new_section(const DutyDisplay *d,int i) {
    const char *a=d->row[i].section;
    if (!*a || !i) return !!*a;
    const char *b=d->row[i-1].section;
    while (*a && *a==*b) { ++a; ++b; }
    return *a!=*b;
}

static void dispatch_menu(DispatchLayer *l,const DutyDisplay *d) {
    int en=d->english;
    const float x=92, y=182, w=544;
    float rows=53*d->count;
    for (int i=0;i<d->count;++i) if (dispatch_new_section(d,i)) rows+=35;
    float h=rows+209;
    char page[24];
    peo_snprintf(page,sizeof(page),"%02d / %02d",d->index+1,d->total);
    dispatch_quad(l,x+5,y+6,w,h,0,0x020710,105);
    dispatch_quad(l,x,y,w,h,0,DP_NAVY,242);
    dispatch_quad(l,x,y,w,100,0,0x163351,255);
    dispatch_quad(l,x,y,w,4,0,DP_BLUE,255);
    dispatch_quad(l,x,y,80,4,0,DP_GOLD,255);
    dispatch_mark(l,x+20,y+28);
    dispatch_text(l,d->title,x+82,y+37,34,326,0,DP_SNOW);
    dispatch_text(l,d->subtitle,x+83,y+73,21,435,0,DP_MIST);
    dispatch_text(l,page,x+w-20,y+37,20,100,1,DP_GOLD);
    float top=y+108;
    for (int i=0;i<d->count;++i) {
        const DutyMenuLine *r=d->row+i;
        int sel=i+d->start==d->index;
        if (dispatch_new_section(d,i)) {
            float label=dispatch_text(l,r->section,x+23,top+16,19,220,0,DP_SKY);
            dispatch_quad(l,x+38+label,top+16,w-label-62,1,0,0x416180,215);
            top+=35;
        }
        if (sel) {
            dispatch_quad(l,x+10,top,w-20,51,0,r->disabled ? 0x283c50 : 0x125ba8,255);
            dispatch_quad(l,x+10,top,5,51,0,r->disabled ? DP_MUTED : DP_GOLD,255);
        }
        float value=dispatch_text(l,r->value,x+w-26,top+25,22,204,1,
                                  r->disabled ? DP_MUTED : sel ? DP_GOLD : DP_SKY);
        dispatch_text(l,r->name,x+27,top+25,en ? 24 : 26,w-55-(value ? value+19 : 0),0,
                      r->disabled ? DP_MUTED : DP_SNOW);
        top+=53;
    }
    if (d->total>d->count)
        dispatch_quad(l,x+w-4,y+108+rows*d->start/d->total,4,rows*d->count/d->total,0,DP_BLUE,235);
    dispatch_quad(l,x,y+h-94,w,94,0,DP_DARK,245);
    dispatch_text(l,d->help,x+24,y+h-68,21,w-48,0,DP_MIST);
    dispatch_text(l,en ? "× Select     ○ Back     Hold ○ Close" : "×  确认        ○  返回        长按 ○  收起",
                  x+24,y+h-27,22,w-48,0,DP_SNOW);
}

static void dispatch_patrol(DispatchLayer *l,const DutyDisplay *d) {
    const float x=438, y=48;
    unsigned mark=dispatch_ink(d);
    float width=d->hidden ? 368 : 1044;
    dispatch_quad(l,x,y,width,78,0,DP_DARK,233);
    dispatch_quad(l,x,y,5,78,0,mark,255);
    dispatch_quad(l,x+78,y+11,1,56,0,0x33536e,255);
    dispatch_text(l,d->identity,x+94,y+23,21,211,0,DP_SNOW);
    dispatch_text(l,d->clock,x+width-18,y+23,21,73,1,DP_MIST);
    dispatch_text(l,d->phase,x+94,y+54,23,159,0,mark);
    dispatch_text(l,d->code,x+(d->hidden ? 350 : 287),y+54,21,78,1,mark);
    if (d->hidden) return;
    dispatch_quad(l,x+305,y+11,1,56,0,0x33536e,255);
    float end=dispatch_text(l,d->range,x+932,y+23,23,196,1,mark);
    dispatch_text(l,d->title_hud,x+325,y+23,26,587-end,0,DP_SNOW);
    float status=dispatch_text(l,d->status,x+1025,y+54,20,403,1,DP_MIST);
    dispatch_text(l,d->task,x+325,y+54,21,681-status,0,DP_SNOW);
    int percent=d->progress<0 ? 0 : d->progress>100 ? 100 : d->progress;
    dispatch_quad(l,x,y+78,width,3,0,0x305271,230);
    dispatch_quad(l,x,y+78,width*percent/100.f,3,0,mark,255);
    if (d->hint[0]) {
        dispatch_quad(l,676,129,568,38,0,DP_DARK,219);
        dispatch_text(l,d->hint,695,148,20,530,0,d->offer ? DP_GOLD : DP_SKY);
    }
}

static void dispatch_traffic(DispatchLayer *l,const DutyDisplay *d) {
    int en=d->english;
    unsigned ink=dispatch_ink(d);
    const float x=92, y=203, w=480;
    float h=d->radio_count>1 ? 135 : 94;
    dispatch_quad(l,x,y,w,h,0,DP_DARK,227);
    dispatch_quad(l,x,y,4,h,0,ink,255);
    for (int i=0;i<5;++i) {
        int bar=i==2 ? 24 : (i&1) ? 15 : 8;
        dispatch_quad(l,x+21+i*6,y+24-bar*.5f,3,bar,0,ink,255);
    }
    dispatch_text(l,en ? "DISPATCH" : "调度电台",x+64,y+24,20,206,0,ink);
    dispatch_text(l,d->agency,x+w-22,y+24,20,161,1,DP_MIST);
    dispatch_text(l,d->radio[0],x+21,y+66,24,w-41,0,DP_SNOW);
    if (d->radio_count>1) dispatch_text(l,d->radio[1],x+21,y+106,20,w-41,0,DP_MIST);
    dispatch_quad(l,x,y+h-2,w*d->radio_life/100.f,2,0,ink,238);
}
