/* Private to mod_npc_crime.c. A live scene provides motion samples or a
 * vehicle to check. Who saw it and when are decided by the witness system. */
#pragma once

static uint32_t plate_observer(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef car) {
    PeoVec3 pos = peo_ent_coords(car);
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = ctx->peds + i;
        if (!cop->is_cop || !(peo_dist_sq(cop->pos, p->pos) <= 35.f * 35.f &&
                              peo_dist_sq(cop->pos, pos) <= 35.f * 35.f) ||
            !crime_evidence_officer(ctx, cop) || !peo_law_cop_facing(cop, pos) ||
            !crime_evidence_cop_los(ctx, cop, p) || !peo_ent_exists(car) ||
            !peo_ent_has_los(cop->ref, car) || !peo_ped_snapshot_current(cop)) continue;
        return cop->slot;
    }
    return 0;
}

/* 只接实际驾驶动作。醉驾、证件、在逃、交易及抢包等仍需核查；
 * 碰撞、劫车和攻击由原采样器处理。路人保留案发位置并按原规则等待安全报案。 */
static int observe_driving(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                           const PeoPedSnap *p, int civilians) {
    int action = mod_callouts_observation(ctx, p->ref);
    int driving = action == CO_WRONGWAY || action == CO_RECKLESS || action == CO_RACING;
    const PeoCalloutInfo *co = mod_callouts_actor(p->ref, p->slot);
    int preset_chase = ctx->player_on_duty && co->preset && co->stage == 2 && !co->resolved &&
                       peo_ref_equal(co->target, p->ref) && co->slot == p->slot &&
                       cfg->ai_enabled;
    int plate = co->id == CO_STOLEN && co->stage == 2 && !co->resolved &&
                peo_ref_equal(co->target, p->ref) && co->slot == p->slot &&
                cfg->ai_enabled && cfg->ai_fix_cop_direct_witness;
    if (!driving && !plate && !preset_chase) return 0;
    WitnessReport *r = report_slot(p);
    if ((r && (r->already_filed || (r->waiting && r->crime != PEO_CRIME_DANGEROUS_DRIVING))) ||
        recently_reported(p, ctx->now_ms) || !crime_actor_current(p) ||
        !peo_ped_is_human(p->ref) || crime_evidence_shooting(ctx, p) ||
        crime_evidence_melee_active(ctx, p) || crime_evidence_jacking(ctx, p) || armed_fight(ctx, p)) return 0;
    PeoEntityRef car;
    if (!crime_traffic_driver(p, &car)) return 0;
    CrimeReport report = {.scene=p->pos, .seen_ms=ctx->now_ms, .stars=1,
                          .observed_driving=1, .nonlethal=1};
    if (preset_chase) {
        report.source = CR_DUTY;
        report.crime = co->id == CO_ROBBERY ? PEO_CRIME_ASSAULT_ARMED : PEO_CRIME_DANGEROUS_DRIVING;
        report.stars = 2;
        report.nonlethal = co->id == CO_ROBBERY ? 0 : 1;
    } else if (plate) {
        if (!peo_ref_equal(car, co->vehicle)) return 0;
        report.observer_slot = plate_observer(ctx, p, car);
        if (!report.observer_slot || !crime_traffic_driver(p, &car) ||
            !peo_ref_equal(car, co->vehicle)) return 0;
        report.crime = mod_callouts_plate_crime(ctx, p, &report.stars);
        if (report.crime != PEO_CRIME_THEFT_VEHICLE || report.stars != 1) return 0;
        report.source = CR_OFFICER;
    } else {
        int observer = traffic_witness(ctx, cfg, p, NULL);
        if (!observer) {
            if (!civilians || !r || r->waiting) return 0;
            /* vehicle 专用于肇逃的原车驶离判定，不能让普通驾驶证词等待二次驶离。 */
            WitnessReport incident = {.ref=p->ref, .crime=PEO_CRIME_DANGEROUS_DRIVING, .stars=1};
            if (begin_testimony(ctx, p, &incident, cfg->crime_witness_radius, civilians)) *r = incident;
            return 0;
        }
        report.source = observer == TRAFFIC_DUTY_PLAYER ? CR_DUTY : CR_OFFICER;
        report.crime = PEO_CRIME_DANGEROUS_DRIVING;
    }
    /* Direct reports use the shared FIFO even when all civilian slots are full. */
    if (report.source == CR_OFFICER) peo_law_note_sighting(p);
    CrimeDecision decision = crime_reports_offer(ctx, cfg, p, report, NULL);
    if (decision.deferred || decision.result != PEO_LAW_REJECTED) {
        peo_logf("[NpcCrimeReport] stage=driving slot=0x%X crime=0x%X source=%d observer=0x%X deferred=%d",
                 p->slot, report.crime, report.source, report.observer_slot, decision.deferred);
        return 1;
    }
    return 0;
}
