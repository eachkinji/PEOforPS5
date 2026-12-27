/* 使用 law_test.c 的实体池、目击者和时间模拟，实际运行交通采样与目击报警流程。 */
static PeoPedSnap *traffic_fixture(void) {
    reset();
    PeoPedSnap *driver = entities[2].p;
    driver->in_vehicle = 1;
    driver->pos.y = 16.f;
    entities[2].vehicle = car;
    seated = driver->ref;
    add(3, 17.f, 0);
    add(4, 20.f, 0);
    return driver;
}

static PeoPedSnap *traffic_patrol_fixture(int staffed) {
    PeoPedSnap *driver = traffic_fixture();
    PeoPedSnap *cop = entities[3].p;
    cop->is_cop = 1;
    cop->pos.y = 20.f;
    PeoPedSnap *patrol = add(8, 21.f, 0);
    --frame.ped_count; /* Vehicle in the mock pool, not in the character snapshot. */
    traffic_cruiser = patrol->ref;
    if (staffed) {
        cruiser_driver = cop->ref;
        cop->in_vehicle = 1;
        entities[3].vehicle = traffic_cruiser;
    }
    car_speed = 8.f;
    page.cfg.crime_fallback_report = 0;
    return driver;
}

static void test_patrol_impacts(void) {
    enum { OCCUPIED, PARKED, OUT_OF_VIEW, REAR_ENDED, POLICE_REVERSED, OLD_HIT, NEAR_MISS,
           SLOW_SCRAPE, SWITCH_CAR, OTHER_EMERGENCY, OTHER_DRIVER, POLICE_DRIVER, PLAYER_DRIVER,
           OFFICER_DISABLED, TRAFFIC_DISABLED, REPEAT, MISSING_OFFICER, TEST_COUNT };
    for (int i = 0; i < TEST_COUNT; ++i) {
        int staffed = i != PARKED && i != OUT_OF_VIEW;
        PeoPedSnap *driver = traffic_patrol_fixture(staffed);
        if (i == OLD_HIT) entities[8].damaged_by = (int)car.lo;
        if (i == SLOW_SCRAPE) car_speed = 1.2f;
        if (i == POLICE_DRIVER) driver->is_cop = 1;
        if (i == PLAYER_DRIVER) driver->is_player = 1;
        if (i == OFFICER_DISABLED) page.cfg.ai_fix_cop_direct_witness = 0;
        if (i == TRAFFIC_DISABLED) page.cfg.crime_report_hit_and_run = 0;
        if (i == OUT_OF_VIEW) entities[3].occluded = 8;
        if (i == OTHER_EMERGENCY) traffic_cruiser = (PeoEntityRef){0};
        if (i == REPEAT) {
            peo_law_frame_begin(&frame);
            assert(peo_law_submit_officer(&frame, driver->ref, driver->pos, 123, 1, 1));
            wanted(2, 1, 710);
            frame.active_incidents = 1;
        }
        tick(0);
        if (i == SWITCH_CAR) {
            ++traffic_cruiser.hi;
            entities[8].p->ref = entities[3].vehicle = traffic_cruiser;
        }
        if (i == MISSING_OFFICER) entities[3].p->is_dead = 1;
        if (i == OTHER_DRIVER) seated = entities[4].p->ref;
        if (i != NEAR_MISS) entities[8].damaged_by = (int)car.lo;
        traffic_car_y += i == REAR_ENDED ? -0.8f : 0.8f;
        driver->pos.y = traffic_car_y;
        if (i == POLICE_REVERSED) entities[8].p->pos.y -= 1.5f;
        car_speed = 0.f; /* A hard impact stops the driver before the evidence scan. */
        tick(100);
        if (!staffed) assert(parked_queries == 1);
        if (i == OCCUPIED || i == PARKED || i == REPEAT) {
            assert(reports == 1 && dispatches[2] == 1 && entities[2].stars == 3);
            assert(peo_law_witnessed_now(driver));
            if (i == REPEAT) assert(raises == 2 && peo_law_case_owned(driver->ref, 710));
            else assert(crime == PEO_CRIME_HIT_AND_RUN_COP && entities[2].initial_report_mode == REPORT_SPOTTED);
            tick(500);
            assert(reports == 1 && dispatches[2] == 1);
        } else assert(!reports && !dispatches[2]);
    }
    for (int visible = 0; visible < 2; ++visible) {
        PeoPedSnap *p = traffic_patrol_fixture(0);
        entities[3].p->is_cop = 0;
        frame.player_on_duty = 1;
        entities[2].on_screen = 1;
        entities[8].on_screen = visible;
        tick(0);
        entities[8].damaged_by = (int)car.lo;
        traffic_car_y = p->pos.y = 16.8f;
        tick(100);
        assert(reports == visible && dispatches[2] == visible && parked_queries == 1);
    }
    for (int mode = 0; mode < 4; ++mode) {
        PeoPedSnap *p = traffic_patrol_fixture(1);
        tick(0);
        PeoPedSnap *other = entities[4].p;
        assert(peo_law_submit_officer(&frame, other->ref, other->pos, 123, 1, 1));
        page.cfg.crime_max_tracked = 1;
        g_reports[0] = (WitnessReport){.ref = other->ref, .slot = other->slot, .waiting=1};
        entities[8].damaged_by = (int)car.lo;
        traffic_car_y = p->pos.y = 16.8f;
        tick(100);
        assert(reports == 1 && pending_count == 1 && !dispatches[2]);
        if (mode == 1) page.cfg.crime_report_hit_and_run = 0;
        if (mode == 2) page.cfg.crime_enabled = 0;
        if (mode == 3) ++p->ref.hi;
        p->pos.y = 80.f;
        tick(150);
        assert(!pending_count && reports == 1 + !mode && dispatches[2] == !mode);
        if (!mode) assert(find_case(p->ref)->last_seen_pos.y == 16.8f);
    }
    /* 一星首报已被接受，撞击早于原案号或星级。撞击不会重复报案、派警或续目击。 */
    enum { WAIT_CASE, WAIT_STARS, REPLACED, EXPIRED, DISABLED, RECEIPT_COUNT };
    for (int i = 0; i < RECEIPT_COUNT; ++i) {
        PeoPedSnap *p = traffic_patrol_fixture(1);
        tick(0);
        assert(peo_law_submit_officer(&frame, p->ref, p->pos, 123, 1, 1));
        if (i == WAIT_STARS) wanted(2, 0, 715);
        else wanted(2, 1, PEO_INCIDENT_NONE);
        entities[8].damaged_by = (int)car.lo;
        traffic_car_y = p->pos.y = 16.8f;
        car_speed = 0.f;
        tick(100);
        assert(find_case(p->ref)->pending_impact && reports == 1 && raises == 1 && !pending_count);
        if (i == REPLACED) ++p->ref.hi;
        if (i == DISABLED) page.cfg.crime_report_hit_and_run = 0;
        wanted(2, 1, 715);
        tick(i == EXPIRED ? LAW_BIND_WAIT_MS : 100U);
        int accepted = i == WAIT_CASE || i == WAIT_STARS;
        assert(raises == 1 + accepted && entities[2].stars == (accepted ? 3 : 1));
        assert(!peo_law_witnessed_now(p) && reports == 1 && dispatches[2] == 1);
        if (accepted) {
            assert(peo_law_case_owned(p->ref, 715) && !find_case(p->ref)->pending_impact);
            wanted(2, 3, 715);
            tick(100);
            assert(raises == 2 && reports == 1 && dispatches[2] == 1);
        }
    }
    puts("PASS officer and parked patrol collision, driver approach, stop, stale damage, role filters and escalation");
}

static void test_traffic_cases(void) {
    test_patrol_impacts();
    PeoPedSnap *p = traffic_fixture();
    PeoEntityRef vehicle;
    assert(crime_traffic_driver(p, &vehicle) && peo_ref_equal(vehicle, car));
    seated = entities[4].p->ref;
    assert(!crime_traffic_driver(p, &vehicle));
    seated = p->ref;
    ++entities[2].vehicle.hi;
    assert(!crime_traffic_driver(p, &vehicle));
    entities[2].vehicle = car;
    replaced_ptr = 1;
    assert(!crime_traffic_driver(p, &vehicle));

    p = traffic_fixture();
    tick(0);
    assert(!mod_npc_crime_participant(p->ref)); /* an uninjured near miss is not a case */
    entities[3].damaged_by = (int)car.lo;
    tick(100);
    assert(!reports);
    assert(mod_npc_crime_participant(p->ref));
    assert(mod_npc_crime_participant(entities[3].p->ref));
    assert(mod_npc_crime_participant(entities[4].p->ref));
    assert(!mod_npc_crime_participant((PeoEntityRef){p->ref.lo, p->ref.hi + 1}));
    p->pos.y += 18.f;
    tick(4000);
    assert(reports == 1 && crime == PEO_CRIME_HIT_AND_RUN && dispatches[2] == 1 && entities[2].stars == 2);
    assert(entities[2].initial_report_mode == REPORT_SEARCH);
    tick(4000);
    assert(reports == 1 && entities[3].damaged_by == (int)car.lo);
    assert(!mod_npc_crime_participant(entities[4].p->ref));

    p = traffic_fixture();
    mod_npc_crime_note_attack(&frame, p, 0, entities[3].p->ref);
    assert(mod_npc_crime_participant(p->ref) && mod_npc_crime_participant(entities[3].p->ref));
    assert(!mod_npc_crime_participant((PeoEntityRef){0}));
    mod_npc_crime_shutdown(&frame);
    assert(!mod_npc_crime_participant(p->ref));

    p = traffic_fixture();
    entities[3].p->is_cop = 1;
    page.cfg.crime_fallback_report = 0;
    tick(0);
    entities[3].damaged_by = (int)car.lo;
    entities[3].ragdoll = 1;
    entities[3].occluded = 2;
    car_speed = 0.f;
    tick(100);
    assert(reports == 1 && crime == PEO_CRIME_HIT_AND_RUN_COP && entities[2].stars == 3);
    assert(entities[2].initial_report_mode == REPORT_SPOTTED);
    assert(peo_law_witnessed_now(p) && find_case(p->ref)->last_seen_pos.y == 16.f);
    p->pos.y += 15.f;
    tick(100);
    assert(reports == 1 && !peo_law_witnessed_now(p) && find_case(p->ref)->last_seen_pos.y == 16.f);

    /* The six-second departure deadline does not shorten the witness window. */
    for (int left = 0; left <= 1; ++left) {
        p = traffic_fixture();
        tick(0);
        entities[3].damaged_by = (int)car.lo;
        entities[3].ragdoll = entities[4].fleeing = 1;
        tick(100);
        if (left) p->pos.y += 16.f;
        tick(1000);
        entities[4].fleeing = 0;
        tick(3000);
        assert(!reports);
        if (!left) p->pos.y += 16.f;
        tick(3900);
        assert(!reports);
        tick(100);
        assert(reports == left && dispatches[2] == left);
    }

    enum { STALE, GAP, PASSENGER, NEW_DRIVER, NEW_CAR, NEW_VICTIM, IN_CAR,
           DISTANT, WRONG_SOURCE, STOPPED, STAYED, SWITCHED, SUSPEND, DISABLED, CASES };
    for (int i = 0; i < CASES; ++i) {
        p = traffic_fixture();
        if (i == STALE) entities[3].damaged_by = (int)car.lo;
        if (i == DISABLED) page.cfg.crime_report_hit_and_run = 0;
        if (i == PASSENGER) seated = entities[4].p->ref;
        tick(0);
        switch (i) {
            case NEW_DRIVER: ++p->ref.hi; seated = p->ref; break;
            case NEW_CAR: ++car.hi; entities[2].vehicle = car; break;
            case NEW_VICTIM: ++entities[3].p->ref.hi; break;
            case IN_CAR: entities[3].p->in_vehicle = 1; entities[3].vehicle = car; break;
            case DISTANT: entities[3].p->pos.y += 50.f; break;
            case STOPPED: car_speed = 0.f; break;
            case SUSPEND:
                frame.mission_suspended = 1;
                tick(100);
                frame.mission_suspended = 0;
                break;
        }
        entities[3].damaged_by = i == WRONG_SOURCE ? 2 : (int)car.lo;
        tick(i == GAP ? 1000 : 100);
        car_speed = 3.f;
        if (i == SWITCHED) seated = entities[4].p->ref;
        if (i != STAYED) p->pos.y += 18.f;
        tick(4000);
        tick(3000);
        assert(!reports && !dispatches[2]);
        if (i == NEW_CAR) --car.hi;
    }
    puts("PASS witnessed hit and run, fresh damage, same driver, same car, departure and reset");
}
