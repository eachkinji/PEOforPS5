/* Run the shared ledger and the pursuit state machine with the same mock world. */
static void support_step(unsigned ms) {
    frame.player_on_duty = 1; /* These requests depend on a police eyewitness. */
    frame.now_ms += ms;
    peo_law_frame_begin(&frame);
    mod_pursuit_tick(&frame);
}

static void test_untracked_support(void) {
    /* The escape driver is wanted while the gang order is still active.
     * Keep ownership of the car with the order, but check for absent police. */
    PeoPedSnap *p = report_case(2);
    entities[2].crew = entities[2].on_screen = 1;
    p->in_vehicle = 1;
    entities[2].vehicle = car;
    seated = p->ref;
    support_step(4750);
    assert(dispatches[2] == 1 && !mod_pursuit_active_count());
    support_step(250);
    assert(dispatches[2] == 2 && find_case(p->ref)->dispatch.pursuit_rounds == 1);
    support_step(9750);
    assert(dispatches[2] == 2);
    support_step(250);
    assert(dispatches[2] == 3 && !tasks && !drives && !mod_pursuit_active_count());
    entities[2].on_screen = 0;
    support_step(11000);
    assert(dispatches[2] == 3);
    entities[2].on_screen = 1;
    page.cfg.pursuit_max_requests = 2;
    support_step(30000);
    assert(dispatches[2] == 3 && reports == 1 && raises == 1);
    page.cfg.pursuit_max_requests = 0;
    entities[2].crew = 0;
    page.cfg.pursuit_escape_task = 0;
    support_step(250);
    assert(dispatches[2] == 3 && mod_pursuit_tracking(p->ref, 702));
    support_step(5000);
    assert(dispatches[2] == 4 && !drives && !tasks);

    /* An unarmed, stopped one-star suspect can receive one police response.
     * No more rounds for a waiting suspect and no change of task ownership. */
    p = report_case(1);
    entities[2].on_screen = 1;
    support_step(5000);
    support_step(10000);
    support_step(25000);
    assert(dispatches[2] == 2 && !mod_pursuit_active_count() && !tasks && !clears);
    p = report_case(1);
    entities[2].on_screen = entities[2].stunned = entities[2].ragdoll = 1;
    entities[2].speed = 4.f;
    support_step(5000);
    support_step(10000);
    assert(dispatches[2] == 2 && reports == 1 && raises == 1 && !mod_pursuit_active_count());
    assert(!tasks && !drives && !clears);
    for (int reason = 0; reason < 12; ++reason) {
        p = report_case(reason == 0 ? 2 : 1);
        entities[2].on_screen = 1;
        switch (reason) {
            case 0: break; /* idle with no one-star handoff */
            case 1: add(3, 4, 1); break;
            case 2: p->is_cuffed = 1; break;
            case 3: frame.player_wanted_level = 1; break;
            case 4: entities[2].forbidden = 1; break;
            case 5: page.cfg.pursuit_quota1 = 0; break;
            case 6: page.cfg.arrest_enabled = 0; break;
            case 7: entities[2].armed = 1; break;
            case 8: page.cfg.vcpd_max_reinforce = 0; break;
            case 9: entities[2].stunned = 1; add(3, 4, 1); break;
            case 10: entities[2].owner = 0; break;
            case 11: page.cfg.law_dynamic_backup = 0; break;
        }
        support_step(5000);
        assert(dispatches[2] == 1 && !tasks && !drives);
    }

    p = report_case(3);
    entities[2].crew = entities[2].on_screen = entities[2].fleeing = 1;
    PeoPedSnap *cop = add(3, 8, 1);
    cop->in_vehicle = 1;
    cop->incident_id = 702;
    entities[3].vehicle = car;
    seated = cop->ref;
    support_step(5000);
    assert(dispatches[2] == 1);
    cop->incident_id = 703;
    support_step(5000);
    assert(dispatches[2] == 2 && !drives && !tasks && !mod_pursuit_active_count());

    /* Two simultaneous foot escapes without entering AI driving or chase ownership. */
    p = report_case(2);
    PeoPedSnap *other = add(3, 60, 0);
    frame.now_ms += 300;
    assert(peo_law_submit_officer(&frame, other->ref, other->pos, 123, 2, 0));
    wanted(3, 2, 703);
    frame.active_incidents = 2;
    peo_law_frame_begin(&frame); /* receive the second case ID within the binding window */
    entities[2].crew = entities[2].on_screen = entities[2].fleeing = 1;
    entities[3].crew = entities[3].on_screen = entities[3].fleeing = 1;
    support_step(5000);
    assert(dispatches[2] == 2 && dispatches[3] == 1);
    support_step(250);
    assert(dispatches[2] == 2 && dispatches[3] == 2 && !tasks && !drives);
    assert(!mod_pursuit_active_count() && reports == 2 && !clears);
    assert(find_case(p->ref)->dispatch.pursuit_rounds == 1 &&
           find_case(other->ref)->dispatch.pursuit_rounds == 1);
    puts("PASS untracked gang driver, pursuit handoff, missing arrest response, case and budget isolation");
}

static void test_pursuit_cases(void) {
    test_untracked_support();
    PeoPedSnap *p = report_case(2);
    frame.player_on_duty = 1;
    page.cfg.vcpd_max_reinforce = 10; /* finite user-selected budget */
    entities[2].on_screen = 1; /* player only, no nearby cop or native sight */
    p->in_vehicle = 1;
    seated = p->ref;
    entities[2].vehicle = car;
    tick(0);
    assert(mod_pursuit_tracking(p->ref, 702) && !mod_pursuit_tracking(p->ref, 703));
    const LawCase *c = find_case(p->ref);
    assert(c && dispatches[2] == 1 && !c->dispatch.rounds);
    tick(4750);
    assert(dispatches[2] == 1);
    delay_dispatch = 1;
    tick(250);
    assert(dispatches[2] == 1 && !c->dispatch.rounds && c->pursuit_hold);
    delay_dispatch = 0;
    tick(5000);
    assert(dispatches[2] == 2 && c->dispatch.pursuit_rounds == 1 && !c->pursuit_hold);
    /* Even with the shortest possible random draws, there should be support
     * left after the first minute. */
    for (unsigned i = 0; i < 60; ++i) tick(1000);
    int at_seventy = dispatches[2];
    assert(at_seventy >= 4 && at_seventy < 1 + page.cfg.vcpd_max_reinforce);
    for (unsigned i = 0; i < 40; ++i) tick(1000);
    assert(dispatches[2] > at_seventy && !clears && reports == 1 && entities[2].stars == 3);
    entities[2].on_screen = 0;
    tick(250);
    int before_loss = dispatches[2];
    tick(14000);
    assert(!mod_pursuit_tracking(p->ref, 702) && dispatches[2] == before_loss);
    entities[2].on_screen = 1;
    tick(250);
    assert(mod_pursuit_tracking(p->ref, 702) && !clears && dispatches[2] == before_loss);

    /* The pursuit-specific cap must survive retirement of the tracking slot.
     * Ordinary backup remains possible under the shared case cap. */
    p = report_case(2);
    frame.player_on_duty = 1;
    page.cfg.pursuit_max_requests = 1;
    entities[2].on_screen = entities[2].fleeing = 1;
    tick(0);
    tick(5000);
    assert(dispatches[2] == 2 && !mod_pursuit_tracking(p->ref, 702));
    entities[2].fleeing = 0;
    tick(250);
    tick(PURSUIT_STOP_MS);
    assert(!mod_pursuit_active_count() && !clears);
    entities[2].fleeing = 1;
    tick(250);
    tick(5000);
    assert(mod_pursuit_active_count() == 1 && dispatches[2] == 2);
    assert(peo_law_reinforce(&frame, p->ref, p->pos) && dispatches[2] == 3);
    assert(find_case(p->ref)->dispatch.pursuit_rounds == 1);

    /* The player can continue watching a stationary suspect after the
     * pursuit track retires, including a frame outside the bounded snapshot. */
    for (int missing = 0; missing <= 1; ++missing) {
        p = report_case(2);
        frame.player_on_duty = entities[2].on_screen = 1;
        tick(0);
        if (missing) --frame.ped_count;
        tick(LAW_MAX_REPORT_MS);
        assert(!clears && peo_law_case_owned(p->ref, 702));
        if (missing) ++frame.ped_count;
        entities[2].on_screen = 0;
        tick(LAW_IDLE_MS - 1);
        assert(!clears);
        tick(1);
        assert(clears == 1);
    }
    puts("PASS player-only sight, paced case backup, dispatch refusal, track replacement and expiry");
}
