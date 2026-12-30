/* LAW and phone simulations exercise dispatch against their own world.
 * Actor state machines run against the field and fleet test worlds. */
#pragma once
#include "duty_field.h"
#include "duty_fleet.h"
#include "duty_uniform.h"
#include "duty_takeover.h"
static int simulated_dress, simulated_agency, simulated_uniform;
static int simulated_takeover_active, simulated_takeover_switching, simulated_preset_calls;
void duty_takeover_reset(const PeoFrameCtx *ctx) {
    (void)ctx;
    simulated_takeover_active = simulated_takeover_switching = 0;
}
int duty_takeover_begin_shift(const PeoFrameCtx *ctx, int agency, int role,
                              PeoVec3 focus_hint, int has_focus_hint) {
    (void)ctx; (void)role; (void)focus_hint; (void)has_focus_hint;
    simulated_agency = agency;
    return 1;
}
int duty_takeover_begin_exit(const PeoFrameCtx *ctx) { (void)ctx; simulated_takeover_active = 0; return 1; }
void duty_takeover_tick(PeoFrameCtx *ctx, PeoVec3 focus_hint, int has_focus_hint) {
    (void)ctx; (void)focus_hint; (void)has_focus_hint;
}
int duty_takeover_active(void) { return simulated_takeover_active; }
int duty_takeover_switching(void) { return simulated_takeover_switching; }
int duty_takeover_exiting(void) { return 0; }
int duty_takeover_stage(void) { return simulated_takeover_active ? DT_ACTIVE : DT_IDLE; }
int duty_takeover_take_handoff(void) { return 0; }
int duty_takeover_take_started(void) { return 0; }
int duty_takeover_take_respawned(void) { return 0; }
int duty_takeover_take_exited(void) { return 0; }
PeoEntityRef duty_takeover_current_cop(void) { return (PeoEntityRef){0}; }
PeoEntityRef duty_takeover_origin_player(void) { return (PeoEntityRef){0}; }
PeoVec3 duty_takeover_target_pos(void) { return (PeoVec3){0}; }
int duty_takeover_has_target_pos(void) { return 0; }
uint32_t duty_takeover_officer_count(void) { return 0; }
int duty_takeover_cop_health_cap(void) { return 120; }
int duty_uniform_state(void) { return simulated_dress; }
void duty_uniform_tick(const PeoFrameCtx *ctx) {}
void duty_uniform_end(const PeoFrameCtx *ctx) { simulated_dress = DRESS_PLAIN; }
void duty_uniform_begin(const PeoFrameCtx *ctx, int agency, int uniform) {
    simulated_agency = agency;
    simulated_uniform = uniform;
    simulated_dress = uniform == 2 ? DRESS_PLAIN : DRESS_LOADING;
}

#include "mod_callouts.h"
#include "duty_evidence.h"
static PeoCalloutInfo simulated_callout;
static const PeoCalloutInfo no_callout;
const PeoCalloutInfo *mod_callouts_actor(PeoEntityRef ref, uint32_t slot) {
    return simulated_callout.slot==slot && simulated_callout.serial &&
        peo_ref_equal(ref,simulated_callout.target) ? &simulated_callout : &no_callout;
}
const PeoCalloutInfo *mod_callouts_find(uint32_t serial) {
    return serial && serial==simulated_callout.serial ? &simulated_callout : &no_callout;
}
const PeoCalloutInfo *mod_callouts_candidate(const PeoFrameCtx *ctx, int tactical) {
    return simulated_callout.site && simulated_callout.stage>=2 &&
        !simulated_callout.accepted && !simulated_callout.resolved && !simulated_callout.declined &&
        (!tactical || peo_callouts[simulated_callout.id].risk) ? &simulated_callout : &no_callout;
}
uint32_t mod_callouts_group(PeoEntityRef r) {
    return simulated_callout.site && peo_ref_equal(r,simulated_callout.target) ? simulated_callout.serial : 0;
}
int mod_callouts_member(PeoEntityRef ref) {
    return simulated_callout.serial && peo_ref_equal(ref,simulated_callout.target);
}
void mod_callouts_detach(void) {
    simulated_callout.accepted=simulated_callout.declined=simulated_callout.attended=0;
}
int mod_callouts_opponent(PeoEntityRef ref) {
    return simulated_callout.id == CO_BANK_ALERT && simulated_callout.accepted &&
           peo_ref_equal(ref, simulated_callout.target);
}
void mod_callouts_reset(const PeoFrameCtx *ctx) { simulated_callout = (PeoCalloutInfo){0}; }
void mod_callouts_tick(const PeoFrameCtx *ctx) {}
int mod_callouts_reply(const PeoFrameCtx *ctx, uint32_t serial, int accept) {
    if (!serial || serial != simulated_callout.serial) return 0;
    if (simulated_callout.stage<2 || simulated_callout.resolved) return 0;
    simulated_callout.accepted = !!accept;
    simulated_callout.declined = !accept;
    simulated_callout.attended = !!accept;
    return 1;
}
void mod_callouts_complete(const PeoFrameCtx *ctx, uint32_t serial) {
    if (serial && simulated_callout.serial == serial) mod_callouts_reset(ctx);
}
int mod_callouts_preset_pursuit(const PeoFrameCtx *ctx, PeoVec3 near_pos) {
    (void)ctx; (void)near_pos;
    ++simulated_preset_calls;
    return 1;
}
void mod_callouts_publish(const PeoFrameCtx *ctx, PeoPhoneState *out) {
    out->value[PH_CALLOUT_ID] = simulated_callout.accepted ? simulated_callout.id : 0;
    out->value[PH_CALLOUT_STAGE] = simulated_callout.accepted ? simulated_callout.stage : 0;
    out->value[PH_CALLOUT_MASK] = peo_ctrl()->cfg.callout_mask;
}
#ifndef TEST_REAL_FIELD
uint32_t duty_evidence_plate_view(PeoEntityRef car,int *checked,int *stolen,int *expired) {
    *checked=*stolen=*expired=0;
#ifdef TEST_VCPD
    if (peo_ref_valid(car)) return 123456;
#endif
    return 0;
}
static unsigned simulated_evidence, simulated_tests, simulated_crime, simulated_verdict;
static PeoEntityRef simulated_subject;
int duty_evidence_document(const PeoPedSnap *p,DutyDocumentView *out) {
#ifdef TEST_VCPD
    if (p && peo_ref_equal(p->ref,simulated_subject) && (simulated_tests&DE_ID)) {
        *out=(DutyDocumentView){.tests=DE_ID,.number=731925};
        return 1;
    }
#endif
    return 0;
}
void duty_evidence_reset(void) {
    simulated_subject = (PeoEntityRef){0};
    simulated_evidence = simulated_tests = simulated_crime = simulated_verdict = 0;
}
void duty_evidence_begin(const PeoFrameCtx *ctx, const PeoPedSnap *p, int id, uint32_t seed) {
    if (!peo_ref_equal(simulated_subject,p->ref)) simulated_tests=0;
    simulated_subject = p->ref;
}
void duty_evidence_confirm(PeoEntityRef ref, uint32_t incident) {}
int duty_evidence_driver(PeoEntityRef ref, PeoEntityRef car) { return 1; }
int duty_evidence_matches(PeoEntityRef ref) { return peo_ref_equal(ref, simulated_subject); }
int duty_evidence_subject(const PeoPedSnap *p) { return duty_evidence_matches(p->ref); }
void duty_evidence_scene(const PeoPedSnap *p, int id) {}
void duty_evidence_tick(const PeoFrameCtx *ctx, const PeoPedSnap *p) {}
void duty_evidence_publish(PeoEntityRef ref, int32_t *v) {
    v[PH_DUTY_EVIDENCE] = simulated_evidence;
    v[PH_DUTY_TESTS] = duty_evidence_matches(ref) ? simulated_tests : 0;
}
uint32_t duty_evidence_crime(PeoEntityRef ref, int *stars) { *stars = 1; return simulated_crime; }
int duty_evidence_verdict(PeoEntityRef ref) { return simulated_verdict; }

static int simulated_field_result, simulated_field_phase;
void duty_field_reset(const PeoFrameCtx *ctx) { simulated_field_result = simulated_field_phase = 0; }
void duty_field_update(const PeoFrameCtx *ctx, int at_station) {}
int duty_field_command(const PeoFrameCtx *ctx, int field, const PeoPedSnap *p,
                       uint32_t incident, int at_station) {
#ifdef TEST_VCPD
    /* Acknowledge only the matching actor. Live animation and evidence
     * lifetimes are tested separately against the real field module. */
    if (p->slot==7 && incident==7007 && field==PH_DUTY_STOP && !simulated_field_phase) {
        simulated_field_phase=DUTY_F_STOPPED;
        return 1;
    }
    if (p->slot==7 && incident==7007 && field==PH_DUTY_ID && simulated_field_phase==DUTY_F_STOPPED) {
        simulated_subject=p->ref;
        simulated_tests|=DE_ID;
        return 1;
    }
#endif
    return 0;
}
int duty_field_stage(void) { return simulated_field_phase; }
int duty_field_owns(PeoEntityRef ref) { return 0; }
int duty_field_take_result(void) {
    int result = simulated_field_result;
    simulated_field_result = 0;
    return result;
}
#endif
static int mock_duty_car, mock_car_plan, mock_plan_calls;
void duty_fleet_plan(const PeoFrameCtx *ctx,int car) {
    if (ctx && ctx->player_on_duty) {
        mock_car_plan=car;
        ++mock_plan_calls;
    }
}
void duty_fleet_reset(const PeoFrameCtx *ctx) { mock_duty_car=0; }
void duty_backup_reset(const PeoFrameCtx *ctx) {}
void duty_backup_update(const PeoFrameCtx *ctx, PeoEntityRef subject) {}
int duty_backup_request(const PeoFrameCtx *ctx, int kind, PeoEntityRef subject) { return 1; }
int duty_backup_status(const PeoFrameCtx *ctx, int kind, PeoEntityRef subject) { return 1; }
void duty_fleet_update(const PeoFrameCtx *ctx, int role, PeoEntityRef ref) {}
void duty_fleet_refs(PeoFrameCtx *ctx) {}
int duty_fleet_command(const PeoFrameCtx *ctx, int field, int role) {
    if (field != PH_DUTY_GARAGE || !ctx->player_on_duty || !role) return 0;
    mock_duty_car = mock_duty_car ? DUTY_UNIT_NONE : DUTY_UNIT_PENDING;
    return 1;
}
int duty_fleet_equip(const PeoFrameCtx *ctx, int role) {
    return ctx && ctx->player_on_duty && (role == DUTY_ROLE_PATROL || role == DUTY_ROLE_SWAT);
}
int duty_fleet_buy(const PeoFrameCtx *ctx, int role) {
    return ctx && ctx->player_on_duty && (role == DUTY_ROLE_PATROL || role == DUTY_ROLE_SWAT);
}
int duty_fleet_car(void) { return mock_duty_car; }
int duty_fleet_buddy(void) { return DUTY_UNIT_NONE; }
