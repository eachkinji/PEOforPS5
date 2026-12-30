/* 执勤会话区分待核查线索与已核实的个人案件。现场拘捕、车辆与派单各自拥有独立状态。 */
#include "duty_dispatch.h"
#include "duty_field.h"
#include "duty_evidence.h"
#include "mod_callouts.h"
#include "duty_fleet.h"
#include "duty_identity.h"
#include "duty_takeover.h"
#include "duty_uniform.h"
#include "mod_duty.h"
#include "duty_crime.h"
#include "law_events.h"
#include "law_dispatch.h"
#include "mod_police_ai.h"
#include "mod_gang_hit.h"
#include "mod_interact_call.h"

typedef struct DutyRow {
    PeoEntityRef ref;
    uint32_t slot, reported_ms, incident;
    int32_t token, kind;
    uint32_t serial, seen_ms, sampled_ms;
    PeoVec3 last_seen;
    uint8_t inquiry, manual;
    PeoEntityRef cop;
    PeoVec3 from, goal;
    uint32_t sample_ms, progress_ms, dispatch_ms;
    uint8_t support, state, counted;
} DutyRow;

static struct {
    DutyIdentity identity;
    PeoEntityRef player, key_owner;
    int32_t selected, key;
    int relieving;
    uint32_t notice_ms, last_clear_ms, idle_preset_ms;
    uint8_t correcting;
    uint8_t ready, notified, role, issued, idle_armed;
    int published_car, published_buddy, published_post;
    int count;
    DutyRow rows[PEO_DUTY_MAX];
} shift;
/* 不随下班、换人或任务恢复归零。旧应用实例另由会话号隔离。 */
static int32_t last_shift;
/* Preferences live outside shift, which gets reset on both sign-in and exit.
 * The actual role is still granted only by a successful station sign-in. */
static struct { int agency, uniform; } preferences;

/* A case handed to AI can become active again. A second intervention
 * must not generate another receipt for the same person and report. */
typedef struct { PeoEntityRef ref; uint32_t slot, report, incident; } Receipt;
static Receipt receipts[32];
static unsigned receipt_cursor;
static int received(const DutyRow *r) {
    for (unsigned i = 0; i < sizeof(receipts)/sizeof(*receipts); ++i)
        if (receipts[i].slot == r->slot && receipts[i].incident == r->incident &&
            receipts[i].report == r->reported_ms && peo_ref_equal(receipts[i].ref, r->ref)) return 1;
    return 0;
}

void mod_duty_reset(const PeoFrameCtx *ctx) {
    if (ctx && peo_ref_valid(shift.player)) peo_law_release_player_shield(ctx);
    duty_takeover_reset(ctx);
    duty_uniform_end(ctx);
    if (!ctx) {
        preferences.agency = preferences.uniform = 0;
        duty_evidence_reset();
        receipt_cursor = 0;
        peo_memset(receipts, 0, sizeof(receipts));
    }
    duty_field_reset(ctx);
    duty_backup_reset(ctx);
    duty_fleet_reset(ctx);
    duty_board_reset(ctx);
    peo_memset(&shift, 0, sizeof(shift));
}

static int eligible(const PeoFrameCtx *ctx) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->shutdown_req || !ctrl->cfg.vcpd_enabled ||
        !ctx->player_valid || !ctx->player_ptr || ctx->mission_suspended ||
        !peo_ref_valid(ctx->player_ref)) return DUTY_UNAVAILABLE;
    int serving = peo_ref_valid(shift.player) && peo_ref_equal(shift.player, ctx->player_ref);
    if (!serving && ctx->player_wanted_level) return DUTY_WANTED;
    if (mod_gang_hit_is_active() || mod_interact_gang_order_id()) return DUTY_GANG;
    if (!peo_ref_valid(shift.player) && mod_interact_is_calling()) return DUTY_CALL;
    /* 接管警员阵亡时由 duty_takeover 在医院复活前自动切换至下一名真实警员，不断班 */
    if (!duty_takeover_active() && peo_ent_is_dead(ctx->player_ref)) return DUTY_UNAVAILABLE;
    if (!serving && peo_law_get_wanted_incident(ctx->player_ref) >= 0) return DUTY_PLAYER_CASE;
    if (duty_suspended(ctx->now_ms)) return DUTY_SUSPENDED;
    /* 取消警局 30 米范围签到限制，自由漫游任意位置均可切换至真实警员上岗 */
    return DUTY_OK;
}

static DutyRow *duty_row(int token) {
    for (int i = 0; i < shift.count; ++i)
        if (shift.rows[i].token == token) return &shift.rows[i];
    return NULL;
}

int mod_duty_role(void) { return shift.role; }
int mod_duty_busy(void) { return shift.selected || duty_board_active() || duty_field_stage() != DUTY_F_IDLE; }
int mod_duty_switching(void) { return duty_takeover_switching(); }
uint32_t mod_duty_officer_seq(void) { return duty_takeover_officer_count(); }
PeoEntityRef mod_duty_subject(void) {
    const DutyRow *r = duty_row(shift.selected);
    return r ? r->ref : (PeoEntityRef){0};
}

static void duty_finish_case(PeoFrameCtx *ctx) {
    int result = duty_field_take_result();
    if (!result) {
        if (duty_field_stage() != DUTY_F_TRANSFER) shift.relieving = 0;
        return;
    }
    DutyRow *r = duty_row(shift.selected);
    if (!r) return;
    int verdict = duty_evidence_verdict(r->ref);
    if (!received(r)) {
        duty_career_review(r->kind, result, verdict);
        receipts[receipt_cursor++ % 32] = (Receipt){r->ref, r->slot, r->reported_ms, r->incident};
        if (verdict == 3 && peo_ctrl()->career.reputation < 30) duty_career_suspend(ctx->now_ms);
    }
    mod_callouts_complete(ctx, r->serial);
    if (shift.relieving && (result == 1 || result == 2)) {
        mod_duty_reset(ctx);
        ctx->player_on_duty = 0;
    }
    shift.selected = 0;
    ctx->duty_threat = (PeoEntityRef){0};
    duty_board_idle(ctx->now_ms);
}

static int crime_kind(uint32_t crime) {
    switch (crime) {
        case PEO_CRIME_ASSAULT_MELEE: return 1;
        case PEO_CRIME_ASSAULT_ARMED: return 2;
        case PEO_CRIME_DISCHARGE_GUN: return 3;
        case PEO_CRIME_CARJACK: return 4;
        case PEO_CRIME_HIT_AND_RUN: case PEO_CRIME_HIT_AND_RUN_COP: return 5;
        case PEO_CRIME_COP_ASSAULT: case PEO_CRIME_COP_DEADLY: return 6;
        default:
            for (unsigned i = 0; i < PEO_CRIME_CATALOG_COUNT; ++i)
                if (g_peo_crimes[i].hash == crime) return DUTY_CATALOG_BASE + (int)i;
            return 0;
    }
}

static int phase(const PeoDutyCase *c) {
    if (c->custody) return DUTY_CUSTODY;
    if (!peo_law_has_incident(c->incident)) return DUTY_PENDING;
    return c->visible ? DUTY_VISIBLE : DUTY_SEARCH;
}

static int matches(const DutyRow *r, const PeoPedSnap *p, const PeoDutyCase *c) {
    return peo_ref_equal(r->ref, p->ref) && r->slot == p->slot && r->reported_ms == c->reported_ms &&
           (r->incident == c->incident || !peo_law_has_incident(r->incident));
}

/* A selected row may still refer to the actor's previous report until the
 * next duty publish. Its badge must not transfer to a newly opened case. */
int mod_duty_radio_subject(const PeoPedSnap *p, const PeoDutyCase *c) {
    const DutyRow *r = duty_row(shift.selected);
    return r && !r->inquiry && p && c && matches(r,p,c);
}

/* A phone row may outlive a sample (transition, release, lost sight).
 * Revalidate the operator and subject before exposing checked records. */
int mod_duty_document(const PeoFrameCtx *ctx, int token, DutyDocumentView *out) {
    if (!out) return 0;
    *out = (DutyDocumentView){0};
    if (!ctx || !ctx->player_on_duty || token <= 0 || token != shift.selected ||
        !duty_identity_same(&shift.identity,ctx)) return 0;
    const DutyRow *r = duty_row(token);
    if (!r) return 0;
    for (int i=0; i<ctx->ped_count; ++i) {
        const PeoPedSnap *p = ctx->peds+i;
        if (!peo_ref_equal(r->ref,p->ref) || p->slot != r->slot) continue;
        if (!peo_law_same_target(p->ref,p->ptr,p->slot)) return 0;
        if (r->inquiry) {
            if (p->wanted_level || peo_law_has_incident(p->incident_id)) return 0;
        } else {
            PeoDutyCase c;
            if (!peo_law_duty_case(p,&c) || !matches(r,p,&c)) return 0;
        }
        if (!duty_evidence_document(p,out)) return 0;
        out->token = token;
        out->active = 1;
        return 1;
    }
    return 0;
}

/* Only identified, visible attackers get a response. The partner tracks
 * one target. Other actors still have independent cases and custody. */
static PeoEntityRef duty_threat(PeoFrameCtx *ctx) {
    DutyRow *r = duty_row(shift.selected);
    PeoEntityRef best = {0};
    float distance = 80.f * 80.f;
    if (!r && !duty_board_active()) return best;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        int primary = r && peo_ref_equal(r->ref, p->ref);
        if (!primary && !mod_callouts_opponent(p->ref)) continue;
        if (p->is_dead || p->is_cuffed || p->is_being_arrested || p->is_cop || p->is_partner ||
            p->is_player || duty_field_owns(p->ref)) continue;
        float d = peo_dist_sq(ctx->player_pos, p->pos);
        PeoDutyCase c;
        if (!(d <= 80.f*80.f) || !peo_law_duty_case(p,&c) || c.custody || !c.visible ||
            (primary && !matches(r,p,&c)) || !peo_law_has_incident(c.incident) ||
            !(peo_ped_is_shooting(p->ref) || peo_ped_in_combat_with(p->ref,ctx->player_ref)) ||
            !peo_ent_on_screen(p->ref) || !peo_ent_has_los(ctx->player_ref,p->ref)) continue;
        if (primary || d <= distance) { best = p->ref; distance = primary ? -1.f : d; }
    }
    return best;
}

void mod_duty_update(PeoFrameCtx *ctx) {
    ctx->player_on_duty = 0;
    ctx->duty_agency = 0;
    ctx->duty_handoff = 0;
    duty_fleet_refs(ctx);
    ctx->duty_threat = (PeoEntityRef){0};

    /* 先推进真实警员接管与高空切换镜头状态机（阵亡时以当前主案坐标为重心选最近警员续接） */
    PeoVec3 focus_hint = ctx->player_pos;
    int has_focus_hint = 0;
    const DutyRow *focus_row = duty_row(shift.selected);
    if (focus_row) {
        focus_hint = focus_row->last_seen;
        has_focus_hint = 1;
    }
    duty_takeover_tick(ctx, focus_hint, has_focus_hint);
    if (duty_takeover_take_handoff()) ctx->duty_handoff = 1;
    if (duty_takeover_take_exited()) {
        peo_logf("[Duty] 下岗切回原主角完成");
        mod_duty_reset(ctx);
        return;
    }
    if (ctx->duty_handoff && peo_ref_valid(shift.player) && ctx->player_valid &&
        peo_ref_valid(ctx->player_ref) && !duty_takeover_exiting()) {
        /* 首次上岗切警或阵亡切换至新警员：将值班归属无缝交接给新警员，保持案件与追捕不断线 */
        shift.player = ctx->player_ref;
        shift.key_owner = ctx->player_ref;
        ctx->player_wanted_level = 0;
        duty_identity_begin(&shift.identity, ctx);
        if (duty_takeover_take_started()) {
            duty_fleet_adopt_or_request_partner(ctx, shift.role);
            shift.idle_armed = 1;
            shift.idle_preset_ms = ctx->now_ms - 4500U; /* 落地 1.5s 后立即触发首次真实犯罪 */
        }
        if (duty_takeover_take_respawned()) {
            duty_fleet_adopt_or_request_partner(ctx, shift.role);
            int en = !peo_language_chinese();
            peo_hud_try_notice(en ? "Switched to new officer - continuing shift"
                                  : "已接入新执勤警员，继续当前任务");
        }
    }

    if (!ctx->player_valid || ctx->mission_suspended ||
        (ctx->player_wanted_level && !peo_ref_valid(shift.player)) ||
        !peo_ref_equal(shift.key_owner, ctx->player_ref)) {
        if (shift.key && !peo_ref_valid(shift.player)) duty_board_reset(ctx);
        shift.key = 0;
    }
    if (!peo_ref_valid(shift.player)) {
        duty_uniform_tick(ctx);
        duty_field_update(ctx, 0);
        duty_backup_update(ctx, (PeoEntityRef){0});
        duty_fleet_update(ctx, DUTY_ROLE_OFF, (PeoEntityRef){0});
        return;
    }
    int reason = peo_ref_equal(shift.player, ctx->player_ref) ? eligible(ctx) : DUTY_UNAVAILABLE;
    if (reason == DUTY_OK && !duty_takeover_switching() && !duty_identity_update(&shift.identity, ctx))
        reason = DUTY_UNAVAILABLE;
    if (reason != DUTY_OK) {
        peo_logf("[Duty] end reason=%d focus=%d", reason, shift.selected);
        mod_duty_reset(ctx);
        return;
    }
    /* Sign-in requires a clean record. Only this same, revalidated actor
     * can recover from a native wanted change during the shift. Never end
     * an incident or modify another participant's crime record. */
    ctx->player_on_duty = 1;
    if (ctx->player_wanted_level || peo_law_get_wanted_incident(ctx->player_ref) >= 0) {
        if (!shift.correcting || ctx->now_ms - shift.last_clear_ms >= 500U) {
            if (!shift.correcting)
                peo_logf("[Duty] correcting wanted=%d focus=%d", ctx->player_wanted_level, shift.selected);
            peo_player_clear_wanted(ctx->player_ref);
            shift.correcting = 1;
            shift.last_clear_ms = ctx->now_ms;
        }
        ctx->player_wanted_level = 0;
    } else shift.correcting = 0;
    ctx->duty_agency = (uint8_t)preferences.agency;
    duty_uniform_tick(ctx);
    duty_field_update(ctx, duty_station_near(ctx->player_pos));
    duty_finish_case(ctx);
    if (!ctx->player_on_duty) return;
    /* 空闲无案时定期自动预设真实犯罪警情，保证持续听从调度无需手动接单 */
    if (!duty_takeover_switching() && !mod_duty_busy() && !duty_board_held()) {
        if (!shift.idle_armed) {
            shift.idle_armed = 1;
            shift.idle_preset_ms = ctx->now_ms;
        } else if (ctx->now_ms - shift.idle_preset_ms >= 6000U) {
            shift.idle_preset_ms = ctx->now_ms;
            mod_callouts_preset_pursuit(ctx, ctx->player_pos);
        }
    } else {
        shift.idle_armed = 0;
    }
    DutyRow *r = duty_row(shift.selected);
    if (r) for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = ctx->peds + i;
        if (!peo_ref_equal(p->ref, r->ref) || p->slot != r->slot || !duty_evidence_subject(p)) continue;
        const PeoCalloutInfo *co = mod_callouts_find(r->serial);
        if (co->accepted && co->finding && co->finding == co->id && r->serial &&
            co->serial == r->serial && co->slot == p->slot && peo_ref_equal(co->target, p->ref))
            duty_evidence_scene(p, co->finding);
        duty_evidence_tick(ctx, p);
        break;
    }
    ctx->duty_threat = duty_threat(ctx);
    PeoControlPage *ctrl = peo_ctrl();
    uint8_t stage = ctrl->tel.script_stage;
    ctrl->tel.script_stage = PEO_STAGE_DUTY;
    duty_fleet_update(ctx, shift.role, ctx->duty_threat);
    duty_backup_update(ctx, mod_duty_subject());
    ctrl->tel.script_stage = stage;
    duty_fleet_refs(ctx);
}
/* 只把同案警员、明确响应此人或正在接手此人的警员算作支援。 */
static int responding(const PeoPedSnap *p, const DutyRow *r) {
    if (peo_law_has_incident(p->incident_id) && p->incident_id != r->incident) return 0;
    if (mod_police_ai_busy_elsewhere(p->ref, r->ref)) return 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
        if (s->active && s->cop_slot == p->slot && peo_ref_equal(s->cop_ref, p->ref))
            return s->suspect_slot == r->slot && peo_ref_equal(s->suspect_ref, r->ref);
    }
    return (peo_law_has_incident(r->incident) && p->incident_id == r->incident) ||
           mod_police_ai_engaged_with(p->ref, r->ref);
}

static int support(const PeoFrameCtx *ctx, DutyRow *r, const PeoDutyCase *c) {
    const PeoPedSnap *nearest = NULL;
    float best = 1.e10f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop || p->is_player || p->is_partner || p->is_dead || p->is_cuffed ||
            peo_ref_equal(p->ref, ctx->duty_buddy) ||
            p->is_being_arrested || p->wanted_level || !peo_ref_valid(p->ref) ||
            peo_ref_equal(ctx->player_ref, p->ref) || peo_ref_equal(ctx->partner_ref, p->ref)) continue;
        float d = peo_dist_sq(p->pos, c->last_seen);
        if (!(d < best) || !responding(p, r) || !peo_law_same_target(p->ref, p->ptr, p->slot)) continue;
        nearest = p;
        best = d;
    }
    int recent_request = c->dispatched && c->dispatch_ms != r->dispatch_ms;
    r->dispatch_ms = c->dispatch_ms;
    int fallback = c->initial_only ? DUTY_INITIAL : c->dispatched ? DUTY_REQUESTED : DUTY_NONE;
    if (r->support == DUTY_LOST && !recent_request) fallback = DUTY_LOST;
    int observed = r->support == DUTY_ARRIVED || r->support == DUTY_APPROACHING;
    uint32_t now = ctx->now_ms;
    if (!nearest) {
        r->cop = (PeoEntityRef){0};
        if (observed && !recent_request)
            return now - r->progress_ms <= 2500U ? r->support : DUTY_LOST;
        return fallback;
    }
    /* 比较同一名警员向上次固定目击点的移动，防止嫌犯靠近静止警员造成误判。 */
    int same = peo_ref_equal(nearest->ref, r->cop);
    int close = best <= 35.f * 35.f;
    int progress = 0;
    if (!same || now - r->sample_ms >= 750U || close) {
        progress = same && !close &&
            peo_dist(nearest->pos, r->goal) + 1.f < peo_dist(r->from, r->goal);
        r->cop = nearest->ref;
        r->from = nearest->pos;
        r->goal = c->last_seen;
        r->sample_ms = now;
    }
    if (close || progress) {
        r->progress_ms = now;
        return close ? DUTY_ARRIVED : DUTY_APPROACHING;
    }
    if (observed && !recent_request) {
        if (now - r->progress_ms > 2500U) return DUTY_LOST;
        return r->support;
    }
    return fallback;
}

/* 每个变化只尝试提示一次。让已有字幕优先，不在主案失效后重放旧消息。 */
static void notify(const PeoFrameCtx *ctx, const DutyRow *r, const int32_t *row) {
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    int state = row[DUTY_STATE], help = row[DUTY_SUPPORT];
    int primary = shift.selected == r->token;
    if (primary && (state != r->state || help != r->support))
        peo_logf("[Duty] status case=%d phase=%d support=%d", r->token, state, help);
    if (!cfg->crime_notify || !shift.ready ||
        (shift.notified && ctx->now_ms - shift.notice_ms < cfg->crime_notify_cd_ms)) return;
    int en = !peo_language_chinese();
    const char *label;
    if (primary && r->state != state && (state == DUTY_SEARCH || state == DUTY_CUSTODY)) {
        label = duty_state_text[state][en];
    } else if (primary && r->support != help &&
               (help == DUTY_APPROACHING || help == DUTY_ARRIVED || help == DUTY_LOST)) {
        label = duty_support_text[help][en];
    } else if (r->state == DUTY_PENDING && (state == DUTY_VISIBLE || state == DUTY_SEARCH) &&
               ctx->now_ms - r->reported_ms <= 4000U) {
        label = cfg->crime_notify_detail ? peo_duty_crime(row[DUTY_KIND], en) : en ? "New case" : "新警情";
    } else return;
    static char line[144];
    peo_snprintf(line, sizeof(line), en ? "%s  %s  %d-star  %s %d m" : "%s  %s  %d星  %s %d米",
                 peo_duty_agency_code(preferences.agency), label, row[DUTY_STARS],
                 duty_bearing_text[row[DUTY_BEARING]][en], row[DUTY_METERS]);
    if (peo_hud_try_notice(line)) {
        shift.notified = 1;
        shift.notice_ms = ctx->now_ms;
    }
}

static void start_file(const PeoFrameCtx *ctx, const PeoPedSnap *p, int id, uint32_t seed) {
    duty_evidence_begin(ctx, p, id, seed);
    PeoEntityRef car = id ? mod_callouts_actor(p->ref,p->slot)->vehicle : (PeoEntityRef){0};
    if (!peo_ref_valid(car) && p->in_vehicle) {
        car = peo_ped_get_vehicle(p->ref);
        if (!peo_ref_valid(car) || !peo_ref_equal(peo_veh_ped_in_seat(car, -1), p->ref)) return;
    }
    if (peo_ref_valid(car)) duty_evidence_driver(p->ref, car);
}

static int query_visible(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return peo_dist_sq(p->pos, ctx->player_pos) <= 100.f*100.f &&
           peo_ent_on_screen(p->ref) && peo_ent_has_los(ctx->player_ref, p->ref);
}

static int query_actor(const PeoPedSnap *p) {
    return p->ptr && p->slot && !p->is_dead && !p->is_partner && !p->is_cop && !p->is_player &&
           !p->is_cuffed && !p->is_being_arrested && !p->wanted_level &&
           !peo_law_has_incident(p->incident_id) && peo_law_same_target(p->ref, p->ptr, p->slot);
}

/* Only an observed, active actor or a manually selected civilian can occupy a
 * zero-star row. Promotion preserves its token but binds the real report. */
static int inquiry_case(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                        const DutyRow *old, PeoDutyCase *c) {
    const PeoCalloutInfo *co = mod_callouts_actor(p->ref,p->slot);
    int manual = old && old->manual && old->inquiry && old->token == shift.selected;
    if (!manual && (!co->noticed || co->stage != 2 || !co->serial || p->slot != co->slot ||
        !peo_ref_equal(p->ref, co->target))) return 0;
    if (!query_actor(p) || (manual && !duty_evidence_subject(p))) return 0;
    *c = (PeoDutyCase){.incident = PEO_INCIDENT_NONE, .visible = query_visible(ctx, p),
                       .last_seen = manual ? old->last_seen : co->last_seen,
                       .reported_ms = manual ? old->reported_ms : co->serial};
    if (c->visible) c->last_seen = p->pos;
    return 1;
}

static void append_case(const PeoFrameCtx *ctx, const PeoPedSnap *p, int recovered,
                        DutyRow *next, int32_t *v) {
    int n = v[PH_DUTY_COUNT];
    if (n >= PEO_DUTY_MAX) return;
    PeoDutyCase c;
    DutyRow *old = NULL;
    for (int i = 0; i < shift.count; ++i)
        if (shift.rows[i].slot == p->slot && peo_ref_equal(shift.rows[i].ref, p->ref)) old = &shift.rows[i];
    const PeoCalloutInfo *co = mod_callouts_actor(p->ref,p->slot);
    int inquiry = !peo_law_duty_case(p, &c);
    if (inquiry && (recovered || !inquiry_case(ctx, p, old, &c))) return;
    int linked = co->serial && co->slot == p->slot && peo_ref_equal(co->target, p->ref);
    if (recovered) c.visible = 0; /* 仅保留最后目击，原人重新入表前不能呼援。 */
    float distance = peo_dist(ctx->player_pos, c.last_seen);
    if (!(distance >= 0.f && distance < 100000.f)) return;
    for (int j = 0; j < n; ++j)
        if (peo_ref_equal(next[j].ref, p->ref)) return;
    DutyRow *r = &next[n];
    *r = (DutyRow){.ref = p->ref, .slot = p->slot, .reported_ms = c.reported_ms};
    if (old && ((old->inquiry == inquiry && matches(old, p, &c)) ||
        (old->inquiry && !inquiry && ((old->manual && duty_evidence_subject(p)) ||
        (linked && old->serial == co->serial))))) *r = *old;
    r->reported_ms = c.reported_ms;
    r->sampled_ms = ctx->now_ms;
    if (linked) r->serial = co->serial;
    else if (!inquiry) r->serial = 0;
    if (!r->seen_ms) r->seen_ms = linked ? co->seen_ms : inquiry ? ctx->now_ms : c.reported_ms;
    if (!inquiry) r->seen_ms = c.last_sight_ms;
    else if (linked) r->seen_ms = co->seen_ms;
    if (c.visible) r->seen_ms = ctx->now_ms;
    r->last_seen = c.last_seen;
    r->inquiry = (uint8_t)inquiry;
    r->kind = inquiry ? DUTY_CALLOUT_BASE + (r->manual ? 0 : co->id) : crime_kind(c.crime);
    if (!r->token) {
        if (recovered || !(r->token = duty_next_token())) return;
        peo_logf("[Duty] case=%d kind=%d stars=%u", r->token, crime_kind(c.crime), (unsigned)c.stars);
    }
    r->incident = c.incident;
    int32_t *row = v + PH_DUTY_AT(n, 0);
    row[DUTY_TOKEN] = r->token;
    duty_board_track(n, r->token, linked ? co->serial : mod_callouts_group(p->ref));
    row[DUTY_STARS] = c.stars;
    row[DUTY_KIND] = r->kind;
    row[DUTY_METERS] = (int32_t)distance;
    row[DUTY_BEARING] = duty_direction(ctx->player_pos, c.last_seen);
    row[DUTY_STATE] = inquiry ? DUTY_INQUIRY : phase(&c);
    row[DUTY_SUPPORT] = inquiry ? DUTY_NONE : support(ctx, r, &c);
    notify(ctx, r, row);
    r->support = (uint8_t)row[DUTY_SUPPORT];
    r->state = (uint8_t)row[DUTY_STATE];
    if (r->token == shift.selected) {
        v[PH_DUTY_SELECTED] = r->token;
        v[PH_DUTY_AGE] = (int32_t)((ctx->now_ms - r->seen_ms) / 1000U);
        if (!inquiry && peo_law_has_incident(c.incident)) duty_evidence_confirm(p->ref, c.incident);
        duty_evidence_publish(p->ref, v);
    }
    ++v[PH_DUTY_COUNT];
}

/* 只在更新手机遥测时重建，主案优先占一格。手机只能取得临时编号和相对方位。 */
void mod_duty_publish(const PeoFrameCtx *ctx, PeoPhoneState *out) {
    int32_t *v = out->value;
    peo_memset(v + PH_DUTY_SET, 0, (PH_DUTY_KEY + 1 - PH_DUTY_SET) * sizeof(*v));
    peo_memset(v + PH_DUTY_SWAT, 0, (PH_DUTY_EVENT_ACTIVE + 1 - PH_DUTY_SWAT) * sizeof(*v));
    peo_memset(v + PH_DUTY_ID, 0, (PH_CALLOUT_MASK - PH_DUTY_ID) * sizeof(*v));
    peo_memset(v + PH_DUTY_EVIDENCE, 0, (PH_DUTY_VERDICT+1 - PH_DUTY_EVIDENCE) * sizeof(*v));
    peo_memset(v + PH_DUTY_AGE, 0, (PH_COUNT - PH_DUTY_AGE) * sizeof(*v));
    v[PH_DUTY_AGENCY] = preferences.agency;
    v[PH_DUTY_UNIFORM] = preferences.uniform;
    v[PH_DUTY_DRESS] = duty_uniform_state();
    duty_board_location(ctx, v);
    v[PH_DUTY_REASON] = eligible(ctx);
    if (v[PH_DUTY_REASON] != DUTY_OK && v[PH_DUTY_REASON] != DUTY_STATION &&
        v[PH_DUTY_REASON] != DUTY_SUSPENDED) {
        shift.key = 0;
        return;
    }
    if (shift.published_car != duty_fleet_car() || shift.published_buddy != duty_fleet_buddy() ||
        shift.published_post != v[PH_DUTY_POST]) shift.key = 0;
    shift.published_car = duty_fleet_car();
    shift.published_buddy = duty_fleet_buddy();
    shift.published_post = v[PH_DUTY_POST];
    /* 上下班也绑定到玩家代际。命令滞留期间换人、下班再上岗都必须重新点击。 */
    if (!shift.key || !peo_ref_equal(shift.key_owner, ctx->player_ref)) {
        if (last_shift == INT32_MAX / 2) return;
        shift.key_owner = ctx->player_ref;
        shift.key = 2 * ++last_shift + !ctx->player_on_duty;
    }
    v[PH_DUTY_KEY] = shift.key;
    if (!ctx->player_on_duty || !peo_ref_equal(ctx->player_ref, shift.player)) return;
    v[PH_DUTY_ACTIVE] = 1;
    v[PH_DUTY_ROLE] = shift.role;
    v[PH_DUTY_IDENTITY] = shift.identity.status;
    v[PH_DUTY_BADGE] = shift.identity.badge;
    v[PH_DUTY_CAR] = duty_fleet_car();
    v[PH_DUTY_BUDDY] = duty_fleet_buddy();
    DutyRow next[PEO_DUTY_MAX];
    PeoEntityRef primary = {0};
    for (int j = 0; j < shift.count; ++j)
        if (shift.rows[j].token == shift.selected) primary = shift.rows[j].ref;
    if (peo_ref_valid(primary)) {
        DutyRow *prev = duty_row(shift.selected);
        int sampled = 0;
        PeoPedSnap recovered;
        if (peo_law_duty_snapshot(ctx, primary, &recovered))
            append_case(ctx, &recovered, 1, next, v);
        else for (int i = 0; i < ctx->ped_count; ++i) {
            if (!peo_ref_equal(primary, ctx->peds[i].ref)) continue;
            sampled = 1;
            append_case(ctx, &ctx->peds[i], 0, next, v);
            break;
        }
        if (!sampled && !v[PH_DUTY_COUNT] && prev && prev->inquiry &&
            ctx->now_ms - prev->sampled_ms <= 1500U && peo_ent_exists(primary) &&
            !peo_ent_is_dead(primary) && duty_evidence_matches(primary)) {
            /* No commands without a current sample. Preserve only the last sight. */
            next[0] = *prev;
            v[PH_DUTY_COUNT] = 1;
            v[PH_DUTY_AT(0,DUTY_TOKEN)] = v[PH_DUTY_SELECTED] = prev->token;
            v[PH_DUTY_AT(0,DUTY_KIND)] = prev->kind;
            v[PH_DUTY_AT(0,DUTY_STATE)] = DUTY_INQUIRY;
            v[PH_DUTY_AT(0,DUTY_METERS)] = (int)peo_dist(ctx->player_pos, prev->last_seen);
            v[PH_DUTY_AT(0,DUTY_BEARING)] = duty_direction(ctx->player_pos, prev->last_seen);
            v[PH_DUTY_AGE] = (int)((ctx->now_ms - prev->seen_ms) / 1000U);
            duty_evidence_publish(primary, v);
        }
    }
    /* A crowd entering the scan cannot evict a still-valid invitation. */
    DutyRow *offered=duty_row(duty_board_offered_actor());
    if (offered && !peo_ref_equal(primary,offered->ref)) {
        for (int i=0;i<ctx->ped_count;++i) {
            const PeoPedSnap *p=ctx->peds+i;
            if (p->slot==offered->slot && peo_ref_equal(p->ref,offered->ref)) {
                append_case(ctx,p,0,next,v);
                break;
            }
        }
    }
    for (int i = 0; i < ctx->ped_count && v[PH_DUTY_COUNT] < PEO_DUTY_MAX; ++i) {
        if (!peo_ref_equal(primary, ctx->peds[i].ref))
            append_case(ctx, &ctx->peds[i], 0, next, v);
    }
    shift.ready = 1;
    if (shift.selected && !v[PH_DUTY_SELECTED] && duty_field_stage() == DUTY_F_TRANSFER) {
        /* Wait for an actual receipt, even if LAW has already hidden the row. */
        v[PH_DUTY_FIELD] = DUTY_F_TRANSFER;
        duty_board_publish(ctx, v);
        return;
    }
    if (shift.selected && !v[PH_DUTY_SELECTED]) {
        DutyRow *missing = duty_row(shift.selected);
        if (missing) {
            int neutralized = peo_law_case_closed(missing->ref, missing->incident) ||
                              (peo_ent_exists(missing->ref) &&
                               (peo_ent_is_dead(missing->ref) || peo_ped_is_fatally_injured(missing->ref)));
            if (neutralized) {
                duty_career_review(missing->kind, 9, 1);
                mod_callouts_complete(ctx, missing->serial);
                peo_logf("[Duty] 主案嫌犯已失能/清案，正常结案 case=%d id=0x%X",
                         missing->token, missing->incident);
            } else {
                if (missing->serial) mod_callouts_reply(ctx, missing->serial, 0);
                duty_career_review(missing->kind, 8, 0);
            }
        }
        duty_field_reset(ctx);
        duty_board_idle(ctx->now_ms);
    }
    shift.count = v[PH_DUTY_COUNT];
    shift.selected = v[PH_DUTY_SELECTED];
    peo_memcpy(shift.rows, next, shift.count * sizeof(next[0]));
    v[PH_DUTY_FIELD] = duty_field_stage();
    duty_board_publish(ctx, v);
    /* 免接单自动绑定：调度指派了有效嫌犯行时立刻设为主案并建档，无需手动接警 */
    int auto_tok = duty_board_take_auto_focus();
    if (auto_tok > 0 && !shift.selected && duty_field_stage() < DUTY_F_CUFFED) {
        DutyRow *ar = duty_row(auto_tok);
        if (ar && (ar->inquiry || peo_law_has_incident(ar->incident))) {
            for (int i = 0; i < ctx->ped_count; ++i) {
                const PeoPedSnap *p = &ctx->peds[i];
                PeoDutyCase c;
                if (!peo_ref_equal(p->ref, ar->ref)) continue;
                if (ar->inquiry) {
                    if (peo_law_duty_case(p, &c) || !inquiry_case(ctx, p, ar, &c) || !matches(ar, p, &c)) break;
                } else if (!peo_law_duty_case(p, &c) || !matches(ar, p, &c) || c.custody) break;
                const PeoCalloutInfo *co = mod_callouts_actor(p->ref, p->slot);
                int cid = ar->serial && co->serial == ar->serial ? co->id : 0;
                if (ar->serial && (!cid || !mod_callouts_reply(ctx, ar->serial, 1))) break;
                duty_field_reset(ctx);
                start_file(ctx, p, cid, cid ? co->seed : c.reported_ms ^ p->slot);
                if (!ar->inquiry) duty_evidence_confirm(p->ref, c.incident);
                if (!ar->counted && !received(ar)) {
                    duty_career_taken();
                    ar->counted = 1;
                    v[PH_DUTY_TAKEN] = peo_ctrl()->career.taken;
                }
                shift.selected = auto_tok;
                v[PH_DUTY_SELECTED] = auto_tok;
                v[PH_DUTY_AGE] = (int32_t)((ctx->now_ms - ar->seen_ms) / 1000U);
                duty_evidence_publish(p->ref, v);
                peo_logf("[Duty] auto_dispatch case=%d id=0x%X", auto_tok, c.incident);
                break;
            }
        }
    }
}

static int inspect(const PeoFrameCtx *ctx) {
    if (mod_duty_busy() || shift.count >= PEO_DUTY_MAX) return 0;
    const PeoPedSnap *pick = NULL;
    float best = 35.f*35.f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = ctx->peds + i;
        float d = peo_dist_sq(ctx->player_pos, p->pos);
        if (!(d <= best) || !query_actor(p) || !query_visible(ctx, p) ||
            !peo_ped_is_human(p->ref) || !peo_ped_is_ambient(p->ref) ||
            peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref) ||
            peo_ref_equal(p->ref, ctx->duty_buddy) || peo_law_report_pending(p->ref) ||
            duty_evidence_verdict(p->ref) || mod_callouts_member(p->ref)) continue;
        if (p->in_vehicle) {
            PeoEntityRef car = peo_ped_get_vehicle(p->ref);
            if (!peo_ref_valid(car) || !peo_ref_equal(p->ref, peo_veh_ped_in_seat(car, -1))) continue;
        }
        pick = p;
        best = d;
    }
    if (!pick) return 0;
    int token = duty_next_token();
    if (!token) return 0;
    start_file(ctx, pick, 0, ctx->now_ms ^ pick->slot);
    if (!duty_evidence_subject(pick)) return 0;
    duty_board_busy(ctx);
    shift.rows[shift.count++] = (DutyRow){.token=token, .ref=pick->ref, .slot=pick->slot,
        .incident=PEO_INCIDENT_NONE, .manual=1, .inquiry=1, .counted=1, .state=DUTY_INQUIRY,
        .kind=DUTY_CALLOUT_BASE, .reported_ms=ctx->now_ms, .seen_ms=ctx->now_ms, .sampled_ms=ctx->now_ms, .last_seen=pick->pos};
    duty_career_taken();
    shift.selected = token;
    return 1;
}

int mod_duty_command(PeoFrameCtx *ctx, int field, int value) {
    if (!peo_duty_field(field) || !peo_phone_valid(field, value)) return 0;
    mod_duty_update(ctx);
    if (peo_duty_preference(field)) {
        if (ctx->player_on_duty || !ctx->player_valid || ctx->mission_suspended ||
            !(shift.key & 1) || !peo_ref_equal(ctx->player_ref, shift.key_owner)) return 0;
        if (field == PH_DUTY_AGENCY) preferences.agency = value;
        else preferences.uniform = value;
        shift.key = 0; /* A pending sign-in still has the previous choice's key. */
        return 1;
    }
    if (field == PH_DUTY_SET || field == PH_DUTY_SWAT || field == PH_DUTY_PIN ||
        field == PH_DUTY_GARAGE || field == PH_DUTY_PARTNER) {
        if (value != shift.key || !peo_ref_equal(shift.key_owner, ctx->player_ref)) {
            if (field == PH_DUTY_GARAGE || field == PH_DUTY_PARTNER)
                peo_logf("[Duty] fleet rejected field=%d stale=%d owner=%d active=%d", field,
                         value != shift.key, peo_ref_equal(shift.key_owner, ctx->player_ref), ctx->player_on_duty);
            return 0;
        }
        int reason = eligible(ctx);
        if (field == PH_DUTY_PIN) {
            if (reason != DUTY_OK && reason != DUTY_STATION && reason != DUTY_SUSPENDED) return 0;
            if (!duty_station_pin(ctx)) return 0;
            shift.key = 0;
            return 1;
        }
        if (field == PH_DUTY_GARAGE || field == PH_DUTY_PARTNER) {
            if (!ctx->player_on_duty || shift.published_car != duty_fleet_car() ||
                shift.published_buddy != duty_fleet_buddy()) {
                peo_logf("[Duty] fleet state changed field=%d active=%d car=%d/%d buddy=%d/%d", field,
                         ctx->player_on_duty, shift.published_car, duty_fleet_car(),
                         shift.published_buddy, duty_fleet_buddy());
                return 0;
            }
            if (!duty_fleet_command(ctx, field, shift.role)) return 0;
            shift.key = 0;
            duty_fleet_refs(ctx);
            return 1;
        }
        int start = value & 1;
        if (start == ctx->player_on_duty || (field == PH_DUTY_SWAT && !start)) return 0;
        DutyIdentity identity = {0};
        if (start && (reason != DUTY_OK || duty_takeover_switching() ||
                      !duty_identity_begin(&identity, ctx))) return 0;
        if (!start) {
            if (duty_field_stage() == DUTY_F_TRANSFER) return 0;
            if (shift.selected && duty_row(shift.selected))
                duty_career_review(duty_row(shift.selected)->kind, 8, 0);
            if (duty_takeover_active()) {
                /* 发起高空切换镜头平滑切回原主角，落地后再完成下岗清理 */
                duty_takeover_begin_exit(ctx);
                shift.key = 0;
                return 1;
            }
        }
        mod_duty_reset(ctx);
        ctx->duty_threat = (PeoEntityRef){0};
        if (start) {
            shift.identity = identity;
            shift.player = ctx->player_ref;
            shift.role = field == PH_DUTY_SWAT ? DUTY_ROLE_SWAT : DUTY_ROLE_PATROL;
            ctx->duty_agency = (uint8_t)preferences.agency;
            /* 寻找场上已有通缉嫌犯作为选警重心；废除换装，直接高空切换接管真实警员 */
            PeoVec3 hint = ctx->player_pos;
            int has_hint = 0;
            float best_d2 = 320.f * 320.f;
            for (int i = 0; i < ctx->ped_count; ++i) {
                const PeoPedSnap *p = &ctx->peds[i];
                if (!p->wanted_level || p->is_dead || p->is_cop || p->is_player || p->is_partner) continue;
                float d2 = peo_dist_sq(p->pos, ctx->player_pos);
                if (d2 < best_d2) { best_d2 = d2; hint = p->pos; has_hint = 1; }
            }
            duty_takeover_begin_shift(ctx, preferences.agency, shift.role, hint, has_hint);
            duty_board_start(ctx->now_ms);
        }
        ctx->player_on_duty = (uint8_t)start;
        if (start) peo_law_update_player_shield(ctx);
        peo_logf("[Duty] role=%d agency=%d takeover_stage=%d", shift.role,
                 preferences.agency, duty_takeover_stage());
        return 1;
    }
    if (!ctx->player_on_duty || duty_field_stage() == DUTY_F_TRANSFER) return 0;
    if (field == PH_DUTY_BUY) {
        if (!shift.key || value != shift.key || mod_duty_busy() || !duty_station_near(ctx->player_pos) ||
            !duty_identity_same(&shift.identity, ctx) || !duty_fleet_buy(ctx, shift.role)) return 0;
        shift.key = 0;
        return 1;
    }
    if (field == PH_DUTY_EQUIP) {
        if (value != shift.key || shift.issued || mod_duty_busy() || !duty_station_near(ctx->player_pos) ||
            !duty_fleet_equip(ctx, shift.role)) return 0;
        shift.issued = 1;
        shift.key = 0;
        return 1;
    }
    if (field == PH_DUTY_INSPECT) return value == shift.key && inspect(ctx);
    if (field == PH_DUTY_LEAVE) {
        if (shift.selected != value) return duty_board_leave(ctx, value);
        DutyRow *leaving = duty_row(value);
        if (leaving) {
            duty_career_review(leaving->kind, 8, 0);
            if (leaving->serial) mod_callouts_reply(ctx, leaving->serial, 0);
        }
        duty_field_reset(ctx);
        shift.selected = 0;
        ctx->duty_threat = (PeoEntityRef){0};
        duty_board_idle(ctx->now_ms);
        return 1;
    }
    if (field == PH_DUTY_ACCEPT || field == PH_DUTY_DECLINE) {
        int result = duty_board_respond(ctx, value, field == PH_DUTY_ACCEPT);
        if (result != 2) return result;
        field = PH_DUTY_FOCUS;
    }
    DutyRow *r = duty_row(value);
    if (!r || (!r->inquiry && !peo_law_has_incident(r->incident))) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        PeoDutyCase c;
        if (!peo_ref_equal(p->ref, r->ref)) continue;
        if (r->inquiry) {
            if (peo_law_duty_case(p, &c) || !inquiry_case(ctx, p, r, &c) || !matches(r, p, &c)) return 0;
        } else if (!peo_law_duty_case(p, &c) || !matches(r, p, &c)) return 0;
        if (field == PH_DUTY_FOCUS) {
            if (c.custody || duty_field_stage() >= DUTY_F_CUFFED || shift.selected == value) return 0;
            const PeoCalloutInfo *co = mod_callouts_actor(p->ref,p->slot);
            int id = r->serial && co->serial == r->serial ? co->id : 0;
            if (r->serial && (!id || !mod_callouts_reply(ctx, r->serial, 1))) return 0;
            duty_field_reset(ctx);
            DutyRow *previous = duty_row(shift.selected);
            if (previous && previous->serial && previous->serial!=r->serial)
                mod_callouts_reply(ctx,previous->serial,0);
            start_file(ctx, p, id, id ? co->seed : c.reported_ms ^ p->slot);
            if (!r->inquiry) duty_evidence_confirm(p->ref, c.incident);
            if (!mod_callouts_opponent(p->ref)) duty_board_busy(ctx);
            if (!r->counted && !received(r)) { duty_career_taken(); r->counted = 1; }
            shift.selected = value;
            ctx->duty_threat = (PeoEntityRef){0};
            peo_logf("[Duty] focus case=%d id=0x%X", value, c.incident);
            return 1;
        }
        if (shift.selected != value) return 0;
        if ((field >= PH_DUTY_STOP && field <= PH_DUTY_HANDOVER) ||
            (field >= PH_DUTY_ID && field <= PH_DUTY_RELIEVE)) {
            if (!duty_field_owns(p->ref) && (c.custody || !c.visible)) return 0;
            int relieve = field == PH_DUTY_RELIEVE;
            int ok = duty_field_command(ctx, relieve ? PH_DUTY_HANDOVER : field, p, c.incident,
                                        duty_station_near(ctx->player_pos));
            if (relieve && ok) shift.relieving = 1;
            duty_finish_case(ctx);
            return ok;
        }
        if (field != PH_DUTY_BACKUP || r->inquiry || c.custody || !c.visible ||
            !peo_law_police_sight(ctx, r->ref, c.incident)) return 0;
        int sent = peo_law_reinforce(ctx, r->ref, c.last_seen);
        peo_logf("[Duty] backup case=%d id=0x%X requested=%d", value, c.incident, sent);
        return sent;
    }
    return 0;
}

/* The panel cannot redirect an old offer to a new primary. An actual police
 * reinforcement stays in the same LAW budget as the phone.
 * Unassigned officers and on-site services instead respond to the player. */
int mod_duty_backup_status(const PeoFrameCtx *ctx, int kind) {
    if (!ctx || !ctx->player_on_duty || !ctx->player_valid || ctx->mission_suspended ||
        ctx->player_wanted_level || !peo_ref_equal(ctx->player_ref, shift.player) ||
        (unsigned)kind >= DUTY_BACKUP_COUNT) return DUTY_BACKUP_UNAVAILABLE;
    const DutyRow *r = duty_row(shift.selected);
    if (shift.selected && !r && kind != DUTY_BACKUP_CANCEL) return DUTY_BACKUP_UNAVAILABLE;
    if (kind == DUTY_BACKUP_POLICE && r && !r->inquiry) {
        if (r->state != DUTY_VISIBLE || duty_field_stage() >= DUTY_F_CUFFED)
            return DUTY_BACKUP_UNAVAILABLE;
        if (r->support == DUTY_ARRIVED) return DUTY_BACKUP_ON_SCENE;
        if (r->support == DUTY_APPROACHING) return DUTY_BACKUP_EN_ROUTE;
        if ((r->support == DUTY_REQUESTED || r->support == DUTY_INITIAL) &&
            ctx->now_ms - r->dispatch_ms < LAW_REINFORCE_GAP_MS) return DUTY_BACKUP_COOLDOWN;
    }
    if (kind == DUTY_BACKUP_CHASE && (!r || r->inquiry || r->state != DUTY_VISIBLE ||
        !peo_law_has_incident(r->incident) || duty_field_stage() >= DUTY_F_CUFFED))
        return DUTY_BACKUP_UNAVAILABLE;
    return duty_backup_status(ctx, kind, mod_duty_subject());
}

int mod_duty_backup(PeoFrameCtx *ctx, int kind, int token) {
    if (!ctx || token != shift.selected || mod_duty_backup_status(ctx, kind) != DUTY_BACKUP_READY ||
        eligible(ctx) != DUTY_OK) return 0;
    DutyRow *r = duty_row(token);
    if (kind == DUTY_BACKUP_POLICE && r && !r->inquiry)
        return mod_duty_command(ctx, PH_DUTY_BACKUP, token);
    if (kind == DUTY_BACKUP_POLICE && !token && peo_ref_valid(ctx->duty_threat) &&
        mod_callouts_opponent(ctx->duty_threat)) {
        if (!shift.key) return 0;
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = ctx->peds + i;
            PeoDutyCase c;
            if (peo_ref_equal(ctx->duty_threat, p->ref) && peo_law_duty_case(p, &c) &&
                c.visible && !c.custody && peo_law_has_incident(c.incident) &&
                peo_law_police_sight(ctx, p->ref, c.incident))
                return peo_law_reinforce(ctx, p->ref, c.last_seen);
        }
        return 0;
    }
    if (kind == DUTY_BACKUP_CHASE) {
        if (!r || !peo_law_police_sight(ctx, r->ref, r->incident)) return 0;
        int matched = 0;
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            PeoDutyCase c;
            if (peo_ref_equal(p->ref, r->ref) && p->in_vehicle && peo_law_duty_case(p, &c) &&
                !c.custody && c.visible && matches(r, p, &c)) { matched = 1; break; }
        }
        if (!matched) return 0;
    }
    return duty_backup_request(ctx, kind, mod_duty_subject());
}
