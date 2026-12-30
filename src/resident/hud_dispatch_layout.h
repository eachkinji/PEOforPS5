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
