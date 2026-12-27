/* Run the real fallback, police and ledger on the same simulated frame. */
static void start_assault(void) {
    reset();
    add(3, 4, 0);
    entities[2].victim = entities[3].p->ref;
    entities[3].damaged_by = 2;
}

static void test_witness_turns_shooter(void) {
    /* The caller fires a single shot between two scans. Discard only that
     * caller's unfinished testimony, even if no one sees the new shot. */
    for (int other = 0; other <= 1; ++other) {
        reset();
        add(3, 4, 0);
        if (other) add(4, 6, 0);
        entities[2].shooting = 1;
        tick(0);
        entities[2].shooting = 0;
        tick(3900);
        entities[3].interior = 3;
        entities[3].shooting = 1;
        tick(20);
        assert(!crime_evidence_pending() && page.tel.script_stage == PEO_STAGE_CRIME);
        entities[3].shooting = 0;
        tick(80);
        tick(4100);
        assert(reports == other && dispatches[2] == other && !dispatches[3]);
    }
    /* A former eyewitness to two gang members can later become a suspect.
     * Neither former suspect can serve as a civilian witness for the new case. */
    reset();
    add(3, 4, 0);
    add(4, 6, 0);
    entities[2].crew = entities[3].crew = 1;
    entities[2].shooting = entities[3].shooting = 1;
    tick(0);
    entities[2].shooting = entities[3].shooting = 0;
    tick(4000);
    tick(300);
    assert(reports == 2 && dispatches[2] && dispatches[3]);
    wanted(2, 3, 301);
    wanted(3, 3, 302);
    frame.active_incidents = 2;
    entities[4].shooting = 1;
    tick(100);
    assert(reports == 2 && !dispatches[4]);
    add(5, 9, 0);
    tick(100);
    entities[4].shooting = 0;
    tick(4000);
    assert(reports == 3 && dispatches[4] == 1 && !dispatches[5]);
    assert(page.tel.script_stage == PEO_STAGE_CRIME && !crime_evidence_pending());
    puts("PASS a witness starts shooting during testimony or after two independent reports");
}

/* A gang member fires with two officers outside the witness radius.
 * A failed civilian check cannot cause another full scan on every frame. */
static void test_crossfire_witness_sampling(void) {
    reset();
    entities[2].crew = entities[2].shooting = 1;
    add(3, 300.f, 1);
    add(4, 301.f, 1);
    for (int i = 5; i <= 13; ++i) {
        add(i, (float)i, 0);
        entities[i].interior = i == 13 ? 0 : 2;
    }
    frame.now_ms = UINT32_MAX - 50;
    tick(0);
    assert(witness_space[2] == GUN_CHECK_LIMIT && !officer_submit && !reports);
    tick(33);
    tick(33);
    tick(33);
    assert(witness_space[2] == GUN_CHECK_LIMIT && !witness_damage);
    tick(1);
    assert(witness_space[2] > GUN_CHECK_LIMIT && witness_damage == 1);
    assert(mod_npc_crime_participant(entities[13].p->ref));
    entities[2].shooting = 0;
    tick(4000);
    assert(reports == 1 && dispatches[2] == 1 && !officer_submit);
    assert(!page.tel.sample_actor && !page.tel.sample_other);

    /* New shooter and reused slot both get an immediate first check. */
    reset();
    add(3, 3, 0);
    add(4, 5, 0);
    entities[2].shooting = 1;
    entities[3].interior = 2;
    entities[4].interior = 3;
    tick(0);
    assert(witness_space[2] == 2);
    entities[3].shooting = 1;
    tick(20);
    assert(witness_space[2] == 2 && witness_space[3] == 1);
    entities[2].p->ref.hi++;
    tick(20);
    assert(witness_space[2] == 3);

    /* The firearm cooldown must never suppress police or duty submissions. */
    reset();
    entities[2].shooting = 1;
    tick(0);
    add(3, 3, 1);
    tick(20);
    assert(reports == 1 && officer_submit == 1 && dispatches[2] == 1);
    assert(!page.tel.sample_actor && !page.tel.sample_other);

    /* A despawn during an interior lookup must stop the following dual-entity probes. */
    for (unsigned lost = 2; lost <= 3; ++lost) {
        reset();
        add(3, 4, 0);
        entities[2].shooting = 1;
        invalidate_at_space = lost;
        tick(0);
        assert(witness_space[2] == 1 && !witness_damage && !reports && !officer_submit);
    }
    puts("PASS bounded gunshot sampling, no dual-entity civilian LOS, slot reuse and timer wrap");
}

/* Check a melee witness who shares the suspect's population group
 * while all four officers are outside direct reporting range. */
static void test_civilian_melee_witness_space(void) {
    enum { NEAR, DISTANT_FACING, DISTANT_BACK, FLOOR, DIFFERENT, UNLOADED,
           REUSED_SUSPECT, REUSED_WITNESS, CONFIG_OFF };
    for (int mode = NEAR; mode <= CONFIG_OFF; ++mode) {
        reset();
        frame.now_ms = 2041962U;
        frame.active_incidents = 3;
        add(3, mode == DISTANT_FACING || mode == DISTANT_BACK ? 22.f : 12.f, 0);
        for (int id = 4; id <= 7; ++id) add(id, 210.f + id, 1);
        entities[2].victim = frame.player_ref;
        entities[2].rel_group = entities[3].rel_group = 0x55AA1122U;
        if (mode == DISTANT_FACING) mock_heading = 3.14159265f;
        if (mode == FLOOR) entities[3].p->pos.z = 5.1f;
        if (mode == DIFFERENT || mode == CONFIG_OFF) entities[3].interior = 2;
        if (mode == UNLOADED) entities[3].interior = -1;
        if (mode == CONFIG_OFF) page.cfg.crime_require_los = 0;
        if (mode == REUSED_SUSPECT) invalidate_at_space = 2;
        if (mode == REUSED_WITNESS) invalidate_at_space = 3;
        tick(0);
        assert(!witness_space[2] && !reports);
        tick(807);
        int expect = mode == NEAR || mode == DISTANT_FACING || mode == CONFIG_OFF;
        assert(!officer_submit && !reports && !page.tel.sample_actor && !page.tel.sample_other);
        assert(witness_space[2] == (unsigned)(mode != FLOOR && mode != CONFIG_OFF));
        assert(!!mod_npc_crime_participant(entities[3].p->ref) == expect);
        entities[2].victim = (PeoEntityRef){0};
        invalidated_slot = invalidate_at_space = 0;
        tick(1000);
        tick(4000);
        assert(reports == expect && !dispatches[3] && dispatches[2] == expect);
    }
    puts("PASS melee, civilian space and heading, reused identities, shared civilian group, no paired LOS");
}

/* A melee hit can confirm a civilian report before the normal delay.
 * The officer is outside direct reporting range and there is no active
 * incident. Check that witness identity survives the confirmation window. */
static void test_early_melee_hit_confirmation(void) {
    enum { PLAYER_HIT, NPC_HIT, NO_HIT, CONTINUED, OTHER_SPACE, REPLACED, LEFT };
    for (int mode = PLAYER_HIT; mode <= LEFT; ++mode) {
        reset();
        frame.now_ms = 644400U;
        assert(!frame.active_incidents && page.cfg.crime_melee_confirm_ms == 800);
        PeoPedSnap *caller = add(3, 5.f, 0);
        add(4, 100.f, 1);
        frame.cop_count = 1;
        int victim = mode == NPC_HIT ? 5 : 1;
        if (victim == 5) add(5, 4.f, 0);
        entities[2].victim = entities[victim].p->ref;
        if (mode == OTHER_SPACE) entities[3].interior = 42;
        if (mode == REPLACED) invalidate_at_space = 3;
        tick(0);
        assert(!reports && !officer_submit && !witness_space[2]);
        if (mode != NO_HIT && mode != CONTINUED) entities[victim].damaged_by = 2;
        tick(535);
        assert(frame.now_ms == 644935U && !reports && !officer_submit);
        assert(!page.tel.sample_actor && !page.tel.sample_other);
        if (mode == NO_HIT || mode == CONTINUED) {
            assert(!witness_space[2] && !mod_npc_crime_participant(caller->ref));
            if (mode == CONTINUED) {
                tick(265);
                assert(witness_space[2] == 1 && mod_npc_crime_participant(caller->ref));
            }
        } else {
            assert(witness_space[2] > 0);
            assert(!!mod_npc_crime_participant(caller->ref) ==
                   (mode != OTHER_SPACE && mode != REPLACED));
        }
        entities[2].victim = (PeoEntityRef){0};
        invalidated_slot = invalidate_at_space = 0;
        if (mode == LEFT) ++caller->ref.hi;
        tick(100);
        tick(victim == 1 ? 900 : 3900);
        tick(4000);
        /* The only cop is out of range and the player is off duty.
         * Check all frames, even if a future call loses its stage marker. */
        assert(!paired_sight_calls);
        int expected = mode == PLAYER_HIT || mode == NPC_HIT || mode == CONTINUED;
        assert(reports == expected && dispatches[2] == expected && !officer_submit);
        assert(!dispatches[3] && !dispatches[4] && !dispatches[5]);
    }
    puts("PASS early melee hit, continued attack, witness identity and distant officer");
}

static void test_report_arbitration(void) {
    /* An actor was released after the world snapshot, before a pending
     * officer report was flushed. Restoring that slot cannot revive it. */
    reset();
    add(3, 3.f, 0);
    add(4, 0, 1);
    entities[2].shooting = entities[3].shooting = 1;
    entities[3].crew = 1;
    tick(0);
    assert(reports == 1 && pending_count == 1);
    entities[2].shooting = 0;
    invalidated_slot = 3;
    tick(250);
    assert(reports == 1 && !pending_count && !dispatches[3]);
    invalidated_slot = entities[3].shooting = 0;
    tick(250);
    assert(reports == 1 && !dispatches[3]);

    /* A ready caller must stay safe until LAW can accept the second case. */
    for (int mode = 0; mode < 5; ++mode) {
        reset();
        add(3, 4.f, 0);
        PeoPedSnap *caller = add(4, 6.f, 0);
        entities[2].crew = entities[3].crew = 1;
        entities[2].shooting = entities[3].shooting = 1;
        tick(0);
        entities[2].shooting = entities[3].shooting = 0;
        tick(4000);
        assert(reports == 1 && dispatches[2] && !dispatches[3] && !crime_reports_pending());
        if (mode == 1) ++caller->ref.hi;
        if (mode == 2) caller->is_cuffed = 1;
        if (mode == 3) entities[4].shooting = 1;
        if (mode == 4) entities[4].damaged_by = 3;
        tick(250);
        assert(dispatches[3] == !mode && reports == 1 + !mode);
        if (mode == 4) {
            tick(100);
            tick(3900);
            assert(reports == 1);
            tick(100);
            assert(reports == 2 && dispatches[3] == 1);
        }
    }
    /* Exactly when the second case becomes eligible, a witnessed gunshot
     * replaces the queued one-star assault and its location. */
    reset();
    PeoPedSnap *second = add(3, 3.f, 0);
    add(4, 0, 1);
    entities[2].shooting = 1;
    entities[3].victim = frame.player_ref;
    tick(0);
    assert(reports == 1 && pending_count == 1);
    entities[2].shooting = 0;
    entities[3].victim = (PeoEntityRef){0};
    entities[3].shooting = 1;
    second->pos.y = 9.f;
    tick(250);
    assert(reports == 2 && dispatches[3] == 1 && !pending_count);
    assert(crime == PEO_CRIME_DISCHARGE_GUN && entities[3].stars == page.cfg.ai_cop_attack_gun_stars);
    assert(find_case(second->ref)->last_seen_pos.y == 9.f);
    puts("PASS one actor per submission, same-frame escalation, independent caller revalidation");
}

static void test_witness_cases(void) {
    test_report_arbitration();
    test_crossfire_witness_sampling();
    test_civilian_melee_witness_space();
    test_early_melee_hit_confirmation();
    test_witness_turns_shooter();
    /* Passive victims need not have a combat task. The attacker's target is enough. */
    start_assault();
    frame.now_ms = UINT32_MAX - 8200U;
    tick(0);
    for (int i = 0; i < 60; ++i) tick(100);
    assert(!reports && !dispatches[2]);
    entities[2].victim = (PeoEntityRef){0};
    tick(100);
    tick(1800);
    entities[2].victim = entities[3].p->ref;
    tick(100);
    entities[2].victim = (PeoEntityRef){0};
    tick(100);
    tick(3900);
    assert(!reports && entities[3].damaged_by == 2);
    tick(100);
    assert(reports == 1 && dispatches[2] == 1 && crime == PEO_CRIME_ASSAULT_MELEE);

    /* A third party need not wait for the victim. Police who see the assault act immediately. */
    start_assault();
    add(4, 6, 0);
    tick(0);
    tick(3900);
    assert(!reports);
    tick(100);
    assert(reports == 1 && dispatches[2] == 1 && !dispatches[3]);
    start_assault();
    add(4, 5, 1);
    tick(0);
    assert(reports == 1 && dispatches[2] == 1);

    /* Two interrupted witnesses cannot combine their safe intervals. */
    start_assault();
    add(4, 6, 0);
    tick(0);
    tick(2000);
    entities[2].victim = (PeoEntityRef){0};
    entities[1].victim = entities[4].p->ref;
    tick(100);
    tick(1900);
    assert(!reports);
    tick(2000);
    assert(!reports);
    tick(100);
    assert(reports == 1 && dispatches[2] == 1);

    /* Interrupt the only witness after 3.8 s, including a third party hitting them.
     * Keep an old damage marker set throughout recovery to catch false retriggers. */
    for (int i = 0; i < 11; ++i) {
        reset();
        add(3, 4, 0);
        entities[2].shooting = 1;
        tick(0);
        entities[2].shooting = 0;
        tick(3800);
        MockPed *w = &entities[3];
        switch (i) {
            case 0: w->stunned = 1; break;
            case 1: w->ragdoll = 1; break;
            case 2: w->getting_up = 1; break;
            case 3: w->knocked = 1; break;
            case 4: w->fleeing = 1; break;
            case 5: w->fighting = 2; break;
            case 6: w->grappler = entities[2].p->ref; break;
            case 7: w->damaged_by = 2; break;
            case 8: entities[2].fighting = 3; break;
            case 9: entities[1].victim = w->p->ref; break;
            case 10: w->victim = entities[2].p->ref; break;
        }
        tick(100);
        entities[1].victim = w->grappler = w->victim = (PeoEntityRef){0};
        w->stunned = w->ragdoll = w->getting_up = w->knocked = 0;
        w->fleeing = w->fighting = entities[2].fighting = 0;
        tick(100);
        tick(3900);
        assert(!reports);
        tick(100);
        assert(reports == 1 && dispatches[2] == 1 && !dispatches[3]);
    }

    /* A real case, including LAW ID 0, supersedes pending testimony.
     * Do not re-file the same continuous assault when the case closes. */
    for (int i = 0; i < 2; ++i) {
        start_assault();
        add(4, 5, 0);
        entities[2].native_case = i == 0;
        tick(0);
        entities[2].native_case = i == 1;
        tick(3900);
        entities[2].native_case = 0;
        tick(100);
        tick(4100);
        assert(!reports && !raises && !dispatches[2]);
        entities[2].victim = (PeoEntityRef){0};
        tick(100);
        entities[2].shooting = 1;
        tick(100);
        tick(4000);
        assert(reports == 1 && crime == PEO_CRIME_DISCHARGE_GUN);
    }
    reset();
    add(3, 4, 0);
    entities[2].shooting = 1;
    frame.active_incidents = 1; /* Unrelated case. */
    tick(0);
    tick(4000);
    assert(reports == 1 && dispatches[2] == 1);

    start_assault();
    tick(0);
    entities[2].victim = (PeoEntityRef){0};
    entities[3].ragdoll = 1;
    tick(100);
    tick(21000);
    entities[3].ragdoll = 0;
    tick(100);
    tick(4000);
    assert(!reports);
    /* Turning off civilian reporting cancels an in-flight report. Police
     * can still see the offence and the original map/dispatch settings survive. */
    start_assault();
    add(4, 7, 0);
    tick(0);
    page.cfg.crime_fallback_report = 0;
    tick(4000);
    tick(4100);
    assert(!reports);
    add(5, 6, 1);
    tick(100);
    assert(reports == 1 && dispatches[2] == 1);
    for (int direct = 0; direct <= 1; ++direct) {
        PeoPedSnap *driver = traffic_fixture();
        page.cfg.crime_fallback_report = 0;
        entities[4].p->is_cop = (uint8_t)direct;
        tick(0);
        entities[3].damaged_by = (int)car.lo;
        tick(100);
        driver->pos.y += 18.f;
        tick(4000);
        assert(reports == direct);
        reset();
        page.cfg.crime_fallback_report = 0;
        add(3, 5, direct);
        entities[2].jacking = 1;
        tick(0);
        tick(4000);
        assert(reports == direct);
    }
    puts("PASS victim under attack, repeated interruption, independent witnesses, existing case and expiry");
}
