static GangMember *hold_path_fixture(void) {
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1;
    sim.seats = 4;
    sim.distance = 120.f;
    assert(mod_gang_hit_start_hold(&frame, (PeoVec3){0}, 0));
    spawn_crew(2);
    sim.distance = 24.f;
    tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD && !sim.ran[FIRST]);
    return &g_order.members[0];
}

/* Exercise the real assembly, arrival and transfer paths. A settings change
 * during the order must only take effect on the next phone call. */
static void start_hold_relief(int waves) {
    prepare_order(PEO_GANG_TEAM_ASSAULT, waves, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1;
    sim.seats = 4;
    sim.distance = 120.f;
    assert(mod_gang_hit_start_hold(&frame, (PeoVec3){0}, 0));
    ctrl.cfg.gang_wave_size = 12;
    ctrl.cfg.gang_max_reinforce = waves ? 0 : 10;
    spawn_crew(2);
    sim.distance = 8.f;
    tick(100); tick(100); tick(250);
    assert(g_order.stage == GANG_HOLD && g_order.wave_num == 1);
    assert(g_order.crew_size == 2 && g_order.max_waves == waves + 1);
    sim.arrest_session = SECOND;
    tick(250);
    sim.arrest_session = 0;
    assert(!sim.registered[SECOND] && sim.registered[FIRST] && sim.released[SECOND] == 1);
    if (waves) {
        assert(g_order.stage == GANG_REQ_VEH && g_order.wave_num == 2 && g_order.want_members == 2);
        assert(g_order.evac[0].active && !g_order.evac[0].requested);
    } else assert(g_order.stage == GANG_HOLD && sim.vehicle_loads == 1);
}

static void check_hold_relief(void) {
    start_hold_relief(0);
    sim.dead[FIRST] = 1;
    tick(100);
    assert(sim.vehicle_loads == 1 && sim.hold_blip_removed == 1);
    check_clear();

    /* Second squad loses half its members, but a veteran is still holding.
     * A third squad is only necessary once total strength reaches one. */
    start_hold_relief(2);
    int order = mod_gang_hit_order_id();
    sim.distance = 120.f;
    spawn_crew(2);
    sim.distance = 8.f;
    tick(100); tick(100); tick(250);
    sim.dead[FIRST + 3] = 1;
    tick(250); tick(5000);
    assert(g_order.stage == GANG_HOLD && mod_gang_hit_active_members() == 2);
    assert(sim.vehicle_loads == 2 && mod_gang_hit_order_id() == order);
    sim.dead[FIRST] = 1;
    tick(250);
    assert(g_order.wave_num == 3 && g_order.evac[1].active && sim.vehicle_loads == 3);
    sim.distance = 120.f;
    spawn_crew(2);
    sim.dead[FIRST + 4] = sim.dead[FIRST + 5] = 1;
    tick(250); tick(5000);
    assert(g_order.stage == GANG_HOLD && sim.registered[FIRST + 2] && sim.vehicle_loads == 3);
    assert(mod_gang_hit_active_members() == 1 && mod_gang_hit_order_id() == order);
    mod_gang_hit_shutdown(&frame);
    check_clear();

    /* After the veteran falls, a visible roadside patrol is not a new
     * destination. Direct fire can interrupt the walk until contact expires. */
    start_hold_relief(2);
    sim.dead[FIRST] = 1;
    sim.distance = 120.f;
    spawn_crew(2);
    assert(!g_order.evac[0].active && g_order.vehs[0].last_goal.x == g_order.hold_center.x);
    sim.distance = 24.f;
    sim.visible = 1;
    sim.group[COP] = 5;
    frame.cop_count = frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .pos={34.f,0,0}, .is_cop=1};
    tick(100); tick(100); tick(250);
    int guard = FIRST + 2;
    assert(g_order.stage == GANG_HOLD && !sim.attacking[guard] && !g_order.hold_enemy_group_cnt);
    assert(sim.ran[guard] && peo_dist(sim.foot_destination[guard], g_order.hold_center) <= hold_radius_val());
    int before = sim.ran[guard];
    sim.damage_by[guard] = COP;
    tick(250);
    assert(sim.attacking[guard] == COP && g_order.evac[1].attacked);
    tick(CONTACT_MS + 500U);
    assert(!sim.attacking[guard] && sim.ran[guard] > before && sim.vehicle_loads == 2);
    sim.distance = 8.f;
    tick(250);
    assert(sim.attacking[guard] == COP && g_order.hold_enemy_group_cnt == 1);
    sim.distance = 26.f;
    tick(250);
    assert(!sim.attacking[guard] && !g_order.hold_enemy_group_cnt);
    assert(g_order.members[0].walk_phase == HOLD_WALK_IN);
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS hold phone budget, custody handoff, combined strength, lost convoy, self-defense and return");
}

static void check_hold_relief_failure(void) {
    /* Never send a one-seat vehicle for two members or debit another wave
     * while replacing the empty vehicle. */
    start_hold_relief(1);
    sim.seats = 1;
    tick(250);
    assert(g_order.stage == GANG_REQ_VEH && g_order.wave_num == 2 && g_order.veh_retry_count == 1);
    assert(sim.deleted[CAR2] && !sim.frozen[CAR2] && sim.issued == 2 && sim.registered[FIRST]);
    sim.seats = 4;
    sim.distance = 120.f;
    spawn_crew(2);
    assert(g_order.wave_num == 2 && sim.issued == 4);
    mod_gang_hit_shutdown(&frame);
    check_clear();

    /* Two bikes in each wave. Only the second bike in the relief convoy
     * misses the dismount deadline. The first pair and veterans stay. */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 4, 12345, PEO_FACTION_FINAL_CHAPTER, 2, 0);
    sim.first_ok = 1;
    sim.distance = 120.f;
    assert(mod_gang_hit_start_hold(&frame, (PeoVec3){0}, 0));
    spawn_crew(4);
    sim.distance = 8.f;
    tick(100); tick(100);
    sim.dead[FIRST] = sim.dead[SECOND] = 1;
    tick(250);
    assert(g_order.wave_num == 2 && g_order.want_vehicles == 2 && g_order.want_members == 4);
    sim.distance = 120.f;
    spawn_crew(4);
    sim.distance = 8.f;
    sim.far_car = CAR1 + 3;
    tick(100); tick(100);
    assert(g_order.stage == GANG_DRIVING && g_order.members[0].dismounted);
    sim.delay_exit = 1;
    sim.far_car = 0;
    tick(GANG_ROUTE_MAX_MS + 16000U);
    assert(g_order.stage == GANG_HOLD && g_order.evac[0].active && mod_gang_hit_active_members() == 4);
    assert(sim.registered[FIRST + 4] && !sim.registered[FIRST + 5]);
    assert(!sim.released[CAR1 + 2] && sim.released[CAR1 + 3] == 1);
    mod_gang_hit_shutdown(&frame);
    check_clear();

    start_hold_relief(2);
    sim.fail_load = 1;
    for (int i = 0; i < 5 && g_order.stage == GANG_REQ_VEH; ++i) tick(250);
    assert(g_order.stage == GANG_WAIT_REINFORCE && g_order.wave_num == 2);
    assert(g_order.evac[0].active && sim.registered[FIRST] && !sim.hold_blip_removed);
    sim.fail_load = 0;
    int loads = sim.vehicle_loads;
    tick(2999);
    assert(sim.vehicle_loads == loads);
    tick(1);
    assert(g_order.stage == GANG_REQ_VEH && g_order.wave_num == 3 && sim.vehicle_loads == loads + 1);
    sim.distance = 240.f;
    spawn_crew(2);
    sim.other_road = 1;
    tick(300000);
    assert(g_order.stage == GANG_REQ_VEH && g_order.route_replaced && g_order.wave_num == 3);
    spawn_crew(2);
    tick(GANG_ROUTE_MAX_MS); tick(5000);
    assert(g_order.stage == GANG_HOLD && g_order.evac[0].active && sim.registered[FIRST]);
    assert(mod_gang_hit_active_members() == 1 && !sim.hold_blip_removed);
    mod_gang_hit_shutdown(&frame);
    check_clear();

    start_hold_relief(2);
    loads = sim.vehicle_loads;
    mod_gang_hit_cancel_all(&frame);
    assert(g_order.exiting && g_order.stage == GANG_EVAC && g_order.veh_load.stage == VEH_LOAD_IDLE);
    frame.cop_count = frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .is_cop=1};
    sim.damage_by[FIRST] = COP;
    tick(250); tick(3500);
    assert(sim.vehicle_loads == loads && sim.issued == 2 && sim.hold_blip_removed == 1);
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS hold alternate seats, split convoy, load failure, timed replacement road and cancellation under fire");
}

static void check_hold_routes(void) {
    /* Simulate a low wall at x=29 crossing the original line. Only allow
     * traversable steps, and verify that the resulting route actually enters. */
    GangMember *m = hold_path_fixture();
    sim.distance = 32.f;
    PeoVec3 pos = {32.f, 0.f, 0.f};
    unsigned collisions = 0;
    uint32_t now = UINT32_MAX - 500U;
    for (int i = 0; i < 90 && m->walk_phase != HOLD_WALK_READY; ++i, now += 250U) {
        hold_walk(m, 0, pos, now);
        PeoVec3 to = sim.foot_destination[FIRST];
        float d = peo_dist(to, pos);
        if (d <= 0.1f) continue;
        float t = d > 1.f ? 1.f / d : 1.f;
        PeoVec3 step = {pos.x + t * (to.x - pos.x), pos.y + t * (to.y - pos.y), 0.f};
        if (pos.x >= 29.f && step.x < 29.f && fabsf(step.y) < 4.5f) ++collisions;
        else pos = step;
    }
    assert(collisions >= 10 && m->walk_phase == HOLD_WALK_READY);
    assert(sim.ran[FIRST] >= 3 && sim.ran[FIRST] <= 6 && peo_dist(pos, g_order.hold_center) <= 20.f);
    int issued = sim.ran[FIRST];
    hold_walk(m, 0, pos, now + 30000U);
    assert(sim.ran[FIRST] == issued);
    hold_walk(m, 0, (PeoVec3){27.f, 0, 0}, now + 30100U);
    assert(m->walk_phase == HOLD_WALK_IN && sim.ran[FIRST] == issued + 1);

    /* A same-level road can guide the detour. Limit calls and reject a road
     * directly under an overpass. */
    sim.has_road = 1;
    sim.road_dest = 23.f;
    m->walk_lane = 0;
    m->walk_retry = 3;
    s_hold_node_budget = 1;
    PeoVec3 street = {25.f, 6.f, 0.f};
    PeoVec3 edge = hold_around(m, street, peo_dist(street, g_order.hold_center));
    assert(!s_hold_node_budget && fabsf(peo_dist(edge, (PeoVec3){23.f,0,0}) - 2.f) < 0.01f);
    s_hold_node_budget = 1;
    street.z = 8.f;
    assert(hold_around(m, street, peo_dist(street, g_order.hold_center)).z == 8.f);
    mod_gang_hit_shutdown(&frame);
    check_clear();

    /* A verified teammate inside the circle gives GO_TO_ENTITY a real
     * destination. Stop following as soon as the guide enters custody. */
    m = hold_path_fixture();
    sim.distance = 10.f;
    now = frame.now_ms;
    pos = (PeoVec3){32,0,0};
    hold_walk(m, 0, pos, now);
    hold_path_begin();
    hold_walk(m, 0, pos, now + 2500U);
    assert(m->walk_phase == HOLD_WALK_GUIDE && m->walk_guide.lo == SECOND);
    assert(sim.approaches[FIRST] == 1 && sim.ran[FIRST] == 1);
    hold_walk(m, 0, (PeoVec3){33,4,0}, now + 5100U);
    assert(m->walk_phase == HOLD_WALK_GUIDE && sim.approaches[FIRST] == 1);
    sim.custody = SECOND;
    hold_walk(m, 0, (PeoVec3){33,4,0}, now + 5200U);
    assert(m->walk_phase == HOLD_WALK_SIDE && !peo_ref_valid(m->walk_guide));
    assert(sim.approaches[FIRST] == 1 && sim.ran[FIRST] == 2);
    sim.custody = 0;
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS hold blocked wall, stable post, displaced member, same-level road and crew guide handoff");
}

static void check_hold_obstruction(void) {
    GangMember *m = hold_path_fixture();
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){.ref=REF(TARGET), .slot=TARGET, .pos={4.f,0,0}};
    sim.can_see_target = 0;
    tick(100); tick(200);
    assert(sim.ran[FIRST] == 1 && !sim.attacking[FIRST] && !sim.approaches[FIRST]);
    sim.can_see_target = 1;
    tick(100);
    assert(sim.attacking[FIRST] == TARGET && m->walk_phase == HOLD_WALK_NONE);
    sim.can_see_target = 0;
    tick(200);
    assert(sim.attacking[FIRST] == TARGET);
    tick(1200);
    assert(!sim.attacking[FIRST] && sim.ran[FIRST] == 2);
    /* A stale protected-target flag must not clear the
     * replacement task and register the same suspect on every game tick. */
    sim.can_see_target = 1;
    int clears = sim.ground_clear[FIRST];
    for (int i = 0; i < 16; ++i) {
        sim.attacking[FIRST] = PLAYER;
        tick(75);
    }
    assert(sim.ground_clear[FIRST] == clears + 1);
    frame.ped_count = 0;
    sim.attacking[FIRST] = PHOTO_B; /* unrelated native combat flag */
    tick(100);
    int runs = sim.ran[FIRST];
    tick(4400);
    assert(sim.ran[FIRST] == runs);
    tick(100);
    assert(sim.ran[FIRST] == runs + 1 && sim.ground_clear[FIRST] == clears + 1);
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS hold sight loss, route resumption, stale combat and friendly-fire throttling");

    /* A stranded squad needs to see police next to its car even before
     * reaching the outer perimeter. Keep distant groups neutral. */
    m = hold_path_fixture();
    sim.visible = 1;
    sim.distance = 65.f;
    frame.cop_count = frame.ped_count = 1;
    sim.group[COP] = 5;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .pos={100.1f,0,0}, .is_cop=1};
    tick(100);
    assert(!sim.attacking[FIRST] && sim.ran[FIRST] == 1);
    frame.peds[0].pos.x = 100.f;
    sim.custody = -COP;
    tick(100);
    assert(!sim.attacking[FIRST]);
    sim.custody = 0;
    tick(100);
    assert(sim.attacking[FIRST] == COP && m->walk_phase == HOLD_WALK_NONE);
    assert(!g_order.hold_enemy_group_cnt);
    tick(2500); tick(2400);
    assert(!sim.ground_aim[FIRST] && !sim.ground_fire[FIRST]);
    tick(100); tick(500);
    assert(sim.ground_aim[FIRST] == 1 && sim.ground_fire[FIRST] == 1);
    frame.peds[0].pos.x = 110.f;
    tick(100);
    assert(!sim.attacking[FIRST] && sim.ran[FIRST] == 2);
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS dismounted crew spots nearby police outside the objective perimeter without global hostility");
}

/* 直接调用实际占点调度。关系组、索敌、持续惊慌与撤回不能相互遮蔽。 */
static void check_hold_first_contact(void) {
    check_hold_routes();
    check_hold_obstruction();
    /* 三名队员同车抵达据点附近，两名警员已在场，离车回执和第一枪相隔一帧。 */
    prepare_order(PEO_GANG_TEAM_FACTION, 2, 3, 0, PEO_FACTION_KOLT, 0, 0);
    sim.first_ok = sim.visible = 1;
    sim.seats = 7;
    sim.distance = 130.f;
    assert(mod_gang_hit_start_hold(&frame, (PeoVec3){0}, 0));
    spawn_crew(3);
    assert(g_order.want_vehicles == 1);
    frame.ped_count = frame.cop_count = 2;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .ptr=peo_resolve_entity_ref(&REF(COP)),
                                 .is_cop=1, .pos={12.f,0,0}};
    frame.peds[1] = (PeoPedSnap){.ref=REF(OTHER_COP), .slot=OTHER_COP,
                                 .ptr=peo_resolve_entity_ref(&REF(OTHER_COP)), .is_cop=1, .pos={10.f,0,0}};
    sim.distance = 35.f;
    tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD);
    tick(50);
    for (int i = FIRST; i < FIRST + 3; ++i)
        assert(sim.leave_orders[i] == 1 && !sim.return_fire[i] && !sim.ran[i]);
    sim.ground_shooter = sim.fleeing = SECOND;
    sim.occupied = FIRST + 2;
    tick(50);
    assert(sim.return_fire[FIRST] == 1 && !sim.ran[FIRST]);
    assert(!sim.return_fire[SECOND] && !sim.ground_clear[SECOND] && !sim.ran[SECOND]);
    assert(!sim.return_fire[FIRST + 2] && !sim.ran[FIRST + 2]);
    sim.ground_shooter = sim.fleeing = sim.occupied = 0;
    tick(100);
    assert(!sim.return_fire[SECOND] && sim.return_fire[FIRST + 2] == 1);
    sim.attacking[SECOND] = COP;
    tick(3100);
    assert(!sim.return_fire[SECOND] && !sim.ground_aim[SECOND] && !sim.ground_fire[SECOND]);
    assert(!sim.ground_clear[SECOND] && !sim.ran[SECOND]);
    frame.ped_count = frame.cop_count = 0;
    tick(100);
    assert(!sim.ground_clear[FIRST] && !sim.ran[FIRST]);
    frame.ped_count = frame.cop_count = 2;
    tick(100);
    assert(sim.return_fire[FIRST] == 1);
    sim.attacking[SECOND] = 0;
    frame.peds[0].ptr = peo_resolve_entity_ref(&REF(PLAYER));
    frame.peds[1].is_being_arrested = 1;
    tick(100);
    assert(!sim.return_fire[SECOND] && sim.ran[SECOND] == 1);
    mod_gang_hit_shutdown(&frame);
    check_clear();
    puts("PASS hold vehicle exit, native gunfire, assignment arbitration, stale slot and custody");
}

static void check_hold_hostility(void) {
    prepare_order(PEO_GANG_TEAM_ASSAULT, 0, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1;
    sim.seats = 4;
    sim.distance = 120.f;
    sim.visible = 1;
    frame.partner_ref = REF(PHOTO_B);
    sim.group[PHOTO_B] = 4;
    sim.group[COP] = 5;
    sim.group[OTHER_COP] = 6;
    sim.group[FIRST] = 9;
    sim.rel = 7;
    assert(mod_gang_hit_start_hold(&frame, (PeoVec3){10.f,0,0}, 0));
    assert(sim.hold_rel_state[1] == 3 && sim.toward_crew[1] == 3);
    assert(sim.hold_rel_state[4] == 3 && sim.toward_crew[4] == 3);
    frame.ped_count = 5;
    frame.peds[0] = (PeoPedSnap){.ref=REF(COP), .slot=COP, .is_cop=1, .pos={45.f,0,0}};
    frame.peds[1] = (PeoPedSnap){.ref=REF(OTHER_COP), .slot=OTHER_COP, .is_cop=1, .pos={49.f,0,0}};
    frame.peds[2] = (PeoPedSnap){.ref=REF(TARGET), .slot=TARGET, .pos={12.f,0,0}};
    frame.peds[3] = (PeoPedSnap){.ref=REF(PLAYER), .slot=PLAYER, .is_cop=1, .pos={8.f,0,0}};
    frame.peds[4] = (PeoPedSnap){.ref=REF(PHOTO_B), .slot=PHOTO_B, .is_cop=1, .pos={8.f,0,0}};
    spawn_crew(2);
    assert(!g_order.hold_enemy_group_cnt && sim.group[FIRST] == 2);
    sim.distance = 8.f;
    tick(100); tick(100); tick(100);
    assert(g_order.stage == GANG_HOLD && sim.attacking[FIRST] == COP);
    assert(g_order.hold_enemy_group_cnt == 2 && sim.hold_rel_state[5] == 5 && sim.hold_rel_state[6] == 5);
    assert(sim.toward_crew[5] == 0 && sim.toward_crew[6] == 0);
    assert(sim.group[COP] == 5 && sim.group[OTHER_COP] == 6);

    sim.attacking[FIRST] = PLAYER;
    tick(100);
    assert(sim.attacking[FIRST] == COP);
    int clears = sim.ground_clear[FIRST];
    sim.fleeing = FIRST;
    tick(100);
    assert(sim.ground_clear[FIRST] == clears && sim.attacking[FIRST] == COP);
    sim.attacking[FIRST] = 0;
    tick(100);
    assert(sim.ground_clear[FIRST] == clears + 1 && sim.attacking[FIRST] == COP);
    sim.attacking[FIRST] = 0;
    tick(2900);
    tick(600);
    assert(sim.ground_clear[FIRST] == clears + 1 && sim.ground_fire[FIRST] > 0);
    sim.fleeing = 0;

    /* 与玩家同车、失效引用、超出警戒范围的警员均不得吸走火力。 */
    frame.peds[0].in_vehicle = 1;
    sim.occupant[TARGET_CAR][0] = REF(COP);
    sim.occupant[TARGET_CAR][1] = REF(PLAYER);
    sim.recycled = OTHER_COP;
    tick(100);
    assert(sim.attacking[FIRST] == TARGET && sim.rel == 7 && sim.hold_rel_state[7] == 0);
    sim.recycled = 0;
    frame.peds[1].pos.x = 80.f;
    frame.peds[2].pos.x = 50.f;
    tick(100);
    assert(!sim.attacking[FIRST] && !peo_ref_valid(g_order.members[0].hold_target));
    sim.group[PHOTO_B] = 5;
    tick(500);
    assert(sim.hold_rel_state[5] == 3 && sim.hold_rel_state[6] == 3 && !g_order.hold_enemy_group_cnt);
    frame.peds[1].pos.x = 49.f;
    sim.rel = 6;
    tick(500);
    assert(sim.attacking[FIRST] == OTHER_COP && !g_order.hold_enemy_group_cnt);
    sim.rel = 7;
    tick(500);
    assert(sim.hold_rel_state[6] == 5 && g_order.hold_enemy_group_cnt == 1);
    hold_register_enemy_group(&frame, 5);
    hold_register_enemy_group(&frame, PEO_REL_CIVMALE);
    hold_register_enemy_group(&frame, PEO_REL_CIVFEMALE);
    assert(g_order.hold_enemy_group_cnt == 1);
    for (unsigned i = 0; i < 20; ++i) hold_register_enemy_group(&frame, 100U + i);
    hold_register_enemy_group(&frame, 8);
    assert(g_order.hold_enemy_group_cnt == 16 && sim.hold_rel_state[8] == 0);
    release_member(&g_order.members[0], 0);
    assert(sim.group[FIRST] == 9);
    mod_gang_hit_cancel_all(&frame);
    assert(g_order.exiting && !g_order.hold_enemy_group_cnt && sim.hold_rel_state[6] == 3);
    mod_gang_hit_cancel_all(&frame);

    /* 增援在途时，留守老兵重伤后立即归还身份和车辆，未被计为存活或继续分派。 */
    prepare_order(PEO_GANG_TEAM_ASSAULT, 1, 2, 12345, PEO_FACTION_FINAL_CHAPTER, 0, 0);
    sim.first_ok = 1;
    sim.seats = 4;
    sim.distance = 120.f;
    sim.group[FIRST] = 9;
    assert(mod_gang_hit_start_hold(&frame, (PeoVec3){10.f,0,0}, 0));
    spawn_crew(2);
    sim.distance = 8.f;
    tick(100); tick(100);
    sim.dead[SECOND] = 1;
    tick(100);
    assert(g_order.wave_num == 2 && g_order.evac[0].active && sim.registered[FIRST]);
    sim.fatal = FIRST;
    tick(100);
    assert(!g_order.evac[0].active && !sim.registered[FIRST] && sim.released[FIRST] == 1);
    assert(sim.group[FIRST] == 9 && sim.doors_locked[CAR1] == 1);
    mod_gang_hit_shutdown(&frame);
    puts("PASS neutral gang identity, local police hostility, sustained panic, protected actors and group cleanup");
}
