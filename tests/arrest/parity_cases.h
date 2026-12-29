static void test_case_assignment(void) {
    reset();
    frame.duty_buddy = REF(COP);
    tick(0);
    assert(!mod_arrest_active_count() && !m.holsters && !m.approaches);

    /* Another response can be en route before a native incident or fight appears. */
    reset();
    frame.active_incidents = 2;
    m.assigned_to[COP] = REF(OTHER);
    tick(0);
    assert(!mod_arrest_active_count() && !m.holsters && !m.approaches);
    m.assigned_to[COP] = REF(SUS);
    frame.peds[1].incident_id = 222;
    tick(50);
    assert(!mod_arrest_active_count() && !m.holsters);
    frame.peds[1].incident_id = CASE_ID;
    ++m.assigned_to[COP].hi;
    tick(50);
    assert(!mod_arrest_active_count() && !m.holsters);
    m.assigned_to[COP] = REF(SUS);
    tick(50);
    assert(mod_arrest_active_count() == 1 && m.holsters == 1);

    /* The closer officer remains assigned to the other suspect. */
    reset();
    frame.peds[frame.ped_count++] = (PeoPedSnap){
        .ptr = actors[PATROL], .ref = REF(PATROL), .slot = PATROL, .is_cop = 1
    };
    m.pos[PATROL].x = .5f;
    m.assigned_to[PATROL] = REF(OTHER);
    tick(0);
    assert(peo_is_cop_in_arrest_session(COP) && !peo_is_cop_in_arrest_session(PATROL));
    puts("PASS arrest skips foreign assignments and accepts same-suspect handoff");
}

static void test_contact_alignment(void) {
    reset(); m.pos[COP].x = frame.peds[1].pos.x = 35.f; m.combat = 1;
    tick(0); tick(100);
    assert(!m.style && !mod_arrest_active_count() && !m.holsters && !m.approaches);
    m.armed = 1;
    tick(50); assert(!m.style);
    m.armed = 0; frame.active_incidents = 2;
    tick(50); assert(!m.style && !m.holsters);
    frame.peds[1].incident_id = 222;
    tick(50); assert(!m.style);
    frame.peds[1].incident_id = CASE_ID;
    m.assigned_to[COP] = REF(OTHER);
    tick(50); assert(!m.style);
    m.assigned_to[COP] = REF(SUS);
    tick(50); assert(!m.style && !m.holsters);
    frame.mission_suspended = 1;
    tick(50); assert(!m.style);

    reset();
    m.pos[COP].x = .4f;
    tick(0); tick(50);
    assert(m.step_calls == 1 && !m.grapple_requests && !m.cuffs_on);
    assert(m.step_goal.x > 1.1f && m.step_goal.x < 1.3f);
    m.pos[COP] = m.step_goal;
    tick(200);
    assert(m.grapple_requests == 1 && m.unblocked == 1 && !m.guards[SUS]);
    m.grappler = COP;
    tick(100);
    assert(m.guards[SUS] && m.action_reads && !m.cuffs_on);

    reset(); m.yaw = 1.5708f; tick(0); tick(50);
    assert(m.face_calls == 2 && !m.grapple_requests);
    m.yaw = -1.5708f;
    tick(200);
    assert(m.grapple_requests == 1 && m.unblocked);
    reset(); m.yaw = 1.5708f; tick(0); tick(50);
    for (int i = 0; i < 35; ++i) tick(100);
    assert(m.face_calls == 2 && !m.grapple_requests && m.cuffs_on == 1);

    reset(); ctrl.cfg.arrest_unblock_grapple = 0;
    tick(0); tick(50);
    assert(m.grapple_requests == 1 && !m.unblocked && m.guards[SUS]);
    reset(); ctrl.cfg.arrest_pair_wait_ms = 800;
    tick(0); tick(50);
    for (int i = 0; i < 7; ++i) tick(100);
    assert(m.unblocked && !m.guards[SUS]);
    tick(100);
    assert(m.guards[SUS] && !m.cuffs_on);

    for (int enabled = 0; enabled <= 1; ++enabled) {
        reset();
        ctrl.cfg.arrest_native_escort = enabled;
        FLAGS |= 8; ARREST_COP = COP;
        m.cuffed = frame.peds[0].is_cuffed = 1;
        tick(0); tick(50);
        assert(!m.cuffs_on && !m.grapple_requests && !m.cuffs_off);
        assert(!!g_sessions[0].cuffs_confirmed == enabled);
        assert(!g_sessions[0].owned_cuffs);
    }
    puts("PASS grapple spacing, heading, unblock timeout and native cuff ownership");
}

static void add_patrol(int with_partner, uint32_t incident, float distance) {
    for (int slot = PATROL; slot <= PATROL + with_partner; ++slot) {
        frame.peds[frame.ped_count++] = (PeoPedSnap){
            .ptr = actors[slot], .ref = REF(slot), .slot = slot,
            .in_vehicle = 1, .is_cop = 1, .incident_id = incident
        };
        m.vehicles[slot] = REF(CAR);
        m.seats[slot - PATROL] = REF(slot);
    }
    frame.active_incidents = 1;
    m.pos[CAR].x = distance;
}

static void await_backup(void) {
    reset(); m.no_car = m.owned = 1; cuff(); tick(50);
    assert(m.backup == 1 && !m.enters);
}

static void test_patrol_pickup(void) {
    reset(); m.no_car = 1;
    frame.peds[1].in_vehicle = 1;
    m.vehicles[COP] = REF(CAR);
    m.seats[0] = REF(COP);
    tick(0);
    assert(!mod_arrest_active_count());
    frame.peds[1].in_vehicle = 0;
    m.vehicles[COP] = m.seats[0] = (PeoEntityRef){0};
    cuff(); tick(50);
    assert(m.enters == 1 && !m.backup);

    await_backup();
    ctrl.cfg.arrest_backup_drive_speed = 17.f;
    ctrl.cfg.arrest_depart_speed = 12.f;
    add_patrol(1, 123, 60.f);
    m.assigned_to[PATROL] = m.assigned_to[MATE] = REF(SUS);
    m.speed[CAR] = 7.f;
    tick(1000);
    assert(m.routes == 1 && m.approach_speed == 17.f && !m.enters && !m.halts);
    assert(peo_is_cop_in_arrest_session(PATROL) && peo_is_cop_in_arrest_session(MATE));
    assert(m.keeps[PATROL] && m.guards[PATROL] && m.keeps[MATE] && m.guards[MATE]);
    m.pos[CAR].x = 10.f;
    tick(300);
    assert(m.halts == 1 && m.braking && !m.enters);
    m.speed[CAR] = 0.f;
    tick(300);
    assert(m.enters == 1 && !m.driver_orders && !m.drives);
    m.vehicles[SUS] = REF(CAR);
    m.seats[2] = REF(SUS);
    tick(50);
    settle_seats();
    assert(m.depart_speed == 12.f && !m.driver_orders && !m.braking && m.resumed);
    assert(!m.keeps[COP] && !m.guards[COP] && m.guards[SUS] && !m.clears);
    m.lost = COP; /* The officer at the scene need not follow the departing patrol. */
    m.pos[CAR].x = 88.f;
    tick(6000); tick(50); tick(6000);
    assert(m.success && m.clears == 1 && !m.cuffed && !m.door_held && !m.guards[SUS]);
    assert(!m.keeps[PATROL] && !m.guards[PATROL] && !m.keeps[MATE] && !m.guards[MATE]);
    assert(!peo_is_cop_in_arrest_session(PATROL) && !peo_is_cop_in_arrest_session(MATE));

    await_backup(); add_patrol(0, 0, 8.f);
    tick(1000);
    assert(!m.enters && !m.halts && !m.routes);
    tick(7000);
    assert(m.enters && m.halts && !m.routes && m.guards[PATROL] && !m.guards[MATE]);
    frame.mission_suspended = 1;
    tick(50);
    assert(!m.braking && !m.keeps[PATROL] && !m.guards[PATROL] && !m.clears);
    puts("PASS previous cruiser, verified pickup, partner reservation, stopped boarding and handoff");
}

static void test_patrol_exclusions(void) {
    for (int scenario = 0; scenario < 18; ++scenario) {
        await_backup(); add_patrol(1, 123, 60.f);
        switch (scenario) {
            case 0: frame.peds[2].incident_id = 222; break;
            case 1: frame.peds[3].incident_id = 222; break;
            case 2: m.vehicles[MATE] = REF(OTHER); break;
            case 3: m.seats[3] = REF(OTHER); break;
            case 4: m.vehicles[PLAYER] = REF(CAR); break;
            case 5: m.incapacitated = MATE; break;
            case 6: frame.peds[3].ptr = actors[OTHER]; break;
            case 7: m.seats[1] = REF(OTHER); break;
            case 8: m.bad_road = 1; break;
            case 9: ctrl.cfg.arrest_backup_spawn_distance = 50.f; break;
            case 10: frame.peds[2].incident_id = 0; break;
            case 11: frame.peds[2].incident_id = 0; m.pos[CAR].x = 9.f; m.speed[CAR] = 4.f; break;
            case 12: frame.peds[2].incident_id = 0; m.pos[CAR].x = 9.f; frame.active_incidents = 2; break;
            case 13: m.assigned_to[PATROL] = REF(OTHER); break;
            case 14: m.assigned_to[MATE] = REF(OTHER); break;
            case 15: frame.duty_buddy = REF(PATROL); break;
            case 16: frame.duty_buddy = REF(MATE); break;
            case 17: frame.duty_car = REF(CAR); break;
        }
        tick(9000);
        assert(!m.enters && !m.halts && !m.routes && !m.keeps[PATROL] && !m.guards[MATE]);
        assert(!peo_is_cop_in_arrest_session(PATROL) && !peo_is_cop_in_arrest_session(MATE));
    }
    await_backup(); add_patrol(1, 123, 40.f);
    tick(1000); tick(7000); tick(7000);
    assert(m.routes == 2 && !m.enters);
    m.seats[1] = REF(OTHER);
    tick(100);
    assert(!m.enters && !m.halts && !m.keeps[PATROL] && !m.guards[MATE] && !m.clears);

    await_backup(); add_patrol(0, 123, 12.f);
    tick(1000);
    assert(m.enters == 1 && m.halts);
    m.vehicles[PATROL] = m.seats[0] = (PeoEntityRef){0};
    tick(100);
    assert(!m.drives && !m.braking && !m.keeps[PATROL] && !m.guards[PATROL] && !m.clears);
    puts("PASS patrol exclusions, foreign cases, moving traffic, lost seats and route retry limit");
}
