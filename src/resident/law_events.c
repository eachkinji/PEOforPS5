#include "law_events.h"
#include "crime_evidence.h"
#include "law_dispatch.h"
#include "dispatch_radio.h"
#include "mod_arrest.h"
#include "mod_callvcpd.h"
#include "mod_gang_hit.h"
#include "mod_npc_crime.h"
#include "mod_police_ai.h"
#include "police_assignment.h"
#include "patrol_progress.h"

#define LAW_BACKUP_RADIUS 35.f
#define LAW_FORGET_MS 30000U
#define LAW_IDLE_MS 45000U
#define LAW_MAX_REPORT_MS 360000U
#define LAW_SUBMIT_GAP_MS 250U
#define LAW_PREPARE_RETRY_MS 500U
#define LAW_CASES (PEO_MAX_SCANNED_PEDS + 16)

typedef struct LawCase {
    PeoEntityRef ref;
    uint32_t incident, seen_ms, reported_ms, last_sight_ms;
    LawDispatch dispatch;
    uint32_t last_active_ms, clear_ms, clear_cop_slot, renewed_ms;
    uint32_t crime, report_slot;
    int32_t receipt_native;
    const void *report_actor;
    const char *receipt_check; /* 最近一次复核走到的分支，仅用于超时日志。 */
    const char *pursuit_hold; /* 同案同原因只记录一次，接受派警后复位。 */
    uint8_t requested_stars, position_pending, transport_budget_logged, accomplice, shared_dispatch;
    PeoVec3 last_pos, last_seen_pos; /* 上次写回位置与最新目击位置相互独立 */
    uint32_t pos_ms, escalation_ms;
    uint8_t escalation_stars, renewed, pending_impact, pending_gun_stars, pending_gun_assault;
    uint8_t reported, spotted, closed, wanted, clear_attempts, arrest_request, visible, manual;
    uint8_t preparing, via_crime, confirmed_sight;
    uint32_t prepare_ms, receipt_incident;
} LawCase;

static LawCase cases[LAW_CASES];
/* 警员在本帧直接看见的行为。外部案件只记录目击，不创建或认领案件。 */
typedef struct DirectSight {
    PeoEntityRef ref;
    uint32_t incident;
} DirectSight;
static DirectSight direct_sights[PEO_MAX_SCANNED_PEDS];
static int direct_count;
static PeoEntityRef world_player;
static uint32_t cleared_ms, pending_ms, last_world_ms;
static uint8_t had_circle, cooldown, pending_circle, world_paused;
static uint8_t g_submit_clock_set;
static uint32_t g_last_submit_ms;

static int excluded_crew(uint32_t slot) {
    return peo_is_gang_member_slot(slot) &&
           (!peo_ctrl() || !peo_ctrl()->cfg.crime_report_gang_members);
}

int peo_law_eligible(const PeoPedSnap *p) {
    return peo_ref_valid(p->ref) && !p->is_player && !p->is_partner && !p->is_cop &&
           !p->is_dead && !p->is_cuffed && !p->is_being_arrested &&
           !peo_is_virtual_anchor_slot(p->slot) && !excluded_crew(p->slot) &&
           !peo_is_suspect_in_arrest_session(p->slot);
}

static const PeoPedSnap *snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    for (int i = 0; i < ctx->ped_count; ++i)
        if (peo_ref_equal(ctx->peds[i].ref, ref)) return &ctx->peds[i];
    return NULL;
}

static LawCase *find_case(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return NULL;
    for (int i = 0; i < LAW_CASES; ++i)
        if (peo_ref_equal(cases[i].ref, ref)) return &cases[i];
    return NULL;
}

/* 收队、离车和出流时，原案号可能仍挂在已经换主的组件上。
 * 不保留组件指针，重新核对原人、槽位、组件归属及已确认的案号。 */
static int original_actor(const LawCase *c, const void *ped, uint32_t slot) {
    return !c || !c->reported || (c->report_actor == ped && c->report_slot == slot);
}

static int matches_component(void *law, const void *ped, uint32_t incident) {
    return peo_c4a_owned_by(law, ped) &&
           (!peo_law_has_incident(incident) || peo_c4a_get_incident_id(law) == incident);
}

/* 先认人，再认案号。提交后同一帧的快照可能还没有星级和 C4A 句柄。 */
static LawCase *response_case(const PeoPedSnap *p) {
    if (!p || !p->slot || !p->ptr || p->is_player || p->is_cop || p->is_dead || p->is_cuffed)
        return NULL;
    LawCase *c = find_case(p->ref);
    if (!c || !c->reported || c->closed || (c->via_crime && !peo_law_has_incident(c->incident)) ||
        c->report_actor != p->ptr || c->report_slot != p->slot ||
        (peo_law_has_incident(p->incident_id) && p->incident_id != c->incident)) return NULL;
    return c;
}

int peo_law_response(const PeoPedSnap *p, PeoLawResponse *out) {
    LawCase *c = response_case(p);
    if (!out || !c || !peo_law_eligible(p) || !peo_law_same_target(p->ref, p->ptr, p->slot) ||
        !matches_component(peo_get_c4a(p->slot), p->ptr, c->incident)) return 0;
    uint8_t stars = p->wanted_level ? p->wanted_level : c->requested_stars;
    *out = (PeoLawResponse){.pos=c->last_seen_pos, .reported_ms=c->reported_ms, .stars=stars,
                            .nonlethal=stars == 1 && c->arrest_request, .visible=c->confirmed_sight};
    return 1;
}

int peo_law_manual_receipt(PeoEntityRef ref, uint32_t slot, uint32_t reported_ms, uint32_t *incident) {
    LawCase *c = find_case(ref);
    if (!incident || !c || !c->reported || !c->manual || c->closed || c->report_slot != slot ||
        c->reported_ms != reported_ms || !peo_law_same_target(ref, (void *)c->report_actor, slot)) return 0;
    void *law = peo_get_c4a(slot);
    if (!matches_component(law, c->report_actor, c->incident)) return 0;
    *incident = peo_law_has_incident(c->incident) ? c->incident : PEO_INCIDENT_NONE;
    return 1;
}

int peo_law_case_owned(PeoEntityRef ref, uint32_t incident) {
    LawCase *c = find_case(ref);
    return peo_law_has_incident(incident) && c && c->reported && c->incident == incident;
}

int peo_law_case_closed(PeoEntityRef ref, uint32_t incident) {
    LawCase *c = find_case(ref);
    return peo_law_has_incident(incident) && c && c->closed && c->incident == incident;
}

static LawCase *search_case(PeoEntityRef ref, uint32_t incident) {
    if (!peo_law_has_incident(incident) || !peo_ctrl()) return NULL;
    LawCase *c = find_case(ref);
    return c && c->reported && !c->closed && c->incident == incident ? c : NULL;
}

/* Legacy response settings only affect the decision to request backup.
 * Neither the map nor police routes can use them to reveal a position. */
static int legacy_backup_anywhere(void) {
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    return cfg->pursuit_response_mode == PEO_RESPONSE_LEGACY && !cfg->law_last_seen_search;
}

int peo_law_searching(PeoEntityRef ref, uint32_t incident) {
    LawCase *c = search_case(ref, incident);
    return c && !c->confirmed_sight;
}

PeoVec3 peo_law_search_center(const PeoPedSnap *p) {
    LawCase *c = search_case(p->ref, p->incident_id);
    return c ? c->last_seen_pos : p->pos;
}

int peo_law_witnessed_now(const PeoPedSnap *p) {
    for (int i = 0; i < direct_count; ++i)
        if (direct_sights[i].incident == p->incident_id &&
            peo_ref_equal(direct_sights[i].ref, p->ref)) return 1;
    return 0;
}

/* 警察 AI 在刷新案件后仍可能直接目击袭击。不可复用增援去重位 spotted。 */
void peo_law_note_sighting(const PeoPedSnap *p) {
    /* 首次目击经常比游戏分配案号早一帧。仅记录本帧的真实目击，不认领案件。 */
    if (direct_count < PEO_MAX_SCANNED_PEDS && !peo_law_witnessed_now(p))
        direct_sights[direct_count++] = (DirectSight){p->ref, p->incident_id};
    LawCase *c = response_case(p);
    if (!c) return;
    c->last_seen_pos = p->pos;
    c->last_sight_ms = last_world_ms;
    c->visible = c->confirmed_sight = 1;
}

/* 只靠距离或无遮挡不能让背对嫌犯的警员持续更新地图。枪声可另行引起注意。 */
int peo_law_cop_facing(const PeoPedSnap *cop, PeoVec3 target) {
    return crime_evidence_facing(cop, target);
}

enum OfficerFilter { NEARBY, AVAILABLE };
static int officers_in_sight(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                             float radius, enum OfficerFilter filter, int needed) {
    if (!ctx || !(radius > 0.f)) return 0;
    const PeoPedSnap *suspect = snapshot(ctx, ref);
    if (!suspect || !original_actor(find_case(ref), suspect->ptr, suspect->slot) ||
        !peo_ped_snapshot_current(suspect)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (!cop->is_cop || !(peo_dist_sq(cop->pos, pos) <= radius * radius) ||
            !crime_evidence_officer(ctx, cop)) continue;
        if (filter == NEARBY && !peo_law_cop_facing(cop, pos)) continue;
        if (filter == AVAILABLE) {
            /* 路过警员可以目击，但不能同时抵扣多个案件的增援需求。 */
            int assigned = peo_law_has_incident(cop->incident_id);
            if ((assigned && cop->incident_id != suspect->incident_id) ||
                mod_police_ai_busy_elsewhere(cop->ref, ref))
                continue;
            if (peo_ped_is_in_combat(cop->ref)) {
                if (!peo_ped_in_combat_with(cop->ref, ref)) continue;
            } else if (!assigned && !mod_police_ai_engaged_with(cop->ref, ref)) {
                if (!police_assignment_contact(ctx, cop, suspect, peo_ctrl()->cfg.arrest_cop_detect_radius) ||
                    !peo_task_can_issue(cop->ref) || peo_ped_is_fleeing(cop->ref) ||
                    peo_ped_is_shooting(cop->ref) || peo_ped_is_in_melee(cop->ref)) continue;
            }
        }
        if (crime_evidence_cop_los(ctx, cop, suspect) && --needed == 0) return 1;
    }
    return 0;
}

int peo_law_cop_nearby(const PeoFrameCtx *ctx, const PeoPedSnap *p, float radius) {
    return officers_in_sight(ctx, p->ref, p->pos, radius, NEARBY, 1);
}

/* 旁观者的镜头不能向警方连续提供定位。只采信在勤玩家的直接目击。 */
static int player_sees_wanted(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    if (!ctx || !ctx->player_valid || !ctx->player_on_duty || ctx->player_wanted_level || ctx->mission_suspended ||
        !peo_ref_valid(ctx->player_ref) || peo_ent_is_dead(ctx->player_ref))
        return 0;
    return peo_ent_on_screen(ref) && peo_ent_has_los(ctx->player_ref, ref);
}

PeoPoliceSight peo_law_sight_source(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    int accepted = response_case(p) != NULL;
    if ((accepted || (p->wanted_level && peo_law_has_incident(p->incident_id))) &&
        peo_law_eligible(p) && player_sees_wanted(ctx, p->ref)) return PEO_SIGHT_PLAYER;
    if (peo_ped_is_spotted_by_law(p->ref)) return PEO_SIGHT_NATIVE;
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    if (cfg->crime_enabled && cfg->crime_cop_spot_assist && (ctx->active_incidents || accepted) &&
        peo_law_eligible(p) && peo_law_cop_nearby(ctx, p, cfg->crime_cop_spot_radius))
        return PEO_SIGHT_NEAR;
    if (peo_law_witnessed_now(p)) return PEO_SIGHT_DIRECT;
    return PEO_SIGHT_NONE;
}

/* The native spotted flag can outlive actual line of sight. Preserve the
 * engine's pursuit state, but never infer a fresh position from it alone. */
int peo_law_position_witnessed(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoPoliceSight sight) {
    return sight == PEO_SIGHT_DIRECT || sight == PEO_SIGHT_NEAR || sight == PEO_SIGHT_PLAYER ||
           (sight == PEO_SIGHT_NATIVE && (peo_law_witnessed_now(p) ||
            peo_law_cop_nearby(ctx, p, peo_ctrl()->cfg.ai_gun_witness_radius)));
}

/* 快照缺样仍须核对原人、槽位、组件及案号。玩家目击与快照内优先级相同。 */
static PeoPoliceSight sight_without_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref,
                                             uint32_t incident, const LawCase *saved) {
    if (!peo_ctrl() || !peo_ent_exists(ref)) return PEO_SIGHT_NONE;
    void *ptr = peo_resolve_entity_ref(&ref);
    uint32_t slot = ptr ? peo_entity_slot(ptr) : 0U;
    if (!slot || !original_actor(saved, ptr, slot)) return PEO_SIGHT_NONE;
    void *c4a = peo_get_c4a(slot);
    if (!matches_component(c4a, ptr, incident) || peo_c4a_get_wanted_level(c4a) < 1)
        return PEO_SIGHT_NONE;
    if (player_sees_wanted(ctx, ref)) return PEO_SIGHT_PLAYER;
    return peo_ped_is_spotted_by_law(ref) ? PEO_SIGHT_NATIVE : PEO_SIGHT_NONE;
}

int peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t incident) {
    if (!ctx || !peo_ctrl() || !peo_law_has_incident(incident) || !peo_ref_valid(ref)) return 0;
    const PeoPedSnap *p = snapshot(ctx, ref);
    LawCase *saved = find_case(ref);
    if (!p) return sight_without_snapshot(ctx, ref, incident, saved) != PEO_SIGHT_NONE;
    if (p->incident_id != incident || !original_actor(saved, p->ptr, p->slot) ||
        !peo_law_same_target(ref, p->ptr, p->slot) ||
        !matches_component(peo_get_c4a(p->slot), p->ptr, incident)) return 0;
    LawCase *c = search_case(ref, incident);
    return c && !legacy_backup_anywhere() ? c->visible : peo_law_sight_source(ctx, p) != PEO_SIGHT_NONE;
}

/* 阶梯升到五星默认需要 415 秒。确认在逃或玩家亲眼看着原案嫌犯时，
 * 即使短暂停车丢掉追捕槽，也不能因报案满六分钟清案。续期不重置派警轮次。 */
static void renew_observed_case(LawCase *c, uint32_t now) {
    c->renewed = 1;
    c->renewed_ms = c->last_active_ms = now;
}

static int report_expired(const LawCase *c, uint32_t now) {
    return now - c->reported_ms >= LAW_MAX_REPORT_MS &&
           (!c->renewed || now - c->renewed_ms >= LAW_IDLE_MS);
}

static void maintain_case(const PeoFrameCtx *ctx, const PeoPedSnap *p, LawCase *c);
static int issue_dispatch(const PeoFrameCtx *ctx, LawCase *c, LawDispatchKind kind);

/* LAW 与 C4A 案号可以任意顺序到达。先有 LAW 就立即按原案派警；
 * 两种案号都未到才允许一次犯罪记录恢复。恢复后仍要等候 LAW 回执。 */
static void recover_unbound_case(const PeoFrameCtx *ctx, const PeoPedSnap *p, LawCase *c) {
    if (!c->reported || c->closed || !c->crime ||
        peo_law_has_incident(c->incident) || peo_law_has_incident(p->incident_id)) return;
    /* A/B/C 只观察原始首报。关联线索也不补交虚构的个人犯罪。
     * 在计算时限前标出不可补交，避免落入逐帧重查。 */
    unsigned mode = peo_ctrl()->cfg.pursuit_response_mode;
    if (c->accomplice || (mode != PEO_RESPONSE_LEGACY && mode != PEO_RESPONSE_ASSISTED))
        c->dispatch.recovery_blocked = 1;
    LawRetry retry = law_dispatch_retry(&c->dispatch, ctx->now_ms, c->reported_ms, 0);
    if (c->dispatch.issued) {
        c->receipt_check = "await_c4a";
        if (c->dispatch.acknowledged || ctx->now_ms - c->dispatch.last_attempt_ms < LAW_DISPATCH_RETRY_MS) return;
    } else if (retry == LAW_RETRY_WAIT) return;
    if (c->report_slot != p->slot || c->report_actor != p->ptr || p->ptr == ctx->player_ptr) {
        c->receipt_check = "identity_changed";
        return;
    }
    if (!peo_law_eligible(p) || peo_ref_equal(p->ref, ctx->player_ref) ||
        peo_ref_equal(p->ref, ctx->partner_ref)) {
        c->receipt_check = "ineligible";
        return;
    }
    if (p->wanted_level > c->requested_stars || (c->wanted && !p->wanted_level)) {
        c->receipt_check = "stars_changed";
        return;
    }
    c->dispatch.last_attempt_ms = ctx->now_ms;
    void *law = peo_law_report_component(p->ref, p->ptr, p->slot);
    if (!peo_c4a_owned_by(law, p->ptr) ||
        peo_law_has_incident(peo_c4a_get_incident_id(law)) ||
        peo_c4a_get_wanted_level(law) != p->wanted_level) {
        c->receipt_check = "component_changed";
        return;
    }
    if (peo_ped_is_cuffed(p->ref) || peo_ped_is_being_arrested(p->ref) ||
        peo_ped_incapacitated(ctx, p->ref)) {
        c->receipt_check = "unavailable";
        return;
    }
    int32_t native = peo_law_get_wanted_incident(p->ref);
    if (p->wanted_level || native >= 0) c->dispatch.acknowledged = 1;
    if (native >= 0) {
        if (c->receipt_native >= 0 && c->receipt_native != native) {
            c->receipt_check = "native_changed";
            return;
        }
        c->receipt_native = native;
        c->dispatch.recovery_blocked = 1; /* 见过 LAW 编号后不能再创建犯罪记录。 */
        c->receipt_check = mode == PEO_RESPONSE_NATIVE ||
                           c->dispatch.issued || issue_dispatch(ctx, c, LAW_FIRST_DISPATCH)
                         ? "await_c4a" : "dispatch_pending";
        return;
    }
    if (c->dispatch.issued) return;
    c->receipt_check = "no_native_id";
    if (retry != LAW_RETRY_ALLOW_RECOVERY) return;
    c->dispatch.recovery_blocked = 1;
    peo_logf("[Law] route=crime_recovery slot=0x%X stars=%u age=%u", p->slot,
             (unsigned)p->wanted_level, ctx->now_ms - c->reported_ms);
    peo_submit_report_crime(p->ref, c->last_seen_pos, c->crime);
}

/* 未收到原案号的举报仅在回执窗口内可认领。保留短期派警间隔，
 * 但即使目标一直在扫描范围外，也不能将迟到的新案当作自有案件。 */
static void expire_unbound_report(LawCase *c, uint32_t now) {
    if (c->reported && !peo_law_has_incident(c->incident) &&
        now - c->reported_ms >= (c->dispatch.acknowledged ? LAW_BIND_WAIT_MS : LAW_REPORT_WAIT_MS)) {
        peo_logf("[Law] suspect_unconfirmed slot=0x%X crime=0x%X manual=%u issued=%u age=%u last=%s",
                 c->report_slot, c->crime, (unsigned)c->manual, (unsigned)c->dispatch.issued,
                 now - c->reported_ms, c->receipt_check ? c->receipt_check : "not_checked");
        if (!c->manual && !c->wanted && !c->dispatch.issued && !c->dispatch.acknowledged &&
            c->receipt_native < 0)
            mod_npc_crime_unconfirmed(c->ref, c->report_slot, c->reported_ms);
        c->reported = c->arrest_request = c->wanted = c->closed = c->manual = 0;
        c->pending_impact = c->pending_gun_stars = c->pending_gun_assault = 0;
    }
}

/* 刚上报时可能尚未分配案件号。其后首次绑定不能清空出警计数。 */
static void bind_case(LawCase *c, PeoEntityRef ref, uint32_t incident, uint32_t now) {
    if (peo_law_has_incident(incident) && peo_law_has_incident(c->incident) &&
        c->incident != incident) peo_memset(c, 0, sizeof(*c));
    c->ref = ref;
    c->seen_ms = now;
    if (peo_law_has_incident(incident)) c->incident = incident;
}

/* 只补有明确指名记录的漏样，优先等回执者。既不驱逐其他角色，也不扩大相机扫描。 */
void peo_law_restore_targets(PeoFrameCtx *ctx) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended) return;
    if (ctx->duty_handoff && peo_ref_valid(world_player)) world_player = ctx->player_ref;
    if (!peo_ref_equal(world_player, ctx->player_ref)) return;
    unsigned budget = 8;
    for (int bound = 0; bound <= 1; ++bound) {
        for (int i = 0; i < LAW_CASES; ++i) {
            if (!budget || ctx->ped_count >= PEO_MAX_SCANNED_PEDS) return;
            const LawCase *c = &cases[i];
            if (!c->manual || !c->reported || c->closed || peo_law_has_incident(c->incident) != bound ||
                snapshot(ctx, c->ref)) continue;
            if (!bound && ctx->now_ms - c->reported_ms >=
                (c->dispatch.acknowledged ? LAW_BIND_WAIT_MS : LAW_REPORT_WAIT_MS)) continue;
            --budget;
            PeoPedSnap p = {0};
            if (peo_read_reported_ped(ctx, c->ref, c->report_actor, c->report_slot, &p) &&
                peo_ref_equal(c->ref, p.ref) && p.ptr == c->report_actor && p.slot == c->report_slot &&
                (!bound || !peo_law_has_incident(p.incident_id) || c->incident == p.incident_id))
                ctx->peds[ctx->ped_count++] = p;
        }
    }
}

/* 开火或撞警可能早于首报回执。只等原案，不重放目击位置、立案或派警。
 * 两种证据同时到期时最多写一次星级，以仍然启用的证据中最高者为准。 */
static void apply_pending_escalation(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                                     LawCase *c, const PeoConfig *cfg) {
    if (!cfg || !cfg->ai_enabled ||
        ctx->now_ms - c->reported_ms >= LAW_BIND_WAIT_MS || response_case(p) != c ||
        !peo_law_eligible(p) || !peo_ped_snapshot_current(p)) {
        c->pending_impact = c->pending_gun_stars = c->pending_gun_assault = 0;
        return;
    }
    if (!cfg->ai_fix_cop_direct_witness && !(c->pending_gun_assault && cfg->ai_cop_attack_create_bc))
        c->pending_gun_stars = c->pending_gun_assault = 0;
    if (!cfg->ai_fix_cop_direct_witness || !cfg->crime_enabled || !cfg->crime_report_hit_and_run)
        c->pending_impact = 0;
    if (!p->wanted_level || !peo_law_has_incident(p->incident_id)) return;
    int stars = c->pending_gun_stars;
    if (c->pending_impact && stars < 3) stars = 3;
    c->pending_impact = c->pending_gun_stars = c->pending_gun_assault = 0;
    if (stars <= c->requested_stars || stars <= p->wanted_level) return;
    if (c->receipt_native >= 0) {
        int32_t native = peo_law_get_wanted_incident(p->ref);
        if (native >= 0 && native != c->receipt_native) return;
    }
    peo_law_escalate_witnessed(ctx, p, stars);
}

void peo_law_frame_begin(const PeoFrameCtx *ctx) {
    crime_evidence_frame(ctx);
    direct_count = 0;
    if (ctx && ctx->player_valid && ctx->duty_handoff && peo_ref_valid(world_player))
        world_player = ctx->player_ref;
    if (!ctx || !ctx->player_valid || !peo_ref_equal(ctx->player_ref, world_player)) {
        peo_memset(cases, 0, sizeof(cases));
        had_circle = cooldown = pending_circle = world_paused = 0;
        g_submit_clock_set = 0;
        g_last_submit_ms = 0;
        world_player = (ctx && ctx->player_valid) ? ctx->player_ref : (PeoEntityRef){0};
        if (!ctx || !ctx->player_valid) return;
    }
    if (had_circle && !ctx->active_incidents) {
        cooldown = 1;
        cleared_ms = ctx->now_ms;
    }
    had_circle = ctx->active_incidents != 0;
    if (had_circle || ctx->now_ms - pending_ms >= LAW_REPORT_WAIT_MS) pending_circle = 0;
    if (cooldown && peo_ctrl() && ctx->now_ms - cleared_ms >= peo_ctrl()->cfg.crime_post_circle_cd_ms)
        cooldown = 0;
    if (ctx->mission_suspended) {
        world_paused = 1;
        return;
    }
    /* 任务保护只冻结空闲计时。报案总时限和未绑定回执仍使用原始报案时间。 */
    uint32_t pause_ms = world_paused ? ctx->now_ms - last_world_ms : 0U;
    world_paused = 0;
    last_world_ms = ctx->now_ms;
    PeoControlPage *ctrl = peo_ctrl();
    for (int i = 0; i < LAW_CASES; ++i) {
        LawCase *c = &cases[i];
        if (!peo_ref_valid(c->ref)) continue;
        expire_unbound_report(c, ctx->now_ms);
        if (c->reported && !c->closed) c->last_active_ms += pause_ms;
        const PeoPedSnap *p = snapshot(ctx, c->ref);
        /* A failed preparation owns no case. Discard this short-lived retry
         * marker on a change of identity, a real case or an expired report. */
        if (c->preparing) {
            if (ctx->now_ms - c->prepare_ms > LAW_REPORT_WAIT_MS ||
                (p && (p->ptr != c->report_actor || p->slot != c->report_slot ||
                       p->wanted_level || peo_law_has_incident(p->incident_id) ||
                       !peo_law_eligible(p))))
                peo_memset(c, 0, sizeof(*c));
            continue;
        }
        if (!p) {
            if (c->reported && !peo_law_has_incident(c->incident)) c->receipt_check = "no_snapshot";
            /* 超出快照容量时检查原生目击或玩家视野目击。 */
            PeoPoliceSight sight = PEO_SIGHT_NONE;
            if (c->reported && !c->closed && peo_law_has_incident(c->incident))
                sight = sight_without_snapshot(ctx, c->ref, c->incident, c);
            c->confirmed_sight = sight == PEO_SIGHT_PLAYER;
            if (c->confirmed_sight) {
                c->last_seen_pos = peo_ent_coords(c->ref);
                c->last_sight_ms = c->last_active_ms = ctx->now_ms;
                if (sight == PEO_SIGHT_PLAYER) renew_observed_case(c, ctx->now_ms);
            }
            c->visible = sight != PEO_SIGHT_NONE;
            if (ctx->now_ms - c->seen_ms >= LAW_FORGET_MS) {
                if (!peo_law_has_incident(c->incident) || !peo_ent_exists(c->ref))
                    peo_memset(c, 0, sizeof(*c));
                else {
                    /* 离开扫描范围不等于实体已经销毁。满时限后按原引用和原案号核实。 */
                    c->seen_ms = ctx->now_ms;
                    if (c->reported && !c->closed && peo_law_has_incident(c->incident) &&
                        ctrl && ctrl->cfg.pursuit_response_mode == PEO_RESPONSE_LEGACY &&
                        report_expired(c, ctx->now_ms) &&
                        !peo_ped_is_in_combat(c->ref) && !peo_ped_is_shooting(c->ref) &&
                        !peo_ped_is_cuffed(c->ref) && !peo_ped_is_being_arrested(c->ref))
                        peo_law_clear(ctx, c->ref);
                }
            }
            continue;
        }
        if ((c->reported || c->closed) && peo_law_has_incident(c->incident) &&
            (c->report_actor != p->ptr || c->report_slot != p->slot)) {
            peo_memset(c, 0, sizeof(*c));
            continue;
        }
        int pending = c->reported && !peo_law_has_incident(c->incident);
        if (!p->wanted_level && !peo_law_has_incident(p->incident_id) &&
            (c->wanted || c->closed || (!pending && ctx->now_ms - c->reported_ms >= LAW_REPORT_WAIT_MS))) {
            if (c->closed) peo_logf("[Law] 确认清案 id=0x%X attempts=%u",
                                    c->incident, (unsigned)c->clear_attempts);
            peo_memset(c, 0, sizeof(*c));
            continue;
        }
        if ((c->reported || c->closed) && peo_law_has_incident(c->incident) &&
            p->incident_id == c->incident &&
            (!peo_law_same_target(p->ref, p->ptr, p->slot) ||
             !matches_component(peo_get_c4a(p->slot), p->ptr, c->incident))) {
            /* 短暂漏样只冻结本案，不替新主体清案或刷新目击。 */
            c->visible = c->confirmed_sight = 0;
            continue;
        }
        if (pending && (!original_actor(c, p->ptr, p->slot) || !peo_ped_snapshot_current(p))) {
            /* 缺少回执时也不能用换代角色的星级、目击或 LAW 编号推进旧案。 */
            c->visible = c->confirmed_sight = 0;
            c->receipt_check = "identity_changed";
            if (peo_law_has_incident(p->incident_id)) peo_memset(c, 0, sizeof(*c));
            continue;
        }
        if (pending && c->receipt_native >= 0) {
            int32_t native = peo_law_get_wanted_incident(p->ref);
            if (native >= 0 && c->receipt_native != native) {
                peo_logf("[Law] receipt_replaced slot=0x%X", p->slot);
                peo_memset(c, 0, sizeof(*c));
                continue;
            }
        }
        if (pending && c->via_crime) {
            /* REPORT_CRIME has no synchronous success return. A native
             * receipt can arrive before the actor's incident handle. Never
             * infer a warrant, a pursuit or a duty card from this call. */
            int32_t native = peo_law_get_wanted_incident(p->ref);
            if (native >= 0 && ctx->player_wanted_level &&
                peo_law_get_wanted_incident(ctx->player_ref) == native) {
                peo_memset(c, 0, sizeof(*c));
                continue;
            }
            if (native >= 0) c->receipt_native = native;
            int has_incident = peo_law_has_incident(p->incident_id);
            if (has_incident) {
                /* A real actor handle may precede both the star level and
                 * the LAW number. Keep it separate until all binding checks
                 * pass. A later different handle is never our original case. */
                if (c->receipt_incident && c->receipt_incident != p->incident_id) {
                    peo_logf("[Law] actor_receipt_replaced slot=0x%X", p->slot);
                    peo_memset(c, 0, sizeof(*c));
                    continue;
                }
                if (!peo_law_same_target(p->ref, p->ptr, p->slot) ||
                    !matches_component(peo_get_c4a(p->slot), p->ptr, p->incident_id)) {
                    c->receipt_check = "component_changed";
                    continue;
                }
                c->receipt_incident = p->incident_id;
            }
            if (native >= 0 || has_incident || p->wanted_level) c->dispatch.acknowledged = 1;
            if (!has_incident || !p->wanted_level) {
                c->receipt_check = has_incident ? "actor_await_stars" :
                                   native >= 0 ? "native_await_actor" : "native_intake";
                continue;
            }
        }
        if (c->reported && !c->closed && !peo_law_has_incident(p->incident_id)) {
            PeoPoliceSight sight = response_case(p) ? peo_law_sight_source(ctx, p) : PEO_SIGHT_NONE;
            c->visible = sight != PEO_SIGHT_NONE;
            c->confirmed_sight = peo_law_position_witnessed(ctx, p, sight);
            if (c->confirmed_sight) {
                c->last_seen_pos = p->pos;
                c->last_sight_ms = c->last_active_ms = ctx->now_ms;
            }
            recover_unbound_case(ctx, p, c);
        }
        if (c->reported && !peo_law_has_incident(c->incident) && peo_law_has_incident(p->incident_id)) {
            if (c->report_slot != p->slot || c->report_actor != p->ptr ||
                !peo_law_same_target(p->ref, p->ptr, p->slot)) {
                peo_memset(c, 0, sizeof(*c));
                continue;
            }
            void *law = peo_get_c4a(p->slot);
            if (!matches_component(law, p->ptr, p->incident_id)) {
                c->receipt_check = "component_changed";
                continue;
            }
            peo_logf("[Law] suspect_bound slot=0x%X id=0x%X stars=%u", p->slot, p->incident_id,
                     (unsigned)p->wanted_level);
        }
        bind_case(c, p->ref, p->incident_id, ctx->now_ms);
        if (p->wanted_level) c->wanted = 1;
        if (peo_law_has_incident(p->incident_id) && (c->reported || c->closed))
            maintain_case(ctx, p, c);
        if (c->pending_impact || c->pending_gun_stars)
            apply_pending_escalation(ctx, p, c, ctrl ? &ctrl->cfg : NULL);
    }
}


int peo_law_submit_busy(const PeoFrameCtx *ctx) {
    if (!ctx || !g_submit_clock_set) return 0;
    return ctx->now_ms - g_last_submit_ms < LAW_SUBMIT_GAP_MS;
}

int peo_law_is_accomplice(const PeoPedSnap *p) {
    LawCase *c = response_case(p);
    return c && c->accomplice;
}

/* 只有本人独立犯罪才可成为新的关联来源。玩家看见或路过不改变共犯身份。 */
void peo_law_note_offence(const PeoPedSnap *p) {
    LawCase *c = response_case(p);
    if (c) c->accomplice = 0;
}

int peo_law_auto_allowed(const PeoFrameCtx *ctx, int require_no_circle) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ctrl()) return 0;
    /* 路人的证词按嫌犯去重。无关案件和消圈冷却不能吞掉首枪。 */
    return !require_no_circle || (!cooldown && !ctx->active_incidents && !pending_circle);
}

int peo_law_has_open_cases(void) {
    for (int i = 0; i < LAW_CASES; ++i)
        if ((cases[i].reported || cases[i].wanted) && !cases[i].closed) return 1;
    return 0;
}

int peo_law_report_pending(PeoEntityRef ref) {
    LawCase *c = find_case(ref);
    return c && (c->reported || c->closed || c->wanted);
}

PeoDirectState peo_law_direct_state(const PeoFrameCtx *ctx, PeoEntityRef ref, void *actor, uint32_t slot) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ctrl() ||
        !peo_ref_valid(ref) || actor == ctx->player_ptr || peo_ref_equal(ref, ctx->player_ref) ||
        peo_ref_equal(ref, ctx->partner_ref) || peo_law_report_pending(ref) ||
        !actor || !slot) return PEO_DIRECT_INVALID;
    const PeoPedSnap *p = snapshot(ctx, ref);
    if (p && (p->ptr != actor || p->slot != slot || !peo_law_eligible(p) ||
              p->wanted_level || peo_law_has_incident(p->incident_id))) return PEO_DIRECT_INVALID;
    /* 复核引用、指针、类型及槽号。短暂缺样只保留证据，绝不解引用旧地址。 */
    PeoPedSnap expected = {.ref = ref, .ptr = actor, .slot = slot};
    if (!peo_ped_snapshot_current(&expected)) return PEO_DIRECT_INVALID;
    /* 原生 LAW 编号 0 有效，不能套用角色组件句柄的判定。 */
    if (peo_law_get_wanted_incident(ref) >= 0) return PEO_DIRECT_INVALID;
    if (!p) {
        if (peo_ent_is_dead(ref) || peo_ped_is_fatally_injured(ref) || peo_ped_is_cuffed(ref) ||
            peo_ped_is_being_arrested(ref) || peo_is_suspect_in_arrest_session(slot) ||
            peo_is_virtual_anchor_slot(slot) || excluded_crew(slot)) return PEO_DIRECT_INVALID;
        void *c4a = peo_get_c4a(slot);
        if (c4a && (peo_law_has_incident(peo_c4a_get_incident_id(c4a)) ||
                    peo_c4a_get_wanted_level(c4a) != 0)) return PEO_DIRECT_INVALID;
        return PEO_DIRECT_MISSING;
    }
    const LawCase *c = find_case(ref);
    if (c && c->preparing && c->report_actor == actor && c->report_slot == slot &&
        ctx->now_ms - c->prepare_ms < LAW_PREPARE_RETRY_MS) return PEO_DIRECT_BUSY;
    return peo_law_submit_busy(ctx) ? PEO_DIRECT_BUSY : PEO_DIRECT_READY;
}

/* 出警请求早于世界快照。只在首报等待期内给同一人保留近身抓捕优先级。 */
int peo_law_arrest_pending(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    LawCase *c = find_case(ref);
    return c && c->arrest_request && c->reported && !c->closed && !c->wanted && !c->via_crime &&
           ctx->now_ms - c->reported_ms < LAW_REPORT_WAIT_MS;
}

/* 在实际操作前重新解析完整引用，并核对帧快照；不使用旧槽号改写新案件。 */
static LawCase *live_case(const PeoFrameCtx *ctx, PeoEntityRef ref, void **ped, void **c4a,
                          int clearing, int allow_manual) {
    LawCase *existing = find_case(ref);
    int manual = allow_manual || (existing && existing->manual);
    if (!ctx || !ctx->player_valid || (ctx->mission_suspended && !clearing) || !peo_ctrl() ||
        !peo_ref_valid(ref) || peo_ref_equal(ref, ctx->player_ref) ||
        (!manual && peo_ref_equal(ref, ctx->partner_ref)) || !peo_ent_exists(ref)) return NULL;
    *ped = peo_resolve_entity_ref(&ref);
    if (!*ped || *ped == ctx->player_ptr || peo_ped_is_cop_fast(*ped, ref)) return NULL;
    uint32_t slot = peo_entity_slot(*ped);
    if (!slot || !original_actor(existing, *ped, slot) || peo_is_virtual_anchor_slot(slot) ||
        (!manual && excluded_crew(slot))) return NULL;
    *c4a = peo_get_c4a(slot);
    if (*c4a && !peo_c4a_owned_by(*c4a, *ped)) return NULL;
    uint32_t id = peo_c4a_get_incident_id(*c4a);
    const PeoPedSnap *p = snapshot(ctx, ref);
    if (p && (*ped != p->ptr || slot != p->slot || p->is_player || (!manual && p->is_partner) || p->is_cop ||
              (peo_law_has_incident(p->incident_id) && p->incident_id != id))) return NULL;
    LawCase *c = existing;
    if (c && peo_law_has_incident(c->incident) && c->incident != id) return NULL;
    if (!c) {
        for (int i = 0; i < LAW_CASES; ++i) {
            if (!peo_ref_valid(cases[i].ref)) {
                c = &cases[i];
                break;
            }
        }
    }
    if (c) {
        expire_unbound_report(c, ctx->now_ms);
        bind_case(c, ref, id, ctx->now_ms);
    }
    return c;
}

/* 只认仍由原人持有的有效 LAW 编号。编号 0 有效，C4A 池句柄不能代替它。
 * 复用同案首次调度，不合并个人通缉状态；原人退场后同号可用于下一案。 */
static const LawCase *other_dispatch_owner(const PeoFrameCtx *ctx, const LawCase *c, int32_t id) {
    for (int i = 0; i < LAW_CASES; ++i) {
        const LawCase *o = &cases[i];
        if (o == c || !o->reported || o->closed || !o->dispatch.issued || o->receipt_native != id)
            continue;
        const PeoPedSnap *p = snapshot(ctx, o->ref);
        if (!p || !original_actor(o, p->ptr, p->slot) || p->is_dead || p->is_cuffed ||
            (peo_law_has_incident(o->incident) && o->incident != p->incident_id) ||
            !peo_ped_snapshot_current(p)) continue;
        if (peo_law_get_wanted_incident(p->ref) == id) return o;
    }
    return NULL;
}

static int shares_player_case(const PeoFrameCtx *ctx, int32_t id) {
    return ctx->player_wanted_level && peo_law_get_wanted_incident(ctx->player_ref) == id;
}

static int issue_dispatch(const PeoFrameCtx *ctx, LawCase *c, LawDispatchKind kind) {
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    int32_t expected = c->reported ? c->receipt_native : -1;
    if (cfg->pursuit_response_mode != PEO_RESPONSE_LEGACY) {
        if (kind == LAW_FIRST_DISPATCH && cfg->pursuit_response_mode == PEO_RESPONSE_NATIVE) return 0;
        int32_t id = peo_law_get_wanted_incident(c->ref);
        if (id < 0 || (expected >= 0 && expected != id) || shares_player_case(ctx, id)) return 0;
        expected = id;
        if (kind == LAW_FIRST_DISPATCH) {
            const LawCase *owner = other_dispatch_owner(ctx, c, id);
            if (owner) {
                c->shared_dispatch = 1;
                c->receipt_native = id;
                c->dispatch.acknowledged = c->dispatch.recovery_blocked = 1;
                law_dispatch_record(&c->dispatch, ctx->now_ms, kind);
                if (cfg->debug_log)
                    peo_logf("[Law] shared_initial slot=0x%X owner=0x%X law=%d", c->report_slot,
                             owner->report_slot, (int)id);
                return 1;
            }
        }
    }
    /* 派警调用内再核对预期编号，不认领另一个案件。 */
    int32_t used_id;
    if (!peo_law_request_case_dispatch(c->ref, expected, &used_id)) return 0;
    if (cfg->debug_log && cfg->pursuit_response_mode != PEO_RESPONSE_LEGACY)
        peo_logf("[Law] dispatch_settings slot=0x%X law=%d kind=%u mode=%u t=%u",
                 c->report_slot, (int)used_id, (unsigned)kind, cfg->pursuit_response_mode, ctx->now_ms);
    if (c->reported && used_id >= 0) {
        c->receipt_native = used_id;
        c->dispatch.acknowledged = 1;
        c->dispatch.recovery_blocked = 1;
    }
    law_dispatch_record(&c->dispatch, ctx->now_ms, kind);
    c->pursuit_hold = NULL;
    return 1;
}

static int witness_actor_valid(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return p && peo_law_eligible(p) && p->ptr != ctx->player_ptr &&
           !peo_ref_equal(p->ref, ctx->player_ref) && !peo_ref_equal(p->ref, ctx->partner_ref) &&
           !p->wanted_level && !peo_law_has_incident(p->incident_id) && !peo_law_report_pending(p->ref) &&
           peo_ped_snapshot_current(p) && !peo_ent_is_dead(p->ref) &&
           !peo_ped_is_cop_fast(p->ptr, p->ref) && peo_ped_is_human(p->ref) &&
           !peo_ped_is_fatally_injured(p->ref) && !peo_ped_is_cuffed(p->ref) &&
           !peo_ped_is_being_arrested(p->ref);
}

/* 取证、挂载组件和电台更新之间都可能发生原生任务接管。复核时只使用初始身份，
 * 不保留上一次读取的组件地址。自动报案的嫌犯和路人沿用同一套角色资格。 */
static const char *report_blocker(const PeoFrameCtx *ctx, const PeoPedSnap *expected,
                        const PeoPedSnap *actor, int manual, int native_report) {
    if (!ctx->player_valid || ctx->mission_suspended || ctx->player_ptr == expected->ptr ||
        peo_ref_equal(expected->ref, ctx->player_ref) ||
        (!manual && peo_ref_equal(expected->ref, ctx->partner_ref)) ||
        !peo_ped_snapshot_current(expected) ||
        (actor && (!peo_ref_equal(actor->ref, expected->ref) || actor->ptr != expected->ptr ||
                   actor->slot != expected->slot || actor->is_player || actor->is_cop ||
                   actor->is_dead || actor->is_cuffed || actor->is_being_arrested ||
                   actor->wanted_level || peo_law_has_incident(actor->incident_id) ||
                   (!manual && !peo_law_eligible(actor))))) return "actor_changed";
    PeoEntityRef ref = expected->ref;
    if (peo_ped_is_cop_fast(expected->ptr, ref) || peo_ent_is_dead(ref) ||
        peo_ped_is_fatally_injured(ref) || peo_ped_is_cuffed(ref) ||
        peo_ped_is_being_arrested(ref) || peo_is_suspect_in_arrest_session(expected->slot) ||
        (!manual && !peo_ped_is_human(ref))) return "actor_unavailable";
    if (peo_law_get_wanted_incident(ref) >= 0) return "native_case";
    if (!peo_ped_snapshot_current(expected)) return "actor_changed";
    void *law = peo_get_c4a(expected->slot);
    /* Only the engine's own crime-intake route can work without a wanted
     * component. Never write wanted state or claim an existing component. */
    if (native_report && !law) return NULL;
    if (!peo_c4a_owned_by(law, expected->ptr)) return "component_owner";
    if (peo_c4a_get_wanted_level(law) || peo_law_has_incident(peo_c4a_get_incident_id(law)))
        return "component_busy";
    return NULL;
}

static PeoLawResult report_rejected(const PeoFrameCtx *ctx, uint32_t slot, const char *reason) {
    if (ctx && peo_ctrl() && peo_ctrl()->cfg.debug_log)
        peo_logf("[Law] report_rejected slot=0x%X reason=%s t=%u", slot, reason, ctx->now_ms);
    return PEO_LAW_REJECTED;
}

enum LawObservation { LAW_INDIRECT, LAW_OFFICER_SIGHT, LAW_FIRE_EXCHANGE };

static PeoLawResult submit_case(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                uint32_t crime, int stars, int nonlethal, const PeoPedSnap *witness,
                                enum LawObservation observation, int allow_manual, int accomplice) {
    if (!crime || stars < 1 || stars > 5 || peo_law_report_pending(ref)) return PEO_LAW_REJECTED;
    if (!allow_manual && peo_law_submit_busy(ctx)) return PEO_LAW_REJECTED;
    void *ped, *c4a;
    LawCase *c = live_case(ctx, ref, &ped, &c4a, 0, allow_manual);
    const PeoPedSnap *actor = ctx ? snapshot(ctx, ref) : NULL;
    if (!c) return report_rejected(ctx, actor ? actor->slot : 0, "case_unavailable");
    uint32_t slot = actor ? actor->slot : peo_entity_slot(ped);
    if (peo_c4a_get_wanted_level(c4a) > 0 || peo_law_has_incident(c->incident))
        return report_rejected(ctx, slot, "existing_case");
    if ((!allow_manual && !peo_ped_is_human(ref)) || peo_ent_is_dead(ref) ||
        peo_ped_is_fatally_injured(ref) || peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref) ||
        peo_ped_incapacitated(ctx, ref)) return report_rejected(ctx, slot, "actor_unavailable");
    PeoPedSnap expected = {.ref=ref, .ptr=ped, .slot=slot};
    PeoEntityRef observer = {0};
    void *observer_ptr = NULL;
    uint32_t observer_slot = 0;
    if (witness) {
        observer = witness->ref;
        observer_ptr = witness->ptr;
        observer_slot = witness->slot;
    }
    if (!peo_ped_snapshot_current(&expected)) return report_rejected(ctx, slot, "actor_changed");
    int prepared = peo_ensure_npc_law_components(ped);
    /* 准备组件期间可能换人或已立案。案号 0 也有效。 */
    if (witness && (!peo_ref_equal(observer, witness->ref) ||
                    !peo_law_same_target(observer, observer_ptr, observer_slot) ||
                    !witness_actor_valid(ctx, witness) || !actor || peo_is_gang_member_slot(observer_slot)))
        return report_rejected(ctx, slot, "witness_changed");
    const char *blocked = report_blocker(ctx, &expected, actor, allow_manual, !prepared);
    if (blocked) return report_rejected(ctx, slot, blocked);
    if (!prepared) {
        int has_law = peo_get_c4a(slot) != NULL;
        int has_arrest = peo_get_c40(slot) != NULL;
        const char *reason = has_law ? (has_arrest ? "prepare_unavailable" : "prepare_no_c40")
                                    : (has_arrest ? "prepare_no_c4a" : "prepare_neither");
        unsigned mode = peo_ctrl()->cfg.pursuit_response_mode;
        /* Only a witnessed, personal offence. A related person, visible
         * weapon alone, crossfire inference or a manual selection must not
         * manufacture a crime for the native intake service. */
        if (!actor || allow_manual || accomplice || (observation == LAW_INDIRECT && !witness) ||
            (observation == LAW_OFFICER_SIGHT && crime == PEO_CRIME_ASSAULT_ARMED) ||
            (has_law && has_arrest) ||
            (mode != PEO_RESPONSE_ASSISTED && mode != PEO_RESPONSE_LEGACY))
            return report_rejected(ctx, slot, reason);
        if (!c->preparing || c->report_actor != ped || c->report_slot != slot ||
            c->crime != crime || ctx->now_ms - c->prepare_ms > LAW_REPORT_WAIT_MS) {
            *c = (LawCase){.ref=ref, .report_actor=ped, .report_slot=slot, .crime=crime,
                           .preparing=1, .prepare_ms=ctx->now_ms};
            if (peo_ctrl()->cfg.debug_log)
                peo_logf("[Law] prepare_wait slot=0x%X reason=%s t=%u", slot, reason, ctx->now_ms);
            return PEO_LAW_RETRY_PREPARE;
        }
        if (ctx->now_ms - c->prepare_ms < LAW_PREPARE_RETRY_MS) return PEO_LAW_RETRY_PREPARE;
    }
    int visible = actor && (peo_law_witnessed_now(actor) || player_sees_wanted(ctx, ref));
    dispatch_radio_report(ctx, allow_manual);
    /* 任何入口都要通过最后一次核对后才登记首报、占用冷却和写星。 */
    if (witness && (!peo_ref_equal(observer, witness->ref) || observer_slot != witness->slot ||
        observer_ptr != witness->ptr || !peo_ped_snapshot_current(witness)))
        return report_rejected(ctx, slot, "witness_changed");
    blocked = report_blocker(ctx, &expected, actor, allow_manual, !prepared);
    if (blocked) return report_rejected(ctx, slot, blocked);
    /* 同一实体上一份未绑定的报案可能在快照外超时。新首报不沿用旧案状态。 */
    *c = (LawCase){.ref = ref, .seen_ms = ctx->now_ms, .receipt_native = -1};
    c->reported = pending_circle = 1;
    c->manual = (uint8_t)(allow_manual != 0);
    c->accomplice = (uint8_t)accomplice;
    c->crime = crime;
    c->report_slot = slot;
    c->report_actor = ped;
    c->requested_stars = (uint8_t)stars;
    c->arrest_request = nonlethal && stars == 1;
    c->last_pos = c->last_seen_pos = pos;
    c->position_pending = actor && peo_dist_sq(actor->pos, pos) >= 1.f;
    c->visible = c->confirmed_sight = (uint8_t)visible;
    if (c->visible) c->last_seen_pos = actor->pos;
    c->pos_ms = ctx->now_ms;
    c->last_sight_ms = c->last_active_ms = c->reported_ms = pending_ms = ctx->now_ms;
    /* 目击位置只影响追踪。直击标志由上报来源明确决定，间接警情不能借用目击。 */
    g_submit_clock_set = 1U;
    g_last_submit_ms = ctx->now_ms;
    if (!prepared) {
        c->via_crime = c->dispatch.recovery_blocked = 1;
        c->receipt_check = "native_intake";
        peo_logf("[Law] route=native_intake slot=0x%X crime=0x%X t=%u", slot, crime, ctx->now_ms);
        peo_submit_report_crime(ref, pos, crime);
        return PEO_LAW_SUBMITTED; /* Never infer stars, dispatch or a receipt. */
    }
    peo_raise_wanted_report(ped, stars, observation == LAW_OFFICER_SIGHT);
    if (!peo_ped_snapshot_current(&expected)) return PEO_LAW_SUBMITTED;
    c4a = peo_law_report_component(ref, ped, slot);
    if (!peo_c4a_owned_by(c4a, ped)) return PEO_LAW_SUBMITTED;
    bind_case(c, ref, peo_c4a_get_incident_id(c4a), ctx->now_ms);
    /* 不再给案件套用电击战斗档。抓捕模块核对警情和嫌犯后负责接近、上铐。 */
    peo_logf("[Law] route=suspect slot=0x%X id=0x%X crime=0x%X stars=%d arrest=%u",
             slot, c->incident, crime, stars, (unsigned)c->arrest_request);
    if (peo_ctrl()->cfg.pursuit_response_mode == PEO_RESPONSE_NATIVE) {
        int32_t law = peo_law_get_wanted_incident(ref);
        if (law >= 0) {
            c->receipt_native = law;
            c->dispatch.acknowledged = c->dispatch.recovery_blocked = 1;
        }
        return PEO_LAW_NATIVE_HANDOFF;
    }
    if (!issue_dispatch(ctx, c, LAW_FIRST_DISPATCH)) {
        c->dispatch.last_attempt_ms = ctx->now_ms;
        peo_logf("[Law] 等待原案派警 slot=0x%X", slot);
        return PEO_LAW_DISPATCH_QUEUED;
    }
    if (c->shared_dispatch) return PEO_LAW_NATIVE_HANDOFF;
    peo_logf("[Law] 已请求原案派警 slot=0x%X id=0x%X", slot, c->incident);
    return PEO_LAW_DISPATCH_REQUESTED;
}

PeoLawResult peo_law_submit(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                            uint32_t crime, int stars, int nonlethal) {
    return submit_case(ctx, ref, pos, crime, stars, nonlethal, NULL, LAW_INDIRECT, 0, 0);
}

/* 双方确实向彼此开枪，允许原生受理。掩体后的目标仍从开枪地点搜索。 */
PeoLawResult peo_law_submit_exchange(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos, int stars) {
    return submit_case(ctx, ref, pos, PEO_CRIME_DISCHARGE_GUN, stars, 0, NULL, LAW_FIRE_EXCHANGE, 0, 0);
}

PeoLawResult peo_law_submit_accomplice(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                       uint32_t crime, int stars, int nonlethal) {
    return submit_case(ctx, ref, pos, crime, stars, nonlethal, NULL, LAW_INDIRECT, 0, 1);
}

PeoLawResult peo_law_submit_manual(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                   uint32_t crime, int stars, int nonlethal) {
    return submit_case(ctx, ref, pos, crime, stars, nonlethal, NULL, LAW_INDIRECT, 1, 0);
}

PeoLawResult peo_law_submit_officer(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                    uint32_t crime, int stars, int nonlethal) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctrl) return PEO_LAW_REJECTED;
    PeoTelemetry *tel = &ctrl->tel;
    uint8_t stage = tel->script_stage;
    uint32_t actor = tel->sample_actor, other = tel->sample_other;
    const PeoPedSnap *p = snapshot(ctx, ref);
    tel->sample_actor = p ? p->slot : 0;
    tel->sample_other = 0;
    tel->script_stage = PEO_STAGE_OFFICER_REPORT;
    if (ctrl->cfg.debug_log)
        peo_logf("[Law] officer_submit begin slot=0x%X crime=0x%X stars=%d t=%u",
                 tel->sample_actor, crime, stars, ctx->now_ms);
    PeoLawResult result = submit_case(ctx, ref, pos, crime, stars, nonlethal, NULL, LAW_OFFICER_SIGHT, 0, 0);
    if (ctrl->cfg.debug_log)
        peo_logf("[Law] officer_submit returned slot=0x%X result=%u t=%u",
                 tel->sample_actor, (unsigned)result, ctx->now_ms);
    tel->sample_actor = actor;
    tel->sample_other = other;
    tel->script_stage = stage;
    return result;
}

PeoLawResult peo_law_submit_witness(const PeoFrameCtx *ctx, const PeoPedSnap *suspect,
                                    const PeoPedSnap *witness, PeoVec3 pos, uint32_t crime, int stars) {
    if (!peo_law_auto_allowed(ctx, 0) || !witness_actor_valid(ctx, suspect) ||
        !witness_actor_valid(ctx, witness) || peo_is_gang_member_slot(witness->slot) ||
        witness->slot == suspect->slot || peo_ref_equal(witness->ref, suspect->ref) ||
        peo_law_get_wanted_incident(suspect->ref) >= 0) return PEO_LAW_REJECTED;
    int nonlethal = crime == PEO_CRIME_ASSAULT_MELEE || crime == PEO_CRIME_DANGEROUS_DRIVING;
    return submit_case(ctx, suspect->ref, pos, crime, stars, nonlethal, witness, LAW_INDIRECT, 0, 0);
}

int peo_law_report(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                   uint32_t crime, int stars, int nonlethal) {
    PeoLawResult r = peo_law_submit(ctx, ref, pos, crime, stars, nonlethal);
    return r == PEO_LAW_DISPATCH_REQUESTED || r == PEO_LAW_DISPATCH_QUEUED || r == PEO_LAW_NATIVE_HANDOFF;
}

/* 原案内警员亲眼看到更严重的攻击。只请求提高星级，不重报、不重复派车。 */
static int escalate_case_stars(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars, int allow_external) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !p || !p->wanted_level ||
        stars <= p->wanted_level || stars > 5 || !peo_law_has_incident(p->incident_id) ||
        !peo_law_eligible(p)) return 0;
    LawCase *c = find_case(p->ref);
    if (!allow_external) {
        if (!c || !c->reported || c->closed || c->incident != p->incident_id) return 0;
    } else {
        if (c && (c->closed || c->incident != p->incident_id)) return 0;
        if (!c) {
            void *ped = NULL, *c4a = NULL;
            c = live_case(ctx, p->ref, &ped, &c4a, 0, 0);
            if (!c || c->closed || c->incident != p->incident_id) return 0;
        }
    }
    if (!original_actor(c, p->ptr, p->slot) || !peo_ped_snapshot_current(p) ||
        (c->escalation_stars >= stars && ctx->now_ms - c->escalation_ms < LAW_REPORT_WAIT_MS)) return 0;
    if (peo_ped_is_cuffed(p->ref) || peo_ped_is_being_arrested(p->ref) ||
        peo_ped_incapacitated(ctx, p->ref)) return 0;
    void *law = peo_law_report_component(p->ref, p->ptr, p->slot);
    if (!matches_component(law, p->ptr, c->incident)) return 0;
    int level = peo_c4a_get_wanted_level(law);
    if (level <= 0 || level >= stars) return 0;
    c->escalation_ms = ctx->now_ms;
    c->escalation_stars = (uint8_t)stars;
    c->arrest_request = 0;
    peo_logf("[Law] escalate group=%d id=0x%X from=%d to=%d", allow_external, c->incident, level, stars);
    if (allow_external) peo_raise_wanted_report(p->ptr, stars, 0);
    else peo_raise_wanted(p->ptr, stars);
    return 1;
}

void peo_law_escalate_witnessed(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars) {
    escalate_case_stars(ctx, p, stars, 0);
}

void peo_law_escalate_gunfire(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars, int assault_cop) {
    LawCase *c = response_case(p);
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !c ||
        stars <= p->wanted_level || stars > 5 || !peo_law_eligible(p)) return;
    uint32_t age = ctx->now_ms - c->reported_ms;
    if (p->wanted_level && peo_law_has_incident(p->incident_id)) {
        /* 首报正在回写时，不能把同一档枪击作为额外升星再次提交。 */
        if (stars > c->requested_stars || age >= LAW_REPORT_WAIT_MS)
            peo_law_escalate_witnessed(ctx, p, stars);
        return;
    }
    if (age >= LAW_BIND_WAIT_MS || stars <= c->requested_stars ||
        stars < c->pending_gun_stars || !peo_ped_snapshot_current(p)) return;
    if (stars == c->pending_gun_stars) {
        if (assault_cop) c->pending_gun_assault = 1;
        return;
    }
    c->pending_gun_stars = (uint8_t)stars;
    c->pending_gun_assault = !!assault_cop;
    peo_logf("[Law] pending_gunfire slot=0x%X stars=%d", p->slot, stars);
}

/* 目击低星原案本人公开持枪，使用已有的待升星队列。仅补足一次，
 * 不能把持续看见同一把枪当成反复开枪，也不能接管外部案件。 */
void peo_law_confirm_carry(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars) {
    LawCase *c = response_case(p);
    if (!c || stars <= c->requested_stars || stars <= p->wanted_level ||
        stars <= c->escalation_stars || stars <= c->pending_gun_stars) return;
    if (c->receipt_native >= 0 && peo_law_get_wanted_incident(p->ref) != c->receipt_native) return;
    peo_law_escalate_gunfire(ctx, p, stars, 0);
}

void peo_law_escalate_impact(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    LawCase *c = response_case(p);
    if (!c) return;
    if (p->wanted_level && peo_law_has_incident(p->incident_id)) {
        peo_law_escalate_witnessed(ctx, p, 3);
    } else if (ctx->now_ms - c->reported_ms < LAW_BIND_WAIT_MS && c->requested_stars < 3) {
        c->pending_impact = 1;
        peo_logf("[Law] pending_impact slot=0x%X", p->slot);
    }
}

int peo_law_escalate_group(const PeoFrameCtx *ctx, const PeoPedSnap *p, int stars) {
    return escalate_case_stars(ctx, p, stars, 1);
}

/* 二星只为已经上铐的原生拘捕接应。不能用未绑定的手铐、别案的
 * 会话或旧警员的槽位绕过一星主动拘捕门槛。 */
static int waiting_for_transport(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t slot,
                                 uint32_t incident, int stars) {
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
        if (!s->active || !s->cuffed || s->in_cruiser || s->suspect_slot != slot ||
            !peo_ref_equal(s->suspect_ref, ref)) continue;
        if (stars == 1) return !s->native_escort_stars;
        if (stars != 2 || s->native_escort_stars != stars || s->escort_incident != incident ||
            !s->cop_slot || !peo_ref_valid(s->cop_ref)) return 0;
        const PeoPedSnap *cop = snapshot(ctx, s->cop_ref);
        return cop && cop->slot == s->cop_slot && cop->is_cop && !cop->is_player &&
               !cop->is_partner && !cop->is_dead && !cop->is_cuffed && !cop->is_being_arrested &&
               !cop->wanted_level && (!peo_law_has_incident(cop->incident_id) ||
                                       cop->incident_id == incident) &&
               peo_law_same_target(s->cop_ref, cop->ptr, s->cop_slot) &&
               !peo_ent_is_dead(s->cop_ref) && !mod_arrest_other_officer(slot, s->cop_slot) &&
               !mod_police_ai_busy_elsewhere(s->cop_ref, ref);
    }
    return 0;
}

/* 不改写游戏的调度表。只统计现场视线内可支援本案的实际警车，
 * 每辆车只认有效的警员驾驶席，乘客、押送和其他案件的车不重复占额。 */
int peo_law_patrol_count(const PeoFrameCtx *ctx, const PeoPedSnap *suspect, PeoVec3 pos, float radius) {
    if (!ctx || !suspect || !peo_law_has_incident(suspect->incident_id) || !(radius > 0.f)) return 0;
    PeoEntityRef ref = suspect->ref;
    const PeoPedSnap *current = snapshot(ctx, ref);
    if (!current || current->ptr != suspect->ptr || current->slot != suspect->slot ||
        current->incident_id != suspect->incident_id || !original_actor(find_case(ref), current->ptr, current->slot) ||
        !peo_ped_snapshot_current(current)) return 0;
    /* INI 各星级的最高配额为 32，不为整池角色预留栈空间。 */
    PeoEntityRef found[32];
    int count = 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (!cop->is_cop || !cop->in_vehicle || !(peo_dist_sq(cop->pos, pos) <= radius * radius) ||
            (peo_law_has_incident(cop->incident_id) && cop->incident_id != suspect->incident_id) ||
            !crime_evidence_officer(ctx, cop) || mod_police_ai_busy_elsewhere(cop->ref, ref) ||
            (cop->incident_id != suspect->incident_id && !mod_police_ai_engaged_with(cop->ref, ref) &&
             !peo_ped_in_combat_with(cop->ref, ref)) ||
            (peo_ped_is_in_combat(cop->ref) && !peo_ped_in_combat_with(cop->ref, ref)) ||
            !peo_ped_is_in_any_vehicle(cop->ref)) continue;
        PeoEntityRef car = peo_ped_get_vehicle(cop->ref);
        if (!peo_ref_valid(car) || !peo_ent_exists(car) || peo_ent_is_dead(car) ||
            !peo_ref_equal(peo_veh_ped_in_seat(car, -1), cop->ref) ||
            !peo_veh_is_police_ptr(peo_resolve_entity_ref(&car), car) ||
            !crime_evidence_cop_los(ctx, cop, current)) continue;
        int j = 0;
        while (j < count && !peo_ref_equal(found[j], car)) ++j;
        if (j == count) found[count++] = car;
        if (count == (int)(sizeof(found) / sizeof(found[0]))) break;
    }
    return count;
}

/* 首报、押送和非追捕案件仍走原路径，普通增援保留一星押送的最后一个名额。 */
static const char *regular_backup_hold(const PeoFrameCtx *ctx, const LawCase *c, PeoVec3 pos,
                                       int stars, int can_arrest, int pursuit) {
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    if (!cfg->law_dynamic_backup || !c->dispatch.issued || (!c->reported && !pursuit)) return NULL;
    int armed = peo_ped_is_shooting(c->ref) || peo_ped_is_armed(c->ref, 4);
    uint8_t limit = cfg->vcpd_max_reinforce;
    if (stars == 1 && !armed && !peo_ped_is_armed(c->ref, 1) && can_arrest &&
        limit != 255U && c->dispatch.rounds + 1U == limit &&
        cfg->arrest_enabled && cfg->arrest_call_backup_veh &&
        !(cfg->arrest_ignore_when_wanted && ctx->player_wanted_level)) return "transport_reserved";
    if (pursuit && cfg->pursuit_manual_dispatch) return NULL;
    unsigned quota = pursuit ? peo_law_patrol_quota(ctx, cfg, stars) : 0;
    if (quota) return peo_law_patrol_count(ctx, snapshot(ctx, c->ref), pos, 85.f) >= (int)quota ?
                      "patrol_quota" : NULL;
    int need = stars;
    if (armed && need < 3) need = 3;
    if (need < 2 && peo_ped_is_in_any_vehicle(c->ref)) need = 2;
    return officers_in_sight(ctx, c->ref, pos, LAW_BACKUP_RADIUS, AVAILABLE, need) ? "police_present" : NULL;
}

static int hold_backup(LawCase *c, uint32_t pursuit_incident, const char *reason) {
    if (pursuit_incident && c->pursuit_hold != reason) {
        c->pursuit_hold = reason;
        peo_logf("[PursuitDispatch] hold id=0x%X reason=%s round=%u limit=%u pursuit=%u max=%u",
                 pursuit_incident, reason, c->dispatch.rounds, (unsigned)peo_ctrl()->cfg.vcpd_max_reinforce,
                 c->dispatch.pursuit_rounds, peo_ctrl()->cfg.pursuit_max_requests);
    }
    return 0;
}

/* 普通增援不能抢占抓捕。只允许正在等待押送的会话凭原案号请求车辆，
 * 并与普通增援共用派遣间隔和轮数。 */
static int request_backup(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                           uint32_t transport_incident, uint32_t pursuit_incident) {
    if (!(pos.x > -32768.f && pos.x < 32768.f && pos.y > -32768.f && pos.y < 32768.f &&
          pos.z > -100.f && pos.z < 2700.f)) return 0;
    void *ped, *c4a;
    LawCase *c = live_case(ctx, ref, &ped, &c4a, 0, 0);
    /* 等原案就绪，期间不扣轮数。 */
    if (!c || c->closed || !peo_law_has_incident(c->incident) || !c4a) return 0;
    if (pursuit_incident && (pursuit_incident != c->incident ||
        !peo_law_police_sight(ctx, ref, pursuit_incident))) return 0;
    int stars = peo_c4a_get_wanted_level(c4a);
    if (stars < 1) return 0;
    int can_arrest = stars == 1 && peo_c4a_can_arrest(c4a);
    if (transport_incident && (c->incident != transport_incident ||
        !peo_ctrl()->cfg.arrest_enabled || !peo_ctrl()->cfg.arrest_call_backup_veh ||
        (stars != 1 && !(stars == 2 && c->reported && peo_ctrl()->cfg.arrest_native_escort))))
        return 0;
    uint8_t limit = peo_ctrl()->cfg.vcpd_max_reinforce;
    /* 首报正在等待 LAW 编号时，近距识别与追捕不得把首轮派警记作增援。 */
    if (c->reported && !c->dispatch.issued && ctx->now_ms - c->reported_ms < LAW_REPORT_WAIT_MS)
        return 0;
    if (pursuit_incident && law_dispatch_full(&c->dispatch, limit, peo_ctrl()->cfg.pursuit_max_requests))
        return hold_backup(c, pursuit_incident, "budget");
    if (transport_incident && law_dispatch_full(&c->dispatch, limit, 0)) {
        if (!c->transport_budget_logged) {
            peo_logf("[Law] 押送未派车 id=0x%X reason=budget round=%u limit=%u",
                     transport_incident, c->dispatch.rounds, (unsigned)limit);
            c->transport_budget_logged = 1;
        }
        return 0;
    }
    if (transport_incident) c->transport_budget_logged = 0;
    if (!law_dispatch_backup_due(&c->dispatch, ctx->now_ms, limit))
        return hold_backup(c, pursuit_incident, "cooldown");
    if (!transport_incident && c->reported && !c->visible && !legacy_backup_anywhere()) return 0;
    uint32_t slot = peo_entity_slot(ped);
    if (peo_ent_is_dead(ref) || (!transport_incident && (peo_is_suspect_in_arrest_session(slot) ||
        peo_ped_is_cuffed(ref) || peo_ped_is_being_arrested(ref))) ||
        peo_ped_incapacitated(ctx, ref) || !peo_law_same_target(ref, ped, slot)) return 0;
    if (!transport_incident && peo_ctrl()->cfg.pursuit_response_mode == PEO_RESPONSE_LEGACY) {
        const char *reason = regular_backup_hold(ctx, c, pos, stars,
            can_arrest && !peo_is_gang_member_slot(slot), !!pursuit_incident);
        if (reason) return hold_backup(c, pursuit_incident, reason);
    }
    /* 案件主目标也可能是逃逸车辆。只认可当前司机和驾驶席双向确认的那一辆。 */
    PeoEntityRef driver_car = {0};
    if (transport_incident) {
        if (!peo_ped_is_cuffed(ref) || peo_ped_is_in_any_vehicle(ref) ||
            peo_ped_is_armed(ref, 4) || (stars == 2 && peo_ped_is_armed(ref, 1)) ||
            peo_ped_is_shooting(ref) ||
            !waiting_for_transport(ctx, ref, slot, transport_incident, stars)) return 0;
    } else if (peo_ped_is_in_any_vehicle(ref)) {
        PeoEntityRef candidate = peo_ped_get_vehicle(ref);
        if (peo_ref_valid(candidate) && peo_ent_exists(candidate) && !peo_ent_is_dead(candidate) &&
            peo_ref_equal(peo_veh_ped_in_seat(candidate, -1), ref)) driver_car = candidate;
    }
    /* 上述查询期间目标、法律组件或案件均可能更换。仅向原案请求调度。 */
    c4a = peo_law_report_component(ref, ped, slot);
    if (!c4a || peo_c4a_get_incident_id(c4a) != c->incident ||
        peo_c4a_get_wanted_level(c4a) < 1) return 0;
    if (transport_incident && (peo_c4a_get_wanted_level(c4a) != stars ||
        (stars == 1 && !peo_c4a_can_arrest(c4a)))) return 0;
    if (!peo_c4a_owned_by(c4a, ped)) return 0;
    const uint8_t *inc = peo_incident_resolve(c->incident);
    if (!inc) return 0;
    uint32_t target = *(const uint32_t *)(inc + OFF_INCIDENT_TARGET_HANDLE);
    if (!peo_incident_targets(target, ped)) {
        void *vehicle = peo_ref_valid(driver_car) ? peo_resolve_entity_ref(&driver_car) : NULL;
        if (!vehicle || !peo_incident_targets(target, vehicle)) return 0;
    }
    if (!issue_dispatch(ctx, c, pursuit_incident ? LAW_PURSUIT_BACKUP : LAW_BACKUP))
        return hold_backup(c, pursuit_incident, "request_refused");
    if (!transport_incident && peo_ctrl()->cfg.pursuit_response_mode == PEO_RESPONSE_ASSISTED) {
        const PeoPedSnap *p = snapshot(ctx, ref);
        if (p) patrol_progress_requested(ctx, p);
    }
    c->wanted = 1;
    peo_logf("[Law] 已请求原案增援 slot=0x%X id=0x%X round=%u t=%u transport=%u pursuit=%u limit=%u",
             slot, c->incident, c->dispatch.rounds, ctx->now_ms, (unsigned)!!transport_incident,
             c->dispatch.pursuit_rounds, (unsigned)limit);
    return 1;
}

int peo_law_reinforce(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos) {
    return request_backup(ctx, ref, pos, 0, 0);
}

int peo_law_request_transport(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                              uint32_t incident) {
    return peo_law_has_incident(incident) && request_backup(ctx, ref, pos, incident, 0);
}

void peo_law_spot_once(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (!peo_ctrl() || peo_ctrl()->cfg.pursuit_response_mode != PEO_RESPONSE_LEGACY) return;
    LawCase *c = find_case(p->ref);
    if ((c && c->spotted) || !ctx->active_incidents || !peo_law_has_incident(p->incident_id)) return;
    if (peo_law_reinforce(ctx, p->ref, p->pos)) {
        c = find_case(p->ref);
        if (c) c->spotted = 1;
    }
}

int peo_law_pursuit_dispatch(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                             uint32_t incident, int initial) {
    if (!ctx || !ctx->player_valid || !peo_ctrl() || ctx->mission_suspended) return 0;
    LawCase *c = find_case(ref);
    unsigned mode = peo_ctrl()->cfg.pursuit_response_mode;
    if (mode != PEO_RESPONSE_LEGACY) {
        if (mode != PEO_RESPONSE_ASSISTED || initial || !peo_ctrl()->cfg.law_dynamic_backup ||
            !c || !c->reported || !c->dispatch.issued || c->receipt_native < 0 ||
            !patrol_progress_allow(ctx, snapshot(ctx, ref))) return 0;
    }
    /* 首次报警或近距识别已经派过车时，追捕接手不再立即重复派警。 */
    if (!peo_law_has_incident(incident) || (initial && c && c->dispatch.issued && c->incident == incident))
        return 0;
    return request_backup(ctx, ref, pos, 0, incident);
}

/* 追捕模块只在本案当前可见且确认在逃时调用。 */
/* 只检查已首派且仍可见的个人案。等候一星抓捕时至多补一次无人接应的缺口。 */
int peo_law_support_due(const PeoFrameCtx *ctx, const PeoPedSnap *p, uint32_t first_ms,
                         uint32_t repeat_ms, int *standby) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || ctx->player_wanted_level ||
        !p || !p->wanted_level || !standby || !peo_ctrl()) return 0;
    LawCase *c = response_case(p);
    if (!c || !c->visible || !peo_law_has_incident(c->incident) || c->incident != p->incident_id ||
        !law_dispatch_support_due(&c->dispatch, ctx->now_ms, first_ms, repeat_ms)) return 0;
    void *law = peo_law_report_component(p->ref, p->ptr, p->slot);
    if (!matches_component(law, p->ptr, c->incident) ||
        peo_c4a_get_wanted_level(law) != p->wanted_level) return 0;
    *standby = p->wanted_level == 1 && !c->dispatch.rounds && !p->in_vehicle &&
               peo_ctrl()->cfg.arrest_enabled && peo_c4a_can_arrest(law) &&
               !officers_in_sight(ctx, p->ref, p->pos, LAW_BACKUP_RADIUS, AVAILABLE, 1);
    return 1;
}

void peo_law_pursuit_active(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t incident) {
    LawCase *c = find_case(ref);
    if (c && c->reported && !c->closed && peo_law_has_incident(incident) && c->incident == incident)
        renew_observed_case(c, ctx->now_ms);
}

/* 即使押送会话先结束，清案重试也只能代表发起时的警员。 */
static uint32_t session_officer(PeoEntityRef ref, uint32_t slot) {
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
        if (s->active && s->suspect_slot == slot && peo_ref_equal(s->suspect_ref, ref))
            return s->cop_slot;
    }
    return 0;
}

/* 仅补读漏采的主案，不挤占共享快照，也不交给其他模块下达任务。 */
int peo_law_duty_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoPedSnap *out) {
    const LawCase *c = find_case(ref);
    return c && c->reported && !c->closed && peo_law_has_incident(c->incident) &&
           !snapshot(ctx, ref) && peo_read_reported_ped(ctx, ref, c->report_actor, c->report_slot, out);
}

int peo_law_duty_case(const PeoPedSnap *p, PeoDutyCase *out) {
    if (!p || !out || !p->ptr || !p->slot || p->is_player || p->is_partner ||
        p->is_cop || p->is_dead) return 0;
    const LawCase *c = find_case(p->ref);
    if (!c || !c->reported || c->closed || !original_actor(c, p->ptr, p->slot) ||
        peo_is_virtual_anchor_slot(p->slot)) return 0;
    int bound = peo_law_has_incident(c->incident);
    if (!bound && c->via_crime) return 0;
    if (peo_law_has_incident(p->incident_id) && p->incident_id != c->incident) return 0;
    void *law = peo_law_report_component(p->ref, p->ptr, p->slot);
    if (!matches_component(law, p->ptr, c->incident)) return 0;
    int custody = p->is_cuffed || p->is_being_arrested || session_officer(p->ref, p->slot);
    int level = peo_c4a_get_wanted_level(law);
    if (bound && !custody && level <= 0) return 0;
    if (level < 1) level = c->requested_stars;
    if (level < 1 || level > 5) return 0;
    *out = (PeoDutyCase){
        .last_seen = c->last_seen_pos, .last_sight_ms = c->last_sight_ms,
        .reported_ms = c->reported_ms, .crime = c->crime,
        .incident = bound ? c->incident : PEO_INCIDENT_NONE, .stars = (uint8_t)level,
        .visible = c->confirmed_sight, .custody = (uint8_t)custody,
        .dispatched = c->dispatch.issued, .dispatch_ms = c->dispatch.last_attempt_ms,
        .initial_only = c->dispatch.issued && !c->dispatch.rounds
    };
    return 1;
}

void peo_law_clear(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    void *ped, *c4a;
    LawCase *c = live_case(ctx, ref, &ped, &c4a, 1, 0);
    if (!c || c->closed || !c4a ||
        (peo_c4a_get_wanted_level(c4a) <= 0 && !peo_law_has_incident(c->incident))) return;
    uint32_t slot = peo_entity_slot(ped);
    c->clear_cop_slot = session_officer(ref, slot);
    if (c->clear_cop_slot && mod_arrest_other_officer(slot, c->clear_cop_slot)) {
        peo_memset(c, 0, sizeof(*c));
        return;
    }
    c->closed = 1;
    c->clear_attempts = 1;
    c->clear_ms = ctx->now_ms;
    peo_clear_wanted(ped, ref);
}

/* 即使追捕关闭或嫌疑人根本没有逃跑，插件提交的报案也要能收尾。
 * 清案回执可能跨帧。重试只针对原人、原案、仍有星级的目标。 */
static void maintain_case(const PeoFrameCtx *ctx, const PeoPedSnap *p, LawCase *c) {
    int manual = c->manual != 0;
    if (!peo_ctrl() || p->is_player || (!manual && p->is_partner) || p->is_cop ||
        peo_is_virtual_anchor_slot(p->slot) || (!manual && excluded_crew(p->slot)) ||
        c->incident != p->incident_id) return;
    uint32_t now = ctx->now_ms;
    uint32_t officer = c->closed ? c->clear_cop_slot : session_officer(p->ref, p->slot);
    if (officer && mod_arrest_other_officer(p->slot, officer)) {
        /* 其他警员接手后放弃本地结案权，包括尚未收到回执的清案。 */
        peo_memset(c, 0, sizeof(*c));
        return;
    }
    if (c->closed) {
        if (p->wanted_level && c->clear_attempts < 3 && now - c->clear_ms >= 1000U) {
            void *ped, *component;
            if (live_case(ctx, p->ref, &ped, &component, 1, manual) == c && component &&
                peo_c4a_get_wanted_level(component) > 0) {
                ++c->clear_attempts;
                c->clear_ms = now;
                peo_logf("[Law] 重试清案 id=0x%X attempt=%u", c->incident, (unsigned)c->clear_attempts);
                peo_clear_wanted(ped, p->ref);
            }
        }
        return;
    }
    int down = p->is_dead || peo_ped_incapacitated(ctx, p->ref);
    /* 活跃会话先清理自己下达的任务与手铐，由逮捕模块在同一帧决定是否结束原案。 */
    if (down && !p->is_dead && peo_is_suspect_in_arrest_session(p->slot) &&
        !peo_ped_is_fatally_injured(p->ref)) return;
    if (!down) {
        const PeoConfig *cfg = &peo_ctrl()->cfg;
        /* 已接管的二星原生拘捕只走押送请求，不让迟到的首派再调一队。 */
        if (c->reported && p->wanted_level && cfg->pursuit_response_mode != PEO_RESPONSE_NATIVE &&
            !(p->wanted_level == 2 && p->is_cuffed && peo_is_suspect_in_arrest_session(p->slot)) &&
            law_dispatch_retry(&c->dispatch, now, c->reported_ms, 1) == LAW_RETRY_DISPATCH) {
            c->dispatch.last_attempt_ms = now;
            void *law = peo_law_report_component(p->ref, p->ptr, p->slot);
            if (matches_component(law, p->ptr, c->incident) && peo_c4a_get_wanted_level(law) > 0 &&
                issue_dispatch(ctx, c, LAW_FIRST_DISPATCH))
                peo_logf("[Law] 延迟原案派警 slot=0x%X id=0x%X", p->slot, c->incident);
        }
        PeoPoliceSight sight = peo_law_sight_source(ctx, p);
        int visible = sight != PEO_SIGHT_NONE;
        if (sight == PEO_SIGHT_PLAYER && p->wanted_level) renew_observed_case(c, now);
        c->visible = (uint8_t)visible;
        /* 未目击时只保留初报点或最后一次目击点。补写节流期内的最后目击也不能传入真实新坐标。 */
        c->confirmed_sight = peo_law_position_witnessed(ctx, p, sight);
        if (c->confirmed_sight) { c->last_seen_pos = p->pos; c->last_sight_ms = now; }
        int legacy = cfg->pursuit_response_mode == PEO_RESPONSE_LEGACY;
        int publish = legacy || cfg->pursuit_response_mode >= PEO_RESPONSE_SIGHT;
        PeoVec3 center = c->last_seen_pos;
        if (publish && p->wanted_level && now - c->pos_ms >= LAW_POSITION_UPDATE_MS &&
            (c->position_pending || peo_dist_sq(c->last_pos, center) >= 1.f)) {
            void *ped, *component;
            c->pos_ms = now;
            if (live_case(ctx, p->ref, &ped, &component, 0, manual) == c && component &&
                peo_c4a_get_wanted_level(component) > 0 &&
                (legacy || (c->reported && c->receipt_native >= 0 &&
                    !shares_player_case(ctx, c->receipt_native) &&
                    !other_dispatch_owner(ctx, c, c->receipt_native))) &&
                peo_law_update_position(p->ref, center, c->reported ? c->receipt_native : -1)) {
                c->last_pos = center;
                c->position_pending = 0;
            }
        }
        /* 原生调度自行决定搜索时限，跳过旧调度的移动检测和空闲清案。 */
        if (!legacy) return;
        if (p->is_being_arrested || p->is_cuffed || peo_is_suspect_in_arrest_session(p->slot)) {
            c->last_active_ms = now;
            return;
        }
        if (peo_ped_is_shooting(p->ref) || peo_ped_is_in_melee(p->ref)) {
            c->last_active_ms = now;
            return;
        }
        int moving = !cfg->law_last_seen_search && peo_ent_speed(p->ref) > 0.25f;
        if (!cfg->law_last_seen_search && !moving && p->in_vehicle) {
            PeoEntityRef veh = peo_ped_get_vehicle(p->ref);
            moving = peo_ref_valid(veh) && peo_ent_exists(veh) &&
                     peo_ref_equal(peo_veh_ped_in_seat(veh, -1), p->ref) && peo_ent_speed(veh) > 0.25f;
        }
        if (visible || (moving && peo_ped_is_fleeing(p->ref)))
            c->last_active_ms = now;
        if (now - c->last_active_ms < LAW_IDLE_MS && !report_expired(c, now)) return;
    }
    peo_law_clear(ctx, p->ref);
    if (c->closed)
        peo_logf("[Law] 结束报案 id=0x%X reason=%s age=%u", c->incident,
                 down ? "incapacitated" : "expired", now - c->reported_ms);
}

/* Keep the optional off-duty cordon rule separate from duty authorization.
 * Duty protection follows the verified shift, including unarmed arrival. */
#define PLAYER_OFFENSE_CD_MS     12000U
#define PLAYER_SHIELD_LINGER_MS  5000U
#define PLAYER_SHIELD_REFRESH_MS 500U
#define DUTY_REL_MAX             16

enum PlayerShield { SHIELD_OFF, SHIELD_DUTY, SHIELD_CORDON };
typedef struct DutyRelEntry {
    uint32_t cop_group;
    uint32_t player_group;
    int      orig_cop_to_player;
    int      orig_player_to_cop;
    uint8_t  active;
} DutyRelEntry;

static enum PlayerShield g_shield_active;
static uint32_t g_shield_apply_ms;
static uint32_t g_shield_scene_ms;
static uint8_t  g_shield_scene_seen;
static uint8_t  g_player_offense_seen;
static uint32_t g_player_offense_ms;
static PeoEntityRef g_shield_player;
static DutyRelEntry g_duty_rels[DUTY_REL_MAX];
static uint32_t g_duty_rel_player_group;

static void duty_rel_restore(void) {
    for (int i = 0; i < DUTY_REL_MAX; ++i) {
        DutyRelEntry *e = &g_duty_rels[i];
        if (!e->active) continue;
        peo_ped_set_rel_between(e->orig_cop_to_player, e->cop_group, e->player_group);
        peo_ped_set_rel_between(e->orig_player_to_cop, e->player_group, e->cop_group);
        e->active = 0;
    }
    peo_memset(g_duty_rels, 0, sizeof(g_duty_rels));
    g_duty_rel_player_group = 0;
}

static void duty_rel_bind_cop(PeoEntityRef player, uint32_t pg, const PeoPedSnap *cop, int refresh) {
    if (!cop || !cop->is_cop || cop->is_dead || !peo_ref_valid(cop->ref) ||
        peo_ref_equal(cop->ref, player) || !peo_ent_exists(cop->ref)) return;
    uint32_t cg = peo_ped_get_rel_group(cop->ref);
    if (!cg || cg == pg || cg == PEO_REL_CIVMALE || cg == PEO_REL_CIVFEMALE) return;
    int empty = -1;
    for (int i = 0; i < DUTY_REL_MAX; ++i) {
        DutyRelEntry *e = &g_duty_rels[i];
        if (e->active) {
            if (e->cop_group == cg && e->player_group == pg) {
                if (refresh) {
                    peo_ped_set_rel_between(0, cg, pg);
                    peo_ped_set_rel_between(0, pg, cg);
                }
                return;
            }
        } else if (empty < 0) empty = i;
    }
    if (empty < 0) return;
    int c2p = peo_ped_get_rel_between_peds(cop->ref, player);
    int p2c = peo_ped_get_rel_between_peds(player, cop->ref);
    if (c2p < 0 || c2p > 5) c2p = 3;
    if (p2c < 0 || p2c > 5) p2c = 3;
    g_duty_rels[empty] = (DutyRelEntry){
        .cop_group = cg, .player_group = pg,
        .orig_cop_to_player = c2p, .orig_player_to_cop = p2c, .active = 1
    };
    peo_ped_set_rel_between(0, cg, pg);
    peo_ped_set_rel_between(0, pg, cg);
}

static void duty_rel_bind_group(uint32_t pg, uint32_t cg, int refresh) {
    if (!cg || cg == pg || cg == PEO_REL_CIVMALE || cg == PEO_REL_CIVFEMALE) return;
    int empty = -1;
    for (int i = 0; i < DUTY_REL_MAX; ++i) {
        DutyRelEntry *e = &g_duty_rels[i];
        if (e->active) {
            if (e->cop_group == cg && e->player_group == pg) {
                if (refresh) {
                    peo_ped_set_rel_between(0, cg, pg);
                    peo_ped_set_rel_between(0, pg, cg);
                }
                return;
            }
        } else if (empty < 0) empty = i;
    }
    if (empty < 0) return;
    g_duty_rels[empty] = (DutyRelEntry){
        .cop_group = cg, .player_group = pg,
        .orig_cop_to_player = 3, .orig_player_to_cop = 3, .active = 1
    };
    peo_ped_set_rel_between(0, cg, pg);
    peo_ped_set_rel_between(0, pg, cg);
}

/* 执勤期间将所有在场警员关系组与玩家绑定为 Companion(0)，并即时化解残留敌意或误伤，
 * 叠加逐帧犯罪压制与载具免通缉，彻底杜绝同事反应、敌意或误加通缉；下班/切人/任务暂停时全部恢复。 */
static void duty_protect_from_cops(const PeoFrameCtx *ctx, int refresh_rel) {
    uint32_t pg = peo_ped_get_rel_group(ctx->player_ref);
    if (!pg) pg = PEO_REL_PLAYER;
    if (g_duty_rel_player_group && g_duty_rel_player_group != pg) duty_rel_restore();
    g_duty_rel_player_group = pg;
    peo_player_suppress_crime_this_frame(ctx->player_ref);
    if (peo_ped_is_in_any_vehicle(ctx->player_ref)) {
        PeoEntityRef car = peo_ped_get_vehicle(ctx->player_ref);
        if (peo_ref_valid(car)) peo_veh_set_influences_wanted(car, 0);
    }
    /* 预绑定引擎内置执法关系组，确保远近同事从第一帧即保持绝对同伴关系 */
    duty_rel_bind_group(pg, peo_joaat("COP"), refresh_rel);
    duty_rel_bind_group(pg, peo_joaat("SECURITY_GUARD"), refresh_rel);
    duty_rel_bind_group(pg, peo_joaat("ARMY"), refresh_rel);
    if (ctx->witness_cops && ctx->witness_cop_count > 0) {
        int wn = ctx->witness_cop_count;
        if (wn > PEO_MAX_SCANNED_PEDS) wn = PEO_MAX_SCANNED_PEDS;
        for (int i = 0; i < wn; ++i)
            duty_rel_bind_cop(ctx->player_ref, pg, &ctx->witness_cops[i], refresh_rel);
    }
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop || p->is_dead || p->is_player || p->is_partner ||
            !peo_ref_valid(p->ref) || peo_ref_equal(p->ref, ctx->player_ref) ||
            !peo_ent_exists(p->ref)) continue;
        duty_rel_bind_cop(ctx->player_ref, pg, p, refresh_rel);
        if (peo_ref_equal(p->ref, ctx->duty_buddy) || p->is_cuffed || p->is_being_arrested ||
            peo_is_cop_in_arrest_session(p->slot)) continue;
        int damaged = peo_ent_damaged_by(p->ref, ctx->player_ref);
        if (damaged) peo_ent_clear_last_damage(p->ref);
        int hostile = peo_ped_in_combat_with(p->ref, ctx->player_ref) ||
                      (peo_ped_is_in_melee(p->ref) &&
                       peo_ref_equal(peo_ped_get_melee_target(p->ref), ctx->player_ref));
        if (hostile) {
            if (!damaged) peo_ent_clear_last_damage(p->ref);
            duty_rel_bind_cop(ctx->player_ref, pg, p, 1);
            if (peo_task_can_issue(p->ref)) {
                peo_task_clear(p->ref);
                if (peo_ctrl()->cfg.debug_log)
                    peo_logf("[Law] duty_deescalate cop=0x%X t=%u", p->slot, ctx->now_ms);
            }
        }
    }
}

static uint32_t g_shield_rel_group;

static void set_player_shield(enum PlayerShield next, uint32_t now) {
    if (next != SHIELD_DUTY && g_duty_rel_player_group) duty_rel_restore();
    if (next == g_shield_active &&
        (!next || now - g_shield_apply_ms < PLAYER_SHIELD_REFRESH_MS)) return;
    PeoEntityRef owner = g_shield_player;
    if (!peo_ref_valid(owner) || !peo_ent_exists(owner)) {
        if (g_shield_active == SHIELD_DUTY && next != SHIELD_DUTY) {
            peo_player_set_max_wanted(5);
            if (g_shield_rel_group) {
                peo_ped_set_rel_group_affects_wanted(g_shield_rel_group, 1);
                g_shield_rel_group = 0;
            }
        }
        g_shield_active = SHIELD_OFF;
        return;
    }
    int protect = next != SHIELD_OFF;
    int duty = next == SHIELD_DUTY;
    peo_law_set_all_police_ignore_ped(owner, protect);
    peo_law_set_wanted_action_ignored(owner, protect);
    peo_law_suppress_reactions_to_ped(owner, protect);
    peo_player_set_police_ignore(owner, duty);
    if (duty) {
        uint32_t rel = peo_ped_get_rel_group(owner);
        if (!rel) rel = PEO_REL_PLAYER;
        if (g_shield_rel_group && g_shield_rel_group != rel)
            peo_ped_set_rel_group_affects_wanted(g_shield_rel_group, 1);
        g_shield_rel_group = rel;
        peo_player_set_max_wanted(0);
        peo_ped_set_rel_group_affects_wanted(rel, 0);
    } else if (g_shield_active == SHIELD_DUTY) {
        peo_player_set_max_wanted(5);
        if (g_shield_rel_group) {
            peo_ped_set_rel_group_affects_wanted(g_shield_rel_group, 1);
            g_shield_rel_group = 0;
        }
    }
    g_shield_active = next;
    g_shield_apply_ms = now;
}

void peo_law_note_player_offense(uint32_t now_ms) {
    g_player_offense_seen = 1U;
    g_player_offense_ms = now_ms;
}

void peo_law_release_player_shield(const PeoFrameCtx *ctx) {
    /* No entity natives while the world is unavailable. Keep the original
     * generation for cleanup on the first valid frame, never the next owner. */
    if (!ctx || !ctx->player_valid) return;
    set_player_shield(SHIELD_OFF, 0);
}

/* Civilian cordon only. Damage flags are sticky, so record rising edges. */
static PeoEntityRef g_player_harmed[PEO_MAX_SCANNED_PEDS];
static int g_harmed_count;
static int player_new_harm(const PeoFrameCtx *ctx) {
    static PeoEntityRef current[PEO_MAX_SCANNED_PEDS];
    int count = 0, offense = 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->is_player || peo_ref_equal(p->ref, ctx->player_ref) || !peo_ref_valid(p->ref) ||
            p->is_dead || p->is_partner || !peo_ent_damaged_by(p->ref, ctx->player_ref)) continue;
        current[count++] = p->ref;
        int seen = 0;
        for (int k = 0; k < g_harmed_count; ++k)
            if (peo_ref_equal(g_player_harmed[k], p->ref)) { seen = 1; break; }
        if (!seen) offense = 1;
    }
    if (count) peo_memcpy(g_player_harmed, current, (unsigned)count * sizeof(*current));
    g_harmed_count = count;
    return offense;
}

void peo_law_update_player_shield(const PeoFrameCtx *ctx) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctrl || !ctx->player_valid || ctx->mission_suspended ||
        (!ctx->player_on_duty && !ctrl->cfg.law_player_cordon_shield) ||
        (unsigned)ctx->ped_count > PEO_MAX_SCANNED_PEDS ||
        !peo_ref_valid(ctx->player_ref) || !peo_ent_exists(ctx->player_ref) || peo_ent_is_dead(ctx->player_ref)) {
        peo_law_release_player_shield(ctx);
        g_shield_scene_seen = 0;
        return;
    }

    if (!peo_ref_equal(ctx->player_ref, g_shield_player)) {
        peo_law_release_player_shield(ctx);
        g_harmed_count = g_player_offense_seen = g_shield_scene_seen = 0;
        g_shield_player = ctx->player_ref;
    }

    if (ctx->player_on_duty) {
        g_shield_scene_seen = 0;
        const PeoPedSnap *player = snapshot(ctx, ctx->player_ref);
        if (!ctx->player_ptr || peo_resolve_entity_ref(&ctx->player_ref) != ctx->player_ptr ||
            (player && (player->is_cuffed || player->is_being_arrested))) {
            peo_law_release_player_shield(ctx);
            return;
        }
        int refresh = g_shield_active != SHIELD_DUTY || ctx->now_ms - g_shield_apply_ms >= PLAYER_SHIELD_REFRESH_MS;
        set_player_shield(SHIELD_DUTY, ctx->now_ms);
        if (g_shield_active == SHIELD_DUTY) duty_protect_from_cops(ctx, refresh);
        return;
    }

    if (player_new_harm(ctx) || peo_ped_is_shooting(ctx->player_ref) ||
        peo_ped_is_in_melee(ctx->player_ref) || peo_ped_is_jacking(ctx->player_ref))
        peo_law_note_player_offense(ctx->now_ms);
    int offense = g_player_offense_seen && ctx->now_ms - g_player_offense_ms < PLAYER_OFFENSE_CD_MS;

    /* Explicit legacy cordon option only. A duty flag can never authorize a
     * one-star correction during a delayed sign-out or character change. */
    if (ctx->active_incidents || mod_callvcpd_active_anchor_count() > 0 || mod_gang_hit_is_active()) {
        g_shield_scene_seen = 1U;
        g_shield_scene_ms = ctx->now_ms;
    }
    if (offense || !g_shield_scene_seen || ctx->now_ms - g_shield_scene_ms >= PLAYER_SHIELD_LINGER_MS) {
        peo_law_release_player_shield(ctx);
        return;
    }
    if (ctx->player_wanted_level == 1 && g_shield_active == SHIELD_CORDON) {
        peo_player_clear_wanted(ctx->player_ref);
        peo_logf("[Law] 已拦截无罪玩家通缉圈误加1星");
        return;
    }
    set_player_shield(ctx->player_wanted_level ? SHIELD_OFF : SHIELD_CORDON, ctx->now_ms);
}
