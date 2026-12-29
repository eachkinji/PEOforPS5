#pragma once
#include "peo_radio.h"
#include "crime_group.h"
#include "law_events.h"
#include "patrol_progress.h"
#include "mod_duty.h"
#include "mod_callouts.h"
#include "mod_npc_crime.h"
#include "callout_scene.h"
#include "dispatch_radio.h"

typedef struct RadioCaseMember {
    PeoRadioPerson person;
    uint32_t scene;
    int32_t law;
    uint8_t ped, root, site, assigned, faction, confirmed;
} RadioCaseMember;

typedef struct RadioCaseRank {
    PeoRadioSummary summary;
    uint32_t age, slot;
    int score, root, continuing;
} RadioCaseRank;

static int radio_case_priority(const RadioCaseRank *a, const RadioCaseRank *b) {
    if (a->score != b->score) return a->score > b->score;
    if (a->continuing != b->continuing) return a->continuing > b->continuing;
    if (a->age != b->age) return a->age < b->age;
    return a->slot < b->slot;
}

/* A/B 只按报案先后及槽号排列，视野、星级、扫描顺序不影响位置。 */
static int radio_case_before(const PeoRadioPerson *a, const PeoRadioPerson *b, uint32_t now) {
    if (!b->slot) return 1;
    /* External cases have no known report time or charge. Keep them after
     * confirmed reports even immediately after the millisecond clock wraps. */
    int known_a = a->reported_ms || a->crime, known_b = b->reported_ms || b->crime;
    if (known_a != known_b) return known_a;
    if (a->reported_ms != b->reported_ms) return now - a->reported_ms > now - b->reported_ms;
    return a->slot < b->slot;
}

static void radio_case_snapshot(const PeoFrameCtx *ctx, PeoRadioCase *out,uint32_t previous) {
    /* 每次仅访问本帧填入的前 n 项，不缓存上帧的在逃人员。 */
    static RadioCaseMember members[PEO_MAX_SCANNED_PEDS];
    int n = 0;
    if (!out) return;
    *out = (PeoRadioCase){0};
    if (!ctx || !ctx->player_valid || !peo_ref_valid(ctx->player_ref) || ctx->mission_suspended ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) return;
    /* The player's own wanted level is only a mode signal. Never count the
     * player among NPC stars or attach an unrelated NPC incident to it. */
    if (ctx->player_wanted_level) {
        out->player_wanted = ctx->player_wanted_level;
        int found = 0, known = 0;
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            if (!p->ptr || !p->is_player || !peo_ref_equal(p->ref, ctx->player_ref) ||
                (ctx->player_ptr && p->ptr != ctx->player_ptr)) continue;
            known = peo_law_has_incident(p->incident_id);
            if (known) out->key = p->incident_id;
            out->player_vehicle = !!p->in_vehicle;
            found = 1;
            break;
        }
        if (!found) out->player_vehicle = !!peo_ped_is_in_any_vehicle(ctx->player_ref);
        /* Only signal ambiguity. Never import NPCs into the player's
         * roster or let an anonymous transmission replace known facts. */
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            if (p->ptr == ctx->player_ptr || !dispatch_radio_wanted_npc(ctx, p)) continue;
            if (known && out->key == p->incident_id) continue;
            out->groups = 2; /* At least two possible sources, no NPC summary. */
            break;
        }
        return;
    }
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        PeoDutyCase c = {0};
        if (!p->ptr || !p->slot || !peo_ref_valid(p->ref) || p->is_dead || p->is_cop ||
            p->is_player || p->is_partner || p->ptr == ctx->player_ptr ||
            peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref) ||
            !peo_law_has_incident(p->incident_id)) continue;
        int confirmed = peo_law_duty_case(p, &c);
        if (!confirmed) {
            c = (PeoDutyCase){.incident = p->incident_id};
            if (!mod_npc_crime_external(ctx, i, &c.stars, &c.visible)) continue;
        }
        if (c.incident != p->incident_id || !c.stars || c.stars > 5) continue;
        int j = 0;
        for (; j < n; ++j)
            if (members[j].person.slot == p->slot ||
                peo_ref_equal(ctx->peds[members[j].ped].ref, p->ref)) break;
        if (j != n) continue;
        RadioCaseMember *m = &members[n];
        uint8_t faction, site_faction, attending;
        uint32_t scene = crime_group_radio(p, &faction);
        uint8_t site = callout_scene_radio(p, &site_faction, &attending);
        int assigned = 0;
        if (ctx->player_on_duty) {
            if (confirmed && mod_duty_radio_subject(p, &c)) assigned = 2;
            else if (attending || mod_callouts_actor(p->ref, p->slot)->accepted) assigned = 1;
        }
        *m = (RadioCaseMember){
            .person = {.incident = c.incident, .slot = p->slot, .crime = c.crime,
                .reported_ms = c.reported_ms, .last_sight_ms = c.last_sight_ms,
                .stars = c.stars, .visible = c.visible, .custody = c.custody,
                .in_vehicle = c.visible && !c.custody ? (p->in_vehicle ? 2 : 1) : 0},
            .scene = scene, .law = patrol_progress_native_case(ctx, p),
            .ped = (uint8_t)i, .root = (uint8_t)n, .site = site, .assigned = (uint8_t)assigned,
            .faction = site_faction ? site_faction : faction, .confirmed=!!confirmed
        };
        /* 已核实的交火现场可连接两个帮派。各类标识分开比较，绝不按距离并案。 */
        for (j = 0; j < n; ++j) {
            const RadioCaseMember *other = &members[j];
            if (m->root == other->root || (m->person.incident != other->person.incident &&
                !(m->scene && m->scene == other->scene) &&
                !(m->site && m->site == other->site))) continue;
            int prev = m->root;
            m->root = other->root;
            for (int k = 0; k < n; ++k)
                if (members[k].root == prev) members[k].root = m->root;
        }
        ++n;
    }
    _Static_assert(PEO_RADIO_PERSON_CAP >= PEO_MAX_SCANNED_PEDS, "radio member capacity");
    _Static_assert(PEO_MAX_SCANNED_PEDS <= 256 && PEO_SCENE_CAP <= 255, "radio index capacity");
    if (!n) return;
    /* A native response can cover several distinct PEO scenes. Never let
     * that ID (even through a third person) merge confirmed case groups.
     * Only attach an ungrouped native suspect to an unambiguous response. */
    for (int i=0;i<n;++i) {
        RadioCaseMember *m=&members[i];
        if (m->confirmed || m->site || m->scene || m->law<0 || m->root!=i) continue;
        int root=-1,external=-1,ambiguous=0;
        for (int j=0;j<n;++j) {
            const RadioCaseMember *o=&members[j];
            if (i==j) continue;
            if (o->root==i) { ambiguous=1; break; }
            if (o->law!=m->law) continue;
            if (!o->confirmed && !o->site && !o->scene) {
                if (j<i) external=o->root;
            } else if (root<0) root=o->root;
            else if (root!=o->root) { ambiguous=1; break; }
        }
        if (!ambiguous && (root>=0 || external>=0)) m->root=(uint8_t)(root>=0?root:external);
    }
    /* Equal-priority arrivals stay below the current open case. Only a
     * matching incident in this fresh sample can keep the previous focus. */
    RadioCaseRank top[3];
    int kept = 0;
    for (int i = 0; i < n; ++i) {
        if (members[i].root != i) continue;
        ++out->groups;
        int assigned = 0;
        RadioCaseRank rank = {.age=UINT32_MAX, .root=i};
        PeoRadioPerson lead = {0};
        for (int j = 0; j < n; ++j) {
            if (members[j].root != i) continue;
            const PeoRadioPerson *p = &members[j].person;
            if (previous && p->incident==previous) rank.continuing=1;
            if (p->custody) ++rank.summary.held;
            else ++rank.summary.active;
            if (members[j].assigned > assigned) assigned = members[j].assigned;
            if ((p->reported_ms || p->crime) && ctx->now_ms - p->reported_ms < rank.age)
                rank.age = ctx->now_ms - p->reported_ms;
            if (radio_case_before(p, &lead, ctx->now_ms)) lead = *p;
        }
        rank.summary.key = lead.incident;
        if (!rank.summary.active) rank.continuing=0;
        rank.summary.crime = lead.crime;
        rank.slot = lead.slot;
        rank.score = assigned*4 + 2*!!rank.summary.active +
                     (rank.summary.active+rank.summary.held > 1);
        int pos = kept;
        while (pos && radio_case_priority(&rank,&top[pos-1])) {
            if (pos < 3) top[pos] = top[pos-1];
            --pos;
        }
        if (pos < 3) top[pos] = rank;
        if (kept < 3) ++kept;
    }
    out->assigned = top[0].score >= 4;
    out->key = top[0].summary.key;
    for (int i = 1; i < kept; ++i) out->other[out->other_count++] = top[i].summary;
    int mixed = 0, uncertain = 0;
    uint8_t side_a = 0, side_b = 0;
    for (int i = 0; i < n; ++i) {
        const RadioCaseMember *m = &members[i];
        if (m->root != top[0].root) {
            if (!m->person.custody) ++out->other_stars[m->person.stars-1];
            continue;
        }
        if (!m->faction) uncertain = 1;
        else if (!side_a) side_a = m->faction;
        else if (m->faction != side_a) {
            if (side_b && side_b != m->faction) uncertain = 1;
            side_b = m->faction;
        }
        if (m->scene) {
            if (out->scene && m->scene != out->scene) mixed = 1;
            out->scene = m->scene;
        }
        unsigned j = out->count++;
        while (j && radio_case_before(&m->person, &out->people[j-1], ctx->now_ms)) {
            out->people[j] = out->people[j-1];
            out->faction[j] = out->faction[j-1];
            --j;
        }
        out->people[j] = m->person;
        out->faction[j] = m->faction;
    }
    out->sides = side_b && !uncertain ? 2 : 0;
    if (mixed) out->scene = 0;
}
