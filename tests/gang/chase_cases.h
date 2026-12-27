static void start_mobile_order(void) {
    start_order(PEO_GANG_TEAM_LIGHT, 0, 2, 0);
    sim.first_ok = sim.moving_target = 1;
    sim.target_speed = 15.f;
    sim.target_car = TARGET_CAR;
    sim.occupant[TARGET_CAR][0] = REF(TARGET);
    sim.can_see_target = 0;
    spawn_crew(2);
    assert(g_order.stage == GANG_DRIVING && sim.chase_orders == 1);
}

static void check_mobile_order(void) {
    /* Being close behind a moving vehicle is not a reason to dismount. */
    start_mobile_order();
    int32_t order = mod_gang_hit_order_id();
    sim.speeding = 1;
    sim.distance = 12.3f;
    tick(250);
    sim.target_x = 310.f;
    sim.distance = 320.f;
    tick(93000);
    assert(g_order.stage == GANG_DRIVING && !sim.halts && !sim.leave_orders[FIRST]);
    assert(mod_gang_hit_order_id() == order && sim.chase_orders == 1 && !sim.drivers);
    sim.target_speed = 0;
    tick(100);
    tick(2900);
    assert(!sim.halts && !sim.leave_orders[FIRST]);
    tick(101);
    assert(sim.halts == 1 && g_order.vehs[0].braking);
    sim.target_speed = 8.f;
    tick(100);
    assert(sim.resumed_halts == 1 && !g_order.vehs[0].braking && sim.chase_orders == 2);
    assert(!sim.leave_orders[FIRST] && !sim.leave_orders[SECOND]);
    sim.speeding = 0;
    sim.moving_target = 0;
    sim.occupant[TARGET_CAR][0] = (PeoEntityRef){0};
    sim.can_see_target = 1;
    tick(100);
    assert(!sim.leave_orders[FIRST]);
    tick(500); tick(100);
    assert(g_order.stage == GANG_COMBAT && sim.attacking[FIRST] == TARGET && sim.attacking[SECOND] == TARGET);
    sim.dead[TARGET] = 1;
    tick(100);
    assert(mod_gang_hit_order_phase() == PEO_GANG_PHASE_DONE && !mod_gang_hit_order_id());
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    start_mobile_order();
    sim.distance = 11.f;
    sim.target_speed = 0.f;
    tick(100);
    for (int n = 0; n < 8; ++n) {
        sim.target_x += 2.f;
        tick(500);
    }
    assert(!sim.leave_orders[FIRST] && !sim.halts);
    tick(3100); tick(100);
    assert(g_order.stage == GANG_COMBAT && sim.leave_orders[FIRST] == 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    start_mobile_order();
    sim.occupant[TARGET_CAR][0] = REF(BYSTANDER);
    sim.target_car = TARGET_CAR_B;
    sim.occupant[TARGET_CAR_B][0] = REF(OTHER_COP);
    sim.occupant[TARGET_CAR_B][1] = REF(TARGET);
    tick(50);
    assert(sim.chase_orders == 2 && sim.chase_target == TARGET && !sim.leave_orders[SECOND]);
    sim.deleted[TARGET] = 1;
    tick(100); tick(4800);
    assert(g_order.awaiting_target && mod_gang_hit_order_id() && sim.chase_orders == 2 && !sim.attacks);
    sim.deleted[TARGET] = 0;
    tick(100);
    assert(!g_order.awaiting_target && sim.chase_orders == 3 && sim.chase_target == TARGET);
    sim.deleted[TARGET] = 1;
    tick(100);
    sim.deleted[TARGET] = 0;
    sim.recycled = TARGET;
    tick(50);
    assert(!mod_gang_hit_is_active() && mod_gang_hit_order_phase() != PEO_GANG_PHASE_DONE);
    check_clear();

    start_mobile_order();
    sim.deleted[TARGET] = 1;
    tick(250); tick(CHASE_GAP_MS);
    assert(!mod_gang_hit_order_id() && mod_gang_hit_order_phase() != PEO_GANG_PHASE_DONE);
    check_clear();

    start_mobile_order();
    sim.deleted[TARGET] = 1;
    tick(100);
    sim.deleted[TARGET] = 0;
    tick(CHASE_GAP_MS);
    assert(!mod_gang_hit_order_id() && mod_gang_hit_order_phase() != PEO_GANG_PHASE_DONE);
    check_clear();

    start_mobile_order();
    sim.dead[FIRST] = 1;
    sim.speeding = 1;
    sim.distance = 130.f;
    tick(3000);
    assert(!sim.leave_orders[SECOND]);
    sim.occupant[CAR1][0] = (PeoEntityRef){0};
    sim.speeding = 0;
    tick(300); tick(2400);
    assert(!sim.leave_orders[SECOND]);
    tick(300); tick(300);
    assert(sim.leave_orders[SECOND] == 1 && g_order.stage == GANG_COMBAT);
    tick(300); tick(300);
    assert(g_order.stage == GANG_DRIVING && sim.occupant[CAR1][0].lo == SECOND && sim.chase_orders == 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A stalled native chase temporarily routes towards the target's road. */
    start_mobile_order();
    sim.stalled = 1;
    sim.distance = 95.f;
    tick(250);
    sim.target_x = 7.f;
    tick(2400);
    sim.target_x = 13.f;
    tick(400);
    assert(sim.drivers == 1 && sim.drive_dest > sim.target_x && sim.drive_style == GANG_DRIVE_BYPASS);
    assert(g_order.vehs[0].intercepting);
    sim.stalled = 0;
    tick(2250);
    assert(sim.chase_orders == 2 && !g_order.vehs[0].intercepting && !sim.leave_orders[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS moving car, red light, abort braking, exit, car swap, gap, recycled slot and bypass");
}
