/* Private helpers for mod_gang_hit.c. Each dispatched wave keeps ownership of its
 * people and vehicles until it gets clear, even while another wave is loading. */
#pragma once

enum ExitTask { EXIT_FREE, EXIT_COVER, EXIT_GET_OUT, EXIT_APPROACH, EXIT_BOARD, EXIT_RIDE,
                EXIT_WALK_OUT, EXIT_RUN };
enum { OBSERVE_MS = 1600, BOARD_MS = 14500, CONTACT_MS = 6000,
       THREAT_GRACE_MS = 3500, SNAPSHOT_GRACE_MS = 1200,
       SUPPORT_DELAY_MS = 3000, SUPPORT_WINDOW_MS = 30000, SUPPORT_HOLD_MS = 15000,
       ENTER_MS = 6000, APPROACH_MS = 8500, SEAT_GRACE_MS = 1200,
       EVAC_MS = 90000, RESULT_MS = 5000, SCAN_MS = 250 };

/* The actual faction is drawn once at dispatch. Vehicle and weapon overrides
 * do not change how the crew responds to an attack during withdrawal. */
enum WithdrawalStyle { BREAK_AWAY, RETURN_FIRE, HOLD_GROUND };
typedef struct WithdrawalProfile {
    uint16_t cover_limit_ms;   /* One interval per wave, including dismount. */
    uint16_t assist_window_ms; /* How recent the previous wave's contact must be. */
    enum WithdrawalStyle style;
} WithdrawalProfile;

static const WithdrawalProfile withdrawal_profiles[] = {
    [PEO_FACTION_FINAL_CHAPTER] = { 2400, 20000, BREAK_AWAY  },
    [PEO_FACTION_KINGFISHERS]   = { 4200, 22000, RETURN_FIRE },
    [PEO_FACTION_PTT]           = { 1800, 20000, BREAK_AWAY  },
    [PEO_FACTION_SAN4SAN]       = { 6000, 22000, RETURN_FIRE },
    [PEO_FACTION_M7]            = { 9000, 23000, RETURN_FIRE },
    [PEO_FACTION_KOLT]          = {12000, 24000, RETURN_FIRE },
    [PEO_FACTION_GUARDIA]       = {18000, 24000, HOLD_GROUND },
    [PEO_FACTION_BLACK_MOTH]    = {24000, 28000, HOLD_GROUND }
};
_Static_assert(sizeof(withdrawal_profiles) / sizeof(*withdrawal_profiles) == PEO_GANG_FACTION_MAX + 1,
               "missing withdrawal profile");

static int can_move(PeoEntityRef ped) {
    return peo_ent_exists(ped) && !peo_ent_is_dead(ped) && !peo_ped_is_fatally_injured(ped);
}

static int eligible_officer(const PeoPedSnap *p) {
    return p->is_cop && !p->is_player && !p->is_partner && !p->is_dead &&
           !p->is_cuffed && !p->is_being_arrested && peo_ref_valid(p->ref) &&
           !peo_is_gang_member_slot(p->slot) && !is_crew_ref(p->ref);
}

/* Apply the same identity and custody checks as the garrison before using
 * an officer as an individual target. Never assign anything to the officer. */
static int gang_officer_safe(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (!p->is_cop || (g_order.kidnap_mode && peo_ref_equal(p->ref, g_order.target_ref)) ||
        !hold_enemy_valid(ctx, p) || peo_is_cop_in_arrest_session(p->slot)) return 0;
    if (p->in_vehicle || peo_ped_is_in_any_vehicle(p->ref)) {
        PeoEntityRef veh = peo_ped_get_vehicle(p->ref);
        if (!peo_ref_valid(veh) ||
            (ctx->player_valid && peo_ref_equal(veh, peo_ped_get_vehicle(ctx->player_ref))) ||
            (peo_ref_valid(ctx->partner_ref) && peo_ent_exists(ctx->partner_ref) &&
             peo_ref_equal(veh, peo_ped_get_vehicle(ctx->partner_ref)))) return 0;
    }
    return 1;
}

static int officer_present(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 near) {
    if (!peo_ref_valid(ref)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (peo_ref_equal(p->ref, ref) && eligible_officer(p) && peo_dist(p->pos, near) < 95.0f)
            return can_move(p->ref);
    }
    return 0;
}

static int under_fire(const EvacWave *w, uint32_t now) {
    return w->has_threat && now - w->last_threat_ms < THREAT_GRACE_MS;
}

/* One scan can omit the officer in a crowded scene. Hold existing orders
 * briefly, without issuing any new combat task on an unverified reference. */
static int missing_officer(const PeoFrameCtx *ctx, const EvacWave *w) {
    if (!peo_ref_valid(w->aggressor) || !can_move(w->aggressor)) return 0;
    if ((!w->has_threat || ctx->now_ms - w->last_threat_ms >= SNAPSHOT_GRACE_MS) &&
        (!w->attacked || ctx->now_ms - w->contact_ms >= SNAPSHOT_GRACE_MS) &&
        (!w->covering || ctx->now_ms - w->cover_ms >= SNAPSHOT_GRACE_MS)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i)
        if (peo_ref_equal(ctx->peds[i].ref, w->aggressor)) return 0;
    return 1;
}

static int new_damage(GangMember *m, PeoEntityRef source) {
    int hit = peo_ent_damaged_by(m->ref, source);
    PeoEntityRef *empty = NULL;
    for (unsigned i = 0; i < sizeof(m->damage_sources) / sizeof(m->damage_sources[0]); ++i) {
        PeoEntityRef *seen = &m->damage_sources[i];
        if (peo_ref_equal(*seen, source)) {
            if (!hit) *seen = (PeoEntityRef){0};
            return 0;
        }
        if (!peo_ref_valid(*seen)) empty = seen;
    }
    if (!hit || !empty) return 0;
    *empty = source;
    return 1;
}

/* Extra officers belong to other scripts. A direct attack can trigger
 * self-defence by the victim only. Never publish it to the wave or start
 * group hostility, dispatch, evacuation cover or a search for nearby cops. */
static int gang_witness_count(const PeoFrameCtx *ctx) {
    if (g_order.exiting || ctx->mission_suspended || !ctx->witness_cops ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS ||
        ctx->witness_cop_count <= 0 ||
        ctx->witness_cop_count > PEO_MAX_SCANNED_PEDS - ctx->ped_count) return 0;
    return ctx->witness_cop_count;
}

static int gang_officer_attack(GangMember *m, PeoEntityRef ref, float distance, int *engaged) {
    int melee = distance <= 4.f && peo_ped_is_in_melee(ref) &&
                peo_ref_equal(peo_ped_get_melee_target(ref), m->ref);
    int directed = peo_ped_in_combat_with(ref, m->ref) && peo_ent_has_los(ref, m->ref);
    int shot = directed && peo_ped_is_shooting(ref);
    /* Visible targeting sustains regular cover, never a backup request. */
    if (engaged) *engaged = melee || shot || (directed && peo_ped_is_in_combat(ref));
    return new_damage(m, ref) || melee || shot;
}

/* Read evidence before releasing a casualty. A persistent damage flag must not
 * keep a team in combat forever. Never erase damage used by other modules. */
static void detect_contact(const PeoFrameCtx *ctx, EvacWave *w, GangMember *m, int dying) {
    m->police_wave = (uint8_t)(w - g_order.evac);
    if ((!dying && !g_order.scanning) || ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) return;
    int extras = dying || !m->dismounted ? 0 : gang_witness_count(ctx);
    if (!ctx->cop_count && !extras) return;
    PeoVec3 pos = peo_ent_coords(m->ref);
    float nearest = 35.f;
    int scan_nearby = !dying && !g_order.exiting && !g_order.hold_mode && m->dismounted;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop) continue;
        float distance = peo_dist(pos, p->pos);
        if (!(distance <= 95.f)) continue;
        if (g_order.exiting) {
            if (!eligible_officer(p) || !peo_ent_exists(p->ref)) continue;
        } else if (!gang_officer_safe(ctx, p)) continue;
        /* Sight alone can redirect a guard, never fund another wave.
         * Hold orders already pick visible patrols in hold_command_squad. */
        int current = m->exit_task == EXIT_COVER && peo_ref_equal(m->police_focus, p->ref);
        if (scan_nearby && distance <= (current ? 35.f : nearest) &&
            peo_ent_has_los(m->ref, p->ref)) {
            /* Keep an existing visible patrol when two officers cross. */
            if (current) scan_nearby = 0;
            nearest = distance;
            m->police_seen = p->ref;
            m->police_seen_ms = ctx->now_ms;
        }
        int engaged;
        int attack = gang_officer_attack(m, p->ref, distance, &engaged);
        if (!attack && !engaged) continue;
        /* The shared threat has hysteresis. Keep each member's own attacker
         * separately, so a second officer is not ignored by the person hit. */
        if (!g_order.exiting && !dying &&
            (attack || !peo_ref_valid(m->police_attacker) ||
             ctx->now_ms - m->police_attack_ms >= 750U ||
             peo_ref_equal(m->police_attacker, p->ref))) {
            m->police_attacker = p->ref;
            m->police_attack_ms = ctx->now_ms;
            m->personal_defense = 0;
        }
        if (!peo_ref_equal(w->aggressor, p->ref) && w->has_threat &&
            ctx->now_ms - w->last_threat_ms < 750U && (!attack || w->attacked) &&
            officer_present(ctx, w->aggressor, w->contact_pos)) continue;
        if (attack && !w->attacked)
            peo_logf("[GangHit] 警方交火 order=%d wave=%u cop=0x%X member=0x%X",
                     g_order.order_id, (unsigned)(w - g_order.evac) + 1U, p->slot, m->slot);
        if (engaged) {
            w->has_threat = 1;
            w->last_threat_ms = ctx->now_ms;
        }
        if (attack) {
            w->attacked = 1;
            w->contact_ms = ctx->now_ms;
            if (!g_order.exiting && !g_order.hold_mode) {
                uint32_t cg = peo_ped_get_rel_group(p->ref);
                if (cg && cg != PEO_REL_PLAYER && cg != g_rel_gang_crew)
                    hold_register_enemy_group(ctx, cg);
            }
        }
        w->aggressor = p->ref;
        w->contact_pos = pos;
    }
    for (int i = 0; i < extras; ++i) {
        const PeoPedSnap *p = &ctx->witness_cops[i];
        float distance = peo_dist(pos, p->pos);
        if (!p->ptr || !(distance <= 95.f) || !gang_officer_safe(ctx, p) ||
            !gang_officer_attack(m, p->ref, distance, NULL)) continue;
        m->police_attacker = p->ref;
        m->police_attack_ms = ctx->now_ms;
        m->personal_defense = 1;
        break;
    }
}

static int recent_contact(const EvacWave *w, uint32_t now) {
    return w->attacked && now - w->contact_ms < CONTACT_MS;
}

/* Moving a group transfers the references, never deregisters a live member.
 * This is also used to keep the first squad fighting while backup loads. */
static EvacWave *store_wave(const PeoFrameCtx *ctx) {
    cancel_boarding();
    EvacWave *w = &g_order.evac[g_order.wave_num - 1];
    w->active = 1;
    w->initial = g_order.spawned_members;
    w->casualties = g_order.casualties;
    w->arrived_ms = ctx->now_ms;
    for (int v = 0; v < GANG_MAX_VEHICLES; ++v) {
        finish_parking(&g_order.vehs[v]);
        w->vehs[v] = g_order.vehs[v];
        w->vehs[v].stall_since_ms = 0;
    }
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) w->members[i] = g_order.members[i];
    peo_memset(g_order.members, 0, sizeof(g_order.members));
    peo_memset(g_order.vehs, 0, sizeof(g_order.vehs));
    peo_async_ped_cancel(&g_order.ped_spawn);
    peo_async_veh_release(&g_order.veh_load);
    return w;
}

static void prepare_exit(const PeoFrameCtx *ctx, EvacWave *w, int initial) {
    w->arrived_ms = ctx->now_ms;
    w->covered = 0;
    w->covering = (under_fire(w, ctx->now_ms) ||
                   (w->attacked && ctx->now_ms - w->contact_ms < SUPPORT_WINDOW_MS)) &&
                  (officer_present(ctx, w->aggressor, w->contact_pos) || missing_officer(ctx, w));
    if (w->covering) w->cover_ms = ctx->now_ms;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &w->members[i];
        if (!m->active || !can_move(m->ref)) continue;
        end_ground_assignment(m);
        if (m->exit_task == EXIT_COVER && w->covering) {
            /* Keep an existing firefight alive across order completion. */
            peo_ped_set_combat_attr(m->ref, 5, 1);
            continue;
        }
        m->exit_task = EXIT_FREE;
        if (peo_ped_is_in_any_vehicle(m->ref) || peo_ref_valid(peo_ped_get_vehicle(m->ref))) {
            /* The target can die before everyone has dismounted. Do not send
             * anyone already in the getaway car back out to fight. */
            if (initial) m->exit_task = EXIT_RIDE;
            m->last_cmd_ms = ctx->now_ms;
            continue;
        }
        if (!initial || peo_ped_is_shooting(m->ref) || peo_ped_is_in_melee(m->ref)) continue;
        peo_task_clear(m->ref);
        /* A short, native regrouping gesture. No unverified voice or animation IDs. */
        PeoEntityRef partner = {0};
        for (int j = 0; j < GANG_MAX_MEMBERS; ++j) {
            if (j != i && w->members[j].active && can_move(w->members[j].ref)) {
                partner = w->members[j].ref;
                break;
            }
        }
        if (peo_ref_valid(partner)) peo_task_gang_face(m->ref, partner);
        else peo_task_stand_still(m->ref, 1200);
    }
}

static void retain_wave(const PeoFrameCtx *ctx, int initial) {
    prepare_exit(ctx, store_wave(ctx), initial);
    g_order.stage = GANG_EVAC;
    g_order.scanning = 1;
    g_order.scanned_ms = ctx->now_ms;
}

/* Support can arrive just before or just after the order completes. In both
 * cases inherit a verified opponent, never a fresh entitlement to dispatch. */
static void link_cover(const PeoFrameCtx *ctx, EvacWave *w) {
    if (w == g_order.evac || w->attacked || under_fire(w, ctx->now_ms)) return;
    const EvacWave *prev = w - 1;
    uint32_t window = withdrawal_profiles[g_order.faction].assist_window_ms;
    if (!prev->requested || !prev->attacked ||
        (ctx->now_ms - prev->contact_ms >= window && !under_fire(prev, ctx->now_ms)) ||
        !officer_present(ctx, prev->aggressor, prev->contact_pos)) return;
    w->aggressor = prev->aggressor;
    w->contact_pos = prev->contact_pos;
    w->cover_ms = ctx->now_ms;
    w->covering = 1;
}

/* Squads already on scene share a confirmed fight, not the right to request
 * more reinforcements. Copy the original time so a stale contact dies out. */
static void share_pressure(const PeoFrameCtx *ctx, EvacWave *w) {
    if (!g_order.scanning || w->boarding || w->covered || under_fire(w, ctx->now_ms)) return;
    for (int i = 0; i < g_order.wave_num; ++i) {
        const EvacWave *other = &g_order.evac[i];
        if (other == w || !other->active || !other->attacked || !under_fire(other, ctx->now_ms) ||
            !officer_present(ctx, other->aggressor, other->contact_pos)) continue;
        for (int j = 0; j < GANG_MAX_MEMBERS; ++j) {
            const GangMember *m = &w->members[j];
            if (!m->active || peo_dist(peo_ent_coords(m->ref), other->contact_pos) > 60.f) continue;
            w->has_threat = 1;
            w->last_threat_ms = other->last_threat_ms;
            w->aggressor = other->aggressor;
            w->contact_pos = other->contact_pos;
            return;
        }
    }
}

static void begin_exit(const PeoFrameCtx *ctx) {
    g_order.exiting = 1;
    hold_restore_enemy_groups();
    air_depart();
    g_order.resolved_ms = ctx->now_ms;
    /* update_targets captured the last confirmed outcome, even for a split group. */
    restore_targets();
    g_order.target_ref = (PeoEntityRef){0};
    int index = g_order.wave_num - 1;
    int waiting = g_order.stage == GANG_WAIT_REINFORCE && g_order.evac[index].requested;
    int incoming = index > 0 && g_order.evac[index - 1].requested &&
                   (g_order.stage == GANG_REQ_VEH || g_order.stage == GANG_SPAWN_CREW ||
                    g_order.stage == GANG_DRIVING);
    for (int i = 0; i <= index; ++i) {
        EvacWave *w = &g_order.evac[i];
        if (w->active) prepare_exit(ctx, w, 1);
    }
    if (!waiting && !incoming) {
        g_order.rendezvous = g_order.scene;
        retain_wave(ctx, 1);
        link_cover(ctx, &g_order.evac[index]);
    } else if (g_order.stage == GANG_DRIVING) {
        for (int v = 0; v < GANG_MAX_VEHICLES; ++v) g_order.vehs[v].routed = 0;
        issue_drive_orders(ctx, g_order.rendezvous, 0);
    }
    peo_logf("[GangHit] 目标已解决，转入接应撤离 order=%d wave=%u support=%d",
             g_order.order_id, (unsigned)g_order.wave_num, waiting || incoming);
}

static int recover_combat_wave(const PeoFrameCtx *ctx);
static void hold_dispatch_failed(const PeoFrameCtx *ctx, const char *reason);

static void dispatch_failure(const PeoFrameCtx *ctx, const char *reason, const char *message) {
    if (!g_order.exiting) {
        if (g_order.hold_mode && g_order.wave_num > 1U) {
            hold_dispatch_failed(ctx, reason);
            return;
        }
        if (recover_combat_wave(ctx)) return;
        finish_order(reason, 1, message);
        return;
    }
    /* A failed reinforcement must not delete the earlier survivors. */
    peo_logf("[GangHit] 撤离支援中断: %s", reason);
    retain_wave(ctx, 0);
}

static void run_away(const PeoFrameCtx *ctx, EvacWave *w, GangMember *m) {
    uint32_t elapsed = ctx->now_ms - m->last_cmd_ms;
    if (peo_ped_is_in_any_vehicle(m->ref)) {
        if (m->exit_task != EXIT_WALK_OUT || elapsed > 3000U) {
            peo_task_leave_any_vehicle(m->ref, 0, 256);
            m->exit_task = EXIT_WALK_OUT;
            m->last_cmd_ms = ctx->now_ms;
        }
        return;
    }
    if (m->exit_task == EXIT_RUN && elapsed < 5500U) return;
    PeoVec3 pos = peo_ent_coords(m->ref);
    if (w->retreat_dir.x == 0.f && w->retreat_dir.y == 0.f) {
        /* All stragglers in this squad use the same escape direction. */
        PeoVec3 from = g_order.scene;
        if (officer_present(ctx, w->aggressor, w->contact_pos)) from = peo_ent_coords(w->aggressor);
        float dx = pos.x - from.x, dy = pos.y - from.y;
        float length = peo_sqrtf(dx * dx + dy * dy);
        if (length < 1.0f)
            peo_sincosf_deg((float)(m->slot % 8U) * 45.0f, &w->retreat_dir.y, &w->retreat_dir.x);
        else w->retreat_dir = (PeoVec3){dx / length, dy / length, 0.f};
    }
    PeoVec3 dest = { pos.x + w->retreat_dir.x * 32.0f, pos.y + w->retreat_dir.y * 32.0f, pos.z };
    PeoVec3 road;
    float heading;
    if (peo_path_closest_veh_node(dest, &road, &heading) && peo_dist(road, dest) < 18.0f &&
        peo_dist(road, g_order.scene) > peo_dist(pos, g_order.scene) + 6.0f) dest = road;
    if (m->exit_task != EXIT_RUN) peo_task_clear(m->ref);
    peo_task_gang_run_to(m->ref, dest);
    m->exit_task = EXIT_RUN;
    m->last_cmd_ms = ctx->now_ms;
}

static void clear_cover_task(GangMember *m) {
    if (m->exit_task != EXIT_COVER) return;
    if (g_order.exiting) peo_ped_set_combat_attr(m->ref, 5, 0);
    peo_task_clear(m->ref);
    m->exit_task = EXIT_FREE;
    m->fire_stage = GROUND_COMBAT;
}

static void cover_teammates(const PeoFrameCtx *ctx, PeoEntityRef officer, GangMember *m) {
    if (peo_ped_is_ragdoll(m->ref) || peo_ped_is_stunned(m->ref) ||
        peo_ped_was_knocked_out(m->ref) || peo_ped_is_getting_up(m->ref)) return;
    if (g_order.scanning) check_ground_gear(m, ctx->now_ms);
    if (!ground_stop_panic(m, ctx) && m->exit_task == EXIT_COVER &&
        peo_ref_equal(m->police_focus, officer)) {
        uint32_t age = ctx->now_ms - m->last_cmd_ms;
        uint32_t due = m->fire_stage == GROUND_AIM ? 400U : 1800U;
        if (!g_order.scanning && age < due) return;
        int correct = peo_ped_is_in_combat(m->ref) && peo_ped_in_combat_with(m->ref, officer);
        if ((!g_order.exiting || correct || m->fire_stage != GROUND_COMBAT) &&
            (peo_ped_is_shooting(m->ref) || peo_ped_is_in_melee(m->ref))) {
            if (!(m->ground_logged & GROUND_COVER_OBSERVED)) {
                m->ground_logged |= GROUND_COVER_OBSERVED;
                peo_logf("[GangHit] 确认掩护交火 order=%d slot=0x%X", g_order.order_id, m->slot);
            }
            m->fire_stage = GROUND_COMBAT;
            m->last_cmd_ms = ctx->now_ms;
            return;
        }
        if (age < due) return;
        /* A combat relation by itself is not evidence of firing. Reuse the
         * ground aim/short-burst recovery, with a fresh LOS check each step. */
        float distance = peo_dist(peo_ent_coords(m->ref), peo_ent_coords(officer));
        if (m->gear.role != GR_MELEE && m->gear.role != GR_GRENADE && m->gear.role != GR_ROCKET &&
            distance <= ground_range(m->gear.role) + 4.f && peo_ped_is_armed(m->ref, 4) &&
            peo_ent_has_los(m->ref, officer) && !peo_ped_is_ragdoll(officer) &&
            !peo_ped_is_stunned(officer) && !peo_ped_was_knocked_out(officer)) {
            ground_recover_fire(m, officer, ctx->now_ms, distance);
            return;
        }
        if (age < 2500U || (correct && peo_ent_speed(m->ref) > 0.3f &&
                            m->fire_stage == GROUND_COMBAT)) return;
    }
    m->last_cmd_ms = ctx->now_ms;
    m->fire_stage = GROUND_COMBAT;
    m->dismounted = 1;
    if (g_order.exiting) peo_task_clear(m->ref);
    peo_ped_set_flee_attr(m->ref, 0x7FF, 0);
    peo_ped_set_combat_attr(m->ref, 5, 1);
    peo_ped_set_combat_attr(m->ref, 46, 1);
    peo_ped_set_can_law_arrest(m->ref, 0);
    peo_ped_register_target(m->ref, officer);
    peo_task_combat_ped(m->ref, officer);
    m->police_focus = officer;
    m->exit_task = EXIT_COVER;
}

/* Only the active cover owner may clear its task before returning to work. */
static void gang_end_police_fight(GangMember *m) {
    if (m->exit_task != EXIT_COVER) return;
    clear_cover_task(m);
    m->assignment = m->approaching = m->hold_burst_stage = 0;
    m->hold_target = m->police_focus = (PeoEntityRef){0};
}

static int gang_under_attack(const GangMember *m, uint32_t now) {
    return peo_ref_valid(m->police_attacker) && now - m->police_attack_ms < 2500U;
}

static int gang_sees_patrol(const GangMember *m, uint32_t now) {
    return peo_ref_valid(m->police_seen) && now - m->police_seen_ms < SNAPSHOT_GRACE_MS;
}

static int gang_defender_ready(const GangMember *m) {
    return peo_task_can_issue(m->ref) && !gang_member_in_custody(m) &&
           !peo_ref_valid(peo_ped_grappler(m->ref)) && !peo_ped_is_in_any_vehicle(m->ref) &&
           !peo_ref_valid(peo_ped_get_vehicle(m->ref)) && !peo_ped_is_ragdoll(m->ref) &&
           !peo_ped_is_stunned(m->ref) && !peo_ped_was_knocked_out(m->ref) &&
           !peo_ped_is_getting_up(m->ref);
}

/* Return true to reserve this member's task for the current tick. A real
 * attack is shared only inside its wave. A patrol seen by one guard is not
 * a wave attack, a support request, or an order to shoot through a wall. */
static int gang_police_fight(const PeoFrameCtx *ctx, GangMember *m) {
    if (g_order.exiting || !m->dismounted ||
        (m->exit_task != EXIT_FREE && m->exit_task != EXIT_COVER)) return 0;
    const EvacWave *w = &g_order.evac[m->police_wave];
    int defending = m->exit_task == EXIT_COVER;
    /* All evidence is sampled at SCAN_MS. Between samples keep the current
     * task without another entity walk or native target validation. */
    if (defending && !g_order.scanning) return 1;
    int own = gang_under_attack(m, ctx->now_ms);
    int attacked = under_fire(w, ctx->now_ms) || recent_contact(w, ctx->now_ms) ||
        (!g_order.hold_mode && !g_order.kidnap_mode && w->attacked &&
         ctx->now_ms - w->contact_ms < SUPPORT_WINDOW_MS);
    int seen = gang_sees_patrol(m, ctx->now_ms);
    if (!own && !attacked && !seen && !defending) return 0;
    if (!gang_defender_ready(m)) return 1;

    const PeoPedSnap *target = NULL;
    int priority = 0;
    PeoVec3 pos = peo_ent_coords(m->ref);
    int extras = own && m->personal_defense ? gang_witness_count(ctx) : 0;
    for (int i = 0; i < extras; ++i) {
        const PeoPedSnap *p = &ctx->witness_cops[i];
        if (!peo_ref_equal(m->police_attacker, p->ref) || !p->ptr ||
            !(peo_dist(pos, p->pos) <= 95.f) || !gang_officer_safe(ctx, p) ||
            peo_ped_was_knocked_out(p->ref) || peo_ped_is_stunned(p->ref)) continue;
        target = p;
        priority = 3;
        break;
    }
    int personal = target != NULL;
    int regular = ctx->ped_count <= PEO_MAX_SCANNED_PEDS ? ctx->ped_count : 0;
    for (int i = 0; !personal && i < regular; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        int rank = own && !m->personal_defense && peo_ref_equal(p->ref, m->police_attacker) ? 3 :
                   attacked && peo_ref_equal(p->ref, w->aggressor) ? 2 :
                   seen && peo_ref_equal(p->ref, m->police_seen) ? 1 : 0;
        if (rank <= priority) continue;
        if (!(peo_dist(pos, p->pos) <= (rank > 1 ? 95.f : 35.f)) ||
            !gang_officer_safe(ctx, p) || peo_ped_was_knocked_out(p->ref) ||
            peo_ped_is_stunned(p->ref)) continue;
        if (rank == 1 && !(defending && peo_ref_equal(m->police_focus, p->ref)) &&
            !peo_ent_has_los(m->ref, p->ref)) continue;
        target = p;
        priority = rank;
        if (rank == 3 || (!own && (rank == 2 || !attacked))) break;
    }
    if (!target) {
        if (defending && attacked && peo_ref_equal(m->police_focus, w->aggressor) &&
            missing_officer(ctx, w)) return 1;
        gang_end_police_fight(m);
        return 0;
    }
    if (!defending || !peo_ref_equal(m->police_focus, target->ref)) {
        if ((peo_ped_is_shooting(m->ref) || peo_ped_is_in_melee(m->ref)) &&
            !targeting_ally(m, ctx, target->ref)) return 1;
        if (!personal && !g_order.hold_mode)
            hold_register_enemy_group(ctx, peo_ped_get_rel_group(target->ref));
        if (peo_ctrl()->cfg.debug_log)
            peo_logf("[GangHit] police response order=%d wave=%u member=0x%X cop=0x%X attack=%d personal=%d",
                     g_order.order_id, (unsigned)m->police_wave + 1U, m->slot, target->slot, priority > 1, personal);
    } else if (g_order.scanning && targeting_ally(m, ctx, target->ref)) {
        clear_cover_task(m);
    }
    cover_teammates(ctx, target->ref, m);
    return 1;
}

/* Being ordered to run toward a car is not the same as having boarded it.
 * A newly attacked squad can stop once while everyone is still on foot. */
static int interrupt_regroup(const PeoFrameCtx *ctx, EvacWave *w) {
    if (w->regroup_interrupted) return 0;
    uint32_t elapsed = ctx->now_ms - w->board_ms;
    if (!(recent_contact(w, ctx->now_ms) && ctx->now_ms - w->contact_ms <= elapsed) &&
        !(under_fire(w, ctx->now_ms) && ctx->now_ms - w->last_threat_ms <= elapsed)) return 0;
    if (!officer_present(ctx, w->aggressor, w->contact_pos)) return 0;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        const GangMember *m = &w->members[i];
        if (!m->active) continue;
        const GangVehicle *car = &w->vehs[m->veh_idx];
        if (car->departing || car->abandoned || m->exit_task == EXIT_RIDE ||
            m->exit_task == EXIT_RUN || m->exit_task == EXIT_WALK_OUT ||
            peo_ped_is_in_any_vehicle(m->ref)) return 0;
    }
    w->regroup_interrupted = 1;
    w->boarding = w->covered = 0;
    peo_logf("[GangHit] 徒步归车遇袭，暂停归车 order=%d wave=%u", g_order.order_id,
             (unsigned)(w - g_order.evac) + 1U);
    return 1;
}

static int provide_cover(const PeoFrameCtx *ctx, EvacWave *w) {
    if (w->boarding && !interrupt_regroup(ctx, w)) return 0;
    int pressure = under_fire(w, ctx->now_ms);
    if (w->covered || (!w->covering && !w->requested && !pressure && !recent_contact(w, ctx->now_ms))) return 0;
    const WithdrawalProfile *profile = &withdrawal_profiles[g_order.faction];
    uint32_t limit = profile->cover_limit_ms;
    int support = w != g_order.evac && (w - 1)->requested;
    if ((w->requested || support) && limit < SUPPORT_HOLD_MS) limit = SUPPORT_HOLD_MS;
    /* A faction's stand-down timer applies to a lull, never an ongoing fight.
     * The overall order timeout remains the hard cleanup boundary. */
    int present = officer_present(ctx, w->aggressor, w->contact_pos);
    if (!present && w->covering && missing_officer(ctx, w)) return 1;
    int hit = w->attacked && ctx->now_ms - w->contact_ms < 1000U;
    int engage = present && (pressure || hit || !w->covering || ctx->now_ms - w->cover_ms < limit);
    int responding = 0;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &w->members[i];
        if (!m->active) continue;
        if (!engage || w->vehs[m->veh_idx].departing || w->vehs[m->veh_idx].abandoned ||
            m->exit_task == EXIT_RIDE || peo_dist(peo_ent_coords(m->ref), w->contact_pos) >
                                         (pressure ? 80.0f : 48.0f)) {
            clear_cover_task(m);
            continue;
        }
        if (peo_ped_is_in_any_vehicle(m->ref)) {
            clear_cover_task(m);
            if (m->dismounted || m->exit_task == EXIT_BOARD || m->exit_task == EXIT_APPROACH) {
                m->exit_task = EXIT_RIDE;
                continue;
            }
            responding = 1;
            uint32_t retry = profile->style == BREAK_AWAY ? 3500U : 3000U;
            if (m->exit_task != EXIT_GET_OUT || ctx->now_ms - m->last_cmd_ms >= retry) {
                peo_task_leave_any_vehicle(m->ref, 0, 256);
                m->exit_task = EXIT_GET_OUT;
                m->last_cmd_ms = ctx->now_ms;
            }
            continue;
        }
        responding = 1;
        cover_teammates(ctx, w->aggressor, m);
    }
    if (responding) {
        if (!w->covering || !peo_ref_equal(w->cover_target, w->aggressor))
            peo_logf("[GangHit] 掩护接敌 order=%d wave=%u directed=%d attack=%u",
                     g_order.order_id, (unsigned)(w - g_order.evac) + 1U, pressure, (unsigned)w->attacked);
        if (!w->covering) w->cover_ms = ctx->now_ms;
        w->covering = 1;
        w->cover_target = w->aggressor;
    } else if (w->covering) {
        peo_logf("[GangHit] 掩护结束 order=%d wave=%u elapsed=%u reason=%s", g_order.order_id,
                 (unsigned)(w - g_order.evac) + 1U, ctx->now_ms - w->cover_ms,
                 !present ? "no_officer" : !engage ? "quiet" : "no_ground_team");
        w->covering = 0;
        w->covered = 1;
    }
    return responding;
}

/* A single seat snapshot per tick. During entry, the game may choose a
 * different passenger seat or briefly report no occupant at all. */
static int owned_seats(const EvacWave *w, int v, int seats, int *actual, uint32_t *taken) {
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) actual[i] = -2;
    for (int seat = -1; seat < seats - 1; ++seat) {
        PeoEntityRef who = peo_veh_ped_in_seat(w->vehs[v].ref, seat);
        if (!peo_ref_valid(who)) continue;
        int i;
        for (i = 0; i < GANG_MAX_MEMBERS; ++i) {
            const GangMember *m = &w->members[i];
            if (m->veh_idx == v && peo_ref_equal(m->ref, who) &&
                (m->active || (peo_ent_exists(who) && peo_ent_is_dead(who)))) break;
        }
        if (i == GANG_MAX_MEMBERS) return 0;
        actual[i] = seat;
        *taken |= 1U << (seat + 1);
    }
    return 1;
}

static void leave_on_foot(const PeoFrameCtx *ctx, EvacWave *w, int v, const char *reason) {
    if (!w->vehs[v].abandoned)
        peo_logf("[GangHit] 徒步撤离 order=%d wave=%u car=%d reason=%s", g_order.order_id,
                 (unsigned)(w - g_order.evac) + 1U, v, reason);
    w->vehs[v].departing = 0;
    w->vehs[v].abandoned = 1;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &w->members[i];
        if (m->active && m->veh_idx == v) run_away(ctx, w, m);
    }
}

static void return_to_car(const PeoFrameCtx *ctx, GangMember *m, PeoEntityRef car,
                          int seat, uint32_t remaining) {
    uint32_t elapsed = ctx->now_ms - m->last_cmd_ms;
    if (m->exit_task == EXIT_BOARD && m->seat == seat && elapsed < ENTER_MS) return;
    if (m->exit_task != EXIT_BOARD && peo_dist(peo_ent_coords(m->ref), peo_ent_coords(car)) > 12.f) {
        /* A crew can be 50+ metres from its vehicle after chasing on foot.
         * Keep the approach separate from the short door/seat animation. */
        if (m->exit_task != EXIT_APPROACH) {
            peo_task_go_to_entity(m->ref, car, APPROACH_MS, 3.f, 3.f);
            m->exit_task = EXIT_APPROACH;
            m->last_cmd_ms = ctx->now_ms;
            return;
        }
        if (elapsed < APPROACH_MS) return;
    }
    if (!peo_veh_seat_free(car, seat)) return;
    if (m->seat != seat && seat == -1) peo_ped_set_driver_ability(m->ref, 1.0f);
    m->seat = (int8_t)seat;
    peo_task_enter_vehicle(m->ref, car, remaining < ENTER_MS ? (int)remaining : ENTER_MS, seat, 2.0f, 1);
    m->exit_task = EXIT_BOARD;
    m->last_cmd_ms = ctx->now_ms;
}

static void regroup_vehicle(const PeoFrameCtx *ctx, EvacWave *w, int v) {
    GangVehicle *car = &w->vehs[v];
    if (!car->active) return;
    if (car->abandoned) { leave_on_foot(ctx, w, v, "abandoned"); return; }
    int seats = peo_ent_exists(car->ref) && !peo_ent_is_dead(car->ref) ?
                peo_veh_seat_count(car->ref) : 0;
    int actual[GANG_MAX_MEMBERS];
    uint32_t taken = 0;
    if (seats <= 0 || seats > 32 || !owned_seats(w, v, seats, actual, &taken)) {
        leave_on_foot(ctx, w, v, seats <= 0 ? "vehicle_lost" : "unsafe_seats");
        return;
    }

    uint32_t now = ctx->now_ms, elapsed = now - w->board_ms;
    GangMember *driver = NULL, *candidate = NULL;
    uint32_t on_foot = 0;
    int waiting = 0, driver_pending = 0, aboard = 0;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &w->members[i];
        if (!m->active || m->veh_idx != v) continue;
        int mounted = peo_ped_is_in_any_vehicle(m->ref);
        PeoEntityRef current = mounted ? peo_ped_get_vehicle(m->ref) : (PeoEntityRef){0};
        if (actual[i] >= -1 && peo_ref_equal(current, car->ref)) {
            if (actual[i] == -1) driver = m;
            ++aboard;
            m->seat = (int8_t)actual[i];
            m->exit_task = EXIT_RIDE;
            m->last_cmd_ms = now;
            continue;
        }
        /* Do not send LEAVE just because the expected seat is empty. The
         * animation and both in-vehicle queries can disagree for a few ticks. */
        if (actual[i] >= -1 || (mounted && (!peo_ref_valid(current) || peo_ref_equal(current, car->ref))) ||
            (m->exit_task == EXIT_RIDE && (now - m->last_cmd_ms < SEAT_GRACE_MS ||
             (car->departing && m->seat == -1 && !mounted && !(taken & 1U))))) {
            waiting = elapsed < BOARD_MS;
            if (actual[i] == -1 || m->seat == -1) driver_pending = 1;
            continue;
        }
        if (car->departing || m->exit_task == EXIT_RIDE || m->exit_task == EXIT_WALK_OUT ||
            m->exit_task == EXIT_RUN || mounted) {
            run_away(ctx, w, m);
            continue;
        }
        on_foot |= 1U << i;
        if (!candidate || m->seat == -1) candidate = m;
    }

    /* Departure is final. A missing driver sample never restarts boarding,
     * and a moving vehicle does not need its working route reset. */
    if (car->departing) {
        int moving = peo_ent_speed(car->ref) >= 1.0f;
        if (moving || driver) car->missing_driver_ms = 0;
        if (moving) car->stall_since_ms = now;
        else if (!driver) {
            /* 堵车时间不能抵扣司机失联确认时间。单次读空时保留整车任务。 */
            if (!car->missing_driver_ms) car->missing_driver_ms = now;
            else if (now - car->missing_driver_ms >= 2000U)
                leave_on_foot(ctx, w, v, "driver_lost");
        } else if (now - car->stall_since_ms > 8500U)
            leave_on_foot(ctx, w, v, "stalled");
        else if (now - car->stall_since_ms >= 4000U && now - car->last_drive_ms >= 4500U) {
            peo_task_veh_flee_coord(driver->ref, car->ref, g_order.scene, 22.0f);
            car->last_drive_ms = now;
        }
        return;
    }

    if (!driver && (elapsed >= BOARD_MS || (!candidate && !driver_pending))) {
        leave_on_foot(ctx, w, v, elapsed >= BOARD_MS ? "driver_timeout" : "no_driver");
        return;
    }
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        if (!(on_foot & (1U << i))) continue;
        GangMember *m = &w->members[i];
        if (elapsed >= BOARD_MS) {
            peo_logf("[GangHit] 归车超时，单人徒步撤离 order=%d slot=0x%X", g_order.order_id, m->slot);
            run_away(ctx, w, m);
            continue;
        }
        waiting = 1;
        int seat = m->seat;
        if (!driver && m == candidate) {
            if (driver_pending || (taken & 1U)) continue; /* A body can still occupy the wheel. */
            seat = -1;
        } else if (seat < 0 || seat >= seats - 1 || (taken & (1U << (seat + 1)))) {
            for (seat = 0; seat < seats - 1 && (taken & (1U << (seat + 1))); ++seat) {}
            if (seat >= seats - 1) continue;
        }
        taken |= 1U << (seat + 1);
        return_to_car(ctx, m, car->ref, seat, BOARD_MS - elapsed);
    }
    if (waiting || !driver) return;
    peo_veh_set_engine_on(car->ref, 1);
    peo_task_veh_flee_coord(driver->ref, car->ref, g_order.scene, 22.0f);
    car->departing = 1;
    car->last_drive_ms = car->stall_since_ms = now;
    car->missing_driver_ms = 0;
    peo_logf("[GangHit] 驾车撤离 order=%d wave=%u car=%d driver=0x%X aboard=%d elapsed=%u",
             g_order.order_id, (unsigned)(w - g_order.evac) + 1U, v, driver->slot, aboard, elapsed);
}

/* One dispatch per newly attacked squad. A support wave must take fire
 * itself before it may call another one. Reserve both helicopter slots. */
static int request_support(const PeoFrameCtx *ctx, EvacWave *w) {
    /* 占点只按守军缺口派车。手机撤退后，交火也不能再触发接应。 */
    if (g_order.hold_mode || g_order.kidnap_mode || w->requested || !w->attacked ||
        ctx->now_ms - w->contact_ms >= SUPPORT_WINDOW_MS ||
        g_order.wave_num >= g_order.max_waves || w != &g_order.evac[g_order.wave_num - 1] ||
        g_order.stage != (g_order.exiting ? GANG_EVAC : GANG_COMBAT) ||
        mod_gang_hit_active_members() + g_order.crew_size + 2U > PEO_MAX_GANG_SLOTS) return 0;
    if (!recent_contact(w, ctx->now_ms) && !officer_present(ctx, w->aggressor, w->contact_pos)) return 0;
    w->requested = 1;
    w->requested_ms = ctx->now_ms;
    g_order.rendezvous = w->contact_pos;
    g_order.stage = GANG_WAIT_REINFORCE;
    g_order.stage_enter_ms = w->requested_ms;
    peo_logf("[GangHit] 交火增援 order=%d wave=%u next=%u/%u exit=%u alive=%u",
             g_order.order_id, (unsigned)g_order.wave_num, (unsigned)g_order.wave_num + 1U,
             (unsigned)g_order.max_waves, (unsigned)g_order.exiting, mod_gang_hit_active_members());
    peo_set_status("滴滴打人: 遭遇警员攻击，已呼叫支援");
    return 1;
}

static int retained_alive(const PeoFrameCtx *ctx, EvacWave *w, GangMember *m) {
    if (!m->active) return 0;
    int exists = crew_member_exists(m);
    int dying = exists && (peo_ent_is_dead(m->ref) || peo_ped_is_fatally_injured(m->ref));
    if (exists) detect_contact(ctx, w, m, dying);
    if (exists && !dying) {
        if (g_order.scanning) ensure_crew_group(m->ref);
        return 1;
    }
    if (m->slot) peo_unregister_gang_member_slot(m->slot);
    if (dying) {
        ++w->casualties;
        release_crew_group(m->ref, m->original_rel);
        peo_ent_set_mission(m->ref, 0);
        peo_ped_set_no_longer_needed(m->ref);
    }
    m->active = 0;
    return 0;
}

/* Assign one task per fighter before considering backup. Both the current
 * squad and retained squads can defend themselves, including the last wave. */
static int fight_as_team(const PeoFrameCtx *ctx, EvacWave *w) {
    GangMember *members = w->active ? w->members : g_order.members;
    int lead = -1, lead_score = -1, ready = 0, alive = 0;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &members[i];
        if (!retained_alive(ctx, w, m)) continue;
        ++alive;
        if (!m->dismounted || !peo_task_can_issue(m->ref)) continue;
        ++ready;
        if (gang_under_attack(m, ctx->now_ms)) continue;
        /* Don't reserve the only observer for pursuit. Prefer a teammate
         * already pursuing, then a driver, preserving ties by crew order. */
        int score = (!gang_sees_patrol(m, ctx->now_ms) ? 4 : 0) +
                    (m->exit_task != EXIT_COVER ? 2 + (m->seat == -1) : 0);
        if (score > lead_score) {
            lead = i;
            lead_score = score;
        }
    }
    if (!alive) {
        if (w->active) release_group(w->members, w->vehs, 0);
        w->active = 0;
        return 0;
    }
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &members[i];
        if (!m->active) continue;
        if ((i != lead || ready <= 1) && gang_police_fight(ctx, m)) continue;
        if (m->exit_task == EXIT_COVER && !gang_defender_ready(m)) continue;
        gang_end_police_fight(m);
        maintain_ground_attack(m, ctx);
    }
    w->cover_target = w->aggressor;
    return 1;
}

static void tick_combat_waves(const PeoFrameCtx *ctx) {
    if (!g_order.scanning) return;
    for (int i = 0; i < g_order.wave_num; ++i)
        if (g_order.evac[i].active) fight_as_team(ctx, &g_order.evac[i]);
}

static int combat_support(const PeoFrameCtx *ctx) {
    EvacWave *w = &g_order.evac[g_order.wave_num - 1];
    w->casualties = g_order.casualties;
    int alive = fight_as_team(ctx, w);
    g_order.casualties = w->casualties;
    if (alive && request_support(ctx, w)) store_wave(ctx);
    return alive;
}

/* Failure or loss of a new team must not discard the surviving original
 * team. The consumed wave number stays consumed. */
static int recover_combat_wave(const PeoFrameCtx *ctx) {
    if (g_order.exiting || g_order.kidnap_mode || g_order.hold_mode) return 0;
    for (int i = g_order.wave_num - 2; i >= 0; --i) {
        EvacWave *w = &g_order.evac[i];
        if (!w->active) continue;
        release_wave_entities(0);
        for (int j = 0; j < GANG_MAX_MEMBERS; ++j) g_order.members[j] = w->members[j];
        for (int v = 0; v < GANG_MAX_VEHICLES; ++v) g_order.vehs[v] = w->vehs[v];
        g_order.spawned_members = w->initial;
        g_order.casualties = w->casualties;
        /* Keep active cover tasks and the original squad's dispatch latch.
         * Losing the replacement does not make an old hit a new attack. */
        EvacWave *current = &g_order.evac[g_order.wave_num - 1];
        peo_memset(current, 0, sizeof(*current));
        current->requested = w->requested;
        current->requested_ms = w->requested_ms;
        current->attacked = w->attacked;
        current->has_threat = w->has_threat;
        current->last_threat_ms = w->last_threat_ms;
        current->contact_ms = w->contact_ms;
        current->contact_pos = w->contact_pos;
        current->aggressor = w->aggressor;
        current->cover_target = w->cover_target;
        peo_memset(w, 0, sizeof(*w));
        g_order.stage = GANG_COMBAT;
        g_order.stage_enter_ms = ctx->now_ms;
        peo_logf("[GangHit] 增援失效，原队继续执行 order=%d wave=%u", g_order.order_id,
                 (unsigned)g_order.wave_num);
        return 1;
    }
    return 0;
}

static void update_evac_wave(const PeoFrameCtx *ctx, EvacWave *w) {
    int alive = 0, clear = 1;
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &w->members[i];
        if (!retained_alive(ctx, w, m)) continue;
        ++alive;
        if (g_order.scanning) {
            if (!peo_ped_is_in_any_vehicle(m->ref) && targeting_ally(m, ctx, w->aggressor)) {
                peo_task_clear(m->ref);
                m->exit_task = EXIT_FREE;
            }
        }
        PeoVec3 pos = peo_ent_coords(m->ref);
        if (peo_dist(pos, g_order.scene) <= 100.0f || peo_dist(pos, ctx->player_pos) <= 85.0f ||
            peo_ent_has_los(ctx->player_ref, m->ref)) clear = 0;
    }
    /* A wipe is tested before the empty group can be released. */
    request_support(ctx, w);
    if (!alive || (clear && w->boarding && !recent_contact(w, ctx->now_ms) && !under_fire(w, ctx->now_ms))) {
        peo_logf("[GangHit] 撤离收尾 order=%d wave=%u alive=%d dead=%u elapsed=%u t=%u", g_order.order_id,
                 (unsigned)(w - g_order.evac) + 1U, alive, (unsigned)w->casualties,
                 ctx->now_ms - w->arrived_ms, ctx->now_ms);
        release_group(w->members, w->vehs, 0);
        w->active = 0;
        return;
    }
    share_pressure(ctx, w);
    if (provide_cover(ctx, w)) return;
    if (ctx->now_ms - w->arrived_ms < OBSERVE_MS) return;
    if (!w->boarding) {
        w->boarding = 1;
        w->board_ms = ctx->now_ms;
        peo_logf("[GangHit] 集合归车 order=%d wave=%u alive=%d elapsed=%u", g_order.order_id,
                 (unsigned)(w - g_order.evac) + 1U, alive, ctx->now_ms - w->arrived_ms);
    }
    for (int v = 0; v < GANG_MAX_VEHICLES; ++v) regroup_vehicle(ctx, w, v);
}

static void support_drive(const PeoFrameCtx *ctx) {
    EvacWave *w = &g_order.evac[g_order.wave_num - 1];
    int arrived = 1, reroute = 0;
    uint8_t occupied[GANG_MAX_VEHICLES] = {0};
    for (int i = 0; i < GANG_MAX_MEMBERS; ++i) {
        GangMember *m = &g_order.members[i];
        if (!m->active || !peo_ent_exists(m->ref)) continue;
        int dying = peo_ent_is_dead(m->ref) || peo_ped_is_fatally_injured(m->ref);
        detect_contact(ctx, w, m, dying);
        if (dying) continue;
        /* Only wait for cars still carrying a crew member, including passengers. */
        PeoEntityRef car = peo_ped_get_vehicle(m->ref);
        if (!peo_ref_valid(car)) continue;
        for (int v = 0; v < g_order.want_vehicles; ++v) {
            if (peo_ref_equal(car, g_order.vehs[v].ref)) occupied[v] = 1;
        }
    }
    for (int i = 0; i < g_order.want_vehicles; ++i) {
        GangVehicle *v = &g_order.vehs[i];
        if (!occupied[i] || !v->active || !peo_ent_exists(v->ref) || peo_ent_is_dead(v->ref)) continue;
        PeoVec3 vpos = peo_ent_coords(v->ref);
        if (peo_dist(vpos, g_order.rendezvous) <= 24.0f ||
            (v->using_drop && peo_dist(vpos, v->drive_goal) <= 24.0f)) continue;
        arrived = 0;
        if (ctx->now_ms - v->last_drive_ms >= 2500U) reroute = 1;
    }
    uint32_t deadline = w != g_order.evac && under_fire(w - 1, ctx->now_ms) ? 30000U : 18000U;
    if (!arrived && !w->attacked && !under_fire(w, ctx->now_ms) &&
        ctx->now_ms - g_order.stage_enter_ms < deadline) {
        if (reroute) issue_drive_orders(ctx, g_order.rendezvous, 0);
        return;
    }
    retain_wave(ctx, 0);
    if (arrived) link_cover(ctx, w);
}

/* Return 1 when the ordinary vehicle/crew loader should step this frame. */
static int tick_exit(const PeoFrameCtx *ctx) {
    uint32_t elapsed = ctx->now_ms - g_order.resolved_ms;
    int expired = elapsed >= EVAC_MS;
    if (!expired) {
        if (elapsed >= OBSERVE_MS) g_order.leaving = 1;
        if (g_order.stage == GANG_DRIVING) support_drive(ctx);
        int remaining = 0;
        for (int i = 0; i < g_order.wave_num; ++i) {
            EvacWave *w = &g_order.evac[i];
            if (w->active) update_evac_wave(ctx, w);
            remaining += w->active;
        }
        if (g_order.stage == GANG_WAIT_REINFORCE) {
            if (ctx->now_ms - g_order.stage_enter_ms >= SUPPORT_DELAY_MS)
                begin_wave(ctx, (uint8_t)(g_order.wave_num + 1U));
            return 0;
        }
        if (g_order.stage == GANG_REQ_VEH || g_order.stage == GANG_SPAWN_CREW) return 1;
        if (remaining || g_order.stage == GANG_DRIVING || !g_order.leaving) return 0;
    }
    finish_order(expired ? "withdrawal_timeout" : "withdrawal_complete", 0, NULL);
    return 0;
}
