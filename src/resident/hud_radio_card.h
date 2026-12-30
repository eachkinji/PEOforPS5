/* Police intel lives independently of the rolling caption list. A heard
 * report has no PEO actor ID. Keep its facts separate from the case board. */
#pragma once
#include "crime_catalog.h"
#include "hud_radio_signal.h"
#include "hud_radio_roster.h"

enum { INTEL_HOLD=30000U, INTEL_FADE=300U, INTEL_NOTICE=2000U, UNIT_HOLD=20000U, CARD_CLOSE=2300U };
typedef struct CardSeen { uint32_t track, cue, role, ms; } CardSeen;
typedef struct VrLookTime {
    uint32_t updated, identity, description, clothes[3];
} VrLookTime;
typedef struct VrObserver {
    uint32_t seen;
    unsigned role;
    char unit[32];
} VrObserver;
static struct {
    PeoRadioIntel report;
    /* New radio cues arrive just before the next case sample. A handoff
     * must not attach a cue to either side of an ambiguous transition. */
    PeoRadioIntel pending[4];
    unsigned waiting;
    PeoRadioCase cases;
    CardSeen seen[8];
    uint32_t next, received, updated, case_ms, present_ms, notice_ms;
    uint32_t place_ms, car_ms, clothes_ms[3], people_ms, gang_ms, sight_ms, code_ms, unit_ms;
    uint32_t phase_ms, search_ms, traits_ms, suspected_ms, source_ms, threat_ms, split_ms, identity_ms;
    uint32_t support_ms[PEO_UNITS], description_ms;
    VrLookTime looks[2];
    VrObserver observers[8];
    uint32_t partial_ms;
    unsigned partial, located;
    char description[48];
    unsigned enabled, preview, compact, english, valid, has_case, paused;
    uint32_t player_key,unbound_ms;
    unsigned deployed[PEO_UNITS], requested[PEO_UNITS], queue[PEO_UNITS], queued;
} intel;
static struct {
    VrMotion w, h, gap;
    uint32_t brief_ms;
    unsigned dense;
    unsigned initialized, lost, role, pending_end, retired, signal;
    uint32_t started, end_ms, signal_ms;
    float progress, transfer, opacity;
    uint32_t last, intro, lost_ms, changed, title_ms;
    uint32_t arrived[PEO_UNITS];
} card;

typedef struct {
    PeoRadioSummary item[2];
    float progress[2], head_p;
    uint32_t pulse_ms[2], last_ms;
    unsigned pulse_color[2], valid[2], started;
} VrOtherAnim;
static VrOtherAnim vr_other;

static void intel_touch(uint32_t now) {
    if (!intel.valid) card.initialized=0;
    intel.valid=1;
    intel.updated=now;
}

static void intel_clear(void) {
    peo_memset(&intel,0,sizeof(intel));
    peo_memset(&card,0,sizeof(card));
    peo_memset(&roster,0,sizeof(roster));
    peo_memset(&vr_other,0,sizeof(vr_other));
    card_pages=0;
}

/* Stop showing a suspended session immediately. A heartbeat cannot restore
 * the board until the game supplies a matching case or wanted snapshot. */
void mod_hud_radio_pause(void) {
    if (!intel.has_case || intel.preview || card.pending_end) { intel_clear(); return; }
    intel.paused=1;
    intel.waiting=0;
    card_pages=0;
}

static int intel_new(const PeoRadioIntel *r,uint32_t now) {
    for (unsigned i=0;i<8;++i) {
        CardSeen *s=&intel.seen[i];
        if (s->role!=r->role || s->track!=r->track || s->cue!=r->cue) continue;
        uint32_t elapsed=now-s->ms;
        s->ms=now;
        return elapsed>2500U;
    }
    intel.seen[intel.next++%8]=(CardSeen){r->track,r->cue,r->role,now};
    return 1;
}

static void vr_drop_facts(uint32_t now);
static void intel_expire_facts(uint32_t now);
#include "hud_radio_reports.h"

static void intel_apply(const PeoRadioIntel *r,uint32_t now) {
    /* Unnumbered transmissions are still captioned. They cannot close or
     * overwrite a known case while their ownership is ambiguous. */
    if (intel.paused || (intel.has_case && (intel.cases.groups>1 || card.pending_end))) return;
    if (intel.report.role) intel_expire_facts(now);
    /* "A suspect is in custody" has no actor ID. Keep the caption but
     * wait for the case snapshot before ending an active pursuit. */
    if ((r->sight==PEO_STOPPED || r->phase==PEO_PHASE_INACTIVE) &&
        intel.has_case && (card.role==VR_WANTED || roster.active)) return;
    if (r->phase==PEO_PHASE_INACTIVE) {
        vr_drop_facts(now);
        intel.report.role=r->role;
        intel.report.phase=PEO_PHASE_INACTIVE;
        intel.received=intel.phase_ms=now;
        intel_touch(now);
        return;
    }
    card.signal=1;
    card.signal_ms=now;
    PeoRadioIntel *v=&intel.report;
    unsigned useful=vr_report_updates(r,now);
#define FACT(k) do { if (r->k[0]) { \
    for (unsigned j=0;j<sizeof(v->k);++j) v->k[j]=r->k[j]; \
    v->k[sizeof(v->k)-1]=0; useful=1; } } while (0)
    if (r->code[0]) { FACT(code); intel.code_ms=now; }
    if (r->unit[0]) { FACT(unit); intel.unit_ms=now; }
    if (r->location[0]) {
        FACT(location);
        intel.place_ms=now;
        v->deployment=r->deployment;
    }
    if (r->suspects || r->gang) {
        if (r->suspects) { v->suspects=r->suspects; intel.people_ms=now; }
        if (r->gang) { v->gang=1; intel.gang_ms=now; }
        useful=1;
    }
    if (r->on_foot) {
        v->vehicle[0]=v->color[0]=0;
        v->on_foot=1;
        intel.car_ms=now;
        useful=1;
    } else if (r->vehicle[0] || r->color[0]) {
        if (r->vehicle[0] && !vr_same_text(r->vehicle,v->vehicle)) v->color[0]=0;
        v->on_foot=0;
        intel.car_ms=now;
        FACT(vehicle);
        FACT(color);
    }
#undef FACT
    if (useful) {
        if (v->phase==PEO_PHASE_INACTIVE) v->phase=0;
        if (!v->role && !intel.has_case) intel.unbound_ms=now;
        v->role=r->role;
        intel.received=now;
        intel_touch(now);
    }
}

static void intel_report(const PeoRadioIntel *r,uint32_t now) {
    if (r->role>=6 && r->role<=8 && intel_new(r,now)) intel_apply(r,now);
}

void mod_hud_radio_intel(const PeoRadioFrame *f,uint32_t now) {
    if (!f || f->card_mode==PEO_CARD_OFF) {
        if (intel.enabled) intel_clear();
        return;
    }
    if (intel.preview!=!!f->preview) intel_clear();
    intel.enabled=1;
    intel.english=f->language==2;
    intel.preview=!!f->preview;
    intel.compact=f->card_mode==PEO_CARD_COMPACT;
    if (f->preview) {
        PeoRadioIntel sample={.role=6, .code="10-51", .unit="2-9-9", .sight=PEO_LOST,
                              .support={PEO_EN_ROUTE,0,PEO_ARRIVED,0}};
        peo_snprintf(sample.location,sizeof(sample.location),"%s",intel.english?"River Road":"沿河公路");
        peo_snprintf(sample.vehicle,sizeof(sample.vehicle),"%s",intel.english?"Blue SUV":"蓝色越野车");
        intel_report(&sample,now);
        intel.cases=(PeoRadioCase){.scene=1,.count=2,.groups=1,.key=32,.assigned=1,
            .people={{.slot=1,.crime=0x201B821EU,.stars=3,.visible=1,.in_vehicle=2},
                     {.slot=2,.crime=0x123B539FU,.stars=2,.visible=1,.in_vehicle=1}}};
        if (!intel.has_case) {
            card.role=VR_ASSIGNED;
            card.started=card.changed=intel.case_ms=now;
            vr_roster(&intel.cases,&intel.cases,1,now);
        }
        intel.present_ms=now;
        intel.has_case=1;
        if (!intel.valid) intel_touch(now);
        return;
    }
    /* Timeline order is newest first. Apply older reports first. */
    for (unsigned i=f->police_count>4?4:f->police_count;i>0;--i) {
        const PeoRadioIntel *r=&f->intel[i-1];
        if (!intel.has_case) { intel_report(r,now); continue; }
        if (r->role<6 || r->role>8 || !intel_new(r,now) || intel.paused ||
            intel.cases.groups>1 || card.pending_end) continue;
        if (intel.waiting==4) {
            for (unsigned j=1;j<4;++j) intel.pending[j-1]=intel.pending[j];
            --intel.waiting;
        }
        intel.pending[intel.waiting++]=*r;
    }
}

/* A voice has no case number. On a change of primary, retire old facts
 * without replaying the last few cues or retagging them as a new report. */
static void vr_drop_facts(uint32_t now) {
    peo_memset(&intel.report,0,sizeof(intel.report));
    peo_memset(intel.deployed,0,sizeof(intel.deployed));
    peo_memset(intel.requested,0,sizeof(intel.requested));
    intel.description[0]=0;
    intel.queued=0;
    card.transfer=0;
    vr_reset_observers();
    intel.located=0;
    card.signal=0;
    intel.received=now;
}

static struct {
    uint8_t active, switching, en;
    char unit[44], status[56], target[64];
} radio_duty;

static void vr_set_duty_card(int active, int switching, int en,
                             const char *unit, const char *status, const char *target) {
    radio_duty.active = active ? 1U : 0U;
    radio_duty.switching = switching ? 1U : 0U;
    radio_duty.en = en ? 1U : 0U;
    peo_snprintf(radio_duty.unit, sizeof(radio_duty.unit), "%s", unit ? unit : "");
    peo_snprintf(radio_duty.status, sizeof(radio_duty.status), "%s", status ? status : "");
    peo_snprintf(radio_duty.target, sizeof(radio_duty.target), "%s", target ? target : "");
}

void mod_hud_radio_case(const PeoRadioCase *snapshot,uint32_t now) {
    if ((!intel.enabled && !radio_duty.active) || intel.preview) return;
    if (!intel.enabled && radio_duty.active) intel.english = radio_duty.en;
    unsigned waiting=intel.waiting;
    intel.waiting=0;
    if (!snapshot || snapshot->count>PEO_RADIO_PERSON_CAP) return;
    const PeoRadioCase *old=&intel.cases;
    int player=snapshot->player_wanted!=0;
    int resumed=intel.paused;
    if (resumed && !player && !snapshot->count && card.role!=VR_WANTED) return;
    intel.paused=0;
    if (resumed && !player && card.role==VR_WANTED) {
        vr_drop_facts(now);
        intel.has_case=intel.valid=card.initialized=card.pending_end=0;
        card.role=VR_LISTEN;
    }
    if (card.retired) {
        /* A closed case can stay in the source list for several seconds. */
        if (!player && snapshot->count && vr_key(snapshot)==vr_key(old)) {
            unsigned i=0;
            while (i<snapshot->count && vr_person_out(&snapshot->people[i])) ++i;
            if (i==snapshot->count) return;
        }
        card.retired=0;
    }
    if (!player && card.role==VR_WANTED) {
        /* Show a quiet clearance, without printing the player's stars.
         * A new wanted event can interrupt it immediately. */
        vr_drop_facts(now);
        card.role=VR_CLEARED;
        card.end_ms=card.changed=now;
        card.pending_end=1;
        intel.present_ms=now;
        intel_touch(now);
        return;
    }
    if (!player && card.role==VR_CLEARED) {
        if (now-card.end_ms<CARD_CLOSE+INTEL_FADE) return;
        intel.has_case=0; card.role=VR_LISTEN; card.pending_end=0;
        card_pages=0; card.initialized=0; intel.valid=0;
    }
    if (!player && !snapshot->count) {
        if (intel.has_case && !card.pending_end && now-intel.present_ms>=1250U)
            mod_hud_radio_pause();
        return;
    }
    unsigned role=player?VR_WANTED:snapshot->assigned?VR_ASSIGNED:VR_LISTEN;
    int fresh=!intel.has_case || (card.role==VR_WANTED)!=player || card.role==VR_CLEARED ||
              (player && snapshot->key && intel.player_key && snapshot->key!=intel.player_key) ||
              (!player && !vr_related(old,snapshot));
    if (!player || fresh || snapshot->key) intel.player_key=player?snapshot->key:0;
    int change=fresh || vr_case_change(snapshot,old);
    if (fresh) {
        if (intel.report.role && (intel.has_case || snapshot->groups>1 || now-intel.unbound_ms>250U ||
            intel.report.sight==PEO_STOPPED || intel.report.phase==PEO_PHASE_INACTIVE)) vr_drop_facts(now);
        if (player) peo_memset(&roster,0,sizeof(roster));
        /* A report may open the card before its first PEO snapshot. A
         * handoff changes content, not visibility. Do not restart the
         * 2-pixel entrance when the lead incident changes. */
        card.pending_end=0;
        intel.case_ms=now;
    }
    if (fresh || card.role!=role || vr_key(old)!=vr_key(snapshot) ||
        (old->count && snapshot->count && old->people[0].crime!=snapshot->people[0].crime))
        card.title_ms=now;
    if (!intel.has_case || card.role!=role) card.started=now;
    card.role=role;
    if (change) {
        if (!player) vr_roster(snapshot,old,fresh,now);
        card.changed=now;
        intel.cases=*snapshot;
        intel_touch(now);
    }
    if (player || roster.active) {
        if (card.pending_end || resumed || !intel.valid) intel_touch(now);
        card.pending_end=0;
    } else if (!card.pending_end) {
        card.pending_end=1; card.end_ms=now;
    }
    intel.present_ms=now;
    intel.has_case=1;
    if (!fresh && !resumed && !card.pending_end && snapshot->groups<=1)
        for (unsigned i=0;i<waiting;++i) intel_apply(&intel.pending[i],now);
}

static const char *intel_tr(const char *zh,const char *en) { return intel.english ? en : zh; }
static const char *card_person(const PeoRadioPerson *p) {
    if (p->killed) return intel_tr("已击毙","Down");
    if (p->custody) return intel_tr("已控制","Custody");
    if (!p->visible) return p->last_sight_ms?intel_tr("失去目视","Lost"):intel_tr("未目视","Unseen");
    if (p->in_vehicle==2) return intel_tr("驾车","In vehicle");
    if (p->in_vehicle==1) return intel_tr("徒步","On foot");
    return intel_tr("目视","In sight");
}
/* A new unit or call sign cannot refresh the time of an old observation. */
static void intel_expire_facts(uint32_t now) {
    PeoRadioIntel *v=&intel.report;
    /* The idle timeout belongs to unattached radio traffic, never to a
     * person's appearance or a confirmed deployment in a live case. */
    if (intel.has_case) { vr_expire_updates(now); return; }
#define EXPIRE(test,stamp,clear) do { if ((test) && now-intel.stamp>=INTEL_HOLD+INTEL_FADE) { \
    clear; } } while (0)
    EXPIRE(v->sight,sight_ms,v->sight=v->regained=0);
    EXPIRE(v->code[0],code_ms,v->code[0]=0);
    EXPIRE(v->unit[0],unit_ms,v->unit[0]=0);
    EXPIRE(v->suspects,people_ms,v->suspects=0);
    EXPIRE(v->gang,gang_ms,v->gang=0);
    EXPIRE(v->location[0],place_ms,v->location[0]=v->deployment=0);
    EXPIRE(v->on_foot || v->vehicle[0] || v->color[0],car_ms,v->on_foot=v->vehicle[0]=v->color[0]=0);
    EXPIRE(v->phase,phase_ms,v->phase=0);
    EXPIRE(v->search,search_ms,v->search=0);
    EXPIRE(v->source,source_ms,v->source=0);
    EXPIRE(v->threat,threat_ms,v->threat=0);
    EXPIRE(v->split,split_ms,v->split=0);
    EXPIRE(v->traits,traits_ms,v->traits=0);
    EXPIRE(v->identified,identity_ms,v->identified=0);
    EXPIRE(intel.description[0],description_ms,intel.description[0]=0);
    for (unsigned i=0;i<3;++i)
        EXPIRE(v->clothing[i][0],clothes_ms[i],v->clothing[i][0]=0);
#undef EXPIRE
    vr_expire_updates(now);
}


static void radio_card_tick(uint32_t now) {
    if (radio_duty.active && !intel.preview) {
        intel.paused = 0;
        intel.english = radio_duty.en;
        if (!intel.valid) {
            intel_touch(now);
            card.role = VR_ASSIGNED;
            card.started = card.changed = card.title_ms = now;
        }
        if (card.role != VR_WANTED && card.role != VR_CLEARED) card.role = VR_ASSIGNED;
    }
    if ((!intel.enabled && !radio_duty.active) || !intel.valid || intel.paused) return;
    if (intel.queued && now-intel.notice_ms>=INTEL_NOTICE+INTEL_FADE) {
        unsigned unit=intel.queue[0];
        vr_finish_notice(unit,now);
        for (unsigned i=1;i<intel.queued;++i) intel.queue[i-1]=intel.queue[i];
        --intel.queued;
        intel.notice_ms=now;
    }
    if (intel.report.role) intel_expire_facts(now);
    if (intel.report.phase==PEO_PHASE_INACTIVE && now-intel.phase_ms>=CARD_CLOSE+INTEL_FADE) {
        vr_drop_facts(now);
        if (!intel.has_case && !radio_duty.active) {
            card_pages=0; card.initialized=0; intel.valid=0;
            return;
        }
    }
    if (!intel.has_case && intel.report.role && now-intel.received>=INTEL_HOLD+INTEL_FADE) {
        vr_drop_facts(now);
    }
    if (card.pending_end && now-card.end_ms>=CARD_CLOSE+INTEL_FADE) {
        card.retired=card.role!=VR_CLEARED && roster.active==0;
        intel.has_case=0; card.pending_end=0; card.role=radio_duty.active ? VR_ASSIGNED : VR_LISTEN;
        vr_drop_facts(now);
        if (!radio_duty.active) {
            card_pages=0; card.initialized=0; intel.valid=0;
            return;
        }
    }
    if (!intel.has_case && !radio_duty.active && now-intel.updated>=INTEL_HOLD+INTEL_FADE && !card.pending_end) {
        card_pages=0; card.initialized=0; intel.valid=0;
        return;
    }
    card_pages=1U|(1U<<(DUTY_SHEETS-1));
    unsigned elapsed=intel.queued?now-intel.notice_ms:0;
    card.transfer=vr_sat(((float)elapsed-INTEL_NOTICE)/INTEL_FADE);
    if (intel.has_case && (card.role==VR_LISTEN || card.role==VR_ASSIGNED))
        vr_focus(&intel.cases,now);
}

static unsigned vr_fresh(uint32_t age,int clock) {
    float fade=vr_sat(((float)age-3000.f)/(clock?27000.f:42000.f));
    return (unsigned)(255-(clock?102:79)*fade)*0x010101U;
}
static void vr_age(float x,float cy,float w,uint32_t elapsed,int alpha) {
    char label[32];
    if (elapsed<1000) peo_snprintf(label,sizeof(label),"%s",intel_tr("刚刚","Now"));
    else peo_snprintf(label,sizeof(label),intel_tr("%u秒前","%us ago"),elapsed/1000);
    vr_text(label,x,cy,w,12,vr_fresh(elapsed,1),alpha,2,0,42);
}
static void vr_fact(float y,float w,const char *label,unsigned icon,const char *body,uint32_t stamp,int a) {
    unsigned age=vr.now-stamp;
    float motion=1-vr_out(age/120.f), x=46;
    int alpha=(int)(a*(1-.55f*motion));
    float cy=y+10+2*motion;
    vr_text(label,x,cy,60,12,VR_HINT,alpha,0,age,42);
    if (icon) vr_icon(icon,x+67,cy-7,14,14,VR_HINT,alpha);
    float start=x+88,field=w-88-55;
    vr_rect(start,cy-9,field,18,VR_MAIN,(int)(a*.13f*(1-vr_out(age/700.f))));
    vr_text(body,start,cy,field,14,vr_fresh(age,0),alpha,0,age,42);
    vr_age(x+w-51,cy,51,age,alpha);
}
static const char *const vr_units[][2]={{"空中支援","Air"},{"战术单位","SWAT"},{"路障","Block"},{"地面支援","Patrol"}};
static void vr_unit_text(char *dst,unsigned n,unsigned id,unsigned phase) {
    const char *state=phase==PEO_WITHDRAWING?intel_tr("撤离中"," withdrawing"):
                     id==PEO_BLOCK?(phase==2?intel_tr("已设置"," set"):intel_tr("待部署"," pending")):
                                     (phase==2?intel_tr("已到场"," on scene"):intel_tr("在途"," en route"));
    peo_snprintf(dst,n,"%s%s",vr_units[id][intel.english],state);
}
static void vr_chip(float x,float y,float w,const char *label,unsigned icon,int a,int alert,float glow) {
    vr_rect(x,y,w,23,alert?0xed2939:VR_MAIN,(int)(a*((alert?.18f:.06f)+glow*.08f)));
    if (icon) {
        float body=vr_min(w-32,vr_text_width(label,12));
        float start=x+.5f*(w-body-19);
        vr_icon(icon,start,y+4.5f,14,14,alert?0xd7635f:VR_META,a);
        vr_text(label,start+19,y+11.5f,body,12,VR_META,a,1,0,42);
    } else vr_text(label,x+6,y+11.5f,w-12,12,VR_META,a,1,0,42);
}

#include "hud_radio_phase.h"
#include "hud_radio_board.h"
#include "hud_radio_details.h"

static float vr_card_layout(uint32_t now) {
    if (!card_pages) return 0;
    const PeoRadioIntel *v=&intel.report;
    const PeoRadioCase *c=&intel.cases;
    unsigned first=!card.initialized;
    if (first) { card.initialized=1; card.intro=now; card.last=now; card.opacity=1; }
    unsigned dt=now-card.last; card.last=now;
    unsigned age=(intel.has_case || radio_duty.active)?0:now-intel.updated;
    if (!intel.has_case && !radio_duty.active && v->phase==PEO_PHASE_INACTIVE && now-intel.phase_ms>=CARD_CLOSE)
        age=INTEL_HOLD+(now-intel.phase_ms-CARD_CLOSE);
    if (card.pending_end && !radio_duty.active) {
        unsigned elapsed=now-card.end_ms;
        age=elapsed<CARD_CLOSE?0:INTEL_HOLD+elapsed-CARD_CLOSE;
    }
    float p=vr_sat(((float)(now-card.intro)-32)/360.f);
    if (age>=INTEL_HOLD) p=vr_min(p,1-vr_sat((age-INTEL_HOLD)/300.f));
    card.progress=p;
    int player=card.role==VR_WANTED || card.role==VR_CLEARED;
    int heard=v->role!=0 && card.role!=VR_CLEARED;
    int board=intel.has_case && !player;
    int seen=0,open=0,observed=0;
    if (board) for (unsigned i=0;i<c->count;++i) if (!vr_person_out(&c->people[i])) {
        open=1; seen|=!!c->people[i].visible; observed|=!!c->people[i].last_sight_ms;
    }
    int context=board && c->groups>1;
    int sight=!context && v->sight?v->sight:board?
              (!open?PEO_STOPPED:seen?PEO_SEEN:observed?PEO_LOST:0):0;
    unsigned phase=vr_police_phase(sight);
    const char *headline=context?intel_tr("警情","Incident"):
                         (radio_duty.active && !intel.has_case && radio_duty.target[0]) ? radio_duty.target :
                         (radio_duty.active && !intel.has_case) ? intel_tr("巡逻执勤","On Duty") :
                         vr_report_title(sight,phase);
    if (sight==PEO_LOST && !card.lost) card.lost_ms=now;
    card.lost=sight==PEO_LOST;
    unsigned stamp=intel.has_case?card.changed:heard?intel.received:card.changed;
    if (heard && !context && now-intel.received<now-stamp) stamp=intel.received;
    /* Previously accepted descriptions and deployments belong to this
     * case even if another case is added to the separate summary. */
    int location=heard && v->location[0] && (sight!=PEO_SEEN || v->deployment);
    int vehicle=!intel.compact && heard && (v->vehicle[0] || v->color[0] || v->on_foot);
    unsigned n=0;
    float clothes=!intel.compact && heard?vr_appearance(0,272,0):0;
    unsigned entering=card.transfer>0?vr_notice_phase(intel.queue[0]):0;
    unsigned merging=entering && entering!=PEO_WITHDRAWING?intel.queue[0]:PEO_UNITS;
    for (unsigned i=0;i<PEO_UNITS;++i) n+=!!intel.deployed[i] || intel.requested[i] || i==merging;
    int people=!player && !board && heard && (v->suspects||v->gang);
    VrTags tags={0};
    if (heard) vr_report_tags(&tags,board && !context,location,headline);
    char buf[192],mobile[112];
    peo_snprintf(mobile,sizeof(mobile),"%s%s%s",v->on_foot?intel_tr("徒步","On foot"):v->color,
                 v->color[0] && v->vehicle[0]?" ":"",v->vehicle);
    static VrBrief brief;
    brief.count=0;
    int dense=vr_dense_card(board,tags.count,location+vehicle,clothes);
    if (dense && (!card.dense || first)) card.brief_ms=now;
    card.dense=dense;
    uint32_t brief_age=now-card.brief_ms;
    if (dense) {
        vr_brief(&brief,&tags,board,location,vehicle?mobile:NULL,clothes>0);
        clothes=22*brief.count;
        location=vehicle=0;
    }
    int summary=dense || intel.compact;
    unsigned facts=location+vehicle;
    int duty_bar=radio_duty.active && radio_duty.unit[0];
    float goal=VR_CARD_WIDTH;
    float height=18+24+((duty_bar || facts || clothes || people || intel.has_case || n || tags.count)?15:0)+
                 (duty_bar?28:0)+facts*25+clothes+((tags.count+2)/3)*26+(people?29:0)+(intel.has_case?29:0)+
                 (board?vr_rows_height(summary):0)+((n+1)/2)*29;
    float fw=vr_spring(&card.w,goal,dt,first),fh=vr_spring(&card.h,height,dt,first);
    float w=vr_width(fw,p),h=vr_height(fh,p),top=140+.5f*(fh-h),inner=goal-28;
    vr_begin(VR_CARD,32,top,w,h);
    vr_police_panel(now,32,top,w,h,sight);
    vr.sight=sight;
    vr.title_start=vr.title_end=vr.n;
    float rest=radio_hud.count||intel.queued?1.f:.88f;
    card.opacity+=vr_min(1,dt/150.f)*(rest-card.opacity);
    int a=(int)(255*card.opacity);
    float y=top+9;
    if (w>14) {
        /* Changing a member's sight status or refreshing a location is
         * not a title change. Keep the heading at full opacity. */
        float motion=1-vr_out((now-(intel.has_case?card.title_ms:stamp))/120.f);
        int alpha=(int)(a*(1-.18f*motion));
        vr_heading(y+motion*2,inner,stamp,alpha,headline);
        vr.title_end=vr.n;
        y+=24;
        if (height>42) {
            vr_rect(46,y+7,inner,1,VR_MAIN,33);
            if (card.role==VR_LISTEN && phase!=PEO_PHASE_INACTIVE)
                vr_sweep(phase,46,y+7,inner,now-(card.signal?card.signal_ms:card.started));
            y+=15;
        }
        if (duty_bar) {
            unsigned bar_ink = radio_duty.switching ? 0xffd178 : 0x90d6ff;
            vr_rect(46,y,inner,23,bar_ink,(int)(a*.11f));
            vr_rect(46,y,3,23,bar_ink,a);
            vr_text(radio_duty.unit,54,y+11.5f,132,12,bar_ink,a,0,0,42);
            vr_text(radio_duty.status,188,y+11.5f,inner-146,12,VR_MAIN,a,2,0,42);
            y+=28;
        }
        y=vr_draw_tags(&tags,y,inner,a);
        if (vehicle) {
            vr_fact(y,inner,v->on_foot?intel_tr("移动","Mode"):intel_tr("载具","Vehicle"),v->on_foot?0:18,mobile,intel.car_ms,a);
            y+=25;
        }
        if (location) {
            vr_fact(y,inner,vr_location_label(),19,v->location,intel.place_ms,a);
            y+=25;
        }
        if (clothes) y=dense?vr_draw_brief(&brief,y,inner,a,brief_age):vr_appearance(y,inner,a);
        if (people) {
            const char *topic=v->gang?intel_tr("帮派活动","Gang activity"):intel_tr("嫌犯","Suspects");
            if (v->suspects && v->suspects<5) peo_snprintf(buf,sizeof(buf),"%s  x%u",topic,(unsigned)v->suspects);
            else peo_snprintf(buf,sizeof(buf),"%s  %s",topic,v->suspects?intel_tr("多名","Multiple"):"");
            vr_chip(46,y,inner,buf,0,a,0,0); y+=29;
        }
        if (player) {
            /* The game already renders the player's native wanted level.
             * No personal star row, star count or simulated level here. */
            const char *label=card.role==VR_CLEARED?intel_tr("警方停止追捕","Pursuit ended"):
                c->player_vehicle?intel_tr("警方正在追捕你   ·   驾车","Pursuit   /   In vehicle"):
                                  intel_tr("警方正在追捕你   ·   徒步","Pursuit   /   On foot");
            if (card.role==VR_WANTED && heard && (v->sight || v->search || v->phase || v->traits)) {
                peo_snprintf(buf,sizeof(buf),intel_tr("警频通报   ·   %s","Radio   /   %s"),headline);
                label=buf;
            }
            float width=vr_min(inner,vr_text_width(label,12)+14);
            vr_chip(46+.5f*(inner-width),y,width,label,0,a,0,0);
            y+=29;
        } else if (board) {
            if (roster.pages)
                peo_snprintf(buf,sizeof(buf),intel_tr("嫌犯 %u · 在逃 %u · 控制 %u · 击毙 %u   %u/%u",
                    "%u total / %u free / %u held / %u down  %u/%u"),
                    roster.total,roster.active,roster.held,roster.killed,roster.page+1,roster.pages);
            else if (roster.active)
                peo_snprintf(buf,sizeof(buf),intel_tr("嫌犯 %u  ·  在逃 %u  ·  控制 %u  ·  击毙 %u",
                    "%u total  /  %u free  /  %u held  /  %u down"),
                    roster.total,roster.active,roster.held,roster.killed);
            else if (roster.killed && roster.held)
                peo_snprintf(buf,sizeof(buf),intel_tr("共 %u 人   ·   控制 %u   ·   击毙 %u",
                    "%u total   /   %u held   /   %u down"),roster.total,roster.held,roster.killed);
            else if (roster.killed)
                peo_snprintf(buf,sizeof(buf),roster.total>1?
                    intel_tr("共 %u 人   ·   全部已击毙","All %u down"):
                    intel_tr("共 %u 人   ·   已击毙","%u suspect down"),roster.total);
            else
                peo_snprintf(buf,sizeof(buf),roster.total>1?
                    intel_tr("共 %u 人   ·   全部已控制","All %u in custody"):
                    intel_tr("共 %u 人   ·   已控制","%u in custody"),roster.total);
            float width=vr_min(inner,vr_text_width(buf,12)+14);
            vr_chip(46+.5f*(inner-width),y,width,buf,0,a,0,0);
            y+=29;
            vr_members(y,inner,a,summary);
            y+=vr_rows_height(summary);
        }
        unsigned k=0;
        float cw=n>1?(inner-6)*.5f:inner;
        for (unsigned i=0;i<PEO_UNITS;++i) if (intel.deployed[i] || intel.requested[i] || i==merging) {
            if (k==n) break;
            unsigned phase=i==merging?v->support[i]:intel.deployed[i];
            if (phase) vr_unit_text(buf,sizeof(buf),i,phase);
            else vr_plan_text(buf,sizeof(buf),i,intel.requested[i]);
            int alpha=i==merging && !intel.deployed[i]?(int)(a*card.transfer):a;
            vr_chip(46+(cw+6)*(k%2),y+29*(k/2),cw,buf,phase==PEO_ARRIVED?25:i==PEO_BLOCK?26:24,alpha,
                    phase==PEO_ARRIVED,1-vr_out((now-card.arrived[i])/220.f));
            ++k;
        }
    }
    float gap=vr_spring(&card.gap,intel.queued?40:0,dt,first);
    if (intel.queued) {
        unsigned unit=intel.queue[0];
        vr_notice_text(buf,sizeof(buf),unit);
        float f=vr_min(vr_sat((now-intel.notice_ms)/360.f),1-card.transfer);
        float width=vr_width(fw,f),nh=vr_height(32,f),ny=140+fh+8+(32-nh)*.5f;
        vr.l=32; vr.t=ny; vr.r=32+width; vr.b=ny+nh;
        vr_strip(32,ny,width,nh,0,0);
        vr_icon(vr_notice_phase(unit)==PEO_ARRIVED?25:unit==PEO_BLOCK?26:24,42,ny+9,14,14,VR_META,255);
        vr_text(buf,63,ny+16,fw-89,14,VR_MAIN,255,0,0,42);
        vr_text(unit==PEO_BLOCK?intel_tr("路障","Block"):intel_tr("支援","Support"),
                32+fw-55,ny+16,45,11,VR_META,255,2,0,42);
        vr_rect(32,ny+nh-2,width*vr_sat(1-(now-intel.notice_ms)/2000.f),2,VR_META,255);
    }
    return fh+gap;
}
