/* Ground drive-by checks use a real dispatched wave and a separate target
 * car. Vehicle membership alone does not confirm a seat, or actual shots. */
static void spawn_passenger_chase(int members) {
    sim.first_ok = sim.moving_target = sim.speeding = 1;
    sim.target_car = TARGET_CAR;
    sim.target_speed = 12.f;
    sim.occupant[TARGET_CAR][0] = REF(TARGET);
    sim.distance = 22.f;
    spawn_crew(members);
    int cars = g_order.want_vehicles;
    assert(sim.chase_target == TARGET && sim.chase_orders == cars);
    assert(sim.occupant[CAR1][0].lo == FIRST && sim.occupant[CAR1][1].lo == (unsigned)(FIRST + cars));
}

static void check_passenger_cooldown(void) {
    /* Brief occlusion must not cause repeated weapon selection
     * or duplicate TASK_DRIVE_BY requests for either passenger. */
    start_faction_order(PEO_GANG_TEAM_FACTION, 2, 3, 0, PEO_FACTION_SAN4SAN, 0, 0);
    sim.seats = 4;
    spawn_passenger_chase(3);
    sim.holstered[SECOND] = 1;
    tick(250);
    assert(sim.passenger_orders[SECOND] == 1 && sim.passenger_orders[FIRST + 2] == 1);
    assert(sim.selected[SECOND] == 1 && !sim.selected[FIRST + 2]);
    for (int i = 0; i < 4; ++i) {
        sim.can_see_target = 0;
        tick(250);
        assert(!peo_ref_valid(g_order.members[1].passenger_target));
        assert(!peo_ref_valid(g_order.members[2].passenger_target));
        sim.can_see_target = 1;
        tick(250);
        assert(sim.passenger_orders[SECOND] == 1 && sim.passenger_orders[FIRST + 2] == 1);
        assert(sim.ground_clear[SECOND] == 1 && sim.ground_clear[FIRST + 2] == 1);
    }
    tick(500);
    assert(sim.passenger_orders[SECOND] == 2 && sim.passenger_orders[FIRST + 2] == 2);
    sim.ground_shooter = SECOND;
    tick(2250);
    sim.ground_shooter = 0;
    sim.unconfirmed_vehicle = SECOND;
    tick(250);
    assert(!peo_ref_valid(g_order.members[1].passenger_target) && sim.ground_clear[SECOND] == 2);
    assert(sim.passenger_orders[FIRST + 2] == 3 && !sim.ground_clear[FIRST]);
    sim.unconfirmed_vehicle = 0;
    tick(250);
    assert(sim.passenger_orders[SECOND] == 2);
    tick(2000);
    assert(sim.passenger_orders[SECOND] == 3);
    assert(sim.selected[SECOND] == 1 && !sim.selected[FIRST + 2]);
    int before = sim.ground_clear[SECOND];
    finish_order("test_release", 0, NULL);
    assert(sim.ground_clear[SECOND] == before + 1);
    check_clear();

    /* A former gunner who stepped out or took a new car no longer owns a drive-by task. */
    start_order(PEO_GANG_TEAM_LIGHT, 0, 2, 0);
    spawn_passenger_chase(2);
    tick(250);
    assert(sim.passenger_orders[SECOND] == 1);
    sim.occupant[CAR1][1] = (PeoEntityRef){0};
    finish_order("release_on_foot", 0, NULL);
    assert(!sim.ground_clear[SECOND] && sim.handed_off[SECOND] == 1);
    check_clear();

    /* A shot at time zero is still a valid cooldown anchor. */
    prepare_order(PEO_GANG_TEAM_LIGHT, 0, 2, 0, 0, 2, 0);
    frame.now_ms = UINT32_MAX - 20U - 2U * 550U - 500U + 1U;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    spawn_passenger_chase(2);
    tick(250);
    assert(sim.passenger_orders[SECOND] == 1);
    sim.ground_shooter = SECOND;
    tick(250);
    assert(!frame.now_ms && g_order.members[1].passenger_observed);
    sim.ground_shooter = 0;
    sim.target_car = TARGET_CAR_B;
    sim.occupant[TARGET_CAR][0] = REF(BYSTANDER);
    sim.occupant[TARGET_CAR_B][0] = REF(TARGET);
    tick(250);
    tick(250);
    assert(sim.passenger_orders[SECOND] == 1 && sim.ground_clear[SECOND] == 1);
    tick(2000);
    assert(sim.passenger_orders[SECOND] == 2 && sim.passenger_target[SECOND] == TARGET);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS passenger LOS, seat jitter, retry clock rollover, car swap and single stop");
}

static void check_passenger_chase(void) {
    check_passenger_cooldown();
    start_order(PEO_GANG_TEAM_LIGHT, 0, 2, 0);
    sim.can_see_target = 0;
    spawn_passenger_chase(2);
    GangMember *gunner = &g_order.members[1];
    uint32_t boarded = gunner->last_cmd_ms;
    tick(250);
    sim.can_see_target = 1;
    sim.distance = 65.f;
    tick(250);
    sim.distance = 22.f;
    sim.unconfirmed_vehicle = SECOND;
    tick(250);
    sim.unconfirmed_vehicle = 0;
    sim.occupant[TARGET_CAR][0] = REF(BYSTANDER);
    tick(250);
    assert(!sim.passenger_orders[SECOND]);
    /* Target is now a passenger. The unrelated driver must never be targeted. */
    sim.occupant[TARGET_CAR][1] = REF(TARGET);
    sim.holstered[SECOND] = 1;
    tick(250);
    assert(sim.passenger_orders[SECOND] == 1 && sim.passenger_target[SECOND] == TARGET);
    assert(sim.selected[SECOND] && !sim.holstered[SECOND] && !gunner->passenger_observed);
    assert(!sim.passenger_orders[FIRST] && !sim.ground_clear[FIRST] && !sim.selected[FIRST]);
    assert(gunner->last_cmd_ms == boarded && !gunner->gear_checks && !gunner->assignment);
    sim.ground_shooter = SECOND;
    tick(2750);
    assert(gunner->passenger_observed && sim.passenger_orders[SECOND] == 1);
    sim.ground_shooter = 0;
    tick(2200);
    assert(sim.passenger_orders[SECOND] == 1);
    tick(300);
    assert(sim.passenger_orders[SECOND] == 2 && sim.give_count[SECOND] == 1);
    sim.can_see_target = 0;
    tick(250);
    tick(250);
    assert(sim.ground_clear[SECOND] == 1 && !peo_ref_valid(gunner->passenger_target));
    assert(!sim.ground_clear[FIRST] && !sim.attacks && !sim.halts && !sim.leave_orders[SECOND]);

    /* Interrupt live fire when a protagonist or protected actor boards. */
    sim.can_see_target = 1;
    const int blocked[] = {PLAYER, PHOTO_D, COP};
    for (int i = 0; i < 3; ++i) {
        sim.occupant[TARGET_CAR][0] = REF(BYSTANDER);
        tick(i ? 2250 : 2000);
        assert(peo_ref_valid(gunner->passenger_target));
        sim.occupant[TARGET_CAR][0] = REF(blocked[i]);
        if (i == 1) frame.partner_ref = REF(PHOTO_D);
        tick(250);
        assert(!peo_ref_valid(gunner->passenger_target) && sim.ground_clear[SECOND] == i + 2);
        frame.partner_ref = (PeoEntityRef){0};
    }
    sim.occupant[TARGET_CAR][0] = REF(BYSTANDER);
    /* A different occupant in custody only suspends fire at this vehicle. */
    sim.custody = BYSTANDER;
    tick(250);
    assert(!peo_ref_valid(gunner->passenger_target));
    sim.custody = 0;
    tick(2000);
    assert(peo_ref_valid(gunner->passenger_target));
    sim.weapon[SECOND] = 0;
    tick(250);
    assert(!peo_ref_valid(gunner->passenger_target) && sim.give_count[SECOND] == 1);
    sim.weapon[SECOND] = sim.first_attempt[SECOND];
    tick(2250);
    assert(peo_ref_valid(gunner->passenger_target));
    int clears = sim.ground_clear[SECOND];
    sim.occupant[CAR1][0] = REF(SECOND);
    sim.occupant[CAR1][1] = REF(FIRST);
    passenger_chase(&frame);
    assert(!peo_ref_valid(gunner->passenger_target) && sim.ground_clear[SECOND] == clears);
    assert(!sim.passenger_orders[FIRST] && !sim.ground_clear[FIRST]);
    sim.occupant[CAR1][0] = REF(FIRST);
    sim.occupant[CAR1][1] = REF(SECOND);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Custody of the selected person ends the order and releases only the gunner's fire task. */
    start_order(PEO_GANG_TEAM_LIGHT, 0, 2, 0);
    spawn_passenger_chase(2);
    tick(250);
    assert(sim.passenger_orders[SECOND] == 1);
    sim.custody = TARGET;
    tick(1);
    assert(sim.ground_clear[SECOND] == 1 && !sim.ground_clear[FIRST] && !sim.ground_clear[TARGET]);
    assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_IDLE && strstr(sim.hud[1], "未完成"));
    check_clear();

    /* A missing sidearm never upgrades a melee or launcher order. */
    const int excluded[] = {PEO_GANG_TEAM_STREET, PEO_GANG_TEAM_HEAVY};
    for (int i = 0; i < 2; ++i) {
        start_order(excluded[i], 0, 2, 0);
        spawn_passenger_chase(2);
        tick(250);
        tick(3000);
        assert(!sim.passenger_orders[FIRST] && !sim.passenger_orders[SECOND]);
        assert(sim.give_count[SECOND] == 1 && !sim.selected[SECOND] && !sim.attacks);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* Two bikes. Handing off the first passenger to police must not clear
     * their task, or stop the other bike's confirmed passenger. */
    start_order(PEO_GANG_TEAM_LIGHT, 0, 4, 0);
    spawn_passenger_chase(4);
    tick(250);
    assert(!sim.passenger_orders[FIRST] && !sim.passenger_orders[SECOND]);
    assert(sim.passenger_orders[FIRST + 2] == 1 && sim.passenger_orders[FIRST + 3] == 1);
    sim.custody = FIRST + 2;
    tick(250);
    assert(!sim.registered[FIRST + 2] && !sim.ground_clear[FIRST + 2]);
    assert(!sim.handed_off[FIRST + 2]);
    assert(peo_ref_valid(g_order.members[3].passenger_target));
    sim.occupant[CAR2][0] = REF(PLAYER);
    tick(250);
    assert(!peo_ref_valid(g_order.members[3].passenger_target));
    assert(sim.ground_clear[FIRST + 3] == 1 && !sim.ground_clear[PLAYER]);
    sim.occupant[CAR2][0] = REF(SECOND);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A fallen teammate occupying a rear seat leaves the other gunner active. */
    start_faction_order(PEO_GANG_TEAM_LIGHT, 0, 3, 0, PEO_FACTION_SAN4SAN, 0, 0);
    sim.seats = 4;
    spawn_passenger_chase(3);
    tick(250);
    assert(sim.passenger_orders[SECOND] && sim.passenger_orders[FIRST + 2]);
    sim.dead[FIRST + 2] = 1;
    tick(250);
    assert(peo_ref_valid(gunner->passenger_target) && !sim.ground_clear[SECOND]);
    assert(!peo_ref_valid(g_order.members[2].passenger_target));
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    photo_order(2, 2, 0);
    spawn_passenger_chase(2);
    tick(250);
    assert(sim.passenger_target[SECOND] == TARGET);
    sim.dead[TARGET] = 1;
    sim.target_car = TARGET_CAR_B;
    sim.occupant[TARGET_CAR_B][0] = REF(PHOTO_B);
    tick(50);
    assert(!peo_ref_valid(gunner->passenger_target) && sim.ground_clear[SECOND] == 1);
    tick(250);
    assert(sim.chase_target == PHOTO_B && sim.passenger_orders[SECOND] == 1);
    tick(2200);
    assert(sim.chase_target == PHOTO_B && sim.passenger_target[SECOND] == PHOTO_B);
    assert(sim.passenger_orders[SECOND] == 2 && !sim.passenger_orders[FIRST]);
    sim.dead[PHOTO_B] = 1;
    tick(50);
    assert(!mod_gang_hit_order_id() && !peo_ref_valid(gunner->passenger_target));
    assert(sim.ground_clear[SECOND] >= 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Exercise the dispatcher boundaries directly without letting the
     * boarding or kidnap state machines change the test fixture. */
    start_order(PEO_GANG_TEAM_LIGHT, 0, 2, 0);
    spawn_passenger_chase(2);
    tick(250);
    assert(peo_ref_valid(gunner->passenger_target));
    g_order.kidnap_mode = 1;
    passenger_chase(&frame);
    assert(!peo_ref_valid(gunner->passenger_target));
    g_order.kidnap_mode = 0;
    g_order.exiting = 1;
    passenger_chase(&frame);
    g_order.exiting = 0;
    g_order.vehs[0].dismount_ordered = 1;
    passenger_chase(&frame);
    g_order.vehs[0].dismount_ordered = 0;
    g_order.chase.mobile = 0;
    passenger_chase(&frame);
    g_order.chase.mobile = 1;
    sim.recycled = TARGET;
    passenger_chase(&frame);
    sim.recycled = 0;
    assert(sim.passenger_orders[SECOND] == 1);
    passenger_chase(&frame);
    assert(sim.passenger_orders[SECOND] == 1);
    tick(2500);
    assert(sim.passenger_orders[SECOND] == 2);
    sim.delay_exit = 1;
    assert(!step_dismount(&frame, 0, 1));
    assert(!peo_ref_valid(gunner->passenger_target) && sim.ground_clear[SECOND] == 2);
    assert(sim.leave_orders[SECOND] == 1 && !sim.ground_clear[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS moving passenger fire, verified seats and gear, protected occupants, retarget and dismount");
}
