static void check_scripted_officer_defense(void) {
    start_combat(1);
    PeoPedSnap extra = frame.peds[0];
    frame.ped_count = frame.cop_count = 0;
    frame.witness_cops = &extra;
    frame.witness_cop_count = 1;
    sim.group[COP] = 5;
    sim.visible = 1;
    sim.attacking[COP] = FIRST;
    tick(250); /* In combat and visible, but no actual attack. */
    for (int i = FIRST; i < FIRST + 4; ++i) assert(!sim.return_fire[i]);
    sim.ground_shooter = COP;
    frame.witness_cop_count = PEO_MAX_SCANNED_PEDS + 1;
    tick(250);
    frame.witness_cop_count = 1;
    extra.ptr = peo_resolve_entity_ref(&REF(PLAYER));
    tick(250);
    extra.ptr = peo_resolve_entity_ref(&REF(COP));
    sim.arrest_session = -COP;
    tick(250);
    sim.arrest_session = 0;
    sim.visible = 0;
    tick(250); /* Shot behind a wall. */
    assert(!sim.return_fire[FIRST]);
    sim.visible = 1;
    tick(250);
    assert(sim.return_fire[FIRST] == 1 && sim.attacking[FIRST] == COP);
    for (int i = SECOND; i < FIRST + 4; ++i) assert(!sim.return_fire[i]);
    sim.ground_shooter = sim.attacking[COP] = 0;
    tick(2600);
    assert(!sim.covering[FIRST] && sim.attacking[FIRST] == TARGET);
    sim.damage_by[SECOND] = COP;
    tick(250);
    assert(sim.return_fire[SECOND] == 1 && sim.attacking[SECOND] == COP);
    tick(2600);
    assert(!sim.covering[SECOND]); /* A persistent damage flag does not extend self-defence. */
    sim.melee_actor = COP;
    sim.melee_target = FIRST + 2;
    tick(250);
    assert(sim.return_fire[FIRST + 2] == 1 && !sim.return_fire[FIRST + 3]);
    assert(!g_order.evac[0].attacked && !g_order.evac[0].has_threat && !g_order.evac[0].requested);
    assert(!g_order.hold_enemy_group_cnt && !sim.hold_rel_state[5] && !sim.ground_clear[COP]);
    frame.witness_cops = NULL;
    tick(250);
    assert(!sim.covering[FIRST + 2] && g_order.stage == GANG_COMBAT);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS scripted officer direct victim only, no group hostility, police tasks or backup");
}

/* Visible patrols and incoming fire are separate inputs. Only the latter
 * can request backup. Task ownership remains on the gang side throughout. */
static void check_gang_police_response(void) {
    check_scripted_officer_defense();
    start_combat(1);
    frame.peds[0].pos.x = sim.distance + 35.f;
    tick(250); /* behind a wall */
    assert(!sim.return_fire[SECOND]);
    sim.visible = 1;
    frame.peds[0].pos.x += .5f;
    tick(250);
    assert(!sim.return_fire[SECOND]);
    frame.peds[0].pos.x -= .5f;
    sim.occupied = FIRST + 2;
    int clears = sim.ground_clear[SECOND];
    tick(250);
    assert(sim.attacking[FIRST] == TARGET && !sim.return_fire[FIRST + 2]);
    assert(sim.attacking[SECOND] == COP && sim.return_fire[SECOND] == 1);
    assert(!g_order.evac[0].attacked && !g_order.evac[0].requested);
    sim.ground_shooter = SECOND;
    for (int k = 0; k < 10; ++k) tick(250);
    assert(sim.return_fire[SECOND] == 1 && sim.ground_clear[SECOND] == clears);
    assert(!sim.ground_aim[SECOND] && !sim.ground_clear[COP]);
    sim.ground_shooter = 0;
    frame.peds[0].ptr = peo_resolve_entity_ref(&REF(PLAYER));
    tick(250);
    assert(!sim.covering[SECOND] && sim.attacking[SECOND] == TARGET);
    assert(!g_order.evac[0].requested);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* The first driver is the only gang member with a clear view. */
    start_combat(0);
    sim.patrol_observer = FIRST;
    tick(250);
    assert(sim.covering[FIRST] && sim.attacking[SECOND] == TARGET);
    assert(!sim.covering[FIRST + 2] && !sim.covering[FIRST + 3]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Two simultaneous police attackers must not collapse into the first
     * wave contact. The lead is allowed to defend himself immediately. */
    start_combat(0);
    frame.ped_count = frame.cop_count = 2;
    frame.peds[1] = (PeoPedSnap){.ref=REF(OTHER_COP), .slot=OTHER_COP,
                                 .ptr=peo_resolve_entity_ref(&REF(OTHER_COP)), .is_cop=1, .pos={11.f,0,0}};
    sim.damage_by[FIRST] = COP;
    sim.damage_by[SECOND] = OTHER_COP;
    tick(250);
    assert(sim.attacking[FIRST] == COP && sim.attacking[SECOND] == OTHER_COP);
    assert(sim.attacking[FIRST + 2] == TARGET && sim.attacking[FIRST + 3] == OTHER_COP);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A lone survivor used to be reserved for the photo even when hit. */
    start_combat(0);
    for (int i = SECOND; i < FIRST + 4; ++i) sim.dead[i] = 1;
    frame.peds[0].pos.x = sim.distance + 48.f;
    sim.damage_by[FIRST] = COP;
    tick(250);
    assert(sim.covering[FIRST] && sim.attacking[FIRST] == COP);
    tick(2000);
    assert(!sim.ground_aim[FIRST] && !sim.ground_fire[FIRST]);
    frame.peds[0].is_being_arrested = 1;
    tick(250);
    assert(sim.attacking[FIRST] == TARGET && !sim.covering[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* The garrison takes a hit from outside the objective's target list.
     * Allow native retaliation without forcing a blind burst. */
    prepare_order(PEO_GANG_TEAM_FACTION, 0, 3, 0, PEO_FACTION_KOLT, 0, 0);
    sim.first_ok = 1;
    sim.seats = 7;
    sim.distance = 130.f;
    assert(mod_gang_hit_start_hold(&frame, (PeoVec3){0}, 0));
    spawn_crew(3);
    sim.distance = 35.f;
    tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD);
    frame.ped_count = frame.cop_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .ptr=peo_resolve_entity_ref(&REF(COP)),
                                 .is_cop=1, .pos={95.f,0,0}};
    sim.damage_by[FIRST] = COP;
    tick(250);
    for (int i = FIRST; i < FIRST + 3; ++i)
        assert(sim.return_fire[i] == 1 && sim.attacking[i] == COP);
    int runs = sim.ran[FIRST];
    tick(1900);
    assert(!sim.ground_fire[FIRST] && !sim.ground_aim[FIRST] && sim.ran[FIRST] == runs);
    frame.peds[0].pos.x = 39.f;
    sim.visible = 1;
    tick(250);
    tick(400);
    assert(sim.ground_aim[FIRST] && sim.ground_fire[FIRST]);
    mod_gang_hit_shutdown(&frame);
    check_clear();

    /* The handler continues the arrest sequence. Guards cannot also be
     * counted as aiming at the captive while assigned to an officer. */
    start_combat(0);
    g_order.kidnap_mode = 1;
    kidnap_begin(&frame);
    sim.visible = 1;
    tick(250);
    assert(g_kidnap.stage == KIDNAP_APPROACH && kidnap_crew_ready(0));
    assert(!sim.return_fire[FIRST] && sim.approaches[FIRST]);
    assert(sim.covering[SECOND] && !kidnap_crew_ready(1));
    sim.ground_shooter = SECOND;
    tick(2500);
    assert(sim.return_fire[SECOND] == 1 && !sim.ground_clear[COP]);
    sim.ground_shooter = 0;
    frame.peds[0].is_cuffed = 1;
    tick(250);
    assert(!sim.covering[SECOND] && kidnap_crew_ready(1));
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS gang police response across pursuit, lone survivor, garrison and kidnap guards");
}
