/* 单脚本线程上的警员分配。此层不查原生对象、不下任务、不清任务。 */
#include "police_assignment.h"
#include "law_events.h"

PoliceRoster g_police_roster;

typedef struct AssignedUnit {
    PeoEntityRef target, officer, driver, partner;
    uint32_t target_slot, driver_slot, partner_slot, incident;
} AssignedUnit;
static AssignedUnit g_custody[PEO_MAX_ARREST_SLOTS], g_road;
static PeoEntityRef g_roster_player;

static int unit_has(const AssignedUnit *unit, PeoEntityRef cop) {
    return peo_ref_valid(cop) && (peo_ref_equal(unit->officer, cop) ||
           peo_ref_equal(unit->driver, cop) || peo_ref_equal(unit->partner, cop));
}

static PeoEntityRef reserved_for(PeoEntityRef cop) {
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i)
        if (unit_has(&g_custody[i], cop)) return g_custody[i].target;
    return unit_has(&g_road, cop) ? g_road.target : (PeoEntityRef){0};
}

PeoEntityRef police_assignment_target(PeoEntityRef cop) {
    if (!peo_ref_valid(cop)) return (PeoEntityRef){0};
    PeoEntityRef target = reserved_for(cop);
    if (peo_ref_valid(target)) return target;
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        const AiEngagedCop *e = &g_police_roster.engaged[i];
        const PatrolResponse *r = &g_police_roster.responses[i];
        if (peo_ref_equal(e->cop, cop)) return e->target;
        if (peo_ref_equal(r->cop, cop)) return r->target;
    }
    return (PeoEntityRef){0};
}

void police_assignment_reset_foot(void) {
    g_police_roster = (PoliceRoster){0};
}

/* 现场还没有案号/任务配对时，仅在贴身距离内计入最近的人，等距按槽位稳定选择。 */
int police_assignment_contact(const PeoFrameCtx *ctx, const PeoPedSnap *cop,
                              const PeoPedSnap *suspect, float radius) {
    float d = peo_dist_sq(cop->pos, suspect->pos);
    if (cop->in_vehicle || cop->wanted_level || !(radius > 0.f && d <= radius * radius)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *other = &ctx->peds[i];
        if (!other->wanted_level || other->is_cop || other->is_dead || other->is_cuffed ||
            other->is_player || other->is_partner || other->slot == suspect->slot) continue;
        float alt = peo_dist_sq(cop->pos, other->pos);
        if (alt < d || (alt == d && other->slot < suspect->slot)) return 0;
    }
    return 1;
}

/* 只清除确有换代、换案、死亡证据的记录。短暂缺样由调度器释放名额，
 * 保留实际落令时间。待编号首次绑定正式案号时不重发。 */
static int replaced(const PeoFrameCtx *ctx, PeoEntityRef cop, uint32_t cop_slot,
                    PeoEntityRef target, uint32_t slot, uint32_t *incident) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->slot == cop_slot && (!peo_ref_equal(cop, p->ref) || !p->is_cop || p->is_dead))
            return 1;
        if (p->slot != slot) continue;
        if (!peo_ref_equal(target, p->ref) || p->is_dead || p->is_cuffed || p->is_being_arrested)
            return 1;
        if (!peo_law_has_incident(p->incident_id)) continue;
        if (peo_law_has_incident(*incident) && *incident != p->incident_id) return 1;
        *incident = p->incident_id;
    }
    return 0;
}

/* 记录仪在本帧调度前取样。复核身份和案号时只改临时副本，不续派任务、
 * 不更新冷却表，也不将已经释放的 recent[] 当成有效指令。 */
static int display_target(const PeoFrameCtx *ctx, const PeoPedSnap *cop, PeoEntityRef target,
                          uint32_t slot, uint32_t incident) {
    return slot && peo_ref_valid(target) &&
           !replaced(ctx, cop->ref, cop->slot, target, slot, &incident);
}

OfficerStatus police_assignment_status(const PeoFrameCtx *ctx, const PeoPedSnap *cop) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !cop || !cop->is_cop ||
        !cop->slot || !peo_ref_valid(cop->ref) || cop->is_dead || cop->is_cuffed ||
        cop->is_being_arrested || ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS ||
        (peo_ref_valid(g_roster_player) && !peo_ref_equal(g_roster_player, ctx->player_ref)))
        return OFFICER_UNKNOWN;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        const AssignedUnit *u = &g_custody[i];
        const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
        if (!s->active || !peo_ref_equal(u->target, s->suspect_ref) || !unit_has(u, cop->ref)) continue;
        if ((s->transport_driver_slot == cop->slot && peo_ref_equal(u->driver, cop->ref)) ||
            (s->transport_partner_slot == cop->slot && peo_ref_equal(u->partner, cop->ref)))
            return OFFICER_ESCORT;
        if (s->cop_slot == cop->slot && peo_ref_equal(u->officer, cop->ref))
            return s->cuffed ? OFFICER_ESCORT : OFFICER_ARREST;
    }
    if (((g_road.driver_slot == cop->slot && peo_ref_equal(g_road.driver, cop->ref)) ||
         (g_road.partner_slot == cop->slot && peo_ref_equal(g_road.partner, cop->ref))) &&
        display_target(ctx, cop, g_road.target, g_road.target_slot, g_road.incident))
        return OFFICER_INTERCEPT;
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        const AiEngagedCop *e = &g_police_roster.engaged[i];
        if (e->cop_slot == cop->slot && peo_ref_equal(e->cop, cop->ref) &&
            display_target(ctx, cop, e->target, e->target_slot, e->incident))
            return e->cordon ? OFFICER_CORDON : OFFICER_COMBAT;
        const PatrolResponse *r = &g_police_roster.responses[i];
        if (r->cop_slot != cop->slot || !peo_ref_equal(r->cop, cop->ref) ||
            !display_target(ctx, cop, r->target, r->target_slot, r->incident)) continue;
        if (r->order == POLICE_RESPOND) return OFFICER_RESPOND;
        if (r->order == POLICE_APPROACH && ctx->now_ms - r->sent_ms < POLICE_APPROACH_MS)
            return OFFICER_APPROACH;
    }
    return OFFICER_UNKNOWN;
}

void police_assignment_begin(const PeoFrameCtx *ctx) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        police_assignment_reset_foot();
        police_assignment_end_intercept();
        g_roster_player = (PeoEntityRef){0};
        return;
    }
    if (peo_ref_valid(g_roster_player) && !peo_ref_equal(g_roster_player, ctx->player_ref)) {
        police_assignment_reset_foot();
        police_assignment_end_intercept();
    }
    g_roster_player = ctx->player_ref;
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        AiEngagedCop *e = &g_police_roster.engaged[i];
        PatrolResponse *r = &g_police_roster.responses[i];
        if (e->cop_slot && replaced(ctx, e->cop, e->cop_slot, e->target, e->target_slot, &e->incident))
            *e = (AiEngagedCop){0};
        if (r->cop_slot && replaced(ctx, r->cop, r->cop_slot, r->target, r->target_slot, &r->incident))
            *r = (PatrolResponse){0};
    }
    for (int i = 0; i < AI_MAX_ENGAGED * 2; ++i) {
        PatrolResponse *r = &g_police_roster.recent[i];
        if (r->cop_slot && (ctx->now_ms - r->sent_ms > 60000U ||
            replaced(ctx, r->cop, r->cop_slot, r->target, r->target_slot, &r->incident)))
            *r = (PatrolResponse){0};
    }
    if (peo_ref_valid(g_road.driver)) {
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            if (p->slot == g_road.target_slot) {
                if (peo_ref_equal(p->ref, g_road.target) && p->incident_id == g_road.incident &&
                    !p->is_cuffed && !p->is_being_arrested && !p->is_dead && p->in_vehicle) continue;
            } else {
                if (!p->slot || (p->slot != g_road.driver_slot && p->slot != g_road.partner_slot)) continue;
                PeoEntityRef assigned = p->slot == g_road.driver_slot ? g_road.driver : g_road.partner;
                if (peo_ref_equal(p->ref, assigned) && p->is_cop && !p->is_dead && p->in_vehicle &&
                    !p->is_cuffed && !p->is_being_arrested && !peo_law_has_incident(p->incident_id)) continue;
            }
            police_assignment_end_intercept();
            break;
        }
    }
}

/* 仅继承仍在有效期内的同一警员、同一嫌犯的接近命令。赴报案点不能继承。 */
int police_assignment_continue_approach(const PeoPedSnap *cop, const PeoPedSnap *suspect,
                                        uint32_t now, uint32_t *sent_ms) {
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        const PatrolResponse *r = &g_police_roster.responses[i];
        if (r->order != POLICE_APPROACH || r->cop_slot != cop->slot || r->target_slot != suspect->slot ||
            !peo_ref_equal(r->cop, cop->ref) || !peo_ref_equal(r->target, suspect->ref) ||
            (peo_law_has_incident(r->incident) && r->incident != suspect->incident_id) ||
            now - r->sent_ms >= POLICE_APPROACH_MS) continue;
        *sent_ms = r->sent_ms;
        return 1;
    }
    return 0;
}

void police_assignment_custody(int index, PeoEntityRef target, PeoEntityRef cop,
                               PeoEntityRef driver, PeoEntityRef partner) {
    AssignedUnit *u = &g_custody[index];
    if (!peo_ref_valid(target)) { *u = (AssignedUnit){0}; return; }
    *u = (AssignedUnit){.target=target, .officer=cop, .driver=driver, .partner=partner};
    if (unit_has(u, g_road.driver) || unit_has(u, g_road.partner) || peo_ref_equal(target, g_road.target))
        police_assignment_end_intercept();
    /* 原生配对或同案徒步接近已转入拘捕。释放后不得重新认领旧的步警任务。 */
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        AiEngagedCop *e = &g_police_roster.engaged[i];
        PatrolResponse *r = &g_police_roster.responses[i];
        if (unit_has(u, e->cop) || peo_ref_equal(target, e->target)) *e = (AiEngagedCop){0};
        if (unit_has(u, r->cop) || peo_ref_equal(target, r->target)) *r = (PatrolResponse){0};
    }
    for (int i = 0; i < AI_MAX_ENGAGED * 2; ++i) {
        PatrolResponse *r = &g_police_roster.recent[i];
        if (unit_has(u, r->cop) || peo_ref_equal(target, r->target)) *r = (PatrolResponse){0};
    }
}

PatrolResponse *police_assignment_last(PeoEntityRef cop, uint32_t now) {
    PatrolResponse *slot = &g_police_roster.recent[0];
    for (int i = 0; i < AI_MAX_ENGAGED * 2; ++i) {
        PatrolResponse *r = &g_police_roster.recent[i];
        if (peo_ref_equal(cop, r->cop)) return r;
        if (!r->cop_slot || (slot->cop_slot && now - r->sent_ms > now - slot->sent_ms)) slot = r;
    }
    return slot;
}

void police_assignment_engage(const AiEngagedCop *pair, uint32_t now, int cordon) {
    /* 发出接敌任务前撤销同一警员的赴警配对，避免回调期间仍被算作旧案警力。 */
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        PatrolResponse *r = &g_police_roster.responses[i];
        if (peo_ref_equal(r->cop, pair->cop)) *r = (PatrolResponse){0};
    }
    *police_assignment_last(pair->cop, now) = (PatrolResponse){
        .cop=pair->cop, .cop_slot=pair->cop_slot, .target=pair->target, .target_slot=pair->target_slot,
        .incident=pair->incident, .sent_ms=now, .order=cordon ? POLICE_CORDON : POLICE_COMBAT};
}

int police_assignment_ready(const PeoPedSnap *cop, PeoEntityRef target,
                            enum PoliceOrder order, uint32_t now, uint32_t delay) {
    if (peo_ref_valid(reserved_for(cop->ref))) return 0;
    const PatrolResponse *r = police_assignment_last(cop->ref, now);
    if (!peo_ref_equal(cop->ref, r->cop) || r->cop_slot != cop->slot ||
        now - r->sent_ms >= (delay ? delay : AI_RETASK_MS)) return 1;
    /* 已有路线由原来的移动/静止间隔决定是否续发。接敌允许抢占赴警和普通警戒。 */
    if (r->order == POLICE_RESPOND || r->order == POLICE_APPROACH)
        return order == POLICE_COMBAT || (order == POLICE_RESPOND && peo_ref_equal(r->target, target));
    return r->order == POLICE_CORDON && order == POLICE_COMBAT;
}

int police_assignment_intercepting(PeoEntityRef cop) { return unit_has(&g_road, cop); }

void police_assignment_end_intercept(void) { g_road = (AssignedUnit){0}; }

int police_assignment_intercept(const PeoPedSnap *cop, const PeoPedSnap *partner,
                                PeoEntityRef target, uint32_t slot, uint32_t incident,
                                uint32_t now, uint32_t delay) {
    if (!cop || !cop->slot || !peo_ref_valid(cop->ref) || !slot || !peo_ref_valid(target) ||
        !peo_law_has_incident(incident) || (partner && (!partner->slot || partner->slot == cop->slot ||
            !peo_ref_valid(partner->ref) || peo_ref_equal(partner->ref, cop->ref))) ||
        peo_ref_valid(g_road.driver) || peo_ref_valid(police_assignment_target(cop->ref)) ||
        !police_assignment_ready(cop, target, POLICE_INTERCEPT, now, delay) ||
        (partner && (peo_ref_valid(police_assignment_target(partner->ref)) ||
                     !police_assignment_ready(partner, target, POLICE_INTERCEPT, now, delay)))) return 0;
    g_road = (AssignedUnit){.target=target, .driver=cop->ref, .target_slot=slot, .incident=incident,
                            .driver_slot=cop->slot, .partner_slot=partner ? partner->slot : 0,
                            .partner=partner ? partner->ref : (PeoEntityRef){0}};
    *police_assignment_last(cop->ref, now) = (PatrolResponse){.cop=cop->ref, .cop_slot=cop->slot,
        .target=target, .target_slot=slot, .incident=incident, .sent_ms=now, .order=POLICE_INTERCEPT};
    return 1;
}
