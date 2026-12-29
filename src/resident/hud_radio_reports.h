/* Merge only spoken facts. An anonymous description does not belong to
 * either of the two named people and never updates the PEO case roster. */
#pragma once

static int vr_same_text(const char *a,const char *b) {
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}

static void vr_reset_observers(void) {
    peo_memset(intel.observers,0,sizeof(intel.observers));
    intel.partial=0;
}

/* A voice without a callsign stands in for its channel; it is never a
 * second observer on top of that channel's named units. */
static int vr_still_in_view(const PeoRadioIntel *r,uint32_t now) {
    /* A dispatch repeat is not a third pair of eyes. */
    if (r->sight==PEO_SEEN && r->role==6 && !r->unit[0]) {
        intel.partial=0;
        return 0;
    }
    VrObserver *slot=NULL,*oldest=&intel.observers[0];
    unsigned remaining=0,known=0;
    uint32_t newest=0;
    if (!r->unit[0] && r->sight!=PEO_SEEN) {
        for (unsigned i=0;i<sizeof(intel.observers)/sizeof(*intel.observers);++i) {
            const VrObserver *o=&intel.observers[i];
            known+=o->role==r->role && o->unit[0] && now-o->seen<INTEL_HOLD+INTEL_FADE;
        }
    }
    for (unsigned i=0;i<sizeof(intel.observers)/sizeof(*intel.observers);++i) {
        VrObserver *o=&intel.observers[i];
        if (o->role && now-o->seen>=INTEL_HOLD+INTEL_FADE) o->role=0;
        if (!o->role) {
            if (!slot) slot=o;
            continue;
        }
        if (now-o->seen>now-oldest->seen) oldest=o;
        if (o->role==r->role && ((!r->unit[0] && known<2) || !o->unit[0] || vr_same_text(o->unit,r->unit))) {
            slot=o;
            if (r->sight!=PEO_SEEN) o->role=0;
            continue;
        }
        if (!remaining || now-o->seen<now-newest) newest=o->seen;
        ++remaining;
    }
    if (r->sight==PEO_SEEN) {
        if (!slot) slot=oldest;
        if (!slot->role || r->unit[0]) peo_snprintf(slot->unit,sizeof(slot->unit),"%s",r->unit);
        slot->role=r->role;
        slot->seen=now;
    } else if (remaining) {
        intel.partial=r->sight;
        intel.partial_ms=now;
        intel.sight_ms=intel.phase_ms=newest;
        return 1;
    }
    intel.partial=0;
    return 0;
}

static unsigned vr_merge_look(const PeoRadioLook *src,uint32_t now) {
    if (!src->subject || src->subject>PEO_SUBJECT_UNKNOWN) return 0;
    PeoRadioIntel *v=&intel.report;
    if (src->subject==PEO_SUBJECT_UNKNOWN) {
        unsigned changed=src->description[0] || src->removed;
        if (src->description[0]) {
            peo_snprintf(intel.description,sizeof(intel.description),"%s",src->description);
            intel.description_ms=now;
        }
        for (unsigned j=0;j<3;++j) {
            if (src->removed&(1U<<j)) v->clothing[j][0]=0;
            else if (src->clothing[j][0]) {
                peo_snprintf(v->clothing[j],sizeof(v->clothing[j]),"%s",src->clothing[j]);
                intel.clothes_ms[j]=now;
                changed=1;
            }
        }
        return changed;
    }
    unsigned i=0;
    while (i<2 && v->looks[i].subject!=src->subject) ++i;
    if (i==2) {
        /* Removal without a matching spoken identifier must not evict
         * somebody else's description, even when both columns are full. */
        if (!src->known && !src->identified && !src->name[0] && !src->description[0] &&
            !src->clothing[0][0] && !src->clothing[1][0] && !src->clothing[2][0]) return 0;
        i=!v->looks[0].subject?0:!v->looks[1].subject?1:
          now-intel.looks[0].updated>=now-intel.looks[1].updated?0:1;
        peo_memset(&v->looks[i],0,sizeof(v->looks[i]));
        v->looks[i].subject=src->subject;
    }
    PeoRadioLook *dst=&v->looks[i];
    VrLookTime *age=&intel.looks[i];
    age->updated=now;
    if (src->identified || src->name[0]) {
        if (src->name[0]) peo_snprintf(dst->name,sizeof(dst->name),"%s",src->name);
        dst->identified|=src->identified;
        age->identity=now;
    }
    if (src->description[0]) {
        peo_snprintf(dst->description,sizeof(dst->description),"%s",src->description);
        age->description=now;
    }
    for (unsigned j=0;j<3;++j) {
        if (src->removed&(1U<<j)) dst->clothing[j][0]=0;
        else if (src->clothing[j][0]) {
            peo_snprintf(dst->clothing[j],sizeof(dst->clothing[j]),"%s",src->clothing[j]);
            age->clothes[j]=now;
        }
    }
    dst->known|=src->known;
    return 1;
}

/* A request / order / approval is a short notification, never proof of
 * movement. Keep an existing deployment visible during those notices. */
static unsigned vr_notice_phase(unsigned i) {
    unsigned plan=intel.report.plan[i];
    if (plan==PEO_PLAN_WITHDRAWN || plan==PEO_PLAN_REFUEL ||
        plan==PEO_PLAN_RETURN || plan==PEO_PLAN_STANDDOWN) return PEO_WITHDRAWING;
    return plan?0:intel.report.support[i];
}
static void vr_finish_notice(unsigned i,uint32_t now) {
    unsigned phase=vr_notice_phase(i);
    unsigned plan=intel.report.plan[i];
    /* A request stays labelled as a request. A later return request
     * cannot turn a confirmed arrival back into a pending deployment. */
    if (phase || plan==PEO_PLAN_UNAVAILABLE) intel.requested[i]=0;
    else if (!intel.deployed[i] && intel.has_case && (plan==PEO_PLAN_REQUEST ||
             plan==PEO_PLAN_ORDER || plan==PEO_PLAN_APPROVED || plan==PEO_PLAN_ADDITIONAL))
        intel.requested[i]=plan;
    if (phase) {
        if (phase==PEO_WITHDRAWING) intel.report.support[i]=phase=0;
        intel.deployed[i]=phase;
        card.arrived[i]=now;
    }
    intel.report.plan[i]=0;
}
static unsigned vr_merge_support(const PeoRadioIntel *r,uint32_t now) {
    PeoRadioIntel *v=&intel.report;
    unsigned changed=0;
    for (unsigned i=0;i<PEO_UNITS;++i) {
        unsigned phase=r->support[i],plan=r->plan[i];
        if ((!phase && !plan) || phase>PEO_WITHDRAWING || plan>PEO_PLAN_STANDDOWN_APPROVED) continue;
        changed=1;
        if (phase) intel.support_ms[i]=now;
        if (v->plan[i]==plan && (!phase || phase==v->support[i])) continue;
        unsigned j=0;
        while (j<intel.queued && intel.queue[j]!=i) ++j;
        if (j==intel.queued) intel.queue[intel.queued++]=i;
        else if (!phase) vr_finish_notice(i,now);
        if (!j) intel.notice_ms=now;
        if (phase) v->support[i]=(uint8_t)phase;
        v->plan[i]=(uint8_t)plan;
    }
    return changed;
}

static unsigned vr_report_updates(const PeoRadioIntel *r,uint32_t now) {
    PeoRadioIntel *v=&intel.report;
    unsigned changed=vr_merge_support(r,now);
    for (unsigned i=0;i<2;++i) changed|=vr_merge_look(&r->looks[i],now);
    for (unsigned j=0;j<3;++j) if (r->clothing[j][0]) {
        peo_snprintf(v->clothing[j],sizeof(v->clothing[j]),"%s",r->clothing[j]);
        intel.clothes_ms[j]=now;
        changed=1;
    }
    if (r->traits || r->phase==PEO_PHASE_HEAT_KNOWN) { v->traits=1; intel.traits_ms=now; changed=1; }
    if (r->identified) { v->identified=1; intel.identity_ms=now; changed=1; }
    if (r->split) { v->split=1; intel.split_ms=now; changed=1; }
    if (r->threat && r->threat<=PEO_THREAT_CLEAR) {
        v->threat=r->threat==PEO_THREAT_CLEAR?0:r->threat;
        intel.threat_ms=now;
        changed=1;
    }
    if (r->source && r->source<=PEO_LOC_CCTV) {
        v->source=r->source;
        intel.source_ms=now;
        intel.located=!!r->location[0];
        changed=1;
    } else if (r->location[0]) v->source=0;
    if (v->source==PEO_LOC_TRACKER &&
        (r->source==PEO_LOC_LOST || r->on_foot ||
         (!r->source && r->vehicle[0] && v->vehicle[0] && !vr_same_text(r->vehicle,v->vehicle)))) {
        v->source=0;
        changed=1;
    }
    if (r->sight==PEO_STOPPED) vr_reset_observers();
    if (r->sight && r->sight<PEO_STOPPED && vr_still_in_view(r,now)) {
        v->suspected=v->regained=0;
        return 1;
    }
    if (r->sight && r->sight<=PEO_STOPPED) {
        v->regained=r->sight==PEO_SEEN && (r->regained || v->sight==PEO_LOST || v->sight==PEO_SEARCH);
        v->sight=r->sight;
        v->suspected=0;
        if (r->sight!=PEO_SEARCH) v->search=0;
        intel.sight_ms=now;
        changed=1;
    } else if (r->suspected) {
        /* An unconfirmed sighting is an overlay on the last known state. */
        v->suspected=1;
        intel.suspected_ms=now;
        changed=1;
    }
    unsigned phase=r->phase;
    if ((phase==PEO_PHASE_REPORTED || phase==PEO_PHASE_RESPONDING) && v->sight==PEO_SEEN)
        phase=0;
    if (!phase && r->sight) {
        phase=r->sight==PEO_SEEN?PEO_PHASE_PURSUIT:r->sight==PEO_STOPPED?0:PEO_PHASE_LOST;
        if (r->sight==PEO_STOPPED) v->phase=0;
    }
    if (phase && phase<PEO_PHASE_INACTIVE) {
        if (!r->sight && (phase==PEO_PHASE_HEAT_UNKNOWN || phase==PEO_PHASE_HEAT_KNOWN ||
                          phase==PEO_PHASE_REPORTED || phase==PEO_PHASE_RESPONDING)) {
            v->sight=v->regained=v->suspected=v->search=0;
            vr_reset_observers();
        }
        v->phase=(uint8_t)phase;
        intel.phase_ms=now;
        changed=1;
    }
    if (v->traits && v->phase==PEO_PHASE_HEAT_UNKNOWN) v->phase=PEO_PHASE_HEAT_KNOWN;
    if (v->traits && v->phase==PEO_PHASE_REPORTED) v->phase=PEO_PHASE_RESPONDING;
    if (r->search && r->search<=PEO_SEARCH_STANDDOWN) {
        v->search=r->search;
        intel.search_ms=now;
        if (r->search==PEO_SEARCH_STANDDOWN) {
            v->suspected=0;
            if (v->sight==PEO_SEARCH) v->sight=0;
            if (v->phase==PEO_PHASE_LOST) v->phase=0;
        }
        changed=1;
    }
    return changed;
}

static void vr_expire_updates(uint32_t now) {
    PeoRadioIntel *v=&intel.report;
    if (intel.partial && now-intel.partial_ms>=INTEL_HOLD+INTEL_FADE) intel.partial=0;
    if (intel.partial && !v->sight) {
        /* The last independent positive observation expired before the
         * more recent negative one. Preserve the negative report's age. */
        v->sight=(uint8_t)intel.partial;
        v->phase=PEO_PHASE_LOST;
        intel.sight_ms=intel.phase_ms=intel.partial_ms;
        vr_reset_observers();
    }
    if (v->suspected && now-intel.suspected_ms>=5000U) v->suspected=0;
    if (v->regained && now-intel.sight_ms>=5000U) v->regained=0;
    if (v->search==PEO_SEARCH_STANDDOWN && now-intel.search_ms>=5000U) v->search=0;
    if (v->phase==PEO_PHASE_HEAT_KNOWN && !v->traits) v->phase=PEO_PHASE_HEAT_UNKNOWN;
    if (intel.has_case) return;
    for (unsigned i=0;i<2;++i) {
        PeoRadioLook *look=&v->looks[i];
        if (!look->subject) continue;
        const VrLookTime *age=&intel.looks[i];
        if (now-age->identity>=INTEL_HOLD+INTEL_FADE) look->identified=look->name[0]=0;
        if (now-age->description>=INTEL_HOLD+INTEL_FADE) look->description[0]=0;
        unsigned present=look->identified || look->name[0] || look->description[0];
        for (unsigned j=0;j<3;++j) {
            if (now-age->clothes[j]>=INTEL_HOLD+INTEL_FADE) look->clothing[j][0]=0;
            present|=!!look->clothing[j][0];
        }
        if (!present) look->subject=look->known=0;
    }
    for (unsigned i=0;i<PEO_UNITS;++i) {
        if (v->support[i] && now-intel.support_ms[i]>=UNIT_HOLD) {
            intel.deployed[i]=v->support[i]=0;
        }
    }
}
