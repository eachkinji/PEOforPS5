/* 一次只发起一场街头冲突。没有角色所有权，也不保存跨帧实体指针。 */
#include "mod_ambient_crime.h"
#include "law_events.h"
#include "crime_reports.h"
#include "crime_evidence.h"
#include "mod_npc_crime.h"
#include "mod_arrest.h"
#include "mod_pursuit.h"
#include "mod_gang_hit.h"
#include "mod_interact_call.h"
#include "mod_callvcpd.h"

enum {
    SCAN_MS = 2000, PREPARE_MS = 1200, ATTEMPT_MS = 10000,
    CHECK_MS = 250, SAMPLE_MAX = 10, REUSE_MS = 120000
};

typedef struct Participant {
    PeoEntityRef ref;
    uint32_t slot;
} Participant;

static struct {
    Participant actor, victim;
    uint32_t last_tick, quiet_start, quiet_ms, scan_ms, phase_ms, check_ms;
    uint32_t seed, log_ms, last_attempt;
    PeoEntityRef recent[2];
    uint8_t mode, status, scanned, logged, attempted;
} scene;

void mod_ambient_crime_reset(void) {
    peo_memset(&scene, 0, sizeof(scene));
}

int mod_ambient_crime_status(void) {
    return scene.status ? scene.status : PEO_RANDOM_WAIT;
}

/* 与帮派、派警的随机序列隔离。 */
static uint32_t roll(uint32_t n) {
    scene.seed = 1664525U * scene.seed + 1013904223U;
    return (scene.seed >> 8) % n;
}

static void pause_scene(void) {
    scene.actor = scene.victim = (Participant){0};
    scene.quiet_ms = scene.scanned = 0;
    scene.status = PEO_RANDOM_WAIT;
}

static int world_busy(const PeoFrameCtx *ctx) {
    return ctx->player_wanted_level || !peo_law_auto_allowed(ctx, 1) ||
           peo_law_has_open_cases() || crime_reports_pending() || mod_npc_crime_pending() ||
           mod_gang_hit_is_active() || mod_interact_gang_order_id() || mod_interact_is_calling() ||
           mod_callvcpd_active_anchor_count() || mod_arrest_active_count() || mod_pursuit_active_count();
}

static int available(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    float d = peo_dist_sq(p->pos, ctx->player_pos);
    if (!(d >= 100.f && d <= 2500.f) || !peo_law_eligible(p) || p->in_vehicle ||
        p->wanted_level || p->wanted_score > 0 || peo_law_has_incident(p->incident_id) ||
        peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref) ||
        peo_is_gang_member_slot(p->slot) || peo_law_report_pending(p->ref) ||
        mod_npc_crime_participant(p->ref)) return 0;
    return !scene.attempted || ctx->now_ms - scene.last_attempt >= REUSE_MS ||
           (!peo_ref_equal(scene.recent[0], p->ref) && !peo_ref_equal(scene.recent[1], p->ref));
}

static int civilian(uint32_t group) {
    return group == PEO_REL_CIVMALE || group == PEO_REL_CIVFEMALE;
}

static int ordinary_ped(const PeoPedSnap *p) {
    PeoEntityRef r = p->ref;
    return peo_law_same_target(r, p->ptr, p->slot) && peo_ped_is_ambient(r) &&
           peo_ped_is_human(r) &&
           civilian(peo_ped_get_default_rel_group(r)) && civilian(peo_ped_get_rel_group(r)) &&
           !peo_ent_is_dead(r) && !peo_ped_is_fatally_injured(r);
}

static int idle(PeoEntityRef r) {
    return peo_task_can_issue(r) && !peo_ped_is_cuffed(r) && !peo_ped_is_being_arrested(r) &&
           peo_law_get_wanted_incident(r) < 0 && !peo_ped_is_in_any_vehicle(r) &&
           !peo_ped_is_armed(r, 7) && !peo_ped_is_shooting(r) && !peo_ped_is_jacking(r) &&
           !peo_ped_is_in_melee(r) && !peo_ped_is_in_combat(r) && !peo_ped_is_fleeing(r) &&
           !peo_ped_is_ragdoll(r) && !peo_ped_is_stunned(r) && !peo_ped_was_knocked_out(r) &&
           !peo_ped_is_getting_up(r) && !peo_ped_is_phone_active(r) && peo_ent_speed(r) <= 2.2f;
}

static int near_pair(const PeoPedSnap *a, const PeoPedSnap *b) {
    float d = peo_dist_sq(a->pos, b->pos), dz = a->pos.z - b->pos.z;
    return d >= 1.f && d <= 49.f && dz * dz <= 2.25f &&
           a->slot != b->slot && !peo_ref_equal(a->ref, b->ref) && peo_ent_has_los(a->ref, b->ref);
}

static void sample(const PeoFrameCtx *ctx, uint32_t remaining, int debug) {
    const PeoPedSnap *pool[SAMPLE_MAX];
    int checked = 0, count = 0, excluded = 0, protected = 0, pairs = 0;
    const PeoPedSnap *actor = NULL, *victim = NULL;
    int first = ctx->ped_count ? (int)roll((uint32_t)ctx->ped_count) : 0;
    for (int i = 0; i < ctx->ped_count && checked < SAMPLE_MAX; ++i) {
        const PeoPedSnap *p = &ctx->peds[(first + i) % ctx->ped_count];
        if (!available(ctx, p)) { ++excluded; continue; }
        ++checked;
        if (!ordinary_ped(p)) { ++protected; continue; }
        if (!idle(p->ref)) continue;
        for (int j = 0; j < count; ++j) {
            if (!near_pair(p, pool[j])) continue;
            if (!roll((uint32_t)++pairs)) {
                actor = p;
                victim = pool[j];
            }
        }
        pool[count++] = p;
    }
    if (debug && (!scene.logged || ctx->now_ms - scene.log_ms >= 10000U)) {
        scene.logged = 1;
        scene.log_ms = ctx->now_ms;
        peo_logf("[Ambient] scan mode=%u excluded=%d protected=%d busy=%d idle=%d pairs=%d wait_ms=%u",
                 (unsigned)scene.mode, excluded, protected, checked - protected - count, count, pairs, remaining);
    }
    if (scene.mode != PEO_RANDOM_MELEE || remaining || !pairs) return;
    if (roll(2)) {
        const PeoPedSnap *swap = actor;
        actor = victim;
        victim = swap;
    }
    scene.actor = (Participant){actor->ref, actor->slot};
    scene.victim = (Participant){victim->ref, victim->slot};
    scene.status = PEO_RANDOM_PREPARE;
    scene.phase_ms = scene.check_ms = ctx->now_ms;
    if (debug) peo_logf("[Ambient] prepare actor=0x%X victim=0x%X", actor->slot, victim->slot);
}

static const PeoPedSnap *lookup(const PeoFrameCtx *ctx, Participant who) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->slot == who.slot && peo_ref_equal(p->ref, who.ref)) return p;
    }
    return NULL;
}

static void prepare(const PeoFrameCtx *ctx, int debug) {
    const PeoPedSnap *a = lookup(ctx, scene.actor), *b = lookup(ctx, scene.victim);
    int ready = ctx->now_ms - scene.phase_ms >= PREPARE_MS;
    if (a && b && available(ctx, a) && available(ctx, b)) {
        if (!ready && ctx->now_ms - scene.check_ms < CHECK_MS) return;
        scene.check_ms = ctx->now_ms;
        if (ordinary_ped(a) && ordinary_ped(b) && idle(a->ref) && idle(b->ref) && near_pair(a, b)) {
            if (!ready) return;
            /* 发令不算犯罪证据。此后只读，不重发、不清任务。 */
            scene.status = PEO_RANDOM_ATTEMPT;
            scene.phase_ms = scene.last_attempt = ctx->now_ms;
            scene.attempted = 1;
            scene.recent[0] = a->ref;
            scene.recent[1] = b->ref;
            if (debug) peo_logf("[Ambient] attempt actor=0x%X victim=0x%X", a->slot, b->slot);
            peo_task_combat_ped(a->ref, b->ref);
            return;
        }
    }
    if (debug) peo_logf("[Ambient] cancel reason=pair_changed");
    pause_scene();
}

static void observe(const PeoFrameCtx *ctx, int debug) {
    const PeoPedSnap *a = lookup(ctx, scene.actor), *b = lookup(ctx, scene.victim);
    uint32_t elapsed = ctx->now_ms - scene.phase_ms;
    if (!a || !b || a->is_dead || b->is_dead || a->in_vehicle || b->in_vehicle ||
        a->is_cuffed || a->is_being_arrested || !peo_law_same_target(a->ref, a->ptr, a->slot) ||
        !peo_law_same_target(b->ref, b->ptr, b->slot)) {
        pause_scene();
        return;
    }
    PeoEntityRef target;
    if (crime_evidence_melee(ctx, a, &target) && peo_ref_equal(target, b->ref)) {
        if (scene.status != PEO_RANDOM_WITNESSED) {
            scene.status = PEO_RANDOM_WITNESSED;
            if (debug) peo_logf("[Ambient] melee actor=0x%X victim=0x%X", a->slot, b->slot);
        }
        scene.phase_ms = ctx->now_ms;
    } else if (elapsed >= (scene.status == PEO_RANDOM_ATTEMPT ? ATTEMPT_MS : 3000)) {
        if (scene.status == PEO_RANDOM_WITNESSED &&
            (peo_ped_in_combat_with(a->ref, b->ref) || peo_ped_in_combat_with(b->ref, a->ref))) {
            scene.phase_ms = ctx->now_ms;
            return;
        }
        if (debug && scene.status == PEO_RANDOM_ATTEMPT) peo_logf("[Ambient] end reason=no_melee");
        pause_scene();
    }
}

void mod_ambient_crime_tick(const PeoFrameCtx *ctx) {
    const PeoControlPage *ctrl = peo_ctrl();
    const PeoConfig *cfg = ctrl ? &ctrl->cfg : NULL;
    if (!cfg || !cfg->ambient_mode || cfg->ambient_mode > PEO_RANDOM_MELEE ||
        ctrl->shutdown_req || !ctx || !ctx->player_valid || !ctx->player_ptr ||
        !peo_ref_valid(ctx->player_ref) || (unsigned)ctx->ped_count > PEO_MAX_SCANNED_PEDS ||
        ctx->mission_suspended ||
        (!cfg->mission_guard_enabled && peo_mission_active())) {
        if (scene.mode) mod_ambient_crime_reset();
        return;
    }
    uint32_t now = ctx->now_ms;
    if (scene.mode != cfg->ambient_mode || now - scene.last_tick > 3000U) {
        mod_ambient_crime_reset();
        scene.mode = cfg->ambient_mode;
        scene.seed = now ^ (uint32_t)ctx->player_ref.lo;
    }
    scene.last_tick = now;
    if (scene.status >= PEO_RANDOM_ATTEMPT) {
        observe(ctx, cfg->debug_log);
        return;
    }
    if (world_busy(ctx)) {
        pause_scene();
        return;
    }
    if (scene.status != PEO_RANDOM_PREPARE && scene.quiet_ms && now - scene.check_ms < CHECK_MS)
        return;
    if (peo_ent_is_dead(ctx->player_ref) || peo_law_get_wanted_incident(ctx->player_ref) >= 0 ||
        peo_ped_is_in_combat(ctx->player_ref) || peo_ped_is_shooting(ctx->player_ref) ||
        peo_ped_is_in_melee(ctx->player_ref)) {
        pause_scene();
        return;
    }
    if (scene.status == PEO_RANDOM_PREPARE) {
        prepare(ctx, cfg->debug_log);
        return;
    }
    scene.check_ms = now;
    if (!scene.quiet_ms) {
        scene.quiet_start = now;
        scene.quiet_ms = 1000U * (cfg->ambient_min_sec + roll(1U + cfg->ambient_max_sec - cfg->ambient_min_sec));
    }
    uint32_t elapsed = now - scene.quiet_start;
    uint32_t remaining = elapsed >= scene.quiet_ms ? 0 : scene.quiet_ms - elapsed;
    scene.status = remaining ? PEO_RANDOM_WAIT : PEO_RANDOM_SCAN;
    if (remaining && scene.mode != PEO_RANDOM_OBSERVE) return;
    if (scene.scanned && now - scene.scan_ms < SCAN_MS) return;
    scene.scanned = 1;
    scene.scan_ms = now;
    sample(ctx, remaining, cfg->debug_log);
}
