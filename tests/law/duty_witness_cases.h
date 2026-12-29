/* Run through the actual frame order. No nearby officers or civilian calls by default. */
static PeoPedSnap *duty_scene(void) {
    reset();
    frame.player_on_duty = 1;
    page.cfg.crime_fallback_report = 0;
    entities[2].on_screen = 1;
    return entities[2].p;
}

static void test_duty_witness_cases(void) {
    PeoPedSnap *p = duty_scene();
    PeoEntityRef cop = add(3, 3.f, 1)->ref, backup = add(4, 4.f, 1)->ref, other_case = add(5, 2.f, 0)->ref;
    g_engaged[0].cop = cop;
    g_engaged[0].target = p->ref;
    g_responses[0].cop = backup;
    g_responses[0].target = other_case;
    assert(mod_police_ai_engaged_with(cop, p->ref) && mod_police_ai_engaged_with(backup, other_case));
    assert(!mod_police_ai_engaged_with(cop, other_case) && !mod_police_ai_engaged_with(backup, p->ref));
    ++cop.hi;
    ++other_case.hi;
    assert(!mod_police_ai_engaged_with(cop, p->ref) && !mod_police_ai_engaged_with(backup, other_case));
    assert(!mod_police_ai_engaged_with((PeoEntityRef){0}, (PeoEntityRef){0}));

    p = duty_scene();
    entities[2].victim = add(3, 3.f, 0)->ref;
    tick(0);
    assert(reports == 1 && dispatches[2] == 1 && crime == PEO_CRIME_ASSAULT_MELEE);
    assert(entities[2].initial_report_mode == REPORT_SPOTTED && find_case(p->ref)->arrest_request);
    assert(!tasks && !drives && !peo_law_witnessed_now(p));
    wanted(2, 1, 702);
    frame.active_incidents = 1;
    entities[2].shooting = 1;
    entities[1].occluded = 2;
    tick(100);
    assert(entities[2].stars == 1);
    entities[1].occluded = 0;
    tick(100);
    assert(entities[2].stars == 3 && reports == 1 && dispatches[2] == 1);
    assert(peo_law_case_owned(p->ref, 702) && !find_case(p->ref)->arrest_request);
    float last_y = find_case(p->ref)->last_seen_pos.y;
    frame.player_on_duty = 0;
    p->pos.y = 90.f;
    tick(500);
    assert(peo_law_sight_source(&frame, p) != PEO_SIGHT_PLAYER);
    assert(find_case(p->ref)->last_seen_pos.y == last_y && reports == 1 && dispatches[2] == 1);
    assert(!tasks && !drives);

    enum { OFF_DUTY, OFF_SCREEN, WALL, TOO_FAR, NO_AI, NO_DIRECT, WANTED_PLAYER,
           DEAD_PLAYER, STALE_PLAYER, SUSPEND, PROTECTED, CUFFED, NATIVE_CASE,
           ARMED_ONLY, STALE_ACTOR, BLOCKED_COUNT };
    for (int scenario = 0; scenario < BLOCKED_COUNT; ++scenario) {
        p = duty_scene();
        entities[2].shooting = entities[2].armed = 1;
        switch (scenario) {
            case OFF_DUTY: frame.player_on_duty = 0; break;
            case OFF_SCREEN: entities[2].on_screen = 0; break;
            case WALL: entities[1].occluded = 2; break;
            case TOO_FAR: p->pos.y = page.cfg.ai_gun_witness_radius + 1.f; break;
            case NO_AI: page.cfg.ai_enabled = 0; break;
            case NO_DIRECT: page.cfg.ai_fix_cop_direct_witness = 0; break;
            case WANTED_PLAYER: frame.player_wanted_level = 1; break;
            case DEAD_PLAYER: entities[1].p->is_dead = 1; break;
            case STALE_PLAYER: ++frame.player_ref.hi; break;
            case SUSPEND: frame.mission_suspended = 1; break;
            case PROTECTED: frame.partner_ref = p->ref; break;
            case CUFFED: p->is_cuffed = 1; break;
            case NATIVE_CASE: entities[2].native_case = 1; break;
            case ARMED_ONLY: entities[2].shooting = 0; break;
            case STALE_ACTOR: p->ptr = add(3, 4.f, 0)->ptr; break;
        }
        tick(0);
        assert(!reports && !pending_count && !tasks);
    }

    duty_scene();
    entities[2].victim = frame.player_ref;
    entities[2].damaged_by = 1;
    tick(0);
    assert(!reports); /* Player provoked the fight. */
    duty_scene();
    entities[2].victim = frame.player_ref;
    page.cfg.ai_melee_player = 0;
    tick(0);
    assert(!reports);
    duty_scene();
    entities[2].fighting = 1;
    tick(0);
    entities[1].damaged_by = 2;
    tick(50);
    assert(!reports); /* A damage edge alone is not a witnessed action. */

    /* Queue a second real attack. Leaving duty won't retract a statement already made.
     * Another actor in the same slot, or disabling direct reports, invalidates it. */
    for (int mode = 0; mode < 3; ++mode) {
        duty_scene();
        PeoPedSnap *other = add(3, 8.f, 0);
        entities[2].shooting = entities[3].shooting = entities[3].on_screen = 1;
        tick(0);
        tick(100);
        assert(reports == 1 && pending_count == 1 && dispatches[2] == 1 && !dispatches[3]);
        frame.player_on_duty = 0;
        entities[2].shooting = entities[3].shooting = entities[3].on_screen = 0;
        other->pos.y = 70.f;
        if (mode == 1) ++other->ref.hi;
        if (mode == 2) page.cfg.ai_fix_cop_direct_witness = 0;
        tick(150);
        assert(!pending_count && reports == 1 + !mode && dispatches[3] == !mode);
        if (!mode) assert(find_case(other->ref)->last_seen_pos.y == 8.f);
    }

    p = duty_scene();
    add(3, 6.f, 1);
    entities[2].shooting = 1;
    tick(0);
    assert(peo_law_witnessed_now(p) && reports == 1 && !pending_count && dispatches[2] == 1);

    duty_scene();
    entities[2].jacking = 1;
    tick(0);
    assert(reports == 1 && crime == PEO_CRIME_CARJACK && dispatches[2] == 1);
    for (int mode = 0; mode < 4; ++mode) {
        p = traffic_fixture();
        page.cfg.crime_fallback_report = 0;
        frame.player_on_duty = entities[2].on_screen = entities[3].on_screen = 1;
        tick(0);
        if (mode == 1) entities[1].occluded = 3;
        if (mode == 2) entities[2].on_screen = 0;
        entities[3].damaged_by = (int)car.lo;
        tick(100);
        assert(!reports);
        if (mode == 3) page.cfg.ai_fix_cop_direct_witness = 0;
        entities[2].on_screen = 0;
        p->pos.y += 16.f;
        tick(100);
        assert(reports == !mode);
        if (!mode) assert(crime == PEO_CRIME_HIT_AND_RUN && find_case(p->ref)->last_seen_pos.y == 16.f);
    }
    puts("PASS on-duty eyewitness, original case escalation, shared queue, independent observation and traffic");
}
