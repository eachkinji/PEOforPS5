/* Reuse this tick's live geometry. The game has a hard shared limit, so
 * never queue a partial caption or cross the end of a recorded layer. */
#pragma once

static int vr_room(unsigned id,unsigned need,unsigned left) {
    VrAdmission *a=&vr_admit[id];
    if (need>left) {
        if (!a->blocked || vr.now-a->lack>=400U || left<a->floor) a->floor=left;
        a->blocked=1;
        a->lack=vr.now;
        return 0;
    }
    if (a->blocked && vr.now-a->lack<400U) return 0;
    a->blocked=0;
    return 1;
}

static unsigned vr_optional(unsigned layer,unsigned left) {
    unsigned id=layer<VR_CHANNELS?vr_order[layer]:layer;
    if (vr_planned && !vr_room(id,vr.layers[layer].cost,left)) return 0;
    return vr_emit(layer,left);
}

/* Only the first language is essential on an overloaded bilingual frame.
 * When even that cannot fit, preserve a complete short plate and a rolling
 * window onto the text. The queue can never receive just an orphaned box. */
static void vr_fit_voice(unsigned left) {
    VrLayer *l=&vr.layers[vr.lead];
    if (!l->cost || vr_room(VR_FULL_VOICE,l->cost,left)) return;
    unsigned end=vr.primary_end[vr.lead];
    if (end<=l->begin) return;
    if (vr_room(VR_FIRST_ROW,end-l->begin,left)) {
        l->cost=end-l->begin;
        return;
    }
    /* Hold the width of the emergency ticker while the available slots
     * oscillate. Never let a previous completely full queue suppress it. */
    unsigned floor=vr_admit[VR_FIRST_ROW].floor;
    if (floor>=6 && left>floor) left=floor;
    if (l->cost<=left || left<6) return;
    VrVoice *p=&voices[vr_order[vr.lead]];
    VrQuad back=vr.batch[l->begin];
    if (back.w<60 || back.h<32) return;
    unsigned old_n=vr.n;
    vr.n=l->begin;
    float size=p->msg.size==0?14:p->msg.size==2?20:16;
    unsigned step=16;
    const char *s=p->msg.text;
    while (*s) {
        unsigned advance=radio_advance(radio_glyph(&s));
        if (advance && advance<step) step=advance;
    }
    float field=vr_min(back.w-40,(left-4)*step*size/16.f);
    float y=back.y;
    vr_begin(vr.lead,32,y-16,back.w,32);
    vr_rect(32,y-16,back.w,32,VR_SURFACE,179);
    unsigned role=p->msg.role;
    vr_icon(role==6?21:role==8?23:22,42,y-6,12,12,VR_META,255);
    vr_text(p->msg.text,62,y,field,size,p->msg.provisional?VR_HINT:VR_MAIN,
            255,0,vr.now-p->start,vr_max(42,p->speed));
    vr.n=old_n;
}

static void vr_lift_plate(unsigned layer,float shift) {
    VrLayer l=vr.layers[layer];
    if (l.begin+l.cost<=vr.n)
        for (unsigned i=0;i<l.cost;++i) vr.batch[l.begin+i].y-=shift;
}

static void radio_fit_budget(unsigned left) {
    if (vr_planned) return;
    vr_planned=1;
    VrLayer *l=&vr.layers[VR_CARD];
    unsigned head=l->cost?vr.title_end-vr.title_start:0;
    /* Keep the primary title while it still leaves room for a readable
     * reply. Below that threshold, speech takes precedence. */
    unsigned reserve=head && card.progress==1 && left>=head+1+20?head+1:0;
    vr_fit_voice(left-reserve);
    unsigned voice=radio_primary_cost();
    if (!l->cost || vr_room(VR_CARD,l->cost+voice,left)) return;
    if (card.progress<1 || vr.title_end<=vr.title_start || vr.title_end>vr.n || vr.bounds<=42) return;
    if (left<voice+head+1) return;
    /* Reuse the existing header. Its shorter surface has no more quads
     * than the full one, so it cannot overwrite any following layer. */
    unsigned old_n=vr.n;
    float dy=vr_pixel(vr.bounds-42);
    vr.n=l->begin;
    vr_begin(VR_CARD,32,140,VR_CARD_WIDTH,42);
    if (vr_room(VR_FULL_SURFACE,voice+vr.title_end,left))
        vr_police_panel(vr.now,32,140,VR_CARD_WIDTH,42,vr.sight);
    else vr_rect(32,140,VR_CARD_WIDTH,42,VR_SURFACE,179);
    for (unsigned i=vr.title_start;i<vr.title_end;++i)
        vr.batch[vr.n++]=vr.batch[i];
    l->cost+=head;
    vr.n=old_n;
    for (unsigned i=0;i<vr_slots;++i) vr_lift_plate(i,dy);
    vr_lift_plate(VR_OTHER,dy);
}
