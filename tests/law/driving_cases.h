/* Simulate only scene outputs. The witness, report, LAW and dispatch code is real. */
void mod_callouts_impact(const PeoFrameCtx *ctx,PeoEntityRef driver,PeoEntityRef vehicle) {}
int mod_callouts_observation(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    return entity(ref)->observed_action;
}
uint32_t mod_callouts_plate_crime(const PeoFrameCtx *ctx, const PeoPedSnap *p, int *stars) {
    ++entity(p->ref)->plate_checks;
    *stars = 1;
    return entity(p->ref)->stolen ? PEO_CRIME_THEFT_VEHICLE : 0;
}

static PeoPedSnap *driving_scene(int id) {
    reset();
    PeoPedSnap *p = entities[2].p;
    p->pos.y = 16.f;
    p->in_vehicle = 1;
    entities[2].vehicle = car;
    seated = p->ref;
    simulated_callout = (PeoCalloutInfo){.serial=123, .id=id, .stage=2, .target=p->ref,
                                         .slot=p->slot, .vehicle=car};
    page.cfg.crime_fallback_ms = 500;
    return p;
}

static void test_driving_cases(void) {
    const int ids[] = {CO_WRONGWAY, CO_RECKLESS, CO_RACING};
    for (unsigned i=0; i<sizeof(ids)/sizeof(ids[0]); ++i) {
        int id = ids[i];
        PeoPedSnap *p = driving_scene(id);
        page.cfg.crime_fallback_report = 0;
        add(3, 1.f, 1);
        tick(0);
        assert(!reports && !pending_count); /* A template alone proves nothing. */
        entities[2].observed_action = id;
        tick(100);
        assert(reports == 1 && entities[2].stars == 1 && crime == PEO_CRIME_DANGEROUS_DRIVING);
        assert(peo_law_witnessed_now(p) && entities[2].initial_report_mode == REPORT_SPOTTED &&
               find_case(p->ref)->arrest_request);
        tick(500);
        assert(reports == 1 && dispatches[2] == 1 && !tasks && !drives);
    }
    driving_scene(CO_RACING);
    entities[2].observed_action = CO_RACING;
    add(3, 19.f, 0)->in_vehicle = 1;
    entities[3].observed_action = CO_RACING;
    tick(0);
    tick(500);
    assert(!reports && !mod_npc_crime_pending()); /* No mutually self-reporting racers. */

    PeoPedSnap *p = driving_scene(CO_RECKLESS);
    page.cfg.crime_report_melee = page.cfg.crime_report_hit_and_run = 0;
    entities[2].observed_action = CO_RECKLESS;
    add(3, 15.f, 0);
    tick(0);
    assert(!reports && mod_npc_crime_pending());
    p->pos.y = 39.f;
    entities[2].observed_action = 0;
    tick(500);
    assert(reports == 1 && dispatches[2] == 1 && entities[2].initial_report_mode == REPORT_SEARCH);
    assert(find_case(p->ref)->arrest_request && find_case(p->ref)->last_seen_pos.y == 16.f);

    driving_scene(CO_WRONGWAY);
    frame.player_on_duty = 1;
    entities[2].observed_action = CO_WRONGWAY;
    entities[2].on_screen = 1;
    entities[1].occluded = 2;
    tick(0);
    assert(!reports);
    entities[1].occluded = 0;
    tick(100);
    assert(reports == 1 && dispatches[2] == 1 && entities[2].initial_report_mode == REPORT_SPOTTED);

    int unproven[] = {CO_DEALING, CO_BAG_SNATCH, CO_SUSPENDED, CO_EXPIRED, CO_DUI, CO_HITRUN,
                      CO_DRIVEOFF, CO_FUGITIVE, CO_TRAFFIC};
    for (unsigned i=0; i<sizeof(unproven)/sizeof(unproven[0]); ++i) {
        driving_scene(unproven[i]);
        add(3, 1.f, 1);
        entities[2].observed_action = unproven[i];
        tick(0);
        assert(!reports && !pending_count && !entities[2].plate_checks);
    }

    enum { NO_OFFICER, OFF_DUTY, FAR, CAR_FAR, BEHIND, NO_DRIVER_LOS, NO_CAR_LOS, SPLIT_SIGHT, PASSENGER,
           WRONG_VEHICLE, STALE_DRIVER, INACTIVE, DISABLED, NO_MATCH, MATCH };
    for (int i=NO_OFFICER; i<=MATCH; ++i) {
        driving_scene(CO_STOLEN);
        frame.player_on_duty = i != OFF_DUTY;
        entities[2].on_screen = 1;
        entities[2].stolen = i != NO_MATCH;
        PeoPedSnap *cop = add(3, 1.f, i > OFF_DUTY);
        if (i == FAR) cop->pos.y = -20.f;
        if (i == CAR_FAR) traffic_car_y = 40.f;
        if (i == BEHIND) cop->pos.y = 28.f;
        if (i == NO_DRIVER_LOS) entities[3].occluded = 2;
        if (i == NO_CAR_LOS) entities[3].occluded = car.lo;
        if (i == SPLIT_SIGHT) {
            add(4, 2.f, 1);
            entities[3].occluded = 2;
            entities[4].occluded = car.lo;
        }
        if (i == PASSENGER) seated = cop->ref;
        if (i == WRONG_VEHICLE) ++simulated_callout.vehicle.hi;
        if (i == STALE_DRIVER) ++simulated_callout.slot;
        if (i == INACTIVE) simulated_callout.stage = 1;
        if (i == DISABLED) page.cfg.ai_fix_cop_direct_witness = 0;
        tick(0);
        assert(entities[2].plate_checks == (i >= NO_MATCH));
        assert(reports == (i == MATCH) && dispatches[2] == reports);
        if (i == MATCH) assert(crime == PEO_CRIME_THEFT_VEHICLE && entities[2].initial_report_mode == REPORT_SPOTTED);
    }
    driving_scene(CO_RACING);
    entities[2].observed_action = CO_RACING;
    entities[2].shooting = 1;
    add(3, 1.f, 1);
    tick(0);
    assert(reports == 1 && dispatches[2] == 1 && crime != PEO_CRIME_DANGEROUS_DRIVING);
    puts("PASS observed driving, original witnesses, police-only plate checks and native attack priority");
}
