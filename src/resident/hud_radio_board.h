/* Three-state Radio card, on the same 1920x1080 design plane as the captions. */
#pragma once

static const char *vr_crime(uint32_t code) {
    if (intel.english) {
        static const char *const category[]={"Violence","Property","Traffic","Weapons","Public order","Other"};
        for (unsigned j=0;j<PEO_CRIME_CATALOG_COUNT;++j)
            if (g_peo_crimes[j].hash==code && g_peo_crimes[j].cat_id<6)
                return category[g_peo_crimes[j].cat_id];
        return "Incident";
    }
    for (unsigned j=0;j<PEO_CRIME_CATALOG_COUNT;++j)
        if (g_peo_crimes[j].hash==code) return g_peo_crimes[j].cn_name;
    return "警情";
}

static const char *vr_team_name(unsigned id) {
    if (intel.english) {
        static const char *const names[]={"","Final Chapter","Kingfishers","PTT","San4San","M7","Kolt","Guardia","Black Moth"};
        return id<sizeof(names)/sizeof(*names)?names[id]:"";
    }
    return peo_gang_faction_name(id);
}

static void vr_star_line(float y,float w,const unsigned *counts,int a) {
    unsigned kinds=0,wide=0;
    for (unsigned i=0;i<5;i++) {
        kinds+=counts[i]!=0;
        wide+=counts[i]>9;
    }
    if (!kinds) return;
    vr_rect(46,y,w,.5f,VR_MAIN,a/4);
    vr_text(intel_tr("本案在逃","At large"),50,y+13,51,12,VR_META,a,0,0,42);
    unsigned ink=VR_MAIN;
    float right=46+w-4,field=w-62;
    int compact=kinds>3 || wide;
    float size=compact?(kinds==5?10:12):13;
    /* Five tiers can exceed a single line. Use 5* x N where necessary,
     * keeping a real star symbol and a number for every non-empty tier. */
    float sum=0;
    for (unsigned k=0;k<2;k++) {
        float scale=k && sum>field?field/sum:1;
        for (unsigned i=0;i<5;i++) {
            if (!counts[i]) continue;
            char text[16];
            peo_snprintf(text,sizeof(text),"x%u",counts[i]);
            float dx=vr_text_width(text,size);
            if (k) vr_text(text,right-dx*scale,y+13,dx*scale+.2f,size*scale,ink,a,2,0,42);
            right-=k?(dx+2)*scale:0;
            unsigned stars=compact?1:i+1;
            for (unsigned j=0;k && j<stars;++j) {
                right-=12*scale;
                vr_symbol(VR_STAR,right,y+13-5.5f*scale,11*scale,11*scale,ink,a);
            }
            if (compact) {
                peo_snprintf(text,sizeof(text),"%u",i+1);
                if (k) {
                    right-=8*scale;
                    vr_text(text,right,y+13,8*scale,size*scale,ink,a,1,0,42);
                }
            }
            float gap=compact?7:12;
            if (!k) sum+=dx+2+stars*12+(compact?8:0)+gap;
            else right-=gap*scale;
        }
    }
}

static unsigned vr_row_slots(void) { return roster.pages?4:roster.rows; }

static float vr_rows_height(int summary) {
    float h=0;
    if (roster.rows) {
        h=summary?23*((vr_row_slots()+1)/2):25*vr_row_slots();
        if (!summary && roster.pages) h+=26;
    }
    else {
        if (!summary && roster.active) h=roster.team[1].id?50:25;
        if (roster.active) h+=26;
    }
    return h;
}

static unsigned vr_person_color(unsigned id) {
    static const unsigned palette[]={0x93d6ff,0xffc998,0x93e8ce,0xcdb9ff,0xffb4cd,0xf3e395};
    return palette[id%(sizeof(palette)/sizeof(*palette))];
}

static void vr_person_row(float x,float y,float w,int a,unsigned idx,int short_row) {
    const PeoRadioPerson *p=&intel.cases.people[idx];
    uint32_t age=vr.now-roster.changed[idx];
    unsigned id=roster.id[idx],ink=p->custody?VR_HINT:VR_MAIN;
    unsigned mark=p->custody?VR_HINT:vr_person_color(id);
    char label[16]={0};
    if (id<26) label[0]=(char)('A'+id);
    else peo_snprintf(label,sizeof(label),"%u",id+1);
    float cy=y+(short_row?11:12.5f);
    if (age<900) {
        float t=1-age/900.f;
        vr_rect(x,y,w,short_row?22:25,mark,(int)(a*.16f*t*t));
    }
    vr_rect(x,cy-9.5f,27,19,mark,a/6);
    vr_text(label,x,cy,27,id>=99?11:14,mark,a,1,age,42);
    if (short_row) {
        if (!p->custody && p->stars) {
            char stars[4];
            peo_snprintf(stars,sizeof(stars),"%u",(unsigned)p->stars);
            vr_symbol(VR_STAR,x+32,cy-5.5f,11,11,mark,a);
            vr_text(stars,x+45,cy,10,12,mark,a,0,0,42);
        }
        const char *state=card_person(p);
        if (intel.english) state=p->custody?"Held":!p->visible?state:
            p->in_vehicle==2?"Car":p->in_vehicle==1?"Foot":"Seen";
        vr_text(state,x+58,cy,w-61,12,ink,a,2,age,42);
        return;
    }
    if (!p->custody)
        for (unsigned j=0;j<p->stars && j<5;++j)
            vr_symbol(VR_STAR,x+35+12*j,y+7,11.5f,11.5f,mark,a);
    const char *description=roster.team[1].id?vr_team_name(intel.cases.faction[idx]):vr_crime(p->crime);
    vr_text(description,x+101,cy,w-178,13,p->custody?VR_HINT:0xe2e2e2,a,0,vr.now-intel.case_ms,42);
    vr_text(card_person(p),x+w-72,cy,68,intel.english?12:14,ink,a,2,age,42);
}

static void vr_members(float y,float w,int a,int summary) {
    char str[72];
    if (summary && roster.rows) {
        float cw=(w-8)*.5f;
        for (unsigned i=0;i<roster.rows;++i)
            vr_person_row(46+(cw+8)*(i%2),y+23*(i/2),cw,a,roster.index[i],1);
    } else if (roster.rows) {
        for (unsigned i=0;i<roster.rows;++i) {
            if (i) vr_rect(46,y,w,.5f,VR_MAIN,a/7);
            vr_person_row(46,y,w,a,roster.index[i],0);
            y+=25;
        }
        if (roster.pages) vr_star_line(y+25*(4-roster.rows),w,roster.stars,a);
    } else if (roster.active) {
        if (!summary && roster.team[1].id) {
            for (unsigned k=0;k<2;++k) {
                const RadioSide *s=&roster.team[k];
                if (k) vr_rect(46,y,w,.5f,VR_MAIN,a/7);
                vr_text(vr_team_name(s->id),50,y+12.5f,71,13,VR_MAIN,a,0,vr.now-intel.case_ms,42);
                peo_snprintf(str,sizeof(str),intel_tr("%u 人","%u"),s->total);
                vr_text(str,117,y+12.5f,31,s->total>=100?10:12,VR_META,a,1,0,42);
                peo_snprintf(str,sizeof(str),intel_tr("%u 人在逃","%u at large"),s->active);
                vr_text(str,148,y+12.5f,77,13,VR_MAIN,a,1,0,42);
                peo_snprintf(str,sizeof(str),intel_tr("%u 人已控制","%u held"),s->total-s->active);
                vr_text(str,226,y+12.5f,w-184,13,VR_META,a,2,0,42);
                y+=25;
            }
        } else if (!summary) {
            peo_snprintf(str,sizeof(str),intel_tr("徒步 %u    驾车 %u    未目视 %u","Foot %u    Vehicle %u    Unseen %u"),
                         roster.foot,roster.vehicles,roster.lost);
            vr_text(str,46,y+12.5f,w,13,VR_MAIN,a,1,vr.now-intel.case_ms,42);
            y+=25;
        }
        vr_star_line(y,w,roster.stars,a);
    }
}

static void vr_heading(float y,float inner,uint32_t stamp,int a,const char *fallback) {
    const PeoRadioCase *c=&intel.cases;
    unsigned role=card.role;
    static const char *const marks[][2]={{"旁听","RX"},{"通缉","Alert"},{"执勤","Duty"},{"解除","Clear"}};
    unsigned ink=role==VR_WANTED?0xffaaa1:role==VR_ASSIGNED?0x90d6ff:0xe0e3e6;
    unsigned icon=role==VR_WANTED?VR_AIM:role==VR_ASSIGNED?VR_SHIELD:VR_RECEIVE;
    if (role==VR_CLEARED) vr_icon(16,46,y+3,17,17,ink,a);
    else vr_symbol(icon,46,y+3,17,17,ink,a);
    vr_text(marks[role][intel.english],66,y+12,31,intel.english?11:12,ink,a,0,0,42);
    const char *title=fallback;
    if (role==VR_WANTED) title=intel_tr("你已被通缉","You are wanted");
    else if (role==VR_CLEARED) title=intel_tr("通缉解除","Wanted level cleared");
    else if (intel.has_case && c->count) title=vr_crime(c->people[0].crime);
    char number[18]={0};
    if (intel.has_case && vr_key(c)) peo_snprintf(number,sizeof(number),"#%04u",vr_key(c));
    float clock=intel.has_case?58:vr.now-stamp<10000U?41:50;
    float num=vr_text_width(number,12),avail=inner-55-clock;
    float size=17,span=vr_text_width(title,size);
    if (span+num+10>avail) { size=14; span=vr_text_width(title,size); }
    span=vr_min(span,avail-num-9);
    float x=98+(avail-span-num-6)*.5f;
    vr_text(title,x,y+12,span+.5f,size,VR_MAIN,a,1,vr.now-intel.case_ms,42);
    if (num) vr_text(number,x+span+6,y+13,num+.5f,12,VR_META,a,0,0,42);
    if (intel.has_case) vr_phase_label(46+inner,y+12,vr_police_phase(vr.sight),a);
    else vr_age(46+inner-clock,y+12,clock,vr.now-stamp,a);
}

/* The voice database has no incident IDs. These compact rows only report
 * verified PEO summaries and stay separate from all raw radio subtitles. */
static void vr_other_cases(float y) {
    const PeoRadioCase *c=&intel.cases;
    if (!card_pages || !intel.has_case || intel.compact || !c->other_count ||
        card.role==VR_WANTED || card.role==VR_CLEARED || card.progress<=.36f) return;
    unsigned n=c->other_count<2?c->other_count:2;
    while (n && y+25+44*n>948) --n;
    if (!n) return;
    float w=vr_width(300,card.progress);
    vr_begin(VR_OTHER,32,y,w,25+44*n);
    vr_rect(32,y+10,111,1,VR_MAIN,142);
    vr_rect(221,y+10,111,1,VR_MAIN,142);
    vr_rect(147,y,70,20,0x101010,181);
    vr_text(intel_tr("其他案件","Other calls"),147,y+10,70,12,VR_META,255,1,0,40);
    y+=25;
    for (unsigned j=0;j<n;++j) {
        const PeoRadioSummary *s=&c->other[j];
        char tag[32],text[80];
        peo_snprintf(tag,sizeof(tag),"#%04u",s->key);
        peo_snprintf(text,sizeof(text),intel_tr("%u 在逃  %u 已控制","%u free  %u held"),s->active,s->held);
        vr_strip(32,y,300,38,VR_HINT,177);
        vr_text(tag,40,y+19,69,12,VR_META,255,0,0,42);
        vr_text(vr_crime(s->crime),111,y+19,91,13,VR_MAIN,255,0,vr.now-intel.case_ms,42);
        vr_text(text,204,y+19,120,11,VR_META,255,2,vr.now-intel.case_ms,42);
        y+=44;
    }
}
