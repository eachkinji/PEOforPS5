/* A chase can begin after the order has already entered foot combat. */
static void rejoin_mobile_target(float x) {
    sim.moving_target = 1;
    sim.target_car = TARGET_CAR;
    sim.target_speed = 14.f;
    sim.occupant[TARGET_CAR][0] = REF(TARGET);
    sim.target_x = x;
}

static void check_rejoin_chase(void) {
    start_combat(0);
    int32_t id = mod_gang_hit_order_id();
    rejoin_mobile_target(16.f);
    tick(300);
    assert(!sim.boarded[FIRST] && !sim.boarded[SECOND] && !sim.chase_orders);
    sim.target_x = 96.f;
    sim.target_speed = 0.f;
    tick(300);
    assert(!sim.boarded[FIRST] && !sim.boarded[SECOND] && !sim.chase_orders);
    sim.target_speed = 14.f;
    tick(300);
    assert(!sim.chase_orders && g_order.stage == GANG_COMBAT);
    for (int i = FIRST; i < FIRST + 4; ++i)
        assert(sim.boarded[i] == 1 && sim.leave_orders[i] == 1 && !sim.attacking[i]);
    /* The seat table updates first. Driver readback is still missing for bike 1. */
    sim.unconfirmed_vehicle = FIRST;
    tick(300);
    assert(g_order.stage == GANG_DRIVING && sim.chase_orders == 1);
    assert(g_order.vehs[0].rejoin_state == REJOIN_BOARDING && g_order.vehs[1].chasing);
    uint32_t started = g_order.vehs[1].last_drive_ms;
    sim.unconfirmed_vehicle = 0;
    tick(300);
    assert(sim.chase_orders == 2 && sim.chase_target == TARGET && !g_order.rejoin_mask);
    assert(g_order.vehs[1].last_drive_ms == started && sim.resumed_halts >= 2);
    assert(mod_gang_hit_order_id() == id && mod_gang_hit_current_wave() == 1 && sim.spawned == 2);
    for (int i = 0; i < 4; ++i) {
        const GangMember *m = &g_order.members[i];
        const GangVehicle *v = &g_order.vehs[m->veh_idx];
        assert(v->chasing && !v->braking && !v->dismount_ordered && !m->dismounted);
        assert(m->exit_task == EXIT_FREE && peo_ref_equal(peo_veh_ped_in_seat(v->ref, m->seat), m->ref));
    }
    tick(300);
    for (int i = FIRST; i < FIRST + 4; ++i) assert(sim.boarded[i] == 1 && sim.leave_orders[i] == 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A brief switch between cars must not launch a chase at a pedestrian,
     * cancel the boarding animation or lock out the replacement car. */
    start_combat(0);
    sim.far_car = CAR1;
    sim.distance = 38.f;
    rejoin_mobile_target(128.f);
    tick(300);
    assert(sim.return_orders[FIRST] == 1 && !sim.boarded[FIRST] && sim.boarded[SECOND] == 1);
    sim.far_car = 0;
    sim.occupant[TARGET_CAR][0] = (PeoEntityRef){0};
    sim.moving_target = 0;
    tick(100);
    assert(!sim.chase_orders && !sim.boarded[FIRST] && sim.leave_orders[SECOND] == 1);
    sim.target_car = TARGET_CAR_B;
    sim.occupant[TARGET_CAR_B][0] = REF(TARGET);
    sim.moving_target = 1;
    tick(300);
    tick(300);
    assert(sim.chase_orders == 2 && sim.boarded[FIRST] == 1 && sim.boarded[SECOND] == 1);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A non-crew passenger prevents use of that bike. Losing the other
     * original driver before boarding permits the surviving rider to drive. */
    start_combat(0);
    sim.occupant[CAR1][1] = REF(PLAYER);
    sim.dead[SECOND] = 1;
    rejoin_mobile_target(95.f);
    tick(300);
    tick(300);
    assert(!sim.boarded[FIRST] && !sim.boarded[FIRST+2] && !sim.boarded[SECOND]);
    assert(sim.occupant[CAR1][1].lo == PLAYER && !sim.occupant[CAR1][0].lo);
    assert(sim.chase_orders == 1 && sim.occupant[CAR2][0].lo == FIRST+3 && sim.boarded[FIRST+3] == 1);
    assert(g_order.casualties == 1 && !sim.registered[SECOND]);
    mod_gang_hit_cancel_all(&frame);
    assert(sim.occupant[CAR1][1].lo == PLAYER);
    check_clear();

    /* Seat takeover during the animation and an unavailable second car
     * return everyone to foot pursuit without repeatedly trying to board. */
    start_combat(0);
    sim.dead[CAR2] = 1;
    sim.missed_ride = FIRST + 2;
    rejoin_mobile_target(95.f);
    tick(300);
    assert(sim.boarded[FIRST] && sim.boarded[FIRST+2] && !sim.boarded[SECOND]);
    sim.occupant[CAR1][1] = REF(BYSTANDER);
    tick(300);
    assert(sim.leave_orders[FIRST] == 2 && sim.occupant[CAR1][1].lo == BYSTANDER);
    assert(g_order.stage == GANG_COMBAT && !sim.chase_orders);
    sim.occupant[CAR1][1] = (PeoEntityRef){0};
    for (int i = 0; i < 6; ++i) tick(2500);
    assert(sim.boarded[FIRST] == 1 && sim.leave_orders[FIRST] == 2 && !sim.chase_orders);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    start_combat(0);
    sim.refuse_enter = 1;
    rejoin_mobile_target(90.f);
    tick(300);
    for (int i = 0; i < 15; ++i) tick(1000);
    assert(g_order.stage == GANG_COMBAT && !sim.chase_orders);
    for (int i = FIRST; i < FIRST + 4; ++i)
        assert(sim.boarded[i] == 1 && sim.leave_orders[i] == 1 && sim.approaches[i]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* If the target exits before confirmation the order stays on foot. */
    start_combat(0);
    rejoin_mobile_target(90.f);
    tick(300);
    sim.occupant[TARGET_CAR][0] = (PeoEntityRef){0};
    sim.moving_target = 0;
    sim.target_x = 0.f;
    tick(300);
    tick(300);
    assert(!sim.chase_orders && g_order.stage == GANG_COMBAT);
    for (int i = FIRST; i < FIRST + 4; ++i)
        assert(sim.boarded[i] == 1 && sim.leave_orders[i] == 2 && !peo_ped_is_in_any_vehicle(REF(i)));
    rejoin_mobile_target(120.f);
    tick(300);
    assert(!sim.chase_orders && sim.boarded[FIRST] == 1);
    tick(6000);
    tick(300);
    assert(sim.chase_orders == 2 && sim.boarded[FIRST] == 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* A verified police attack still belongs to team combat and support. */
    start_combat(1);
    sim.ground_shooter = COP;
    sim.visible = 1;
    sim.attacking[COP] = FIRST;
    rejoin_mobile_target(90.f);
    tick(300);
    assert(g_order.stage == GANG_WAIT_REINFORCE && g_order.evac[0].requested);
    for (int i = FIRST; i < FIRST + 4; ++i) assert(!sim.boarded[i]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* The first subject escapes while a different photographed target is
     * still next to the crew. Do not cancel the close-range assignments. */
    photo_order(2, 4, 0);
    spawn_crew(4);
    sim.distance = 8.f;
    tick(100);
    tick(100);
    assert(g_order.stage == GANG_COMBAT);
    sim.far_car = PHOTO_B;
    sim.distance = 65.f;
    rejoin_mobile_target(155.f);
    tick(300);
    for (int i = FIRST; i < FIRST + 4; ++i) assert(!sim.boarded[i]);
    sim.dead[PHOTO_B] = 1;
    tick(300);
    tick(300);
    assert(sim.chase_orders == 2 && sim.chase_target == TARGET);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS returning to original vehicles, staggered readbacks, driver loss, occupied seats, boarding timeout, target exit and nearby photo subjects");
}
