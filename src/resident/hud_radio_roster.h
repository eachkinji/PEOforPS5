/* Derived once per confirmed case change. The radio never assigns a voice
 * to a suspect, nor infers factions from clothing, proximity or star count. */
#pragma once
#include "peo_gang_factions.h"

typedef struct {
    unsigned id,total,active,held,killed;
} RadioSide;
typedef struct {
    uint32_t key, next_id, changed[PEO_RADIO_PERSON_CAP], id[PEO_RADIO_PERSON_CAP];
    unsigned total,active,held,killed,foot,vehicles,lost,stars[5];
    RadioSide team[2];
    unsigned large,settling,rows,index[4],page,pages;
    uint32_t settle_ms,page_ms;
} RadioRoster;

static RadioRoster roster;

static int vr_person_out(const PeoRadioPerson *p) { return p->custody || p->killed; }

static uint32_t vr_key(const PeoRadioCase *c) {
    return c->key?c->key:(c->count?c->people[0].incident:0);
}
static int vr_same_person(const PeoRadioPerson *a,const PeoRadioPerson *b) {
    return a->slot==b->slot && a->incident==b->incident && a->reported_ms==b->reported_ms;
}
/* A confirmed group may lose its first reporter. Keep the remaining
 * report letters even when a different member now supplies the heading. */
static int vr_related(const PeoRadioCase *a,const PeoRadioCase *b) {
    /* A reused game incident number alone cannot resurrect a prior owner. */
    if (a->scene && b->scene && a->scene!=b->scene) return 0;
    for (unsigned i=0;i<a->count;i++)
        for (unsigned j=0;j<b->count;j++)
            if (vr_same_person(&a->people[i],&b->people[j])) return 1;
    return 0;
}
static int vr_person_change(const PeoRadioPerson *a,const PeoRadioPerson *b) {
    return a->stars!=b->stars || a->visible!=b->visible || a->crime!=b->crime ||
           a->custody!=b->custody || a->killed!=b->killed || a->in_vehicle!=b->in_vehicle ||
           !!a->last_sight_ms!=!!b->last_sight_ms;
}
static int vr_case_change(const PeoRadioCase *a,const PeoRadioCase *b) {
    if (a->key!=b->key || a->count!=b->count || a->groups!=b->groups || a->scene!=b->scene ||
        a->sides!=b->sides || a->assigned!=b->assigned || a->other_count!=b->other_count ||
        a->player_wanted!=b->player_wanted || a->player_vehicle!=b->player_vehicle) return 1;
    for (unsigned i=0;i<a->count;i++) if (!vr_same_person(&a->people[i],&b->people[i]) ||
        vr_person_change(&a->people[i],&b->people[i]) || a->faction[i]!=b->faction[i]) return 1;
    for (unsigned i=0;i<5;++i) if (a->other_stars[i]!=b->other_stars[i]) return 1;
    for (unsigned i=0;i<a->other_count && i<2;++i) {
        const PeoRadioSummary *u=&a->other[i], *v=&b->other[i];
        if (u->key!=v->key || u->active!=v->active || u->crime!=v->crime ||
            u->held!=v->held || u->killed!=v->killed) return 1;
    }
    return 0;
}

static void vr_focus(const PeoRadioCase *c,uint32_t now) {
    if (roster.active>4) {
        /* A change in sight, stars, or the other cases must not restart
         * page one. A fixed four-row slot keeps the radio voices still. */
        unsigned pages=(roster.active+3)/4;
        unsigned page=((now-roster.page_ms)/4200U)%pages;
        if (roster.rows && roster.page==page && roster.pages==pages) return;
        roster.page=page;
        roster.pages=pages;
        roster.rows=0;
        for (unsigned i=0,k=0;i<c->count && roster.rows<4;++i)
            if (!vr_person_out(&c->people[i]) && k++>=page*4) roster.index[roster.rows++]=i;
        return;
    }
    if (!roster.settling || now-roster.settle_ms<800U) return;
    roster.settling=0;
    roster.rows=0;
    for (unsigned i=0;i<c->count && roster.rows<4;++i)
        if (!vr_person_out(&c->people[i])) roster.index[roster.rows++]=i;
}

static void vr_roster(const PeoRadioCase *next,const PeoRadioCase *old,int reset,uint32_t now) {
    if (reset) peo_memset(&roster,0,sizeof(roster));
    /* Identity travels with the report, not its current position in the scan. */
    uint32_t ids[PEO_RADIO_PERSON_CAP],changed[PEO_RADIO_PERSON_CAP];
    unsigned keep[4]={0},shown=0;
    roster.key=vr_key(next);
    roster.total=next->count;
    roster.foot=roster.vehicles=roster.lost=roster.active=roster.held=roster.killed=0;
    peo_memset(roster.stars,0,sizeof(roster.stars));
    peo_memset(roster.team,0,sizeof(roster.team));
    int known=next->sides==2;
    for (unsigned i=0;i<next->count;i++) {
        const PeoRadioPerson *p=&next->people[i];
        unsigned j=0;
        if (!reset) for (;j<old->count;++j) if (vr_same_person(p,&old->people[j])) break;
        if (reset || j==old->count) {
            ids[i]=roster.next_id++;
            changed[i]=now-900;
        } else {
            ids[i]=roster.id[j];
            changed[i]=vr_person_change(p,&old->people[j])?now:roster.changed[j];
            for (unsigned k=0;k<roster.rows;++k)
                if (roster.index[k]==j && shown<4) keep[shown++]=i;
        }
        if (known) {
            unsigned id=next->faction[i];
            RadioSide *a=&roster.team[0];
            if (a->id && id!=a->id) ++a;
            if (!id || id>PEO_GANG_FACTION_MAX || (a->id && a->id!=id)) known=0;
            else {
                a->id=id;
                ++a->total;
                if (p->killed) ++a->killed;
                else if (p->custody) ++a->held;
                else ++a->active;
            }
        }
        if (p->killed) { ++roster.killed; continue; }
        if (p->custody) { ++roster.held; continue; }
        ++roster.active;
        if (p->stars && p->stars<=5) ++roster.stars[p->stars-1];
        if (!p->visible) ++roster.lost;
        else if (p->in_vehicle==1) ++roster.foot;
        else if (p->in_vehicle==2) ++roster.vehicles;
    }
    if (!known || !roster.team[1].id) peo_memset(roster.team,0,sizeof(roster.team));
    for (unsigned i=0;i<next->count;++i) {
        roster.id[i]=ids[i]; roster.changed[i]=changed[i];
    }
    int was_large=roster.large,was_paging=roster.pages!=0;
    roster.large|=next->count>4;
    roster.rows=roster.page=roster.pages=0;
    if (!roster.large) {
        for (unsigned i=0;i<next->count;i++) roster.index[roster.rows++]=i;
    } else if (roster.active>4) {
        roster.settling=0;
        if (!was_paging) roster.page_ms=now;
        vr_focus(next,now);
    } else {
        /* Only keep the previous four if they still cover everyone at large. */
        unsigned covered=0;
        for (unsigned k=0;k<shown;++k) covered+=!vr_person_out(&next->people[keep[k]]);
        if (was_large && !was_paging && shown && covered==roster.active) {
            for (unsigned k=0;k<shown;k++) roster.index[roster.rows++]=keep[k];
            roster.settling=0;
        } else if (!roster.settling) {
            roster.settling=1; roster.settle_ms=now;
        }
        vr_focus(next,now);
    }
}
