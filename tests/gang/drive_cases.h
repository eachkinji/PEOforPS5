static void check_blocked_approach(void) {
    /* 已到路边附近，导航点在墙后。纠偏时最近道路跳到另一侧，不能因此重新计时。 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = sim.stalled = 1;
    sim.target_road_offset = 85.f;
    sim.distance = 110.f;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    spawn_crew(2);
    sim.target_road_offset = 45.f;
    tick(100); tick(2650);
    assert(sim.drivers == 2 && sim.drive_dest == 85.f && !sim.leave_orders[FIRST]);
    tick(250); tick(100);
    assert(g_order.stage == GANG_COMBAT && sim.approaches[FIRST] && !sim.attacks);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* 反复挪车，速度读数偶尔超过停车阈值，但十秒内没有更接近。 */
    start_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0);
    sim.first_ok = 1;
    sim.distance = 68.f;
    spawn_crew(2);
    for (int i = 0; i < 10; ++i) {
        sim.stalled = i & 1;
        sim.distance = 68.f + (i & 1);
        tick(1000);
        if (i < 9) assert(!sim.leave_orders[FIRST]);
    }
    tick(100);
    assert(g_order.stage == GANG_COMBAT && sim.approaches[FIRST]);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* 圈边绕行十秒先刹车，等待离车时车辆再次加速也不可补发下车。 */
    start_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0);
    sim.first_ok = sim.speeding = sim.delay_exit = 1;
    sim.distance = 29.f;
    spawn_crew(2);
    tick(9999);
    assert(!sim.halts && !sim.leave_orders[FIRST]);
    tick(1);
    assert(sim.halts == 1 && !sim.leave_orders[FIRST]);
    sim.speeding = 0;
    tick(100);
    assert(sim.leave_orders[FIRST] == 1);
    sim.speeding = 1;
    tick(3000);
    assert(sim.leave_orders[FIRST] == 1 && !sim.attacks);
    sim.speeding = sim.delay_exit = 0;
    tick(100);
    sim.speeding = 1; /* 人已离车，空车滚动不能阻止离车确认。 */
    tick(100);
    assert(g_order.stage == GANG_COMBAT && sim.leave_orders[FIRST] == 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* 远端整车被堵，保留绕道时间，不在远处下车。 */
    start_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0);
    sim.first_ok = sim.stalled = 1;
    sim.distance = 145.f;
    spawn_crew(2);
    for (int i = 0; i < 80; ++i) tick(250);
    assert(g_order.stage == GANG_DRIVING && !sim.leave_orders[FIRST]);
    assert(g_order.vehs[0].corrections >= 2 && sim.drivers <= 8);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS stable curb, creeping traffic, safe delayed exit and bounded far reroutes");
}

static void check_hold_walk_recovery(void) {
    PeoVec3 center = {0};
    /* 仍在步行范围内，制动滑行五米不能被误判为路线恢复而再次起步。 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = sim.speeding = 1;
    sim.distance = 44.f;
    assert(mod_gang_hit_start_hold(&frame, center, 0));
    spawn_crew(2);
    tick(10000);
    assert(sim.halts == 1 && !sim.leave_orders[FIRST]);
    sim.speeding = 0;
    sim.distance = 39.f;
    tick(500); tick(100);
    assert(g_order.stage == GANG_HOLD && !sim.ran[FIRST]);
    tick(100);
    assert(g_order.stage == GANG_HOLD && sim.ran[FIRST] == 1);
    assert(strstr(sim.hud[sim.hud_calls - 1], "步行"));
    mod_gang_hit_shutdown(&frame);
    check_clear();

    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 4, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = 1;
    sim.distance = 32.f;
    sim.far_car = CAR2;
    sim.interrupted = FIRST;
    assert(mod_gang_hit_start_hold(&frame, center, 0));
    spawn_crew(4);
    tick(100); tick(100);
    assert(g_order.stage == GANG_DRIVING && !sim.ran[FIRST]);
    tick(100);
    assert(g_order.stage == GANG_DRIVING && sim.ran[FIRST] == 1 && !sim.ran[SECOND]);
    assert(peo_dist(sim.foot_destination[FIRST], sim.foot_destination[FIRST + 2]) > 3.f);
    tick(2400);
    assert(sim.ran[FIRST] == 1);
    tick(100);
    PeoVec3 left = sim.foot_destination[FIRST];
    assert(sim.ran[FIRST] == 2 && fabsf(left.y) >= 4.f);
    tick(2500);
    PeoVec3 right = sim.foot_destination[FIRST];
    assert(sim.ran[FIRST] == 3 && left.y * right.y < 0.f);
    hold_walk(&g_order.members[0], 0, right, frame.now_ms);
    assert(!g_order.members[0].walk_detour && peo_dist(center, sim.foot_destination[FIRST]) < 20.f);
    sim.far_car = 0;
    tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD);
    int runs = sim.ran[FIRST];
    for (int i = 0; i < 5; ++i) {
        sim.distance -= 2.f;
        tick(1000);
    }
    assert(sim.ran[FIRST] == runs);
    tick(500);
    assert(sim.ran[FIRST] == runs + 1 && !g_order.members[0].walk_detour);
    sim.distance = 15.f;
    tick(200); tick(2500);
    assert(sim.ran[FIRST] == runs + 2 && peo_dist(center, sim.foot_destination[FIRST]) <= 20.f);
    mod_gang_hit_cancel_all(&frame);
    assert(g_order.exiting);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    /* 第二辆车还在路上时，已经下车的人沿用占点调度。司机任务和原生交火不受干扰。 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 4, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = sim.visible = 1;
    sim.distance = 32.f;
    sim.far_car = CAR2;
    assert(mod_gang_hit_start_hold(&frame, center, 0));
    spawn_crew(4);
    frame.ped_count = frame.cop_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .is_cop=1, .pos={8.f,0,0}};
    tick(100); tick(100); tick(100);
    assert(g_order.stage == GANG_DRIVING && sim.return_fire[FIRST] == 1 && !sim.ran[FIRST]);
    assert(!sim.return_fire[SECOND] && !sim.leave_orders[SECOND]);
    sim.far_car = 0;
    tick(100); tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD && sim.return_fire[FIRST] == 1 && sim.return_fire[SECOND] == 1);
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS hold split arrivals, alternating detours, return, progress and patrol recovery");
}

/* Test vehicle spacing, routing and recovery during a long approach. */
static void check_urgent_driving(void) {
    check_blocked_approach();
    check_hold_walk_recovery();
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0, PEO_FACTION_GUARDIA, 2, 0);
    g_order.want_vehicles = 2;
    PeoVec3 scene = {0};
    frame.player_pos.x = 80.f;
    assert(!commit_road_spawn(&frame, scene, (PeoVec3){125.f, 0, 0}, 0));
    frame.player_pos.x = 0;
    assert(!commit_road_spawn(&frame, scene, (PeoVec3){0, 90.f, 0}, 0));
    assert(commit_road_spawn(&frame, scene, (PeoVec3){0, 125.f, 0}, 0));
    puts("PASS both dispatch vehicles respect player and scene separation");
    /* 第二辆车吸附到了第三辆的预计落点。回退后仍然重叠，必须保留原方案。 */
    g_order.want_vehicles = 3;
    g_order.veh_spec_idx = 0;
    assert(commit_road_spawn(&frame, scene, (PeoVec3){0, 125.f, 0}, 0));
    sim.road_dest = 110.f;
    assert(!commit_road_spawn(&frame, scene, (PeoVec3){125.f, 0, 0}, -1.5707963f));
    assert(g_order.vehs[0].spawn_pos.x == 0.f && g_order.vehs[0].spawn_pos.y == 125.f);
    sim.road_dest = 125.f;
    g_order.want_vehicles = 6;
    g_order.veh_spec_idx = V_SANCHEZ;
    assert(commit_road_spawn(&frame, scene, (PeoVec3){125.f, 0, 0}, 0));
    for (int i = 0; i < 6; ++i)
        for (int j = 0; j < i; ++j)
            assert(peo_dist(g_order.vehs[i].spawn_pos, g_order.vehs[j].spawn_pos) >= 3.5f);
    static const float far[] = {124.6f, 130.3f, 163.2f, 228.0f};
    for (unsigned i = 0; i < sizeof(far) / sizeof(far[0]); ++i) {
        start_order(PEO_GANG_TEAM_FACTION, 0, 2, 0);
        sim.first_ok = 1;
        spawn_crew(2);
        assert(sim.drive_style == GANG_DRIVE_URGENT && sim.drive_speed >= 27.f);
        sim.distance = far[i];
        for (int n = 0; n < 26; ++n) tick(1000);
        assert(g_order.stage == GANG_DRIVING && g_order.vehs[0].corrections > 2);
        assert(!sim.attacks && !sim.released[CAR1] && sim.occupant[CAR1][0].lo == FIRST);
        /* The car is closing again. Do not abandon it while recovering. */
        for (int n = 1; n <= 16; ++n) {
            sim.distance = far[i] - 4.f * (float)n;
            tick(1000);
        }
        assert(!g_order.route_replaced && !sim.released[CAR1]);
        sim.distance = 11.f;
        tick(100); tick(100);
        assert(g_order.stage == GANG_COMBAT && sim.attacks == 2);
        mod_gang_hit_cancel_all(&frame);
        check_clear();
    }

    /* A jam halfway there. Drive to the alternate node, but stay in the
     * car there and resume the original destination rather than unloading. */
    start_order(PEO_GANG_TEAM_FACTION, 0, 2, 0);
    sim.first_ok = 1;
    sim.distance = 90.f;
    spawn_crew(2);
    sim.stalled = 1;
    tick(100); tick(2700);
    assert(sim.drivers == 2 && sim.drive_style == GANG_DRIVE_BYPASS);
    assert(g_order.vehs[0].via_active && sim.drive_dest == 45.f);
    sim.distance = 45.f;
    sim.stalled = 0;
    tick(1800);
    assert(sim.drivers == 3 && !g_order.vehs[0].via_active && sim.drive_dest == 0.f);
    assert(!sim.attacks && sim.occupant[CAR1][0].lo == FIRST);
    mod_gang_hit_cancel_all(&frame);
    check_clear();

    /* Prefer the second lane facing the scene over the first facing away. */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = sim.choose_lane = 1;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    assert(g_order.vehs[0].spawn_pos.x == 125.f);
    sim.choose_lane = 0;
    int order = g_order.order_id;
    spawn_crew(2);
    /* The entire wave is trapped. Exactly one fresh dispatch on a
     * different road, with no teleport or phantom arrival. */
    sim.other_road = 1;
    sim.distance = 135.f;
    tick(GANG_ROUTE_MAX_MS);
    assert(g_order.stage == GANG_REQ_VEH && g_order.route_replaced);
    assert(sim.vehicle_loads == 2 && g_order.vehs[0].spawn_pos.x == -125.f);
    assert(sim.released[CAR1] && sim.released[FIRST] && !sim.deleted[CAR1]);
    assert(g_order.wave_num == 1 && g_order.order_id == order && !sim.attacks);
    spawn_crew(2);
    sim.other_road = 0;
    tick(GANG_ROUTE_MAX_MS);
    assert(sim.vehicle_loads == 2 && !sim.attacks);
    check_clear();

    /* A requested driver may never appear. A replacement
     * request must be for a different model and a disjoint spawn point. */
    start_order(PEO_GANG_TEAM_FACTION, 0, 2, 0);
    sim.first_ok = 1;
    tick(20); tick(500);
    PeoVec3 previous = sim.crew_spawn;
    uint64_t model = g_order.ped_model_key;
    sim.fail_member = FIRST;
    tick(4100);
    assert(g_order.late_model_mask && !g_order.unavailable_models);
    assert(sim.attempts == 2 && !sim.registered[FIRST]);
    assert(peo_dist(previous, sim.crew_spawn) > 4.f && g_order.ped_model_key != model);
    sim.fail_member = 0;
    tick(50); tick(500); tick(50);
    assert(sim.drivers == 1 && g_order.spawned_members == 2);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    /* A distant road node should not trigger early braking.
     * Never unload at the old curb after the person has walked away. */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 0, PEO_FACTION_GUARDIA, 2, 0);
    sim.first_ok = 1;
    sim.target_road_offset = 43.f;
    assert(mod_gang_hit_start(&frame, REF(TARGET), 0));
    spawn_crew(2);
    sim.speeding = 1;
    sim.distance = 62.7f;
    tick(100);
    assert(!sim.halts && !sim.attacks);
    sim.target_x = -22.f;
    sim.distance = 44.f;
    tick(2200);
    assert(!sim.halts && g_order.stage == GANG_DRIVING && sim.drive_dest == 21.f);
    sim.distance = 25.f;
    tick(100);
    assert(sim.halts == 1 && !sim.attacks);
    mod_gang_hit_cancel_all(&frame);
    check_clear();
    puts("PASS rerouting, sustained recovery, congestion via node, lane choice, bounded redispatch and delayed crew");
}
