/* mod_arrest.c 私有。原生拘捕结束后，手铐、抓握和警员关联可能分帧变化。 */
#ifndef PEO_ARREST_CUSTODY_H
#define PEO_ARREST_CUSTODY_H

static const char *native_custody_wait(const PeoFrameCtx *ctx, const PeoPedSnap *sus,
                                       uint32_t handle) {
    if (peo_ref_valid(peo_ped_grappler(sus->ref)) || peo_ped_is_getting_up(sus->ref) ||
        !mobile_for_contact(sus->ref) ||
        (handle == NO_ARREST_OFFICER && peo_ped_is_being_arrested(sus->ref)))
        return "native_action_pending";
    if (!peo_task_can_issue(sus->ref)) return "suspect_task_busy";
    NativeCuffs *record = NULL;
    uint32_t now = ctx->now_ms;
    for (unsigned i = 0; i < sizeof(g_native_cuffs) / sizeof(*g_native_cuffs); ++i) {
        NativeCuffs *entry = &g_native_cuffs[i];
        if (entry->slot == sus->slot && peo_ref_equal(entry->ref, sus->ref)) {
            record = entry;
            break;
        }
        if (!entry->slot || now - entry->seen > MAX_OBSERVATION_GAP_MS) record = entry;
    }
    if (!record) return "native_observation_full";
    /* 完整引用、原案、警员或连续性变化都要重算。没有绑定时给原生 AI
     * 更多接手机会，之后也只允许同案附近可见、空闲且未被占用的警员。 */
    if (record->slot != sus->slot || !peo_ref_equal(record->ref, sus->ref) ||
        record->incident != sus->incident_id || record->officer != handle ||
        g_native_sample - record->sample != 1U || now - record->seen > MAX_OBSERVATION_GAP_MS) {
        *record = (NativeCuffs){.ref=sus->ref, .slot=sus->slot, .incident=sus->incident_id,
                                .officer=handle, .since=now};
    }
    record->seen = now;
    record->sample = g_native_sample;
    uint32_t wait = handle == NO_ARREST_OFFICER ? UNBOUND_CUFF_WAIT_MS : NATIVE_CUFF_SETTLE_MS;
    return now - record->since < wait ? "native_cuffs_settling" : NULL;
}

/* 分派后警员可能转赴他案。不能凭已占用的本地槽认定仍有押送权。 */
static int custody_officer_current(const PeoFrameCtx *ctx, const ArrestSession *s) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->slot != s->cop_slot) continue;
        return peo_ref_equal(p->ref, s->cop_ref) && p->ptr &&
               same_ped(p->ref, p->slot) == p->ptr && p->is_cop && !p->is_player &&
               !p->is_partner && !p->is_dead && !p->is_cuffed && !p->is_being_arrested &&
               !p->wanted_level && (!peo_law_has_incident(p->incident_id) ||
                                    p->incident_id == s->incident_id) &&
               !mod_police_ai_busy_elsewhere(p->ref, s->suspect_ref);
    }
    return 0;
}
#endif
