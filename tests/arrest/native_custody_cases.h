/* A manual two-star report starts without arrest permission. */
static void native_two_star(int bound) {
    reset();
    m.owned = 1;
    STARS = frame.peds[0].wanted_level = 2;
    FLAGS = 0x20;
    if (bound) { FLAGS |= 8; ARREST_COP = COP; }
    frame.peds[0].is_cuffed = m.cuffed = 1;
}

static void native_samples(int n) {
    for (int i = 0; i < n; ++i) tick(100);
}

static void test_native_two_star_escort(void) {
    native_two_star(1);
    m.grappler = COP;
    native_samples(10);
    m.grappler = 0; m.getting_up = 1;
    native_samples(10);
    assert(!mod_arrest_active_count() && !m.enters && !m.custody_holds);
    m.getting_up = 0;
    native_samples(6);
    assert(!mod_arrest_active_count());
    tick(100);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && g_peo_shared_arrests[0].cuffed);
    assert(g_peo_shared_arrests[0].native_escort_stars == 2 &&
           g_peo_shared_arrests[0].escort_incident == 123);
    expect_threat(3);
    assert(!m.clamps && !m.grapple_requests && !m.cuffs_on && !m.holsters && !m.stops);
    tick(50);
    assert(m.enters == 1 && !m.clears && !m.cuffs_off);
    m.vehicles[SUS] = REF(CAR); m.seats[2] = REF(SUS); tick(100);
    m.vehicles[COP] = REF(CAR); m.seats[0] = REF(COP); tick(100);
    settle_seats();
    assert(m.drives == 1 && !m.clears && !m.success);
    m.slow_clear = 1; m.pos[CAR].x = 80.f;
    tick(6000);
    assert(m.clears == 1 && !m.success && STARS == 2);
    CASE_ID = 0; tick(500);
    assert(mod_arrest_active_count() && !m.success);
    STARS = 0; tick(50); tick(6000);
    assert(m.success && !m.cuffs_off && !mod_arrest_active_count());
    assert(!g_peo_shared_arrests[0].native_escort_stars && !g_peo_shared_arrests[0].escort_incident);

    native_two_star(0);
    m.no_car = 1; m.speed[SUS] = 1.f;
    native_samples(25);
    assert(!mod_arrest_active_count());
    tick(100); tick(100);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && m.custody_holds == 1 && m.backup == 1);
    native_samples(20);
    assert(m.custody_holds == 1 && m.backup == 1 && !m.cuffs_on);
    m.no_car = 0; tick(1000);
    assert(m.enters == 1 && !m.clears && !m.cuffs_off);
    puts("PASS native two-star handover, stable cuffs, backup, boarding and departure");
}

static void test_native_escort_filters(void) {
    for (int n = 0; n < 15; ++n) {
        native_two_star(1);
        switch (n) {
            case 0: m.cuffed = 0; break;
            case 1: m.owned = 0; break;
            case 2: ARREST_COP = OTHER; break;
            case 3: m.kidnapped = 1; break;
            case 4: m.armed = 1; break;
            case 5: m.shooting = 1; break;
            case 6: ++CASE_ID; break;
            case 7: m.stale = 1; break;
            case 8: STARS = frame.peds[0].wanted_level = 3; break;
            case 9: ctrl.cfg.arrest_native_escort = 0; break;
            case 10: m.crew = SUS; break;
            case 11: frame.peds[1].incident_id = 222; break;
            case 12: m.grappler = OTHER; break;
            case 13: m.blocked = 1; break;
            case 14: frame.peds[0].is_cuffed = 0; m.arresting = 1; break;
        }
        native_samples(30);
        assert(!mod_arrest_active_count() && !m.clamps && !m.grapple_requests);
        assert(!m.cuffs_on && !m.cuffs_off && !m.clears && !m.enters && !m.backup);
    }
    native_two_star(1);
    native_samples(6);
    m.cuffed = 0; tick(50); m.cuffed = 1; tick(50);
    assert(!mod_arrest_active_count());
    native_samples(6);
    assert(mod_arrest_active_count());
    ARREST_COP = OTHER; tick(50);
    assert(!mod_arrest_active_count() && !m.enters && !m.cuffs_off && !m.clears);
    native_two_star(1); native_samples(7);
    STARS = 3; tick(50);
    assert(!mod_arrest_active_count() && !m.clamps && !m.cuffs_off && !m.clears);
    for (int other = 0; other < 3; ++other) {
        native_two_star(1); native_samples(7);
        assert(g_sessions[0].stage == ARR_FIND_CRUISER);
        if (other == 0) frame.peds[1].incident_id = 222;
        if (other == 1) frame.peds[1].is_cuffed = 1;
        if (other == 2) frame.peds[1].is_being_arrested = 1;
        tick(50);
        assert(!mod_arrest_active_count() && !m.enters && !m.backup && !m.clears && !m.cuffs_off);
    }
    puts("PASS two-star exclusions, discontinuous observations, officer handoff and escalation");
}

static void test_preboarding_recovery(void) {
    native_two_star(1); native_samples(8);
    assert(m.enters == 1 && m.keeps[SUS]);
    m.lost = CAR; tick(100);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && !m.keeps[SUS] && !m.keeps[COP]);
    assert(!m.clears && !m.cuffs_off && m.guards[SUS] && m.guards[COP]);
    tick(100);
    assert(m.backup == 1 && !m.clears);
    tick(45000);
    assert(!m.clears && !m.cuffs_off && !m.success && !mod_arrest_active_count());
    assert(!m.guards[SUS] && !m.guards[COP]);

    native_two_star(1); native_samples(8);
    m.lost = CAR; tick(100); tick(100);
    m.replacement = 1; tick(1000);
    assert(m.backup == 1 && m.enters == 2 && !m.clears && !m.cuffs_off);
    assert(g_sessions[0].stage == ARR_ESCORT_IN_VEH &&
           peo_ref_equal(g_sessions[0].cruiser_ref, REF(OTHER)));
    assert(m.keeps[SUS] && m.keeps[COP]);

    await_backup(); add_patrol(1, 123, 40.f); tick(1000);
    assert(m.routes == 1);
    m.lost = CAR; tick(100);
    assert(g_sessions[0].stage == ARR_FIND_CRUISER && !peo_is_cop_in_arrest_session(PATROL));
    assert(!m.keeps[MATE] && !m.keeps[PATROL] && m.cuffed && !m.clears);
    tick(1000);
    assert(m.backup == 1 && !m.enters);

    native_two_star(1); m.pos[CAR].x = 15.f;
    native_samples(8);
    m.pos[SUS].x = -6.f; m.speed[SUS] = 1.5f;
    tick(4000); tick(4000);
    assert(m.enters == 2 && !m.clears && !m.custody_holds);
    native_two_star(1); m.pos[CAR].x = 15.f;
    native_samples(8);
    m.pos[SUS].x = 5.f; m.speed[SUS] = 1.5f; tick(4000);
    m.pos[SUS].x = 10.f; tick(4000);
    assert(m.enters == 1 && !m.clears);
    puts("PASS lost cruiser, bounded wait, no false closure, and walking away versus real boarding progress");
}
