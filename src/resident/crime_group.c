/* 只在已核验的同帮派成员之间，从有星的独立案件向外关联一层。 */
#include "crime_group.h"
#include "crime_reports.h"
#include "gang_models.h"
#include "mod_gang_hit.h"

#define GROUP_PERIOD_MS 250U
#define GROUP_SPLIT_MS 5000U
_Static_assert(PEO_MAX_SCANNED_PEDS <= 256, "group snapshot index overflow");

typedef struct GroupIdentity {
    PeoEntityRef ref;
    const void *actor; /* 仅比较身份，不解引用缓存地址 */
    uint32_t slot, incident;
} GroupIdentity;

typedef struct GroupMember {
    GroupIdentity id;
    uint32_t scene, previous, far_since;
    uint8_t index, faction, stars, independent, leader, far, increased, peak, pending, sent;
} GroupMember;

typedef struct GroupExit {
    GroupIdentity id;
    uint32_t scene;
} GroupExit;

typedef struct GroupWatch {
    GroupIdentity id;
    uint8_t stars, independent, index;
} GroupWatch;

/* 按人保留上一轮的场次和补星回执，不保存叠加至今的历史最高星。 */
static struct {
    PeoEntityRef player;
    uint32_t scanned_ms, raised_ms;
    float radius;
    int count, watched;
    unsigned bank, offer_cursor, raise_cursor, leave_cursor;
    uint8_t scanned, raised;
    GroupWatch watch[PEO_MAX_SCANNED_PEDS];
    GroupMember members[2][PEO_MAX_SCANNED_PEDS];
    GroupExit left[PEO_MAX_SCANNED_PEDS];
} g_group;

/* 现场号还用于首报去重。开关重置后不能复用刚结束的场号。 */
static uint32_t scene_serial;

void crime_group_reset(void) {
    peo_memset(&g_group, 0, sizeof(g_group));
}

static int group_original(const GroupIdentity *id, const PeoPedSnap *p) {
    return p->slot == id->slot && p->ptr == id->actor && peo_ref_equal(id->ref, p->ref);
}

/* 每轮每名候选最多查一次模型，仅在有实际案号或靠近独立案源时调用。
 * 登记身份失效时不能改用模型兜底。模型查询之后由 group_actor_ready 再核身。 */
static int group_faction(const PeoPedSnap *p) {
    if (!peo_ped_snapshot_current(p)) return 0;
    int known = mod_gang_hit_known_faction(p);
    if (known) return peo_gang_faction_id(known);
    return gang_model_faction(peo_ent_model(p->ref));
}

static int group_still_matches(const PeoPedSnap *p, uint8_t faction) {
    int known = mod_gang_hit_known_faction(p);
    return !known || known == faction;
}

/* 每人每次警力采样只查询一次。旧场号不得跟随同一人换到另一案。 */
uint32_t crime_group_radio(const PeoPedSnap *p, uint8_t *faction) {
    if (faction) *faction = 0;
    if (!p || !p->wanted_level || !g_group.count) return 0;
    for (int i = 0; i < g_group.count; ++i) {
        const GroupMember *m = &g_group.members[g_group.bank][i];
        if (m->id.incident == p->incident_id && group_original(&m->id, p) &&
            group_still_matches(p, m->faction)) {
            if (faction) *faction = (uint8_t)peo_gang_faction_id(m->faction);
            return m->scene;
        }
    }
    return 0;
}

uint32_t crime_group_scene(const PeoPedSnap *p) { return crime_group_radio(p, NULL); }

static int group_candidate(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return p->slot && p->ptr && p->ptr != ctx->player_ptr &&
           !peo_ref_equal(p->ref, ctx->player_ref) && !peo_ref_equal(p->ref, ctx->partner_ref) &&
           peo_law_eligible(p) && !peo_law_case_closed(p->ref, p->incident_id);
}

/* 索引只在本帧使用。新案、升星、换人和实际犯罪使共犯转为独立源时提前刷新。 */
static int group_due(const PeoFrameCtx *ctx, float radius) {
    int periodic = !g_group.scanned || ctx->now_ms - g_group.scanned_ms >= GROUP_PERIOD_MS;
    int due = periodic || radius != g_group.radius;
    int n = 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->wanted_level || p->wanted_level > 5 || !peo_law_has_incident(p->incident_id) ||
            !group_candidate(ctx, p))
            continue;
        GroupWatch *w = &g_group.watch[n++];
        int independent = !peo_law_is_accomplice(p);
        if (!group_original(&w->id, p) || w->id.incident != p->incident_id ||
            w->stars != p->wanted_level || w->independent != independent) due = 1;
        *w = (GroupWatch){{p->ref, p->ptr, p->slot, p->incident_id},
                          p->wanted_level, (uint8_t)independent, (uint8_t)i};
    }
    if (g_group.watched != n) due = 1;
    g_group.watched = n;
    if (!due) return 0;
    g_group.scanned = 1;
    if (periodic) g_group.scanned_ms = ctx->now_ms;
    g_group.radius = radius;
    return 1;
}

static int group_actor_ready(const PeoPedSnap *p) {
    return peo_ped_snapshot_current(p) && !peo_ent_is_dead(p->ref) && peo_ped_is_human(p->ref) &&
           !peo_ped_is_cop_fast(p->ptr, p->ref) && !peo_ped_is_fatally_injured(p->ref);
}

static int group_live_case(const PeoPedSnap *p, uint8_t faction) {
    if (!group_still_matches(p, faction) || !peo_ped_snapshot_current(p) || peo_ped_is_cuffed(p->ref) ||
        peo_ped_is_being_arrested(p->ref)) return 0;
    void *law = peo_get_c4a(p->slot);
    return peo_c4a_owned_by(law, p->ptr) && peo_c4a_get_incident_id(law) == p->incident_id &&
           peo_c4a_get_wanted_level(law) == p->wanted_level;
}

static int group_collect(const PeoFrameCtx *ctx, GroupMember *next) {
    GroupMember *old = g_group.members[g_group.bank];
    int n = 0;
    for (int i = 0; i < g_group.watched; ++i) {
        const GroupWatch *w = &g_group.watch[i];
        const PeoPedSnap *p = &ctx->peds[w->index];
        uint8_t faction = (uint8_t)group_faction(p);
        if (!faction || !group_actor_ready(p) || peo_ped_incapacitated(ctx, p->ref) ||
            !group_live_case(p, faction)) continue;
        GroupMember m = {.id=w->id, .index=w->index, .faction=faction, .stars=w->stars,
                         .independent=w->independent};
        for (int j = 0; j < g_group.count; ++j) {
            const GroupMember *prior = &old[j];
            if (prior->faction != faction || !group_original(&prior->id, p) ||
                prior->id.incident != p->incident_id) continue;
            m.previous = prior->scene;
            m.leader = prior->leader;
            m.far = prior->far;
            m.far_since = prior->far_since;
            m.increased = m.stars > prior->stars && m.stars > prior->sent;
            m.sent = m.stars >= prior->sent ? 0 : prior->sent;
            m.pending = prior->pending;
            break;
        }
        /* 优先保留上一轮仍在的独立源，角色扫描顺序变化不应反复换场。 */
        int k = n++;
        while (k && (next[k-1].independent < m.independent ||
               (next[k-1].independent == m.independent && next[k-1].leader < m.leader))) {
            next[k] = next[k-1];
            --k;
        }
        next[k] = m;
    }
    return n;
}

static int group_scene_exists(const GroupMember *members, int n, uint32_t scene) {
    for (int i = 0; i < n; ++i)
        if (members[i].scene == scene) return 1;
    return 0;
}

/* 按现场聚合。旧同伙短暂散开仍属原场，超过 1.5 倍半径连续 5 秒才拆场。 */
static void group_partition(const PeoFrameCtx *ctx, GroupMember *members, int count, float radius2) {
    uint8_t anchors[PEO_MAX_SCANNED_PEDS];
    for (int i = 0; i < count; ++i) {
        GroupMember *root = &members[i];
        if (root->scene) continue;
        uint32_t scene = root->previous;
        if (!scene || group_scene_exists(members, i, scene)) {
            if (++scene_serial == 0) ++scene_serial;
            scene = scene_serial;
        }
        root->scene = scene;
        root->leader = 1;
        root->far = 0;
        /* 同场可能有多个独立案源。共犯只作为终点，不能串联两端的人。 */
        anchors[0] = (uint8_t)i;
        int sources = 1;
        for (int a = 0; a < sources; ++a) {
            const GroupMember *source = &members[anchors[a]];
            for (int j = i + 1; j < count; ++j) {
                GroupMember *m = &members[j];
                if (m->scene || m->faction != source->faction) continue;
                float d2 = peo_dist_sq(ctx->peds[source->index].pos, ctx->peds[m->index].pos);
                if (!(d2 <= radius2)) {
                    if (m->previous != scene) continue;
                    if (!(d2 <= 2.25f * radius2)) {
                        if (!m->far) m->far_since = ctx->now_ms;
                        m->far = 1;
                        continue;
                    }
                }
                m->scene = scene;
                m->leader = m->far = 0;
                if (m->independent) anchors[sources++] = (uint8_t)j;
            }
        }
        int changed = 0;
        uint8_t peak = 0;
        for (int j = i; j < count; ++j) {
            GroupMember *m = &members[j];
            if (!m->scene && m->previous == scene && m->far &&
                ctx->now_ms - m->far_since < GROUP_SPLIT_MS) {
                m->scene = scene;
                m->leader = 0;
            }
            if (m->scene != scene) continue;
            /* 同一批人仅因拆场换号，不视为新入伙。 */
            changed |= m->increased || !m->previous || m->previous != root->previous;
            if (m->stars > peak) peak = m->stars;
        }
        for (int j = i; j < count; ++j) {
            GroupMember *m = &members[j];
            if (m->scene != scene) continue;
            m->peak = peak;
            if (!changed && m->previous != scene) m->pending = 0;
            else if (changed || m->pending > peak) m->pending = peak;
            if (m->stars >= m->pending || m->sent >= m->pending) m->pending = 0;
        }
    }
}

/* 刚结案者不能被仍在附近的同一场次立刻重新立案。 */
static void group_retire(const GroupMember *next, int n) {
    for (int i = 0; i < g_group.count; ++i) {
        const GroupMember *prior = &g_group.members[g_group.bank][i];
        int j = 0;
        while (j < n && !peo_ref_equal(next[j].id.ref, prior->id.ref)) ++j;
        if (j < n || !group_scene_exists(next, n, prior->scene)) continue;
        g_group.left[g_group.leave_cursor++ % PEO_MAX_SCANNED_PEDS] = (GroupExit){prior->id, prior->scene};
    }
}

static int group_left(const PeoPedSnap *p, uint32_t scene) {
    for (int i = 0; i < PEO_MAX_SCANNED_PEDS; ++i)
        if (g_group.left[i].scene == scene && group_original(&g_group.left[i].id, p)) return 1;
    return 0;
}

/* 关联线索只活一帧。轮询且提交前复核，直击优先；被限频者下一轮重新判距离和身份。 */
static void group_offer(const PeoFrameCtx *ctx, const PeoConfig *cfg, const GroupMember *members,
                        float radius2) {
    if (!g_group.count || !members[0].independent || peo_law_submit_busy(ctx)) return;
    for (int k = 0; k < ctx->ped_count; ++k) {
        int i = (int)((g_group.offer_cursor + (unsigned)k) % (unsigned)ctx->ped_count);
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->wanted_level || peo_law_has_incident(p->incident_id) || !group_candidate(ctx, p)) continue;
        const GroupMember *best = NULL;
        float nearest = radius2;
        int faction = 0;
        for (int j = 0; j < g_group.count && members[j].independent; ++j) {
            const GroupMember *m = &members[j];
            float d2 = peo_dist_sq(p->pos, ctx->peds[m->index].pos);
            if (!(d2 <= nearest)) continue;
            if (!faction) {
                faction = group_faction(p);
                if (!faction) break;
            }
            if (m->faction != faction || group_left(p, m->scene)) continue;
            best = m;
            nearest = d2;
        }
        if (!best || peo_law_report_pending(p->ref) || crime_reports_direct_pending(p) ||
            !group_actor_ready(p) || peo_ped_incapacitated(ctx, p->ref) || peo_ped_is_cuffed(p->ref) ||
            peo_ped_is_being_arrested(p->ref) || !peo_ped_snapshot_current(p)) continue;
        const PeoPedSnap *origin = &ctx->peds[best->index];
        PeoDutyCase fact;
        int known = peo_law_duty_case(origin, &fact);
        if (!group_live_case(origin, best->faction) || (!known && peo_law_case_owned(origin->ref, origin->incident_id)))
            continue;
        CrimeReport r = {.source=CR_ACCOMPLICE, .group_scene=best->scene,
                         .stars=best->peak, .nonlethal=best->peak == 1,
                         .crime=known && fact.crime ? fact.crime :
                                best->peak == 1 ? PEO_CRIME_ASSAULT_MELEE : PEO_CRIME_ASSAULT_ARMED,
                         .scene=known ? fact.last_seen : origin->pos, .seen_ms=ctx->now_ms};
        if (!crime_reports_offer(ctx, cfg, p, r, NULL).deferred) continue;
        g_group.offer_cursor = (unsigned)i + 1;
        return;
    }
}

void crime_group_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!ctx || !cfg || !cfg->ai_enabled || !cfg->crime_report_gang_members || !(cfg->crime_group_radius > 0.f) ||
        !ctx->player_valid || !peo_ref_valid(ctx->player_ref) || ctx->mission_suspended ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        if (g_group.scanned) crime_group_reset();
        return;
    }
    if (ctx->duty_handoff && peo_ref_valid(g_group.player)) g_group.player = ctx->player_ref;
    if (!peo_ref_equal(ctx->player_ref, g_group.player)) {
        crime_group_reset();
        g_group.player = ctx->player_ref;
    }
    if (!group_due(ctx, cfg->crime_group_radius)) return;
    if (!g_group.watched) {
        g_group.count = 0;
        return;
    }
    GroupMember *next = g_group.members[1 - g_group.bank];
    int n = group_collect(ctx, next);
    float radius2 = cfg->crime_group_radius * cfg->crime_group_radius;
    group_partition(ctx, next, n, radius2);
    group_retire(next, n);
    g_group.bank = 1 - g_group.bank;
    g_group.count = n;
    /* 每轮最多一次补差。自然降星、换案或原生回写不能反复触发补星。 */
    if (!g_group.raised || ctx->now_ms - g_group.raised_ms >= GROUP_PERIOD_MS) {
        for (int j = 0; j < n; ++j) {
            unsigned i = (g_group.raise_cursor + (unsigned)j) % (unsigned)n;
            GroupMember *m = &next[i];
            if (!m->pending) continue;
            g_group.raise_cursor = i + 1;
            const PeoPedSnap *p = &ctx->peds[m->index];
            if (!group_live_case(p, m->faction) || !peo_law_escalate_group(ctx, p, m->pending)) continue;
            m->sent = m->pending;
            m->pending = 0;
            g_group.raised = 1;
            g_group.raised_ms = ctx->now_ms;
            return;
        }
    }
    group_offer(ctx, cfg, next, radius2);
}
