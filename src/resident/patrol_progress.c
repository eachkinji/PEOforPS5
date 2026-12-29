/* 仅从可见快照和角色状态观察原生响应。设置过派警许可不代表车辆已经到场。 */
#include "patrol_progress.h"
#include "crime_evidence.h"
#include "crime_group.h"
#include "law_events.h"

#define PATROL_PROGRESS_TICK_MS 500U
#define PATROL_GRACE_MS 15000U
#define PATROL_OBSERVE_MS 30000U
#define PATROL_STALL_MS 6000U
#define PATROL_NEAR_SQ (85.f * 85.f)
#define PATROL_TRACK_SQ (150.f * 150.f)

typedef struct PatrolWindow {
    uint32_t last_progress, sent_at, logged_at;
    int seen_events, arrival_events, exit_events;
    uint8_t sent, waiting, logged;
} PatrolWindow;

typedef struct PatrolCase {
    PeoEntityRef ref;
    uint32_t slot, incident, sampled, group;
    int32_t law;
    uint8_t law_current;
    int ped, scene; /* 当前采样索引，跨帧只读身份和计时 */
    PatrolWindow window;
} PatrolCase;

typedef struct PatrolUnit {
    PeoEntityRef cop, target, car;
    uint32_t slot, incident, sampled, motion;
    PeoVec3 pos;
    float distance;
} PatrolUnit;

typedef struct PatrolStats {
    int members, nearby, assigned, first_seen, closing, arrived, dismounted, foot, engaged, stalled;
    int counted_driver, driver_closing;
} PatrolStats;

static struct {
    PeoEntityRef player;
    uint32_t now;
    int sampled, count;
    int active[PEO_MAX_SCANNED_PEDS];
    PatrolCase cases[PEO_MAX_SCANNED_PEDS];
    PatrolStats stats[PEO_MAX_SCANNED_PEDS];
    PatrolUnit units[PEO_MAX_SCANNED_PEDS];
} progress;

void patrol_progress_reset(void) {
    peo_memset(&progress, 0, sizeof(progress));
}

static int patrol_world(const PeoFrameCtx *ctx) {
    return ctx && ctx->player_valid && peo_ref_valid(ctx->player_ref) && !ctx->mission_suspended &&
           ctx->ped_count >= 0 && ctx->ped_count <= PEO_MAX_SCANNED_PEDS;
}

static int patrol_candidate(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return p && p->wanted_level && p->slot && peo_law_has_incident(p->incident_id) &&
           peo_law_eligible(p) && p->ptr != ctx->player_ptr &&
           !peo_ref_equal(p->ref, ctx->player_ref) && !peo_ref_equal(p->ref, ctx->partner_ref) &&
           !peo_law_case_closed(p->ref, p->incident_id) && peo_ped_snapshot_current(p);
}

static int patrol_matches(const PatrolCase *c, const PeoPedSnap *p) {
    return c->slot == p->slot && c->incident == p->incident_id && peo_ref_equal(c->ref, p->ref);
}

/* 短暂缺样不重置无进展后的阻断。池满时只回收本轮未使用的最旧记录。 */
static void patrol_track(const PeoFrameCtx *ctx, int ped) {
    const PeoPedSnap *p = &ctx->peds[ped];
    int index = -1;
    for (int i = 0; i < PEO_MAX_SCANNED_PEDS; ++i) {
        const PatrolCase *c = &progress.cases[i];
        if (c->slot == p->slot) {
            if (c->ped >= 0) return;
            index = i;
            break;
        }
        if (c->ped < 0 && (index < 0 || !c->slot ||
            (progress.cases[index].slot && ctx->now_ms - c->sampled > ctx->now_ms - progress.cases[index].sampled)))
            index = i;
    }
    if (index < 0) return;
    int32_t law = peo_law_get_wanted_incident(p->ref);
    PatrolCase *c = &progress.cases[index];
    if (!patrol_matches(c, p) || (law >= 0 && c->law >= 0 && c->law != law)) {
        *c = (PatrolCase){.ref=p->ref, .slot=p->slot, .incident=p->incident_id, .law=law,
                          .window={.last_progress=ctx->now_ms}};
    }
    c->law_current = law >= 0;
    if (c->law_current) c->law = law;
    c->sampled = ctx->now_ms;
    c->ped = ped;
    c->group = crime_group_scene(p);
    c->scene = index;
    progress.active[progress.count++] = index;
}

static int patrol_root(int i) {
    while (progress.cases[i].scene != i) i = progress.cases[i].scene;
    return i;
}

/* 共用原生编号（0 也有效）或同一个团伙现场只观察一轮。个人案号不合并。 */
static void patrol_scenes(void) {
    for (int i = 0; i < progress.count; ++i) {
        int root = progress.active[i];
        PatrolCase *a = &progress.cases[root];
        for (int j = 0; j < i; ++j) {
            int k = progress.active[j];
            PatrolCase *b = &progress.cases[k];
            if (a->incident != b->incident && !(a->law >= 0 && a->law == b->law) &&
                !(a->group && a->group == b->group)) continue;
            int r = patrol_root(k);
            if (r != root) {
                progress.cases[root].scene = r;
                root = r;
            }
        }
    }
    for (int i = 0; i < progress.count; ++i) {
        int index = progress.active[i];
        PatrolCase *c = &progress.cases[index];
        c->scene = patrol_root(index);
        PatrolStats *s = &progress.stats[c->scene];
        if (index == c->scene) *s = (PatrolStats){0};
    }
    for (int i = 0; i < progress.count; ++i) {
        PatrolCase *c = &progress.cases[progress.active[i]];
        ++progress.stats[c->scene].members;
        PatrolWindow *w = &progress.cases[c->scene].window;
        const PatrolWindow *other = &c->window;
        if (progress.now - other->last_progress < progress.now - w->last_progress)
            w->last_progress = other->last_progress;
        if (other->sent && (!w->sent || progress.now - other->sent_at < progress.now - w->sent_at)) {
            w->sent = 1;
            w->sent_at = other->sent_at;
        }
        w->waiting |= other->waiting;
    }
}

static PatrolUnit *patrol_unit(const PeoPedSnap *cop) {
    PatrolUnit *oldest = &progress.units[0];
    for (int i = 0; i < PEO_MAX_SCANNED_PEDS; ++i) {
        PatrolUnit *u = &progress.units[i];
        if (u->slot == cop->slot || !u->slot) return u;
        if (progress.now - u->sampled > progress.now - oldest->sampled) oldest = u;
    }
    return oldest;
}

/* 每辆车只认实际驾驶员，乘客不重复计数。下车后按警员而非原车计数。 */
static int patrol_driver(const PeoPedSnap *cop, PeoEntityRef *vehicle) {
    if (!cop->in_vehicle) return !peo_ped_is_in_any_vehicle(cop->ref);
    if (!peo_ped_is_in_any_vehicle(cop->ref)) return 0;
    *vehicle = peo_ped_get_vehicle(cop->ref);
    return peo_ref_valid(*vehicle) && peo_ent_exists(*vehicle) && !peo_ent_is_dead(*vehicle) &&
           peo_ref_equal(peo_veh_ped_in_seat(*vehicle, -1), cop->ref) &&
           peo_veh_is_police_ptr(peo_resolve_entity_ref(vehicle), *vehicle) &&
           peo_ref_equal(peo_ped_get_vehicle(cop->ref), *vehicle);
}

static void patrol_measure(const PeoPedSnap *cop, PeoEntityRef car, const PatrolCase *c,
                           PeoVec3 target, int fighting) {
    PatrolStats *s = &progress.stats[c->scene];
    PatrolUnit *u = patrol_unit(cop);
    float d = peo_sqrtf(peo_dist_sq(cop->pos, target));
    int same = u->slot == cop->slot && peo_ref_equal(u->cop, cop->ref) &&
               peo_ref_equal(u->target, c->ref) && u->incident == c->incident;
    int continuous = same && progress.now - u->sampled <= 3U * PATROL_PROGRESS_TICK_MS;
    int mounted = peo_ref_valid(car);
    int changed = !same || !peo_ref_equal(u->car, car);
    uint32_t motion = changed ? progress.now : u->motion;
    if (mounted) {
        ++s->assigned;
        if (changed) ++s->first_seen;
    } else {
        ++s->foot;
        if (continuous && peo_ref_valid(u->car)) ++s->dismounted;
    }
    if (fighting) ++s->engaged;
    /* 已知单位须自身驶近并越过边界才算到场。嫌犯走向停着的车、
     * 短暂漏采后原车再次出现，都不能解除待确认状态。 */
    int closing = continuous && !changed && peo_dist_sq(cop->pos, u->pos) >= 1.f &&
        peo_dist_sq(u->pos, target) > (d + 0.5f) * (d + 0.5f) && u->distance >= d + 0.5f;
    if (d <= 25.f && (!same || (closing && u->distance > 25.f))) ++s->arrived;
    if (closing) {
        ++s->closing;
        if (mounted) s->driver_closing = 1;
        motion = progress.now;
    }
    if (!fighting && progress.now - motion >= PATROL_STALL_MS) ++s->stalled;
    *u = (PatrolUnit){cop->ref, c->ref, car, cop->slot, c->incident, progress.now, motion, cop->pos, d};
}

static void patrol_officer(const PeoFrameCtx *ctx, int index, unsigned *combat_budget) {
    const PeoPedSnap *cop = &ctx->peds[index];
    if (!cop->is_cop || !cop->slot || cop->is_dead) return;
    int close = 0;
    for (int j = 0; j < progress.count && !close; ++j) {
        const PatrolCase *c = &progress.cases[progress.active[j]];
        close = peo_dist_sq(cop->pos, ctx->peds[c->ped].pos) <= PATROL_TRACK_SQ;
    }
    PeoEntityRef car = {0};
    if (!close || !crime_evidence_officer(ctx, cop) || !patrol_driver(cop, &car)) return;
    int busy = peo_ped_is_in_combat(cop->ref);
    const PatrolCase *best = NULL;
    float nearest = PATROL_TRACK_SQ;
    for (int j = 0; j < progress.count; ++j) {
        const PatrolCase *c = &progress.cases[progress.active[j]];
        const PeoPedSnap *p = &ctx->peds[c->ped];
        float d2 = peo_dist_sq(cop->pos, p->pos);
        PatrolStats *s = &progress.stats[c->scene];
        if (cop->in_vehicle && d2 <= PATROL_NEAR_SQ && s->counted_driver != index + 1) {
            ++s->nearby;
            s->counted_driver = index + 1;
        }
        if (!(d2 <= nearest) || (peo_law_has_incident(cop->incident_id) &&
            cop->incident_id != c->incident)) continue;
        if (busy) {
            if (best || !*combat_budget || !peo_ped_snapshot_current(p)) continue;
            --*combat_budget;
            if (!peo_ped_in_combat_with(cop->ref, p->ref)) continue;
        } else if (cop->incident_id != c->incident) continue;
        nearest = d2;
        best = c;
    }
    if (best) patrol_measure(cop, car, best, ctx->peds[best->ped].pos, busy);
}

static void patrol_finish(const PeoConfig *cfg, PatrolCase *c) {
    PatrolWindow *w = &c->window;
    const PatrolStats *s = &progress.stats[c->scene];
    /* An assigned car may chase a faster driver for several blocks without
     * ever crossing the 25 m arrival radius. Its own verified approach is
     * a response too. Keep both timers and the no-response retry guard. */
    if (s->closing || s->arrived || s->dismounted || s->engaged) w->last_progress = progress.now;
    if (s->driver_closing || s->arrived || s->dismounted || s->engaged) w->waiting = 0;
    if (!cfg->debug_log) return;
    /* 保存两次日志之间的瞬时事件。车数、步警和交火仍用本轮快照。 */
    w->seen_events += s->first_seen;
    w->arrival_events += s->arrived;
    w->exit_events += s->dismounted;
    uint32_t interval = w->seen_events || w->arrival_events || w->exit_events ? 1500U : 10000U;
    if (w->logged && progress.now - w->logged_at < interval) return;
    w->logged = 1;
    w->logged_at = progress.now;
    peo_logf("[Patrol] slot=0x%X id=0x%X law=%d n=%d near=%d cars=%d firstSeen=%d closing=%d arrived=%d "
             "exited=%d foot=%d combat=%d stalled=%d quiet=%u pending=%u t=%u",
             c->slot, c->incident, c->law, s->members, s->nearby, s->assigned, w->seen_events,
             s->closing, w->arrival_events, w->exit_events, s->foot, s->engaged, s->stalled,
             progress.now - w->last_progress, (unsigned)w->waiting, progress.now);
    w->seen_events = w->arrival_events = w->exit_events = 0;
}

void patrol_progress_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!cfg || !patrol_world(ctx)) {
        if (progress.sampled) patrol_progress_reset();
        return;
    }
    if (!peo_ref_equal(progress.player, ctx->player_ref)) {
        patrol_progress_reset();
        progress.player = ctx->player_ref;
    }
    if (progress.sampled && ctx->now_ms - progress.now < PATROL_PROGRESS_TICK_MS) return;
    progress.sampled = 1;
    progress.now = ctx->now_ms;
    progress.count = 0;
    for (int i = 0; i < PEO_MAX_SCANNED_PEDS; ++i) progress.cases[i].ped = -1;
    for (int i = 0; i < ctx->ped_count; ++i) {
        if (patrol_candidate(ctx, &ctx->peds[i])) patrol_track(ctx, i);
    }
    if (!progress.count) return;
    patrol_scenes();
    unsigned budget = 32;
    for (int i = 0; i < ctx->ped_count; ++i) patrol_officer(ctx, i, &budget);
    for (int i = 0; i < progress.count; ++i) {
        int index = progress.active[i];
        PatrolCase *c = &progress.cases[index];
        if (index == c->scene) patrol_finish(cfg, c);
    }
    for (int i = 0; i < progress.count; ++i) {
        PatrolCase *c = &progress.cases[progress.active[i]];
        c->window = progress.cases[c->scene].window;
    }
}

static PatrolCase *patrol_sample(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (!patrol_world(ctx) || !peo_ref_equal(ctx->player_ref, progress.player) ||
        !progress.sampled || ctx->now_ms - progress.now > PATROL_PROGRESS_TICK_MS || !p) return NULL;
    for (int i = 0; i < progress.count; ++i) {
        PatrolCase *c = &progress.cases[progress.active[i]];
        if (c->sampled == progress.now && patrol_matches(c, p)) return c;
    }
    return NULL;
}

int32_t patrol_progress_native_case(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    const PatrolCase *c = patrol_sample(ctx, p);
    return c && c->law_current && p->wanted_level ? c->law : -1;
}

static PatrolCase *patrol_record(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    PatrolCase *c = patrol_sample(ctx, p);
    return c && patrol_candidate(ctx, p) ? c : NULL;
}

int patrol_progress_allow(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    const PatrolCase *c = patrol_record(ctx, p);
    if (!c || ctx->player_wanted_level) return 0;
    const PatrolWindow *w = &c->window;
    return !w->waiting && ctx->now_ms - w->last_progress >= PATROL_GRACE_MS &&
           (!w->sent || ctx->now_ms - w->sent_at >= PATROL_OBSERVE_MS);
}

void patrol_progress_requested(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    const PatrolCase *c = patrol_record(ctx, p);
    /* 手动呼援可先于本轮追捕。新案尚未采样或上次采样已过期时补采一次，
     * 只记录已成功的请求，不经过自动补援的 15 秒准入判断。 */
    if (!c && patrol_world(ctx) && patrol_candidate(ctx, p)) {
        PeoControlPage *ctrl = peo_ctrl();
        if (!ctrl) return;
        progress.sampled = 0;
        patrol_progress_tick(ctx, &ctrl->cfg);
        c = patrol_record(ctx, p);
    }
    if (!c) return;
    for (int i = 0; i < progress.count; ++i) {
        PatrolCase *peer = &progress.cases[progress.active[i]];
        if (peer->scene == c->scene) {
            peer->window.sent_at = ctx->now_ms;
            peer->window.waiting = peer->window.sent = 1;
        }
    }
}
