/* Independent of the experimental mode chosen by the full script pass. */
static void patrol_sample_after(uint32_t dt) {
    frame.now_ms += dt;
    patrol_progress_tick(&frame, &page.cfg);
}

static const PatrolStats *patrol_read_stats(unsigned actor) {
    const PatrolCase *c = patrol_record(&frame, entities[actor].p);
    assert(c);
    return &progress.stats[c->scene];
}

static PeoPedSnap *patrol_setup(void) {
    reset();
    crime_group_reset();
    patrol_progress_reset();
    page.cfg.debug_log = 1;
    wanted(2, 3, 701);
    entities[2].native_case = 1; /* Native id 0, separate from the pool handle. */
    return entities[2].p;
}

static void test_patrol_progress_cases(void) {
    PeoPedSnap *sample = patrol_setup();
    assert(patrol_progress_native_case(&frame, sample) == -1);
    patrol_sample_after(0);
    assert(patrol_progress_native_case(&frame, sample) == 0);
    PeoPedSnap reused = *sample;
    ++reused.ref.hi;
    assert(patrol_progress_native_case(&frame, &reused) == -1);
    reused = *sample;
    ++reused.incident_id;
    assert(patrol_progress_native_case(&frame, &reused) == -1);
    frame.now_ms += 501;
    assert(patrol_progress_native_case(&frame, sample) == -1);
    entities[2].native_case = 0;
    patrol_sample_after(0);
    assert(patrol_progress_native_case(&frame, sample) == -1);

    /* Five suspects in a single incident can only initiate one request.
     * Distinct LAW ids remain independent when they do not share a scene. */
    PeoPedSnap *p = patrol_setup();
    for (int i = 3; i <= 7; ++i) {
        add(i, (float)i, 0);
        wanted(i, 3, (uint32_t)(700 + i));
        entities[i].native_case = i == 7 ? 2 : 1;
    }
    frame.now_ms = UINT32_MAX - 2000U;
    patrol_sample_after(0);
    assert(patrol_read_stats(2)->members == 5 && patrol_read_stats(7)->members == 1);
    patrol_sample_after(14999);
    assert(!patrol_progress_allow(&frame, p));
    patrol_sample_after(1);
    assert(patrol_progress_allow(&frame, p));
    patrol_progress_requested(&frame, p);
    for (int i = 2; i <= 6; ++i) assert(!patrol_progress_allow(&frame, entities[i].p));
    assert(patrol_progress_allow(&frame, entities[7].p));
    patrol_sample_after(60000);
    assert(!patrol_progress_allow(&frame, entities[4].p)); /* no progress, no repeated requests */
    entities[4].native_case = 3;
    patrol_sample_after(500);
    assert(patrol_read_stats(4)->members == 1 && !patrol_progress_allow(&frame, entities[4].p));
    patrol_sample_after(15000);
    assert(patrol_progress_allow(&frame, entities[4].p) && !patrol_progress_allow(&frame, p));
    assert(!tasks && !drives && !reports && !raises && !clears && !position_updates);

    /* Manual support can precede the first sample, a new case may appear
     * between samples, and a slow frame can leave the last sample stale. */
    for (int before = 0; before < 3; ++before) {
        p = patrol_setup();
        if (before) patrol_sample_after(0);
        add(3, 6.f, 0);
        wanted(3, 3, 703);
        entities[3].native_case = 1;
        frame.now_ms += before == 2 ? 501U : 10U;
        patrol_progress_requested(&frame, before == 1 ? entities[3].p : p);
        assert(patrol_read_stats(2)->members == 2 && patrol_record(&frame, p)->window.waiting);
        patrol_sample_after(30000);
        assert(!patrol_progress_allow(&frame, p) && !patrol_progress_allow(&frame, entities[3].p));
        assert(!tasks && !drives && !reports && !raises && !clears && !position_updates);
    }

    /* A passenger is not another vehicle. An unrelated passing officer
     * counts as nearby, not as a response, regardless of line of sight. */
    p = patrol_setup();
    PeoPedSnap *driver = add(3, 70.f, 1);
    PeoPedSnap *passenger = add(4, 70.f, 1);
    driver->in_vehicle = passenger->in_vehicle = 1;
    driver->incident_id = passenger->incident_id = 999;
    entities[3].vehicle = entities[4].vehicle = car;
    seated = driver->ref;
    entities[3].occluded = 2;
    patrol_sample_after(0);
    assert(patrol_read_stats(2)->nearby == 1 && !patrol_read_stats(2)->assigned);
    driver->incident_id = passenger->incident_id = p->incident_id;
    patrol_sample_after(500);
    assert(patrol_read_stats(2)->assigned == 1 && patrol_read_stats(2)->first_seen == 1);
    const PatrolWindow *window = &patrol_record(&frame, p)->window;
    assert(window->seen_events == 1 && window->logged_at == frame.now_ms - 500U);
    p->pos.y += 4.f;
    patrol_sample_after(500);
    assert(!patrol_read_stats(2)->closing && !patrol_read_stats(2)->first_seen);
    assert(window->seen_events == 1);
    patrol_sample_after(500);
    assert(!window->seen_events && window->logged_at == frame.now_ms);
    for (int i = 0; i < 27; ++i) patrol_sample_after(500);
    assert(patrol_read_stats(2)->stalled == 1 && patrol_progress_allow(&frame, p));
    patrol_progress_requested(&frame, p);
    /* No response if the suspect closes the gap to a parked cruiser,
     * even when the same unit is observed after a gap in sampling. */
    p->pos.y = 60.f;
    patrol_sample_after(500);
    assert(!patrol_read_stats(2)->arrived && !patrol_read_stats(2)->closing && window->waiting);
    patrol_sample_after(2000);
    assert(!patrol_read_stats(2)->arrived && !patrol_read_stats(2)->first_seen && window->waiting);
    p->pos.y = 6.f;
    patrol_sample_after(500);
    patrol_progress_requested(&frame, p);
    driver->pos.y = 59.f;
    patrol_sample_after(500);
    assert(patrol_read_stats(2)->closing == 1 && !patrol_read_stats(2)->stalled && !window->waiting);
    driver->pos.y = 18.f;
    patrol_sample_after(500);
    assert(patrol_read_stats(2)->arrived == 1);
    driver->in_vehicle = passenger->in_vehicle = 0;
    entities[3].vehicle = entities[4].vehicle = seated = (PeoEntityRef){0};
    entities[3].fighting = 2;
    patrol_sample_after(500);
    assert(patrol_read_stats(2)->foot == 2 && !patrol_read_stats(2)->assigned);
    assert(patrol_read_stats(2)->dismounted == 1 && patrol_read_stats(2)->engaged == 1);
    assert(window->exit_events == 1 && !window->waiting);
    driver->is_dead = passenger->is_dead = 1;
    patrol_sample_after(1000);
    assert(!window->exit_events && window->logged_at == frame.now_ms);
    patrol_sample_after(27000);
    assert(!patrol_progress_allow(&frame, p)); /* 29.5 s since the extra request */
    patrol_sample_after(500);
    assert(patrol_progress_allow(&frame, p)); /* verified response, then lost support */
    assert(!tasks && !drives && !reports && !raises && !clears && !position_updates);

    /* A real response that never reached 25 m may stall later. Only a
     * verified approach opens the retry window, with both timers intact. */
    p = patrol_setup();
    driver = add(3, 100.f, 1);
    driver->in_vehicle = 1;
    driver->incident_id = p->incident_id;
    entities[3].vehicle = car;
    seated = driver->ref;
    patrol_sample_after(0);
    patrol_progress_requested(&frame, p);
    driver->pos.y = 80.f;
    patrol_sample_after(500);
    assert(patrol_read_stats(2)->driver_closing && !patrol_read_stats(2)->arrived);
    patrol_sample_after(29000);
    assert(!patrol_progress_allow(&frame, p));
    patrol_sample_after(500);
    assert(patrol_progress_allow(&frame, p));
    patrol_progress_requested(&frame, p);
    patrol_sample_after(60000);
    assert(!patrol_progress_allow(&frame, p)); /* no new motion */

    /* A new actor, a new pool generation, or a player change gets a fresh
     * observation window. Unrelated combat and stale snapshots never count. */
    p = patrol_setup();
    PeoPedSnap *cop = add(3, 5.f, 1);
    entities[3].fighting = 1;
    patrol_sample_after(0);
    assert(!patrol_read_stats(2)->engaged);
    entities[3].fighting = 2;
    invalidated_slot = cop->slot;
    patrol_sample_after(500);
    assert(!patrol_read_stats(2)->engaged);
    invalidated_slot = 0;
    patrol_sample_after(500);
    assert(patrol_read_stats(2)->engaged == 1);
    cop->is_dead = 1;
    patrol_sample_after(15000);
    assert(patrol_progress_allow(&frame, p));
    ++p->ref.hi;
    assert(!patrol_progress_allow(&frame, p));
    patrol_sample_after(500);
    assert(!patrol_progress_allow(&frame, p));
    patrol_sample_after(15000);
    assert(patrol_progress_allow(&frame, p));
    wanted(2, 3, 802);
    patrol_sample_after(500);
    assert(!patrol_progress_allow(&frame, p));
    patrol_sample_after(15000);
    frame.player_wanted_level = 1;
    assert(!patrol_progress_allow(&frame, p));
    frame.player_wanted_level = 0;
    frame.mission_suspended = 1;
    patrol_sample_after(0);
    assert(!progress.sampled);
    frame.mission_suspended = 0;
    patrol_sample_after(0);
    assert(!patrol_progress_allow(&frame, p));
    patrol_progress_reset();
    puts("PASS native patrol progress, shared response, stationary cars, dismount, loss and case identity");
}
