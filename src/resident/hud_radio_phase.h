/* Phase text stays readable between flashes and when lamps are off. */
#pragma once

static unsigned vr_police_phase(unsigned sight) {
    const PeoRadioIntel *v=&intel.report;
    if (card.pending_end || card.role==VR_CLEARED) return PEO_PHASE_INACTIVE;
    /* Transmissions do not identify a PEO incident. Keep the primary case
     * independent of unrelated traffic when several scenes are active. */
    if (!intel.has_case || intel.cases.groups<=1) {
        if (v->phase>=PEO_PHASE_REPORTED && v->phase<=PEO_PHASE_INACTIVE)
            return v->phase;
        if (!sight && v->traits) return PEO_PHASE_RESPONDING;
    }
    if (!sight && card.role==VR_WANTED) return PEO_PHASE_PURSUIT;
    if (sight==PEO_SEEN) return PEO_PHASE_PURSUIT;
    if (sight==PEO_LOST || sight==PEO_SEARCH) return PEO_PHASE_LOST;
    if (sight==PEO_STOPPED) return PEO_PHASE_INACTIVE;
    return PEO_PHASE_REPORTED;
}

static void vr_phase_label(float right,float cy,unsigned phase,int alpha) {
    static const char *const label[][2]={
        {"",""},{"接报","Filed"},{"响应","Units"},{"追缉","Chase"},
        {"失联","Lost"},{"待识别","Unk."},{"已识别","Known"},{"结束","Clear"}
    };
    static const unsigned icon[]={0,21,24,14,15,17,20,16};
    static const unsigned ink[]={0,0xc3d8ea,0x95cefb,0xffbcac,0xffd490,0xffbd92,0xffa197,0xb5e2d1};
    if (phase<PEO_PHASE_REPORTED || phase>PEO_PHASE_INACTIVE) return;
    int search=phase==PEO_PHASE_LOST && (intel.report.search==PEO_SEARCH_ACTIVE ||
               intel.report.search==PEO_SEARCH_ORDERED || intel.report.sight==PEO_SEARCH);
    const char *text=search?intel_tr("搜索","Search"):label[phase][intel.english];
    unsigned color=ink[phase];
    float width=vr_min(40,vr_text_width(text,12));
    vr_icon(search?17:icon[phase],right-width-18,cy-7,14,14,color,alpha);
    vr_text(text,right-width,cy,width+.5f,12,color,alpha,2,0,42);
}

static void vr_police_panel(uint32_t now,float x,float y,float w,float h,unsigned sight) {
    vr_surface(x,y,w,h);
    unsigned phase=vr_police_phase(sight);
    if (phase!=PEO_PHASE_INACTIVE)
        vr_lights(card.role,phase,now-card.started,x,y,w,h);
}
