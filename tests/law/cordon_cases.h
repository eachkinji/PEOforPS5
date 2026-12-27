/* The simulated world records actual combat orders independently of reports. */
static PeoPedSnap *approach_cordon(void) {
    reset();
    anchor = hostile = 1;
    page.cfg.ai_combat_mode = 0;
    page.cfg.crime_wanted_blip_enabled = 0;
    frame.player_pos.y = 200.f;
    entities[1].p->pos = frame.player_pos;
    PeoPedSnap *p = entities[2].p;
    p->pos.y = 24.f;
    add(3, 19.f, 1);
    tick(0);
    assert(!tasks && !warnings);
    p->pos.y = 21.f;
    return p;
}

static void test_cordon_entry(void) {
    /* An unarmed walk-in is a single local target, even with the map hidden.
     * No fabricated assault, area attack, second officer or per-frame retask. */
    PeoPedSnap *p = approach_cordon();
    add(4, 21.f, 1);
    tick(500);
    assert(tasks == 1 && target_slot == 2 && assigned_to(3) == 2 && !assigned_to(4));
    assert(mod_police_ai_cop_engaged(entities[3].p->ref) && !area_tasks && !warnings && !reports);
    tick(40);
    tick(460);
    assert(assigned_to(3) == 2 && tasks == 1 && !reports);
    entities[3].shooting = 1;
    entities[3].fighting = 2;
    entities[2].damaged_by = entities[2].fighting = 3;
    tick(500);
    tick(500);
    assert(!reports && !area_tasks && tasks == 1);
    p->pos.y = 25.f;
    tick(20);
    assert(!assigned_to(3) && !threat_for(p->ref));
    /* Native combat can survive PEO releasing the pair. Police fire must not
     * turn a passive, injured trespasser into a reported gunman. */
    for (int i = 0; i < 8; ++i) tick(500);
    assert(!reports && !raises && tasks == 1);

    /* Those already present are evacuated. Returning across the perimeter is a breach. */
    reset();
    anchor = 1;
    p = entities[2].p;
    add(3, 12.f, 1);
    tick(0);
    tick(500);
    assert(warnings == 1 && !tasks && exit_pos.y > 22.5f);
    p->pos = exit_pos;
    tick(500);
    p->pos.y = 21.f;
    tick(500);
    assert(warnings == 1 && tasks == 1 && assigned_to(3) == 2);
    anchor = 0;
    tick(10);
    assert(!assigned_to(3) && !threat_for(p->ref));

    /* Occluded contact can be confirmed later, only by a dismounted officer
     * who is both inside the same perimeter and close enough. */
    p = approach_cordon();
    entities[3].occluded = 2;
    add(4, 23.f, 1);
    add(5, 9.f, 1);
    tick(500);
    assert(!tasks && !warnings);
    entities[3].occluded = 0;
    tick(500);
    assert(assigned_to(3) == 2 && tasks == 1 && !area_tasks);
    p->is_dead = 1;
    tick(50);
    assert(!mod_police_ai_engaged_count() && !settled);

    for (int mode = 0; mode < 19; ++mode) {
        p = approach_cordon();
        switch (mode) {
            case 0: anchor = 2; break;                 /* replacement at same coordinates */
            case 1: ++p->ref.hi; break;                /* recycled actor */
            case 2: frame.partner_ref = p->ref; break;
            case 3: p->ptr = frame.player_ptr; break;
            case 4: p->is_being_arrested = 1; break;
            case 5: p->is_cuffed = 1; break;
            case 6: wanted(2, 1, 92); break;
            case 7: entities[2].crew = 1; break;
            case 8: p->in_vehicle = 1; break;
            case 9: entities[2].fleeing = 1; break;
            case 10: entities[2].stunned = 1; break;
            case 11: entities[2].knocked = 1; break;
            case 12: entities[3].arresting = 1; break;
            case 13: entities[3].vehicle = car; break;
            case 14: entities[3].fighting = 1; break;
            case 15: frame.mission_suspended = 1; break;
            case 16: page.cfg.ai_enabled = 0; break;
            case 17: frame.now_ms += 3000; break;
            case 18: anchor = 0; frame.active_incidents = 1; break;
        }
        tick(500);
        assert(!tasks && !reports && !mod_police_ai_engaged_count());
        if (mode == 0 || mode == 1 || mode == 17) assert(warnings == 1);
    }

    /* A real shooter has priority over a simultaneous cordon breach. */
    approach_cordon();
    page.cfg.ai_max_engaged_cops = 1;
    add(4, 25.f, 0);
    entities[4].shooting = entities[4].armed = 1;
    tick(500);
    assert(tasks == 1 && assigned_to(3) == 4 && !area_tasks);

    /* A body alone never creates a cordon, even with police beside it. */
    reset();
    entities[2].p->is_dead = 1;
    add(3, 6.f, 1);
    p = add(4, 14.f, 0);
    tick(0);
    p->pos.y = 3.f;
    tick(500);
    tick(5000);
    assert(!warnings && !tasks && !settled && !mod_police_ai_engaged_count());
    puts("PASS witnessed cordon entry, evacuation, guards, scoped hostility, priority and cleanup");
}
