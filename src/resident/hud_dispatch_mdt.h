/* Parked terminal. Keep the command list interactive even with a full log.
 * Bound the glyph cost per row; the selected transmission is repeated in full. */
#pragma once

static void dispatch_mdt(DispatchLayer *l,const DutyDisplay *d,int compact) {
    static const char *const names[MDT_TABS][2]={
        {"辖区案件","Cases"},{"人员核查","People"},{"车辆查验","Vehicles"},
        {"请求增援","Backup"},{"通讯记录","Radio"},{"本班勤务","Shift"}
    };
    const DutyMdtView *m=&d->mdt;
    int en=!!d->english;
    int tab=(unsigned)m->tab<MDT_TABS ? m->tab : MDT_CASES;
    unsigned mark=dispatch_ink(d);
    const float x=164,y=180,w=1592;
    dispatch_quad(l,x+8,y+9,w,734,0,0x010711,136);
    dispatch_quad(l,x,y,w,734,0,DP_DARK,249);
    dispatch_quad(l,x,y,w,84,0,0x173756,255);
    dispatch_quad(l,x,y,w,4,0,DP_BLUE,255);
    dispatch_mark(l,x+27,y+21);
    dispatch_text(l,d->agency,x+89,y+43,29,164,0,DP_SNOW);
    dispatch_text(l,en ? "MOBILE TERMINAL" : "警用车载电脑",x+291,y+43,28,464,0,DP_SNOW);
    dispatch_text(l,d->phase,x+w-156,y+43,23,254,1,mark);
    dispatch_text(l,d->clock,x+w-30,y+43,23,110,1,DP_MIST);
    dispatch_quad(l,x,y+84,261,567,0,DP_NAVY,255);
    for (int i=0;i<MDT_TABS;++i) {
        float top=y+108+i*73;
        if (i==tab) {
            dispatch_quad(l,x,top,261,62,0,0x135ba2,255);
            dispatch_quad(l,x,top,6,62,0,DP_GOLD,255);
        }
        dispatch_text(l,names[i][en],x+30,top+31,26,211,0,i==tab ? DP_SNOW : DP_MIST);
    }
    int at=d->index-d->start;
    const DutyMenuLine *r=(unsigned)at<(unsigned)d->count ? d->row+at : NULL;
    char pos[28];
    peo_snprintf(pos,sizeof(pos),"%02d  /  %02d",d->index+1,d->total);
    dispatch_text(l,names[tab][en],x+291,y+131,27,365,0,DP_SKY);
    dispatch_text(l,pos,x+918,y+131,21,150,1,DP_MIST);
    for (int i=0;i<d->count;++i) {
        const DutyMenuLine *row=d->row+i;
        float top=y+169+i*64;
        int sel=i==at;
        dispatch_quad(l,x+282,top,654,59,0,sel ? (row->disabled ? 0x2c4056 : 0x184979) :
                      (i&1) ? 0x10243b : 0x132a44,255);
        if (sel) dispatch_quad(l,x+282,top,5,59,0,row->disabled ? DP_MUTED : DP_GOLD,255);
        /* Always keep the selected value and all command labels. In the
         * compact pass the other case rows show a shorter preview. */
        int short_row=compact && !sel && (tab==MDT_CASES || tab==MDT_TRAFFIC);
        float value=dispatch_clipped(l,row->value,x+918,top+29,22,211,1,row->disabled ? DP_MUTED : DP_SKY,10);
        dispatch_clipped(l,row->name,x+304,top+29,25,590-value,0,row->disabled ? DP_MUTED : DP_SNOW,
                         short_row ? 10 : value ? 16 : 23);
    }
    dispatch_quad(l,x+960,y+107,606,505,0,0x112942,255);
    dispatch_quad(l,x+960,y+107,606,4,0,mark,255);
    dispatch_text(l,m->title,x+990,y+166,30,548,0,DP_SNOW);
    dispatch_quad(l,x+990,y+211,546,1,0,0x47607c,255);
    if (tab==MDT_TRAFFIC && r) {
        dispatch_text(l,r->name,x+990,y+272,23,550,0,DP_SNOW);
        dispatch_text(l,m->detail[0],x+990,y+340,22,550,0,DP_MIST);
    } else {
        for (int i=0;i<4;++i)
            dispatch_text(l,m->detail[i],x+990,y+263+62*i,24,548,0,i ? DP_MIST : DP_SKY);
    }
    if (m->action[0] && r) {
        dispatch_quad(l,x+990,y+515,544,63,0,DP_DARK,255);
        dispatch_text(l,r->disabled ? (en ? "Unavailable" : "当前不可用") : m->action,
                      x+1010,y+546,24,501,0,r->disabled ? DP_MUTED : DP_GOLD);
    }
    dispatch_quad(l,x,y+650,w,1,0,0x345573,255);
    dispatch_text(l,en ? "← → Tabs    ↑ ↓ Rows    × Select    ○ Back" : "← → 栏目      ↑ ↓ 条目      × 确认      ○ 返回",
                  x+29,y+692,22,724,0,DP_SNOW);
    dispatch_text(l,d->help,x+w-30,y+692,21,775,1,DP_MIST);
}
