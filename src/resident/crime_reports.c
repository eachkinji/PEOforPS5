#include "crime_reports.h"

/* 每个人只占一个 FIFO 位置。不同开关独立撤销，保留同人其它仍有效的目击。 */
enum ReportLane { DIRECT, PLAYER_MELEE, IMPACT, ASSAULT, CROSSFIRE, REPORT_LANES };
typedef struct ReportActor {
    PeoEntityRef ref;
    void *identity; /* 跨帧只比较地址，绝不解引用 */
    uint32_t slot;
} ReportActor;
typedef struct PendingReport {
    ReportActor actor;
    CrimeReport evidence[REPORT_LANES];
    uint32_t checked_ms;
    uint8_t intake_wait;
} PendingReport;

static PendingReport pending[CRIME_REPORT_CAPACITY];
static int pending_count, collecting;
static uint32_t last_full_ms;
static int full_logged;
/* 关联人不挤占取证队列。首报限频每次最多容纳一人，下一帧由现场重新核对。 */
static ReportActor associate;
static CrimeReport association;
static PeoEntityRef pending_player;
/* 即使准备组件时失败，也禁止另一入口对同一对象在本帧重入。 */
static PeoEntityRef attempted[PEO_MAX_SCANNED_PEDS];
static int attempt_count;
/* 只对确实提交失败的持续事实限频。新枪击、袭警、路人证词不继承此退避。 */
typedef struct RejectedReport {
    ReportActor actor;
    CrimeSource source;
    uint32_t ms, delay;
} RejectedReport;
static RejectedReport rejected[2 * CRIME_REPORT_CAPACITY];
static unsigned reject_cursor;

/* 同一份关联证据只能在 LAW 实际受理后消费一次。
 * 本人犯罪、另一场次或同槽换人都可以独立报案。 */
typedef struct GroupReceipt {
    ReportActor actor;
    uint32_t scene;
} GroupReceipt;
static GroupReceipt submitted[PEO_MAX_SCANNED_PEDS];
static unsigned receipt_cursor;

static int same_report_actor(ReportActor a, ReportActor b) {
    return a.slot == b.slot && a.identity == b.identity && peo_ref_equal(a.ref, b.ref);
}

static int group_already_submitted(ReportActor a, uint32_t scene) {
    for (unsigned i = 0; i < PEO_MAX_SCANNED_PEDS; ++i)
        if (submitted[i].scene == scene && same_report_actor(submitted[i].actor, a)) return 1;
    return 0;
}

static int retry_later(ReportActor a, const CrimeReport *report, uint32_t now) {
    CrimeSource source = report->source;
    if (source != CR_OPEN_GUN && source != CR_ACCOMPLICE && !report->observed_driving) return 0;
    for (unsigned i = 0; i < 2 * CRIME_REPORT_CAPACITY; ++i) {
        const RejectedReport *r = &rejected[i];
        if (r->source == source && now - r->ms < r->delay && same_report_actor(r->actor, a)) return 1;
    }
    return 0;
}

/* Repeated observations of the same openly carried gun were making one
 * failed preparation per second per actor. Do not apply the escalating
 * delay to a shot, an assault on an officer or a civilian's testimony. */
static void remember_rejection(ReportActor a, CrimeSource source, uint32_t now) {
    uint32_t delay = source == CR_ACCOMPLICE ? 6000U : 1000U;
    for (unsigned i = 0; i < 2 * CRIME_REPORT_CAPACITY; ++i) {
        RejectedReport *r = &rejected[i];
        if (r->source != source || !same_report_actor(r->actor, a)) continue;
        if (source == CR_OPEN_GUN && now - r->ms < r->delay + 5000U)
            delay = r->delay < 8000U ? r->delay * 2 : 8000U;
        r->ms = now;
        r->delay = delay;
        return;
    }
    rejected[reject_cursor++ % (2 * CRIME_REPORT_CAPACITY)] = (RejectedReport){a, source, now, delay};
}

static const CrimeDecision denied = {PEO_LAW_REJECTED, 0};
static const CrimeDecision deferred = {PEO_LAW_REJECTED, 1};

void crime_reports_reset(void) {
    pending_count = collecting = attempt_count = 0;
    full_logged = 0;
    reject_cursor = receipt_cursor = 0;
    for (unsigned i = 0; i < PEO_MAX_SCANNED_PEDS; ++i)
        submitted[i] = (GroupReceipt){0};
    for (unsigned i = 0; i < 2 * CRIME_REPORT_CAPACITY; ++i)
        rejected[i] = (RejectedReport){0};
    association.crime = 0;
    pending_player = (PeoEntityRef){0};
}

int crime_reports_pending(void) { return pending_count != 0; }

/* 持枪目击和交叉火力推断不能压掉本人行为的直接证据。 */
static int personal_report(const CrimeReport *r) {
    return r->source != CR_OPEN_GUN && r->source != CR_CROSSFIRE && r->source != CR_ACCOMPLICE;
}

static int pending_for(const PeoPedSnap *p, int personal_only) {
    if (!p) return 0;
    for (int i = 0; i < pending_count; ++i) {
        const PendingReport *r = &pending[i];
        if (r->actor.slot != p->slot || r->actor.identity != p->ptr ||
            !peo_ref_equal(r->actor.ref, p->ref)) continue;
        for (int n = 0; n < REPORT_LANES; ++n)
            if (n != CROSSFIRE && r->evidence[n].crime &&
                (!personal_only || personal_report(&r->evidence[n]))) return 1;
    }
    return 0;
}

int crime_reports_direct_pending(const PeoPedSnap *p) { return pending_for(p, 0); }
int crime_reports_offence_pending(const PeoPedSnap *p) { return pending_for(p, 1); }

/* The eyewitness module retains and validates its own testimony. Only
 * discard weaker, reproducible observations for that exact same actor. */
void crime_reports_prioritize_testimony(PeoEntityRef ref, uint32_t slot) {
    if (association.crime && associate.slot == slot && peo_ref_equal(associate.ref, ref))
        association.crime = 0;
    for (int i = 0; i < pending_count; ++i) {
        PendingReport *entry = &pending[i];
        if (entry->actor.slot != slot || !peo_ref_equal(entry->actor.ref, ref)) continue;
        for (int n = 0; n < REPORT_LANES; ++n) {
            CrimeReport *r = &entry->evidence[n];
            if (r->crime && !personal_report(r)) r->crime = 0;
        }
        break;
    }
}

static int indirect(const CrimeReport *r) {
    return r->source == CR_CROSSFIRE;
}

static enum ReportLane report_lane(const CrimeReport *r) {
    if (r->source == CR_CROSSFIRE) return CROSSFIRE;
    if (r->source == CR_OFFICER_HIT) return ASSAULT;
    if (r->crime == PEO_CRIME_HIT_AND_RUN_COP) return IMPACT;
    return r->player_melee ? PLAYER_MELEE : DIRECT;
}

static const char *report_source(CrimeSource source) {
    switch (source) {
        case CR_OFFICER: return "officer";
        case CR_DUTY: return "duty_player";
        case CR_CIVILIAN: return "civilian";
        case CR_OFFICER_HIT: return "officer_hit";
        case CR_CROSSFIRE: return "crossfire";
        case CR_EXCHANGE: return "fire_exchange";
        case CR_OPEN_GUN: return "open_gun";
        case CR_ACCOMPLICE: return "accomplice";
    }
    return "unknown";
}

static int report_enabled_for(const PeoConfig *cfg, const CrimeReport *r) {
    if (r->observed_driving && (!cfg->crime_enabled || !(cfg->callout_mask & (1U << CO_VEHICLE)))) return 0;
    if (r->source == CR_CIVILIAN) return cfg->crime_enabled && cfg->crime_fallback_report;
    if (!cfg->ai_enabled) return 0;
    if (r->source == CR_EXCHANGE)
        return cfg->ai_cop_attack_create_bc && r->crime == PEO_CRIME_DISCHARGE_GUN &&
               peo_ref_valid(r->victim) && r->observer_slot;
    if (r->source == CR_DUTY && r->field_check) return 1;
    if (r->source == CR_ACCOMPLICE) return cfg->crime_report_gang_members && cfg->crime_group_radius > 0.f;
    switch (report_lane(r)) {
        case CROSSFIRE: return cfg->ai_cop_attack_create_bc;
        case ASSAULT: return cfg->ai_cop_attack_create_bc || cfg->ai_fix_cop_direct_witness;
        case IMPACT: return cfg->crime_enabled && cfg->crime_report_hit_and_run &&
                            cfg->ai_fix_cop_direct_witness;
        default: return cfg->ai_fix_cop_direct_witness;
    }
}

/* 同星的持械袭击和开枪有不同的取证条件。先前的近战不可覆盖亲眼所见的新枪击。 */
static int shot_over_melee(const CrimeReport *candidate, const CrimeReport *other) {
    return candidate->crime == PEO_CRIME_DISCHARGE_GUN && personal_report(candidate) &&
           candidate->stars == other->stars &&
           (other->crime == PEO_CRIME_ASSAULT_ARMED || other->crime == PEO_CRIME_ASSAULT_MELEE);
}

static const CrimeReport *strongest(const PendingReport *entry, uint32_t now) {
    const CrimeReport *best = NULL;
    for (int i = 0; i < REPORT_LANES; ++i) {
        const CrimeReport *r = &entry->evidence[i];
        if (!r->crime) continue;
        if (!best || (personal_report(r) && !personal_report(best)) ||
            (indirect(best) && !indirect(r)) || shot_over_melee(r, best) ||
            (personal_report(r) == personal_report(best) && indirect(best) == indirect(r) &&
             (r->stars > best->stars ||
              (r->stars == best->stars && !shot_over_melee(best, r) &&
               now - r->seen_ms > now - best->seen_ms)))) best = r;
    }
    return best;
}

void crime_reports_begin(const PeoFrameCtx *ctx, const PeoConfig *cfg, int allow_player_melee) {
    if (!ctx || !cfg || !ctx->player_valid || ctx->mission_suspended || !cfg->ai_enabled) {
        crime_reports_reset();
        return;
    }
    if (ctx->duty_handoff && peo_ref_valid(pending_player)) pending_player = ctx->player_ref;
    if (!peo_ref_equal(pending_player, ctx->player_ref)) crime_reports_reset();
    pending_player = ctx->player_ref;
    attempt_count = 0;
    association.crime = 0;
    collecting = 1;
    int kept = 0;
    for (int i = 0; i < pending_count; ++i) {
        PendingReport *entry = &pending[i];
        /* 每次受理至少相隔 250 ms，实际还要向上取整到下一个脚本帧。
         * 满队列加上准备时间会超过 4 秒。只给连续通过复核的本人证据
         * 留出排队余量；断采、长帧和旧目击不续期。 */
        int waiting = entry->intake_wait && ctx->now_ms - entry->checked_ms <= 400U;
        for (int n = 0; n < REPORT_LANES; ++n) {
            CrimeReport *r = &entry->evidence[n];
            if (!r->crime) continue;
            uint32_t age = ctx->now_ms - r->seen_ms;
            uint32_t limit = CRIME_REPORT_TTL_MS + (waiting && personal_report(r) ? 2000U : 0U);
            if (age > limit && cfg->debug_log && personal_report(r))
                peo_logf("[CrimeReports] expired source=%s slot=0x%X crime=0x%X age=%u wait=%d t=%u",
                         report_source(r->source), entry->actor.slot, r->crime, age, waiting, ctx->now_ms);
            if (age > limit || (r->player_melee && !allow_player_melee) || !report_enabled_for(cfg, r))
                r->crime = 0;
        }
        if (strongest(entry, ctx->now_ms)) pending[kept++] = *entry;
    }
    pending_count = kept;
}

static int already_attempted(PeoEntityRef ref) {
    for (int i = 0; i < attempt_count; ++i)
        if (peo_ref_equal(attempted[i], ref)) return 1;
    return 0;
}

static CrimeDecision submit_report(const PeoFrameCtx *ctx, const PeoConfig *cfg, ReportActor a,
                                   const CrimeReport *r, const PeoPedSnap *p, const PeoPedSnap *w,
                                   PendingReport *queued) {
    if (attempt_count >= PEO_MAX_SCANNED_PEDS || already_attempted(a.ref)) return denied;
    if ((indirect(r) || r->source == CR_EXCHANGE || r->source == CR_CIVILIAN || r->source == CR_ACCOMPLICE) &&
        !peo_law_auto_allowed(ctx, cfg->crime_one_circle)) return denied;
    PeoDirectState state = peo_law_direct_state(ctx, a.ref, a.identity, a.slot);
    if (state == PEO_DIRECT_INVALID) return denied;
    if (queued) {
        queued->intake_wait = personal_report(r) && state != PEO_DIRECT_MISSING;
        queued->checked_ms = ctx->now_ms;
    }
    if (state != PEO_DIRECT_READY) return deferred;

    attempted[attempt_count++] = a.ref;
    if (cfg->debug_log)
        peo_logf("[CrimeReports] begin source=%s slot=0x%X witness=0x%X victim=%llX/%llX crime=0x%X stars=%d age=%u t=%u",
                 report_source(r->source), a.slot, w ? w->slot : r->observer_slot,
                 (unsigned long long)r->victim.lo, (unsigned long long)r->victim.hi,
                 r->crime, r->stars, ctx->now_ms - r->seen_ms, ctx->now_ms);
    PeoLawResult result;
    if (r->source == CR_CIVILIAN)
        result = peo_law_submit_witness(ctx, p, w, r->scene, r->crime, r->stars);
    else if (r->source == CR_ACCOMPLICE)
        result = peo_law_submit_accomplice(ctx, a.ref, r->scene, r->crime, r->stars, r->nonlethal);
    else if (r->source == CR_EXCHANGE)
        result = peo_law_submit_exchange(ctx, a.ref, r->scene, r->stars);
    else if (indirect(r))
        result = peo_law_submit(ctx, a.ref, r->scene, r->crime, r->stars, r->nonlethal);
    else
        result = peo_law_submit_officer(ctx, a.ref, r->scene, r->crime, r->stars, r->nonlethal);
    if (result == PEO_LAW_RETRY_PREPARE) {
        if (cfg->debug_log)
            peo_logf("[CrimeReports] deferred source=%s slot=0x%X reason=prepare t=%u",
                     report_source(r->source), a.slot, ctx->now_ms);
        return deferred;
    }
    if (r->source == CR_ACCOMPLICE && result != PEO_LAW_REJECTED)
        submitted[receipt_cursor++ % PEO_MAX_SCANNED_PEDS] = (GroupReceipt){a, r->group_scene};
    if (result == PEO_LAW_REJECTED && (r->source == CR_ACCOMPLICE || r->source == CR_OPEN_GUN || r->observed_driving))
        remember_rejection(a, r->source, ctx->now_ms);
    if (cfg->debug_log)
        peo_logf("[CrimeReports] returned source=%s slot=0x%X result=%u t=%u scene=%u",
                 report_source(r->source), a.slot, (unsigned)result, ctx->now_ms, r->group_scene);
    return (CrimeDecision){result, 0};
}

CrimeDecision crime_reports_offer(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                   const PeoPedSnap *p, CrimeReport r, const PeoPedSnap *w) {
    if (!ctx || !cfg || !ctx->player_valid || ctx->mission_suspended || !p || !p->ptr ||
        !peo_ref_valid(p->ref) || !p->slot || !r.crime || r.stars < 1 || r.stars > 5 ||
        (unsigned)r.source > CR_ACCOMPLICE || !report_enabled_for(cfg, &r) ||
        (r.source == CR_CIVILIAN && (!w || !r.testimony))) return denied;
    if (ctx->duty_handoff && peo_ref_valid(pending_player)) pending_player = ctx->player_ref;
    if (!peo_ref_equal(pending_player, ctx->player_ref)) {
        crime_reports_reset();
        pending_player = ctx->player_ref;
    }
    /* 亮枪先尝试但同帧未能立案时，让原证人下一轮重新核实，禁止重入。 */
    if (already_attempted(p->ref)) return r.testimony ? deferred : denied;
    ReportActor a = {p->ref, p->ptr, p->slot};
    if (retry_later(a, &r, ctx->now_ms)) return denied;
    int i = 0;
    while (i < pending_count && !peo_ref_equal(pending[i].actor.ref, a.ref)) ++i;
    if (i < pending_count && (pending[i].actor.identity != a.identity ||
                             pending[i].actor.slot != a.slot)) return denied;
    if (r.source == CR_ACCOMPLICE) {
        if (!collecting || r.testimony || !r.group_scene || r.seen_ms != ctx->now_ms ||
            group_already_submitted(a, r.group_scene)) return denied;
        if (i != pending_count || association.crime) return deferred;
        associate = a;
        association = r;
        return deferred;
    }
    if (r.testimony) {
        /* 不把已就绪的路人复制进直报队列。下一轮须由原证人重新通过安全检查。 */
        if (i < pending_count && crime_reports_offence_pending(p)) return deferred;
        return submit_report(ctx, cfg, a, &r, p, w, NULL);
    }
    if (!collecting && i == pending_count) {
        CrimeDecision decision = submit_report(ctx, cfg, a, &r, p, NULL, NULL);
        if (!decision.deferred) return decision;
    }
    if (i == CRIME_REPORT_CAPACITY) {
        if (!personal_report(&r)) return denied;
        /* A transient action cannot be reconstructed later. Drop only the
         * newest passive entry, retaining FIFO among actual offences. */
        int drop = pending_count - 1;
        while (drop >= 0) {
            const CrimeReport *other = strongest(&pending[drop], ctx->now_ms);
            if (!other || !personal_report(other)) break;
            --drop;
        }
        if (drop < 0) {
            if (cfg->debug_log && (!full_logged || ctx->now_ms - last_full_ms >= 1000U)) {
                full_logged = 1;
                last_full_ms = ctx->now_ms;
                peo_logf("[CrimeReports] full source=%s slot=0x%X crime=0x%X t=%u",
                         report_source(r.source), a.slot, r.crime, ctx->now_ms);
            }
            return denied;
        }
        for (int k = drop + 1; k < pending_count; ++k) pending[k-1] = pending[k];
        i = --pending_count;
    }
    if (i == pending_count) pending[pending_count++] = (PendingReport){.actor = a};
    CrimeReport *old = &pending[i].evidence[report_lane(&r)];
    /* 同类同级不刷新坐标或寿命。真实枪击可以替换同星的近战。 */
    if (!old->crime || (personal_report(&r) && !personal_report(old)) || shot_over_melee(&r, old) ||
        (old->source == CR_EXCHANGE && r.source == CR_OFFICER && r.crime == PEO_CRIME_DISCHARGE_GUN) ||
        (personal_report(old) == personal_report(&r) && (old->stars < r.stars ||
         (old->observed_driving && !r.observed_driving && r.stars == old->stars)))) *old = r;
    return deferred;
}

void crime_reports_flush(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    collecting = 0;
    if (!ctx || !cfg || !ctx->player_valid || ctx->mission_suspended || !cfg->ai_enabled ||
        !peo_ref_equal(pending_player, ctx->player_ref)) {
        crime_reports_reset();
        return;
    }
    /* Keep the original queue intact until both passes have finished.
     * Otherwise a direct submission can overwrite an older deferred item. */
    const CrimeReport *best[CRIME_REPORT_CAPACITY];
    for (int i = 0; i < pending_count; ++i) best[i] = strongest(&pending[i], ctx->now_ms);
    for (int direct = 1; direct >= 0; --direct) {
        for (int i = 0; i < pending_count; ++i) {
            if (!best[i] || personal_report(best[i]) != direct) continue;
            if (!submit_report(ctx, cfg, pending[i].actor, best[i], NULL, NULL, &pending[i]).deferred)
                best[i] = NULL;
        }
    }
    int kept = 0;
    for (int i = 0; i < pending_count; ++i)
        if (best[i]) pending[kept++] = pending[i];
    pending_count = kept;
    if (association.crime && association.seen_ms == ctx->now_ms && !attempt_count &&
        report_enabled_for(cfg, &association)) {
        int i = 0;
        while (i < kept && !peo_ref_equal(pending[i].actor.ref, associate.ref)) ++i;
        if (i == kept) submit_report(ctx, cfg, associate, &association, NULL, NULL, NULL);
    }
    association.crime = 0;
}
