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

#define RADIO_CLOSE_HOLD_MS 2800U
#define RADIO_SEEN_HOLD_MS  15000U

typedef struct RadioCaseMember {
    PeoRadioPerson person;
    uint32_t scene, dead_ms;
    int32_t law;
    uint8_t ped, root, site, assigned, faction, confirmed;
} RadioCaseMember;

typedef struct RadioTrackedMember {
    PeoEntityRef ref;
    const void *ptr;
    PeoRadioPerson person;
    uint32_t scene, seen_ms, dead_ms;
    int32_t law;
    uint8_t site, assigned, faction, confirmed, dead_set, live;
} RadioTrackedMember;

typedef struct RadioCaseRank {
    PeoRadioSummary summary;
    uint32_t age, slot;
    int score, root, continuing, shown_assigned;
} RadioCaseRank;

static struct {
    PeoEntityRef player;
    RadioTrackedMember items[PEO_RADIO_PERSON_CAP];
    int count;
} g_radio_track;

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

static void radio_track_remove(int idx) {
    if (idx < 0 || idx >= g_radio_track.count) return;
    g_radio_track.items[idx] = g_radio_track.items[--g_radio_track.count];
}

static void radio_case_union(RadioCaseMember *members, int count, RadioCaseMember *m) {
    /* 已核实的交火现场可连接两个帮派。各类标识分开比较，绝不按距离并案。 */
    for (int j = 0; j < count; ++j) {
        const RadioCaseMember *other = &members[j];
        if (m->root == other->root || (m->person.incident != other->person.incident &&
            !(m->scene && m->scene == other->scene) &&
            !(m->site && m->site == other->site))) continue;
        int prev = m->root;
        m->root = other->root;
        for (int k = 0; k <= count; ++k)
            if (members[k].root == prev) members[k].root = m->root;
    }
}

static void radio_case_snapshot(const PeoFrameCtx *ctx, PeoRadioCase *out,uint32_t previous) {
    /* 每次仅访问本帧填入的前 n 项，不缓存上帧的在逃人员。 */
    static RadioCaseMember members[PEO_MAX_SCANNED_PEDS];
    int n = 0;
    if (!out) return;
    *out = (PeoRadioCase){0};
    if (!ctx || !ctx->player_valid || !peo_ref_valid(ctx->player_ref) || ctx->mission_suspended ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        g_radio_track.count = 0;
        g_radio_track.player = (PeoEntityRef){0};
        return;
    }
    if (ctx->duty_handoff && peo_ref_valid(g_radio_track.player))
        g_radio_track.player = ctx->player_ref;
    if (!peo_ref_equal(g_radio_track.player, ctx->player_ref)) {
        g_radio_track.count = 0;
        g_radio_track.player = ctx->player_ref;
    }
    /* The player's own wanted level is only a mode signal. Never count the
     * player among NPC stars or attach an unrelated NPC incident to it. */
    if (ctx->player_wanted_level) {
        g_radio_track.count = 0;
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
    for (int k = 0; k < g_radio_track.count; ++k) g_radio_track.items[k].live = 0;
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
                .in_vehicle = c.visible && !c.custody ? (p->in_vehicle ? 2 : 1) : 0, .killed = 0},
            .scene = scene, .law = patrol_progress_native_case(ctx, p),
            .ped = (uint8_t)i, .root = (uint8_t)n, .site = site, .assigned = (uint8_t)assigned,
            .faction = site_faction ? site_faction : faction, .confirmed=!!confirmed
        };
        radio_case_union(members, n, m);
        ++n;

        int tk = -1;
        for (int k = 0; k < g_radio_track.count; ++k) {
            if (g_radio_track.items[k].person.slot == p->slot ||
                peo_ref_equal(g_radio_track.items[k].ref, p->ref)) {
                tk = k;
                break;
            }
        }
        if (tk < 0) {
            if (g_radio_track.count < PEO_RADIO_PERSON_CAP) {
                tk = g_radio_track.count++;
            } else {
                tk = 0;
                for (int k = 1; k < g_radio_track.count; ++k)
                    if (ctx->now_ms - g_radio_track.items[k].seen_ms >
                        ctx->now_ms - g_radio_track.items[tk].seen_ms) tk = k;
            }
        }
        g_radio_track.items[tk] = (RadioTrackedMember){
            .ref = p->ref, .ptr = p->ptr, .person = m->person, .scene = m->scene,
            .seen_ms = ctx->now_ms, .dead_ms = 0, .law = m->law, .site = m->site,
            .assigned = m->assigned, .faction = m->faction, .confirmed = m->confirmed,
            .dead_set = 0, .live = 1
        };
    }

    /* 核对曾入册的嫌犯是否被击毙：仅对同一实体确认死亡后保留击毙状态；存活消星或换代立即移除。 */
    for (int k = 0; k < g_radio_track.count; ) {
        if (g_radio_track.items[k].live) { ++k; continue; }
        RadioTrackedMember *t = &g_radio_track.items[k];
        const PeoPedSnap *found = NULL;
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            if (p->slot == t->person.slot || peo_ref_equal(p->ref, t->ref)) {
                found = p;
                break;
            }
        }
        if (found) {
            int same = found->slot == t->person.slot && found->ptr == t->ptr &&
                       peo_ref_equal(found->ref, t->ref) && !found->is_player &&
                       !found->is_partner && !found->is_cop && found->ptr != ctx->player_ptr;
            if (!same || !found->is_dead) {
                radio_track_remove(k);
                continue;
            }
            t->person.killed = 1;
            t->person.custody = 0;
            t->person.visible = 0;
            t->person.in_vehicle = 0;
            if (!t->dead_set) {
                t->dead_ms = ctx->now_ms;
                t->dead_set = 1;
            }
            t->seen_ms = ctx->now_ms;
            ++k;
        } else if (!t->person.killed && ctx->now_ms - t->seen_ms > RADIO_SEEN_HOLD_MS) {
            radio_track_remove(k);
        } else {
            ++k;
        }
    }

    int track_member[PEO_RADIO_PERSON_CAP];
    for (int k = 0; k < g_radio_track.count; ++k) {
        track_member[k] = -1;
        const RadioTrackedMember *t = &g_radio_track.items[k];
        if (!t->person.killed || n >= PEO_MAX_SCANNED_PEDS) continue;
        int dup = 0;
        for (int j = 0; j < n; ++j)
            if (members[j].person.slot == t->person.slot) { dup = 1; break; }
        if (dup) continue;
        RadioCaseMember *m = &members[n];
        *m = (RadioCaseMember){
            .person = t->person, .scene = t->scene, .dead_ms = t->dead_ms, .law = -1,
            .ped = 0, .root = (uint8_t)n, .site = t->site,
            .assigned = ctx->player_on_duty ? t->assigned : 0,
            .faction = t->faction, .confirmed = t->confirmed
        };
        radio_case_union(members, n, m);
        track_member[k] = n++;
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

    uint8_t valid_root[PEO_MAX_SCANNED_PEDS] = {0};
    for (int i = 0; i < n; ++i) {
        if (members[i].root != i) continue;
        int has_living = 0, matches_prev = 0;
        uint32_t latest_dead = 0;
        int any_dead = 0;
        for (int j = 0; j < n; ++j) {
            if (members[j].root != i) continue;
            const PeoRadioPerson *p = &members[j].person;
            if (!p->killed) has_living = 1;
            else if (!any_dead || ctx->now_ms - members[j].dead_ms < ctx->now_ms - latest_dead) {
                latest_dead = members[j].dead_ms;
                any_dead = 1;
            }
            if (previous && p->incident == previous) matches_prev = 1;
        }
        if (has_living || (matches_prev && any_dead && ctx->now_ms - latest_dead <= RADIO_CLOSE_HOLD_MS))
            valid_root[i] = 1;
    }
    /* 已无存活同伙且不再处于当前主卡结案过渡期的击毙记录立即回收。 */
    for (int k = g_radio_track.count - 1; k >= 0; --k) {
        if (!g_radio_track.items[k].person.killed) continue;
        int mi = track_member[k];
        if (mi < 0 || !valid_root[members[mi].root]) radio_track_remove(k);
    }

    /* Equal-priority arrivals stay below the current open case. Only a
     * matching incident in this fresh sample can keep the previous focus. */
    RadioCaseRank top[3];
    int kept = 0;
    for (int i = 0; i < n; ++i) {
        if (members[i].root != i || !valid_root[i]) continue;
        ++out->groups;
        int assigned = 0, has_living = 0;
        RadioCaseRank rank = {.age=UINT32_MAX, .root=i};
        PeoRadioPerson lead = {0};
        for (int j = 0; j < n; ++j) {
            if (members[j].root != i) continue;
            const PeoRadioPerson *p = &members[j].person;
            if (previous && p->incident==previous) rank.continuing=1;
            if (p->killed) ++rank.summary.killed;
            else if (p->custody) { ++rank.summary.held; has_living = 1; }
            else { ++rank.summary.active; has_living = 1; }
            if (members[j].assigned > assigned) assigned = members[j].assigned;
            if ((p->reported_ms || p->crime) && ctx->now_ms - p->reported_ms < rank.age)
                rank.age = ctx->now_ms - p->reported_ms;
            if (radio_case_before(p, &lead, ctx->now_ms)) lead = *p;
        }
        rank.summary.key = lead.incident;
        if (!rank.summary.active) rank.continuing=0;
        rank.summary.crime = lead.crime;
        rank.slot = lead.slot;
        rank.shown_assigned = assigned;
        int rank_assigned = has_living ? assigned : 0;
        unsigned total_members = rank.summary.active + rank.summary.held + rank.summary.killed;
        rank.score = rank_assigned*4 + 2*!!rank.summary.active + (total_members > 1);
        int pos = kept;
        while (pos && radio_case_priority(&rank,&top[pos-1])) {
            if (pos < 3) top[pos] = top[pos-1];
            --pos;
        }
        if (pos < 3) top[pos] = rank;
        if (kept < 3) ++kept;
    }
    if (!kept) return;
    out->assigned = top[0].shown_assigned >= 1;
    out->key = top[0].summary.key;
    for (int i = 1; i < kept; ++i) out->other[out->other_count++] = top[i].summary;
    int mixed = 0, uncertain = 0;
    uint8_t side_a = 0, side_b = 0;
    for (int i = 0; i < n; ++i) {
        const RadioCaseMember *m = &members[i];
        if (!valid_root[m->root]) continue;
        if (m->root != top[0].root) {
            if (!m->person.custody && !m->person.killed) ++out->other_stars[m->person.stars-1];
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
