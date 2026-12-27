/* The real reporting, pursuit and duty modules share the same snapshots here. */
static void ambient_start(int mode) {
    reset();
    page.cfg.ambient_mode = (uint8_t)mode;
    page.cfg.ambient_min_sec = page.cfg.ambient_max_sec = 15;
    entities[2].p->pos.y = 12;
    add(3, 14, 0);
    frame.now_ms = UINT32_MAX - 7200U;
    for (int i = 0; i < 16; ++i) tick(i ? 1000 : 0);
    assert(!tasks && !reports && !created);
}

static void test_ambient_cases(void) {
    ambient_start(PEO_RANDOM_OFF);
    assert(!scene.scanned && !scene.mode);
    ambient_start(PEO_RANDOM_OBSERVE);
    assert(scene.scanned && scene.status == PEO_RANDOM_SCAN);
    for (int i = 0; i < 10; ++i) tick(2000);
    assert(!tasks && !reports && !created && !scene.attempted);
    page.cfg.ambient_mode = PEO_RANDOM_MELEE;
    tick(1000);
    assert(scene.status == PEO_RANDOM_WAIT && !tasks);
    for (int i = 0; i < 15; ++i) tick(1000);
    assert(scene.status == PEO_RANDOM_PREPARE);
    tick(1199);
    assert(!tasks);
    tick(1);
    assert(tasks == 1 && !reports && !created && scene.status == PEO_RANDOM_ATTEMPT);
    /* No actual action by the simulation. Never retry, even after another quiet period. */
    for (int i = 0; i < 30; ++i) tick(1000);
    assert(tasks == 1 && !reports && !created && scene.status == PEO_RANDOM_SCAN);
    puts("PASS ambient default off, passive mode, clock wrap, one command and failure without a case");

    for (int change = 0; change < 24; ++change) {
        ambient_start(PEO_RANDOM_MELEE);
        assert(scene.status == PEO_RANDOM_PREPARE);
        PeoPedSnap *p = entities[2].p;
        switch (change) {
        case 0: p->in_vehicle = 1; break;
        case 1: p->is_partner = 1; break;
        case 2: p->is_cop = 1; break;
        case 3: p->is_cuffed = 1; break;
        case 4: p->ref.hi++; break;
        case 5: entities[2].crew = 1; break;
        case 6: task_blocked_slot = 3; break;
        case 7: entities[3].native_case = 1; break; /* native zero is a valid case */
        case 8: entities[2].rel_group = PEO_REL_PLAYER; break;
        case 9: entities[3].armed = 1; break;
        case 10: entities[2].stunned = 1; break;
        case 11: entities[2].fleeing = 1; break;
        case 12: ambient_scripted = 2; break;
        case 13: p->pos.z = 2; break;
        case 14: entities[2].occluded = 3; entities[3].occluded = 2; break;
        case 15: mock_gang_active = 1; break;
        case 16: frame.player_wanted_level = 1; break;
        case 17: frame.active_incidents = 1; break;
        case 18: frame.mission_suspended = 1; break;
        case 19: page.cfg.mission_guard_enabled = 0; ambient_story = 1; break;
        case 20: g_reports[0].waiting = 1; break;
        case 21: pending_count = 1; break;
        case 22: cases[0].reported = 1; break;
        case 23: page.cfg.ambient_mode = PEO_RANDOM_OFF; break;
        }
        frame.now_ms += PREPARE_MS;
        mod_ambient_crime_tick(&frame);
        assert(!tasks && !reports && !created && !scene.quiet_ms && !scene.actor.slot);
    }
    puts("PASS ambient cancels on ownership, identity, mission, protection, combat, dispatch or mode change");

    ambient_start(PEO_RANDOM_MELEE);
    frame.player_on_duty = 1;
    tick(PREPARE_MS);
    assert(tasks == 1 && !reports && !created && scene.status == PEO_RANDOM_ATTEMPT);
    int victim = target_slot, actor = victim == 2 ? 3 : 2;
    assert(victim == 2 || victim == 3);
    entities[actor].on_screen = 1;
    entities[actor].victim = entities[victim].p->ref;
    tick(200);
    assert(scene.status == PEO_RANDOM_WITNESSED);
    assert(reports == 1 && crime == PEO_CRIME_ASSAULT_MELEE && dispatches[actor] == 1);
    assert(!dispatches[victim] && tasks == 1 && !clears);
    page.cfg.ambient_mode = PEO_RANDOM_OFF;
    tick(200);
    assert(!scene.mode && peo_law_report_pending(entities[actor].p->ref));
    assert(!clears && tasks == 1 && reports == 1);
    puts("PASS actual on-duty melee observation opens one actor case, disabling random events leaves it alone");
}
