/* Police radio and case members have different identifiers. Keep the
 * two-column spoken descriptions together, before the numbered roster. */
#pragma once

static const char *vr_report_title(unsigned sight,unsigned phase) {
    const PeoRadioIntel *v=&intel.report;
    if (v->phase==PEO_PHASE_INACTIVE) return intel_tr("警戒解除","All clear");
    if (sight==PEO_STOPPED) {
        if (intel.has_case && !roster.active && roster.killed)
            return roster.held?intel_tr("现场控制","Scene clear"):intel_tr("已击毙","Neutralized");
        return intel_tr("已控制","In custody");
    }
    if (v->search==PEO_SEARCH_STANDDOWN) return intel_tr("停止搜索","Search ended");
    if (phase==PEO_PHASE_HEAT_KNOWN) return intel_tr("区域警戒 · 特征已知","Alert / Description known");
    if (phase==PEO_PHASE_HEAT_UNKNOWN) return intel_tr("区域警戒 · 特征未知","Alert / No description");
    if (v->search==PEO_SEARCH_ORDERED) return intel_tr("下令搜索","Search ordered");
    if (v->search==PEO_SEARCH_ACTIVE || sight==PEO_SEARCH) return intel_tr("正在搜索","Searching");
    if (v->phase==PEO_PHASE_REPORTED) return intel_tr("接到报案","Reported");
    if (phase==PEO_PHASE_RESPONDING) return intel_tr("警力响应","Responding");
    if (intel.partial) return intel_tr("部分单位仍在目视","Partial visual");
    if (v->regained) return intel_tr("重新发现目标","Visual regained");
    if (sight==PEO_SEEN || phase==PEO_PHASE_PURSUIT) return intel_tr("报告目视","Visual contact");
    if (sight==PEO_LOST || phase==PEO_PHASE_LOST) return intel_tr("失去目视","Visual lost");
    return intel_tr("警频通报","Police radio");
}

static const char *vr_location_label(void) {
    const PeoRadioIntel *v=&intel.report;
    if (v->deployment) return intel_tr("警力部署点","Units");
    if (intel.located) {
        if (v->source==PEO_LOC_CCTV) return intel_tr("监控定位","CCTV");
        if (v->source==PEO_LOC_TRACKER) return intel_tr("信号定位","Tracker");
    }
    return intel_tr("已知位置","Last seen");
}

/* One short status row for up to three facts. A longer set wraps once.
 * The phase is already in the heading on radio-only cards, or in the
 * dedicated player strip on wanted cards. */
typedef struct VrTags {
    const char *label[6];
    unsigned count,warning;
} VrTags;
static void vr_report_tags(VrTags *tags,int board,int location,const char *title) {
    const PeoRadioIntel *v=&intel.report;
    if (board && (v->phase || v->sight || v->search || v->traits))
        tags->label[tags->count++]=title;
    if (v->suspected) tags->label[tags->count++]=intel_tr("疑似目击","Possible visual");
    else if ((v->phase==PEO_PHASE_HEAT_KNOWN || v->phase==PEO_PHASE_HEAT_UNKNOWN) &&
             (v->search==PEO_SEARCH_ACTIVE || v->search==PEO_SEARCH_ORDERED))
        tags->label[tags->count++]=v->search==PEO_SEARCH_ACTIVE?
            intel_tr("正在搜索","Searching"):intel_tr("下令搜索","Search ordered");
    if (v->threat && v->threat!=PEO_THREAT_CLEAR) {
        tags->warning=tags->count+1;
        tags->label[tags->count++]=v->threat==PEO_THREAT_GUN?intel_tr("持枪","Firearm"):
            v->threat==PEO_THREAT_KNIFE?intel_tr("持刀","Knife"):
            v->threat==PEO_THREAT_POSSIBLE?intel_tr("疑似持械","Possibly armed"):
                                           intel_tr("持械","Armed");
    }
    if (v->split) tags->label[tags->count++]=intel_tr("分头逃窜","Split up");
    if (v->source && (!location || v->deployment || !intel.located))
        tags->label[tags->count++]=v->source==PEO_LOC_CCTV?
            intel_tr("监控发现","CCTV sighting"):intel_tr("追踪信号","Tracker signal");
    if (v->identified && (intel.compact || !(v->looks[0].identified || v->looks[1].identified)))
        tags->label[tags->count++]=intel_tr("身份确认","Identified");
}
static float vr_draw_tags(const VrTags *tags,float y,float inner,int a) {
    unsigned n=tags->count;
    for (unsigned first=0;first<n;) {
        unsigned cols=n-first;
        if (cols>3) cols=cols==4?2:3;
        float w=(inner-6*(cols-1))/cols;
        for (unsigned j=0;j<cols;++j) {
            unsigned i=first+j;
            int warning=tags->warning==i+1;
            unsigned ink=warning?(intel.report.threat==PEO_THREAT_POSSIBLE?0xf1cb8c:0xffaaa1):VR_META;
            float x=46+(w+6)*j;
            vr_rect(x,y,w,21,ink,a/(warning?7:14));
            vr_text(tags->label[i],x+4,y+10.5f,w-8,12,ink,a,1,vr.now-intel.received,42);
        }
        first+=cols;
        y+=26;
    }
    return y;
}

static void vr_appearance_line(const char *s,uint32_t stamp,float x,float y,float w,int a) {
    unsigned age=vr.now-stamp;
    int flash=(int)(a*.13f*(1-vr_out(age/700.f)));
    if (flash) vr_rect(x,y,w,19,VR_MAIN,flash);
    vr_text(s,x,y+9.5f,w,14,vr_fresh(age,0),a,1,age,42);
}

/* The same pass measures and draws. Description/garment timestamps are
 * independent, so an updated hat never refreshes a stale pair of jeans. */
static const char *vr_look_name(const PeoRadioLook *look) {
    return look->name[0]?look->name:
        look->subject==PEO_SUBJECT_A?intel_tr("通报 1","Subject 1"):
        look->subject==PEO_SUBJECT_B?intel_tr("通报 2","Subject 2"):
        look->subject==PEO_SUBJECT_JASON?intel_tr("杰森","Jason"):intel_tr("露西娅","Lucia");
}

static float vr_appearance(float y,float w,int a) {
    const PeoRadioIntel *v=&intel.report;
    int columns=!!v->looks[0].subject+!!v->looks[1].subject;
    float cw=columns==2?(w-10)*.5f:w;
    unsigned col=0,rows=0;
    for (unsigned i=0;i<2;++i) {
        const PeoRadioLook *look=&v->looks[i];
        const VrLookTime *age=&intel.looks[i];
        if (!look->subject) continue;
        float x=46+(cw+10)*col++;
        if (a) {
            char title[72];
            peo_snprintf(title,sizeof(title),"%s%s",vr_look_name(look),look->identified?
                         intel_tr(" · 身份确认"," / Identified"):intel_tr(" · 外观"," / Appearance"));
            vr_text(title,x,y+9,cw,12,VR_HINT,a,1,vr.now-age->updated,42);
        }
        unsigned row=0;
        if (look->description[0]) {
            if (a) vr_appearance_line(look->description,age->description,x,y+21,cw,a);
            ++row;
        }
        for (unsigned j=0;j<3;++j) if (look->clothing[j][0]) {
            if (a) vr_appearance_line(look->clothing[j],age->clothes[j],x,y+21+row*21,cw,a);
            ++row;
        }
        if (rows<row) rows=row;
    }
    if (columns) {
        if (a && columns==2) vr_rect(46+w*.5f,y,1,19+21*rows,VR_MAIN,a/6);
        y+=24+21*rows;
    }
    if (intel.description[0] || v->clothing[0][0] || v->clothing[1][0] || v->clothing[2][0]) {
        if (a) {
            vr_icon(20,46,y+1,18,15,VR_HINT,a);
            vr_text(columns?intel_tr("未指明的外观","Unassigned description"):
                            intel_tr("警方掌握的外观","Suspect description"),66,y+9,w-40,12,VR_HINT,a,1,0,42);
        }
        y+=24;
        if (intel.description[0]) {
            if (a) vr_appearance_line(intel.description,intel.description_ms,46,y,w,a);
            y+=21;
        }
        for (unsigned j=0;j<3;++j) if (v->clothing[j][0]) {
            if (a) vr_appearance_line(v->clothing[j],intel.clothes_ms[j],46,y,w,a);
            y+=21;
        }
    }
    return y;
}

static void vr_plan_text(char *dst,unsigned n,unsigned i,unsigned plan) {
    static const char *const plans[][2]={
        {"",""},{"请求支援","requested"},{"下令出动","ordered out"},{"批准出动","approved"},
        {"正在返航","returning"},{"正在撤回","withdrawing"},{"无法出动","unavailable"},
        {"返回加油","refueling"},{"已撤离","withdrawn"},{"追加支援","reinforcements"},
        {"请求返航","requests return"},{"下令返航","ordered back"},{"批准返航","return approved"},
        {"请求撤回","requests withdrawal"},{"下令撤回","stand down"},{"批准撤回","may withdraw"}
    };
    if (!plan || plan>=sizeof(plans)/sizeof(*plans)) {
        vr_unit_text(dst,n,i,intel.report.support[i]);
        return;
    }
    peo_snprintf(dst,n,"%s · %s",vr_units[i][intel.english],plans[plan][intel.english]);
}

static void vr_notice_text(char *dst,unsigned n,unsigned i) {
    vr_plan_text(dst,n,i,intel.report.plan[i]);
}

/* Reserve a complete primary voice. Estimate with full rows and every
 * incoming unit, not the number of glyphs visible during the current
 * animation frame. Reserve four slots even on the smaller last page. */
static int vr_dense_card(int board,unsigned tags,unsigned facts,float clothes) {
    const PeoRadioIntel *v=&intel.report;
    unsigned en=intel.english;
    unsigned cost=en?78:64;
    if (board) {
        cost+=en?42:26;
        cost+=intel.compact?48:roster.rows?vr_row_slots()*(en?34:21):
              roster.team[1].id?(en?103:76):(en?69:49);
        if (roster.pages) cost+=32;
    } else cost+=en?40:28;
    cost+=tags*(en?18:10)+facts*(en?36:25);
    if (intel.queued) cost+=en?40:22;
    for (unsigned i=0;i<PEO_UNITS;++i)
        if (intel.deployed[i] || intel.requested[i] || v->support[i]) cost+=en?22:15;
    if (clothes) {
        unsigned named=!!v->looks[0].subject+!!v->looks[1].subject;
        cost+=(unsigned)(clothes/21)*(named==2?(en?39:23):(en?28:14));
    }
    return cost>286;
}

/* Dense case cards retain an anchored row per spoken subject. Only the
 * text inside each row scrolls; no timer replaces a person or deployment. */
typedef struct VrBrief {
    const char *label[4];
    char text[4][352];
    unsigned count;
} VrBrief;
static void vr_note(char *line,unsigned capacity,const char *text) {
    if (!text || !text[0]) return;
    unsigned n=0;
    while (n<capacity && line[n]) ++n;
    if (n<capacity) peo_snprintf(line+n,capacity-n,"%s%s",n?"   /   ":"",text);
}
static void vr_brief(VrBrief *b,VrTags *tags,int board,int location,const char *vehicle,int clothes) {
    const PeoRadioIntel *v=&intel.report;
    unsigned n=0,alert=tags->warning;
    char *line=b->text[0];
    const unsigned cap=sizeof(b->text[0]);
    line[0]=0;
    for (unsigned i=0;i<tags->count;++i) {
        if ((board && !i) || i+1==alert) {
            tags->label[n++]=tags->label[i];
            if (i+1==alert) tags->warning=n;
        } else vr_note(line,cap,tags->label[i]);
    }
    tags->count=n;
    vr_note(line,cap,vehicle);
    if (location) vr_note(line,cap,v->location);
    if (*line) b->label[b->count++]=intel_tr("警频","Radio");
    if (!clothes) return;
    for (unsigned i=0;i<2;++i) {
        const PeoRadioLook *look=&v->looks[i];
        if (!look->subject) continue;
        line=b->text[b->count];
        line[0]=0;
        if (look->identified) vr_note(line,cap,intel_tr("身份确认","Identified"));
        vr_note(line,cap,look->description);
        for (unsigned j=0;j<3;++j) vr_note(line,cap,look->clothing[j]);
        if (*line) b->label[b->count++]=vr_look_name(look);
    }
    line=b->text[b->count];
    line[0]=0;
    vr_note(line,cap,intel.description);
    for (unsigned j=0;j<3;++j) vr_note(line,cap,v->clothing[j]);
    if (*line) b->label[b->count++]=intel_tr("外观","Look");
}
static float vr_draw_brief(const VrBrief *b,float y,float w,int a,uint32_t age) {
    for (unsigned i=0;i<b->count;++i) {
        vr_text(b->label[i],46,y+10,72,12,VR_HINT,a,0,age,42);
        vr_text(b->text[i],124,y+10,w-78,14,VR_MAIN,a,0,age,45);
        y+=22;
    }
    return y;
}
