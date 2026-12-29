/* Included by law_test.c to exercise the production scheduler with the same world snapshot. */
static int ai_approaches, ai_holsters, approaching_cop, approached_ped;
static int ai_routes, routed_cop;
static PeoVec3 routed_pos;

void peo_task_respond_to(PeoEntityRef cop, PeoVec3 dest) {
    assert(entity(cop)->p->is_cop && !entity(cop)->vehicle.lo && !entity(cop)->fighting);
    assert(!entity(cop)->arresting && !entity(cop)->shooting && !mod_police_ai_cop_engaged(cop));
    routed_cop = (int)cop.lo;
    routed_pos = dest;
    ++ai_routes;
}
void peo_ped_holster(PeoEntityRef cop) {
    assert(entity(cop)->p->is_cop && !entity(cop)->fighting && !entity(cop)->shooting);
    ++ai_holsters;
}
void peo_task_go_to_entity(PeoEntityRef cop, PeoEntityRef suspect, int ms, float distance, float speed) {
    assert(ms > 0 && distance > 0.f && speed > 0.f && !entity(cop)->vehicle.lo);
    assert(!entity(suspect)->armed && !entity(suspect)->melee_weapon && !entity(suspect)->shooting);
    assert(peo_ent_has_los(cop, suspect) && !mod_police_ai_cop_engaged(cop));
    approaching_cop = (int)cop.lo;
    approached_ped = (int)suspect.lo;
    ++ai_approaches;
}

static int assigned_to(int cop) {
    int target = 0;
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        if (!peo_ref_equal(g_engaged[i].cop, entities[cop].p->ref)) continue;
        assert(!target);
        target = (int)g_engaged[i].target.lo;
    }
    return target;
}

static void test_police_first_attack(void) {
    /* The only officer who saw the opening shot gets the first assignment,
     * even with a nearer officer behind a wall and no incident on the map. */
    reset();
    add(3, 0, 1);
    add(4, 32, 1);
    page.cfg.ai_max_engaged_cops = 1;
    entities[3].occluded = 2;
    entities[2].shooting = hostile = 1;
    assert(!frame.active_incidents && page.cfg.ai_only_in_blue_circle);
    tick(0);
    assert(reports == 1 && dispatches[2] == 1 && crime == PEO_CRIME_DISCHARGE_GUN);
    assert(assigned_to(4) == 2 && !assigned_to(3) && tasks == 1 && !area_tasks);
    entities[2].shooting = 0;
    tick(100);
    assert(reports == 1 && raises == 1 && dispatches[2] == 1);

    /* The police tick can see a one-frame event between civilian scans even
     * with no officers. A bystander still needs to have seen that frame. */
    for (int shot = 0; shot <= 1; ++shot) {
        reset();
        add(3, 4, 0);
        tick(0);
        if (shot) entities[2].shooting = 1;
        else {
            entities[1].damaged_by = 2;
            entities[2].fighting = 1;
        }
        tick(16);
        entities[2].shooting = entities[2].fighting = 0;
        tick(100);
        /* A witnessed hit on the player has a 1 s deadline. Gunshots
         * retain the configured witness delay. */
        tick(shot ? 3800 : 800);
        assert(!prepare_count && !reports && !tasks);
        tick(100);
        assert(reports == 1 && raises == 1 && dispatches[2] == 1 && !tasks);
        assert(!dispatches[1] && !dispatches[3] && mod_npc_crime_report_total() == 1);
        assert(crime == (shot ? PEO_CRIME_DISCHARGE_GUN : PEO_CRIME_ASSAULT_MELEE));
        assert(entities[2].stars == (shot ? 3 : 1));
    }

    /* An unrelated case cannot silence direct witnesses or turn hidden
     * attackers into known targets. A native case for this actor is left alone. */
    for (int mode = 0; mode < 4; ++mode) {
        reset();
        add(3, 0, 1);
        frame.active_incidents = 1;
        if (mode == 0) entities[3].occluded = 2;
        if (mode == 1) entities[2].native_case = 1;
        if (mode == 2) {
            tick(0);
            frame.active_incidents = 0;
        }
        entities[2].shooting = 1;
        tick(100);
        assert(reports == (mode >= 2) && dispatches[2] == (mode >= 2));
        assert(tasks == (mode != 0));
    }

    /* A brief hit between scans still needs a fresh damage edge, the correct
     * combat target and a live officer's view. Old damage cannot be replayed. */
    for (int mode = 0; mode < 8; ++mode) {
        reset();
        add(3, -4, 1);
        page.cfg.crime_enabled = 0;
        entities[2].fighting = mode == 2 ? 3 : 1;
        if (mode == 1) entities[1].damaged_by = 2;
        if (mode == 3) entities[3].occluded = 2;
        if (mode == 4) entities[2].damaged_by = 1;
        if (mode == 7) {
            entities[2].armed = 1;
            entities[2].p->pos.y = 36; /* outside open carry, inside gunshot range */
        }
        tick(0);
        assert(!reports && !tasks);
        if (mode == 5) ++entities[2].p->ref.hi;
        entities[1].damaged_by = 2;
        tick(mode == 6 ? 400U : 50U);
        entities[3].occluded = 0;
        tick(100);
        assert(reports == (mode == 0 || mode == 7));
        if (mode == 0) assert(crime == PEO_CRIME_ASSAULT_MELEE && !tasks);
        if (mode == 7) assert(crime == PEO_CRIME_DISCHARGE_GUN && assigned_to(3) == 2);
    }
    reset();
    add(3, 0, 1);
    entities[2].fighting = 1;
    entities[3].occluded = 2;
    tick(0);
    entities[2].shooting = 1;
    entities[1].damaged_by = 2;
    tick(20);
    entities[2].shooting = entities[3].occluded = 0;
    tick(20);
    assert(!reports && !tasks);

    /* Location calls alone establish a cordon. During player/partner swaps,
     * full references and the player pointer take precedence over cached flags. */
    reset();
    add(3, 3, 1);
    add(4, 4, 0);
    wanted(2, 1, 40);
    frame.active_incidents = 1;
    tick(0);
    assert(!warnings);
    anchor = 1;
    tick(500);
    assert(warnings == 1 && warned.lo == 4);
    reset();
    anchor = 1;
    add(3, 3, 1);
    frame.partner_ref = entities[2].p->ref;
    entities[1].p->is_player = 0;
    add(4, 2, 0)->ptr = frame.player_ptr;
    page.cfg.crime_enabled = 0;
    tick(0);
    assert(!warnings);
    entities[1].shooting = entities[2].shooting = entities[4].shooting = 1;
    tick(500);
    assert(!reports && !tasks && !warnings);
    puts("PASS first shot, direct sight, player hit samples, protected roles and location cordons");
}

static void test_armed_suspect_response(void) {
    /* Two separate reports were filed while officers were out of range. Both
     * armed suspects are now in sight. No need for another shot or report. */
    for (int original = 0; original < 3; ++original) {
        reset();
        add(3, 10, 0);
        add(4, 0, 1);
        add(5, 3, 1);
        frame.active_incidents = 2;
        page.cfg.ai_max_engaged_cops = 2;
        entities[2].armed = 1;
        entities[3].armed = original == 1 ? 0 : 1;
        entities[2].crew = entities[3].crew = 1;
        entities[2].spotted = entities[3].spotted = 1;
        wanted(2, 3, 0x140000);
        if (original == 1) {
            tick(0);
            assert(assigned_to(4) == 2 && assigned_to(5) == 2 && tasks == 2);
            entities[3].armed = 1;
        }
        if (original) entities[4].fighting = entities[5].fighting = 2;
        wanted(3, 3, 0x160000);
        entities[4].occluded = 3;
        tick(100);
        /* Once the engine reports active combat, both officers keep A.
         * B can get a free officer when one becomes available. */
        int expected = original == 2 ? 0 : original == 1 ? 2 : 3;
        assert(!reports && !area_tasks && assigned_to(5) == expected);
        assert(assigned_to(4) == (original == 2 ? 0 : 2));
        int sent = original == 2 ? 0 : 2;
        assert(tasks == sent);
        for (int frame_no = 0; frame_no < 8; ++frame_no) tick(50);
        assert(tasks == sent && assigned_to(5) == expected);
        entities[4].fighting = 2;
        entities[5].fighting = 3;
        tick(100);
        assert(assigned_to(5) == (original ? 0 : 3) && tasks == sent);
    }

    for (int mode = 0; mode < 5; ++mode) {
        reset();
        add(3, 2, 1);
        wanted(2, 3, 123);
        entities[2].armed = entities[2].spotted = 1;
        if (mode == 0) entities[2].spotted = 0;
        if (mode == 1) entities[3].occluded = 2;
        if (mode == 2) entities[3].fighting = 1;
        if (mode == 3) entities[2].p->is_cuffed = 1;
        if (mode == 4) entities[2].stunned = 1;
        tick(0);
        assert(!tasks && !reports);
    }

    for (int mode = 0; mode < 6; ++mode) {
        reset();
        add(3, 0, 1);
        entities[2].shooting = 1;
        tick(0);
        assert(tasks == 1 && assigned_to(3) == 2);
        entities[2].shooting = 0;
        entities[2].p->is_dead = 1;
        if (mode == 1) entities[3].fighting = 1;
        if (mode == 2) entities[3].p->in_vehicle = 1;
        if (mode == 3) ++entities[2].p->ref.hi;
        if (mode == 4) entities[3].fighting = 2;
        if (mode == 5) {
            add(4, 4, 0);
            entities[4].shooting = 1;
        }
        tick(100);
        tick(100);
        assert(assigned_to(3) == (mode == 5 ? 4 : 0));
        assert(!settled && !entities[3].task_clears);
        assert(tasks == (mode == 5 ? 2 : 1)); /* no post-kill task or takeover */
    }
    /* Two native officers on B must not be diverted to A. The first one
     * returning to idle can pick up A, even with a third officer behind a wall. */
    reset();
    add(3, 10, 0);
    for (int i = 4; i <= 6; ++i) add(i, (float)i, 1);
    wanted(2, 3, 40);
    wanted(3, 3, 41);
    entities[2].armed = entities[3].armed = entities[2].spotted = entities[3].spotted = 1;
    entities[4].occluded = entities[4].fighting = 2;
    entities[5].fighting = entities[6].fighting = 3;
    tick(0);
    assert(!tasks && !assigned_to(5) && !assigned_to(6));
    tick(2000);
    assert(!tasks);
    entities[6].fighting = 0;
    tick(50);
    assert(tasks == 1 && assigned_to(6) == 2 && !assigned_to(5));
    entities[6].fighting = 2;
    tick(2100);
    tick(50);
    assert(tasks == 1);

    reset();
    tick(0);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 3, 0));
    wanted(2, 3, 321);
    add(3, 4, 1);
    entities[2].armed = entities[2].spotted = 1;
    entities[3].fighting = 2;
    tick(100);
    assert(!tasks);
    p->is_dead = 1;
    tick(100);
    tick(100);
    assert(!tasks && !settled && !entities[3].task_clears);
    puts("PASS late armed suspects, native and assigned coverage, safe death handoff");
}

static void test_parallel_case_engagement(void) {
    /* Multiple direct observations can share a placeholder before
     * separate LAW receipts. Later receipts must not replace a teammate's order. */
    reset();
    add(3, 30, 0);
    add(4, 0, 1);
    add(5, 31, 1);
    wanted(2, 0, PEO_INCIDENT_NONE);
    wanted(3, 0, PEO_INCIDENT_NONE);
    entities[2].shooting = entities[3].shooting = 1;
    tick(0);
    assert(tasks == 2 && assigned_to(4) == 2 && assigned_to(5) == 3 && !area_tasks);
    assert(reports == 1);
    tick(250);
    assert(reports == 2);
    wanted(3, 3, 0x40005);
    tick(100);
    wanted(2, 3, 0x60008);
    tick(100);
    assert(tasks == 2 && reports == 2 && assigned_to(4) == 2 && assigned_to(5) == 3);
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        const AiEngagedCop *e = &g_engaged[i];
        if (peo_ref_valid(e->cop)) assert(e->incident == entities[e->target.lo].incident);
    }

    /* A blind primary officer cannot occupy the only slot while a second
     * officer has direct sight on another gunman. No task through the wall. */
    reset();
    page.cfg.ai_max_engaged_cops = 1;
    add(3, 20, 0);
    add(4, 0, 1);
    entities[2].shooting = 1;
    tick(0);
    assert(assigned_to(4) == 2);
    add(5, 21, 1);
    entities[4].fighting = entities[4].occluded = entities[5].occluded = 2;
    entities[3].shooting = 1;
    tick(AI_BLIND_MS);
    assert(!assigned_to(4) && assigned_to(5) == 3 && tasks == 2);
    assert(!entities[4].task_clears && !area_tasks);

    /* Repeated sight losses used to bounce one officer among three targets
     * before the first task even started. Other officers remain available. */
    reset();
    add(3, 9, 0);
    add(4, 0, 1);
    entities[2].shooting = 1;
    tick(0);
    entities[2].shooting = 0;
    entities[3].shooting = 1;
    tick(100);
    assert(!assigned_to(4) && tasks == 1);
    add(5, 8, 1);
    tick(100);
    assert(assigned_to(5) == 3 && !assigned_to(4) && tasks == 2);
    tick(AI_RETASK_MS - 200U);
    assert(assigned_to(4) == 3 && tasks == 3);

    /* Native fleeing can coexist with a stale combat target. Neither signal
     * entitles us to clear a native task or force a combat restart. */
    for (int mode = 0; mode < 12; ++mode) {
        reset();
        add(3, 0, 1);
        entities[2].shooting = 1;
        tick(0);
        assert(assigned_to(3) == 2 && tasks == 1);
        entities[3].fighting = mode ? 2 : 0;
        entities[3].fleeing = 1;
        if (mode == 2) entities[3].fighting = 1;
        if (mode == 3) entities[3].arresting = 1;
        if (mode == 4) entities[3].p->in_vehicle = 1;
        if (mode == 5) entities[3].occluded = 2;
        if (mode == 6) entities[3].shooting = 1;
        if (mode == 7) {
            g_peo_shared_arrests[0].active = 1;
            g_peo_shared_arrests[0].cop_slot = 3;
        }
        if (mode == 8) entities[2].p->is_cuffed = 1;
        if (mode == 9) entities[3].getting_up = 1;
        if (mode == 10) {
            frame.partner_ref = add(4, 2, 0)->ref;
            entities[3].fighting = 4;
        }
        if (mode == 11) entities[3].victim = frame.player_ref;
        tick(AI_RETASK_MS - 1U);
        assert(tasks == 1 && !entities[3].task_clears);
        tick(1U);
        tick(100U);
        assert(tasks == 1 && !entities[3].task_clears);
    }
    reset();
    add(3, 0, 1);
    entities[2].shooting = entities[3].fleeing = 1;
    entities[3].fighting = 2;
    tick(0);
    assert(!assigned_to(3) && !entities[3].task_clears && !tasks);
    entities[3].fleeing = 0;
    tick(3000);
    assert(!tasks);
    entities[3].fighting = 0;
    for (int i = 0; i < 4; ++i) tick(2000);
    assert(tasks == 4 && !area_tasks && !entities[3].task_clears);
    puts("PASS parallel pending cases, sight loss, stable assignment and native flight protection");
}

static void test_patrol_witness_handoff(void) {
    /* The patrol driver and passenger see a drive-by. A second attacker may
     * be observed firing, actively assisting, or simply seated in the car. */
    for (int mode = 0; mode < 3; ++mode) {
        reset();
        add(3, 4, 0);
        add(4, 0, 1);
        add(5, 0, 1);
        add(6, 8, 0);
        for (int i = 2; i <= 6; ++i) entities[i].p->in_vehicle = 1;
        entities[2].vehicle = entities[3].vehicle = (PeoEntityRef){92, 1};
        entities[4].vehicle = entities[5].vehicle = car;
        entities[6].vehicle = (PeoEntityRef){93, 1};
        seated = entities[4].p->ref;
        entities[2].crew = entities[3].crew = entities[2].armed = entities[3].armed = 1;
        entities[2].shooting = 1;
        entities[2].fighting = 6;
        entities[3].shooting = mode == 0;
        entities[3].fighting = mode < 2 ? 6 : 0;
        tick(0);
        int joint = mode == 0; /* 同车不代表同阵营，其他枪手须独立目击。 */
        assert(reports == 1 && dispatches[2] == 1 && !tasks && !mod_police_ai_engaged_count());
        tick(250);
        assert(reports == 1 + joint && dispatches[2] == 1 && dispatches[3] == joint);
        assert(entities[2].stars == 3 && entities[3].stars == 3 * joint);
        assert(!tasks && !mod_police_ai_engaged_count());
        entities[2].shooting = entities[3].shooting = 0;
        /* Either indication of occupancy protects the officer while seat
         * readback and the frame snapshot disagree in opposite directions. */
        entities[4].p->in_vehicle = 0;
        entities[5].vehicle = (PeoEntityRef){0};
        tick(250);
        assert(!tasks && !settled && !mod_police_ai_engaged_count());
        entities[4].vehicle = seated = (PeoEntityRef){0};
        entities[5].p->in_vehicle = 0;
        tick(250);
        assert(tasks == 2 && !area_tasks && reports == 1 + joint);
        assert(assigned_to(4) && assigned_to(5) && (assigned_to(4) != assigned_to(5)) == joint);
    }

    /* Native case ownership and a delayed dispatch are independent of
     * direct sight. Neither is permission to override a driver's task. */
    for (int known = 0; known < 2; ++known) {
        reset();
        add(3, 0, 1);
        entities[2].shooting = entities[2].armed = entities[2].crew = 1;
        entities[2].native_case = known;
        delay_dispatch = !known;
        entities[3].vehicle = car;
        tick(0);
        assert(reports == !known && !dispatches[2] && !tasks && !assigned_to(3));
        entities[3].fighting = 2;
        entities[3].fleeing = 1;
        tick(AI_RETASK_MS);
        assert(!tasks && !entities[3].task_clears && !assigned_to(3));
        entities[2].shooting = 0;
        entities[2].p->is_dead = 1;
        tick(100);
        assert(!settled && !entities[3].task_clears);
    }

    /* Boarding releases the only foot assignment immediately. Confirmed
     * native combat still covers one suspect, so the foot cop takes the other. */
    for (int busy = 0; busy < 2; ++busy) {
        reset();
        page.cfg.ai_max_engaged_cops = 1;
        add(3, 15, 0);
        add(4, 0, 1);
        entities[2].shooting = 1;
        tick(0);
        assert(assigned_to(4) == 2 && tasks == 1);
        entities[4].vehicle = car;
        entities[4].fleeing = 1;
        entities[4].fighting = busy ? 2 : 0;
        entities[3].shooting = busy;
        add(5, 0, 1);
        tick(50);
        assert(!assigned_to(4) && assigned_to(5) == (busy ? 3 : 2) && tasks == 2);
        assert(!entities[4].task_clears && !settled && mod_police_ai_engaged_count() == 1);
    }

    /* A seated officer may count as real cover, but may never be the
     * reassignment candidate, including when only the live seat is known. */
    reset();
    add(3, 10, 0);
    add(4, 0, 1);
    add(5, 0, 1);
    entities[2].shooting = entities[3].shooting = 1;
    entities[4].fighting = entities[5].fighting = 2;
    entities[4].vehicle = entities[5].vehicle = car;
    tick(0);
    assert(!tasks && !mod_police_ai_engaged_count());
    entities[5].vehicle = (PeoEntityRef){0};
    tick(100);
    assert(!assigned_to(5) && !tasks); /* Dismount alone does not end native combat. */
    entities[5].fighting = 0;
    tick(100);
    assert(!assigned_to(4) && assigned_to(5) == 3 && tasks == 1);
    puts("PASS patrol witnesses, native driving, case ownership, crew split and dismounted handoff");
}

static void test_idle_recruit_and_reassign(void) {
    for (int enabled = 0; enabled <= 1; ++enabled) {
        reset();
        page.cfg.pursuit_idle_recruit = enabled;
        wanted(2, 2, 409);
        entities[2].armed = entities[2].spotted = 1;
        add(3, 0, 1);
        tick(0);
        assert(assigned_to(3) == (enabled ? 2 : 0));
        entities[2].shooting = 1;
        tick(250);
        assert(assigned_to(3) == 2 && tasks == 1);
    }
    for (int mode = 0; mode < 9; ++mode) {
        reset();
        wanted(2, 2, 409);
        entities[2].armed = entities[2].spotted = 1;
        entities[2].p->pos.y = mode == 4 ? 14.f : mode == 7 ? 45.f : 80.f;
        add(3, mode == 7 ? 23.f : 4.f, 0);
        add(4, 0, 1);
        tick(0);
        assert(assigned_to(4) == 2 && tasks == 1);
        if (mode == 1) page.cfg.pursuit_stale_reassign = 0;
        if (mode == 2) entities[4].fighting = 2;
        if (mode == 3) frame.player_wanted_level = 1;
        if (mode == 5) add(5, 1, 1);
        if (mode == 6) entities[4].occluded = 3;
        if (mode == 8) entities[4].vehicle = car;
        entities[3].shooting = 1;
        tick(AI_RETASK_MS);
        int switched = mode == 0 || mode == 7;
        assert(assigned_to(4) == (switched ? 3 : mode == 8 ? 0 : 2));
        if (mode == 5) assert(assigned_to(5) == 3);
        assert(tasks == 1 + (switched || mode == 5) && !entities[4].task_clears && !settled);
    }
    puts("PASS idle recruitment, closer witnessed threat and preservation of busy police or player cases");
}

static void test_melee_controls(void) {
    for (int mode = 0; mode < 5; ++mode) {
        reset();
        add(3, 0, 1);
        entities[2].victim = frame.player_ref;
        if (mode == 1 || mode == 4) page.cfg.ai_melee_player = 0;
        if (mode >= 2) frame.player_wanted_level = 1;
        if (mode == 3) page.cfg.ai_melee_ignore_wanted = 0;
        if (mode == 4) entities[2].victim = add(4, 3, 0)->ref;
        tick(0);
        assert(reports == (mode == 0 || mode == 3 || mode == 4));
        assert(!tasks && dispatches[2] == reports);
    }
    reset();
    add(3, 0, 1);
    anchor = entities[2].melee_weapon = 1;
    entities[2].victim = frame.player_ref;
    tick(0);
    assert(reports == 1 && assigned_to(3) == 2 && tasks == 1);
    frame.player_wanted_level = 1;
    tick(2000);
    assert(!assigned_to(3) && tasks == 1);

    /* The player-specific switch also covers hits caught between scans.
     * An independent civilian who saw the assault can still report it. */
    reset();
    page.cfg.ai_melee_player = 0;
    add(3, 0, 1);
    add(4, 4, 0);
    entities[2].fighting = 1;
    tick(0);
    entities[1].damaged_by = 2;
    tick(50);
    assert(!tasks && !reports);
    entities[3].p->is_dead = 1;
    tick(4000);
    assert(reports == 1 && mod_npc_crime_report_total() == 1 && !tasks);

    for (int mode = 0; mode < 5; ++mode) {
        reset();
        add(3, 0, 1);
        page.cfg.ai_melee_foot_only = mode != 0;
        entities[3].p->in_vehicle = mode != 1;
        if (mode != 2) entities[3].vehicle = car;
        if (mode == 3) {
            entities[2].shooting = 1;
            frame.player_wanted_level = 1;
            page.cfg.ai_melee_player = 0;
        }
        else entities[2].victim = frame.player_ref;
        if (mode == 4) {
            page.cfg.ai_melee_foot_only = 0;
            entities[3].occluded = 2;
        }
        tick(0);
        assert(reports == (mode == 0 || mode == 3) && !tasks);
    }
    reset();
    PeoPedSnap *cop = add(3, -7, 1);
    entities[2].victim = frame.player_ref;
    page.cfg.ai_melee_react_radius = 8.f;
    tick(0);
    assert(!reports);
    page.cfg.ai_melee_react_radius = 45.f;
    cop->pos.y = -31.f;
    tick(250);
    assert(!reports);
    page.cfg.ai_melee_witness_radius = 35.f;
    tick(250);
    assert(reports == 1 && !tasks);
    puts("PASS melee controls preserve NPC assaults, verify LOS, reaction radius and patrol seat state");
}

static void test_reissue_controls(void) {
    for (int mode = 0; mode < 3; ++mode) {
        reset();
        add(3, 0, 1);
        entities[2].shooting = 1;
        assert(page.cfg.ai_reissue_ms == AI_RETASK_MS);
        page.cfg.ai_reissue_ms = mode == 2 ? 3500 : 2000;
        tick(0);
        assert(tasks == 1 && assigned_to(3) == 2);
        if (mode < 2) {
            entities[3].fighting = 2;
            tick(100);
            entities[3].fighting = 0;
            entities[3].fleeing = mode == 1;
        } else tick(100);
        tick(page.cfg.ai_reissue_ms - 101U);
        assert(tasks == 1);
        tick(1);
        assert(tasks == (mode == 1 ? 1 : 2) && !entities[3].task_clears);
    }
    puts("PASS custom police reissue interval for confirmed, fleeing and pending engagements");
}

static void test_direct_report_queue(void) {
    for (int mode = 0; mode < 8; ++mode) {
        reset();
        PeoPedSnap *second = add(3, 22, 0);
        add(4, 0, 1);
        entities[2].shooting = entities[3].shooting = 1;
        tick(0);
        assert(reports == 1 && dispatches[2] && !dispatches[3]);
        entities[2].shooting = entities[3].shooting = 0;
        entities[4].occluded = 3;
        second->pos.y = 56.f;
        tick(249);
        assert(reports == 1 && !dispatches[3]);
        if (mode == 1) ++second->ref.hi;
        if (mode == 2) second->is_dead = 1;
        if (mode == 3) entities[3].native_case = 1;
        if (mode == 4) frame.partner_ref = second->ref;
        if (mode == 5) frame.mission_suspended = 1;
        if (mode == 6) second->is_cuffed = 1;
        tick(mode == 7 ? CRIME_REPORT_TTL_MS : 1);
        frame.mission_suspended = 0;
        tick(250);
        assert(reports == 1 + !mode && dispatches[3] == !mode);
        if (!mode) {
            assert(entities[3].initial_report_mode == REPORT_SPOTTED);
            assert(find_case(second->ref)->last_seen_pos.y == 22.f && !peo_law_witnessed_now(second));
        }
    }
    /* A single melee frame must survive another officer's first gunshot report. */
    reset();
    add(3, 3, 0);
    add(4, 0, 1);
    entities[2].shooting = 1;
    entities[3].victim = frame.player_ref;
    tick(0);
    entities[2].shooting = 0;
    entities[3].victim = (PeoEntityRef){0};
    tick(250);
    assert(reports == 2 && entities[3].stars == 1 && crime == PEO_CRIME_ASSAULT_MELEE);
    assert(!assigned_to(4) && peo_law_arrest_pending(&frame, entities[3].p->ref));
    puts("PASS independent one-frame officer reports, original sight, cooldown, replacement and reset");
}

static void test_direct_report_snapshot_gap(void) {
    for (int mode = 0; mode < 8; ++mode) {
        reset();
        add(4, 0, 1);
        PeoPedSnap *second = add(3, 22, 0);
        entities[2].shooting = entities[3].shooting = 1;
        tick(0);
        assert(reports == 1 && dispatches[2] && !dispatches[3]);
        entities[2].shooting = entities[3].shooting = 0;
        entities[4].occluded = 3;
        second->pos.y = 56.f;
        --frame.ped_count; /* absent from the law snapshot, still in the world */
        if (mode == 1) entities[3].native_case = 1; /* LAW id 0 is valid */
        if (mode == 2) entities[3].incident = 121;
        if (mode == 3) entities[3].stars = 1;
        if (mode == 4) second->is_cuffed = 1;
        if (mode == 5) second->is_dead = 1;
        if (mode == 6) frame.partner_ref = second->ref;
        if (mode == 7) ++second->ref.hi;
        tick(50);
        tick(200); /* even after the throttle expires, never submit while absent */
        assert(reports == 1 && !dispatches[3]);
        entities[3].native_case = entities[3].stars = 0;
        entities[3].incident = 0;
        second->is_dead = second->is_cuffed = 0;
        frame.partner_ref = (PeoEntityRef){0};
        if (mode == 7) --second->ref.hi;
        ++frame.ped_count;
        tick(50);
        assert(reports == 1 + !mode && dispatches[3] == !mode);
        if (!mode)
            assert(find_case(second->ref)->last_seen_pos.y == 22.f && !peo_law_witnessed_now(second));
    }
    puts("PASS brief officer report snapshot gaps, original location and stale-case rejection");
}

static void test_dispatch_before_binding(void) {
    for (int after_recovery = 0; after_recovery <= 1; ++after_recovery) {
        reset();
        delay_dispatch = 1;
        tick(0);
        PeoPedSnap *p = entities[2].p;
        assert(peo_law_submit(&frame, p->ref, p->pos, 123, 1, 1) == PEO_LAW_DISPATCH_QUEUED);
        wanted(2, 1, PEO_INCIDENT_NONE);
        if (after_recovery) {
            recovery = 1;
            tick(LAW_CASE_RECOVERY_MS);
            assert(recovery == 2);
        }
        entities[2].native_case = 1; /* LAW is ready; still no C4A receipt. */
        tick(LAW_DISPATCH_RETRY_MS);
        assert(!dispatches[2]);
        delay_dispatch = 0;
        tick(LAW_DISPATCH_RETRY_MS - 1);
        assert(!dispatches[2]);
        tick(1);
        assert(dispatches[2] == 1 && reports == 1 && raises == 1);
        wanted(2, 1, 120);
        tick(500);
        assert(dispatches[2] == 1 && recovery == after_recovery * 2);
    }
    puts("PASS LAW before C4A, retry after recovery, no duplicate reports or dispatch");
}

static void test_visible_response(void) {
    for (int mode = 0; mode < 6; ++mode) {
        reset();
        wanted(2, 3, 403);
        frame.active_incidents = 1;
        entities[2].armed = 1;
        add(3, -38.f, 1);
        if (mode == 1) entities[3].occluded = 2;
        if (mode == 2) mock_heading = 3.1415926f;
        if (mode == 3) page.cfg.ai_gun_witness_radius = 35.f;
        if (mode == 4) page.cfg.pursuit_idle_recruit = 0;
        if (mode == 5) entities[3].arresting = 1;
        tick(0);
        assert(tasks == !mode && !reports && assigned_to(3) == (mode ? 0 : 2));
    }
    for (int mode = 0; mode < 8; ++mode) {
        reset();
        ai_approaches = ai_holsters = 0;
        add(3, 0, 1);
        entities[2].victim = frame.player_ref;
        if (mode == 1) entities[3].occluded = 2;
        if (mode == 2) entities[3].vehicle = car;
        if (mode == 3) entities[3].fighting = 1;
        if (mode == 4) page.cfg.arrest_nonlethal_force = 0;
        if (mode == 5) { add(4, 7, 0); entities[4].shooting = 1; }
        if (mode == 6) entities[2].victim = add(4, 3, 0)->ref;
        if (mode == 7) { entities[3].vehicle = car; add(4, -9, 1); }
        tick(0);
        tick(50);
        int close = mode == 0 || mode == 6 || mode == 7;
        assert(ai_approaches == close && ai_holsters == close && !area_tasks);
        if (close) {
            assert(approaching_cop == (mode == 7 ? 4 : 3) && approached_ped == 2);
            assert(entities[2].stars == 1 && !tasks && !mod_police_ai_engaged_count());
        }
        if (mode == 5) assert(assigned_to(3) == 4 && tasks == 1);
    }
    puts("PASS actual sight on armed suspects, immediate nonlethal approach and gunfire priority");
}

static void test_patrol_response(void) {
    /* The player's buddy remains a witness even on a tick with no fleet task. */
    report_case(2);
    add(3, -26, 1);
    frame.duty_buddy = add(4, -13, 1)->ref;
    entities[3].occluded = entities[4].occluded = 2;
    ai_routes = 0;
    tick(50);
    assert(ai_routes == 1 && routed_cop == 3 && !mod_police_ai_responding(4));

    PeoPedSnap *p = report_case(2);
    add(3, -26, 1);
    PeoPedSnap *near = add(4, -13, 1);
    PeoPedSnap *other = add(5, 80, 1);
    entities[3].occluded = entities[4].occluded = entities[5].occluded = 2;
    p->pos.y = 82;
    ai_routes = 0;
    tick(50);
    assert(ai_routes == 1 && routed_cop == 4 && routed_pos.y == 2 && !tasks);
    assert(mod_police_ai_responding(4) && !mod_police_ai_responding(3));
    assert(!mod_police_ai_busy_elsewhere(near->ref, p->ref));
    assert(mod_police_ai_busy_elsewhere(near->ref, other->ref));
    p->pos.y = 112;
    tick(1700);
    assert(ai_routes == 1 && !position_updates);
    entities[4].vehicle = car;
    tick(50);
    assert(ai_routes == 2 && routed_cop == 3 && routed_pos.y == 2 && !mod_police_ai_responding(4));
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){.active=1, .cop_slot=3, .suspect_slot=2};
    tick(50);
    assert(!mod_police_ai_responding(3) && ai_routes == 2 && !entities[3].task_clears);

    reset();
    tick(0);
    p = entities[2].p;
    delay_dispatch = 1;
    assert(peo_law_submit(&frame, p->ref, p->pos, 123, 1, 1) == PEO_LAW_DISPATCH_QUEUED);
    add(3, -20, 1);
    add(4, -12, 1)->incident_id = 701; /* Nearest officer already belongs to a different case. */
    entities[4].occluded = 2;
    entities[3].occluded = 2;
    ai_routes = ai_approaches = 0;
    tick(50);
    assert(ai_routes == 1 && routed_cop == 3 && routed_pos.y == 2);
    assert(!tasks && !ai_approaches && !dispatches[2] && mod_police_ai_responding(3));
    wanted(2, 1, 702);
    tick(50);
    assert(ai_routes == 1 && mod_police_ai_responding(3));
    wanted(2, 1, 703);
    tick(50);
    assert(!mod_police_ai_responding(3) && !tasks);

    reset();
    tick(0);
    p = entities[2].p;
    other = add(3, 10, 0);
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 2, 0));
    frame.now_ms += 250;
    assert(peo_law_report(&frame, other->ref, other->pos, 123, 2, 0));
    add(4, -20, 1);
    ai_routes = 0;
    tick(50);
    tick(100);
    assert(ai_routes == 1 && routed_cop == 4);
    add(5, -30, 1);
    tick(50);
    assert(ai_routes == 2 && routed_cop == 5 && mod_police_ai_responding(4));
    frame.mission_suspended = 1;
    tick(50);
    assert(!mod_police_ai_responding(4) && !mod_police_ai_responding(5));
    puts("PASS nearest foot patrol, report-only coordinates, pending case, handoff and two scenes");
}

static void test_response_after_withdrawal(void) {
    /* The crew member disappears from the snapshot at handoff, then
     * returns with the same case. Do not restart a route on that frame. */
    PeoPedSnap *p = report_case(3);
    PeoPedSnap *cop = add(3, -22, 1);
    entities[3].occluded = 2;
    frame.player_on_duty = 1;
    entities[2].on_screen = 1;
    ai_routes = 0;
    tick(0);
    assert(ai_routes == 1 && mod_police_ai_responding(3));
    PeoPedSnap saved = *p;
    *p = (PeoPedSnap){.is_dead=1, .incident_id=PEO_INCIDENT_NONE};
    frame.now_ms += 33;
    mod_police_ai_tick(&frame);
    assert(!mod_police_ai_responding(3) && !mod_police_ai_busy_elsewhere(cop->ref, frame.player_ref));
    *p = saved;
    p->pos.y = 10;
    tick(33);
    assert(ai_routes == 1 && mod_police_ai_responding(3));
    tick(1933);
    assert(ai_routes == 1 && routed_pos.y == 2);
    tick(1);
    assert(ai_routes == 2 && routed_pos.y == 10);
    --frame.ped_count; /* Temporary loss of the only officer, too. */
    tick(50);
    assert(!mod_police_ai_responding(3));
    ++frame.ped_count;
    tick(6449);
    assert(ai_routes == 2 && mod_police_ai_responding(3));
    tick(1);
    assert(ai_routes == 3);
    ++cop->ref.hi;
    tick(1);
    assert(ai_routes == 4); /* A new officer in the same slot receives the task now. */
    ++find_case(p->ref)->reported_ms;
    tick(1);
    assert(ai_routes == 5); /* A fresh report cannot inherit an earlier cooldown. */

    p = report_case(1);
    add(3, -12, 1);
    entities[3].occluded = 2;
    ai_routes = ai_approaches = 0;
    tick(0);
    assert(ai_routes == 1 && !ai_approaches);
    entities[3].occluded = 0;
    tick(50);
    assert(ai_routes == 1 && ai_approaches == 1 && approached_ped == 2);
    entities[3].occluded = 2;
    tick(50);
    assert(ai_routes == 1 && ai_approaches == 1);
    tick(AI_RETASK_MS - 50U);
    assert(ai_routes == 2 && ai_approaches == 1);
    add(4, 0, 0);
    entities[4].shooting = 1;
    tick(50);
    assert(assigned_to(3) == 4 && !mod_police_ai_responding(3));
    puts("PASS patrol response across withdrawal, officer gaps, identity, mode and combat changes");
}

static void test_native_travel(void) {
    for (int mode = 0; mode < 6; ++mode) {
        report_case(3);
        PeoPedSnap *cop = add(3, -20, 1);
        entities[3].occluded = 2;
        if (mode != 2) cop->incident_id = 702;
        if (mode != 4) entities[3].speed = 2.f;
        if (mode == 3) mock_heading = 3.1415926f;
        if (mode == 5) entities[3].fighting = 1;
        ai_routes = 0;
        tick(0);
        int immediate = mode == 2 || mode == 3 || mode == 4;
        assert(ai_routes == immediate && mod_police_ai_responding(3) == immediate);
        if (mode == 4) entities[3].speed = 2.f; /* Keep the existing PEO route. */
        if (mode != 1) cop->pos.y += 1.f;
        tick(PATROL_SAMPLE_MS);
        assert(ai_routes == (immediate || mode == 1));
        if (mode == 0) {
            cop->pos.y += 1.f;
            tick(PATROL_SAMPLE_MS);
            assert(!ai_routes);
            tick(PATROL_SAMPLE_MS); /* Speed readback alone cannot sustain protection. */
            assert(ai_routes == 1 && mod_police_ai_responding(3));
        }
        if (mode == 4) assert(mod_police_ai_responding(3));
    }
    puts("PASS same-case native travel, stalled sample, unknown case, confirmed PEO route and busy officer");
}

static void test_hold_first_shot_ownership(void) {
    /* During a hold, another incident is active and two officers are between
     * 55m and 85m away. The first genuine witness must still respond. */
    reset();
    mock_gang_order_id = 5;
    mock_hold_mode = 1;
    frame.active_incidents = 1;
    entities[2].crew = entities[2].armed = entities[2].shooting = 1;
    add(3, -60, 1);
    add(4, -70, 1);
    peo_law_frame_begin(&frame);
    mod_police_ai_tick(&frame);
    assert(!threat_for(entities[2].p->ref) && !tasks && !reports);
    entities[3].p->pos.y = -15.f;
    task_blocked_slot = 3;
    tick(50);
    assert(reports == 1 && !assigned_to(3) && assigned_to(4) == 2);
    mock_hold_mode = 0;

    /* Native, shooting, melee and a different incident each independently
     * exclude an officer. Nobody clears a task to take a slot. */
    for (int mode = 0; mode < 5; ++mode) {
        report_case(3);
        PeoPedSnap *c = add(3, 0, 1);
        entities[2].armed = entities[2].spotted = entities[2].shooting = 1;
        if (mode == 0) c->incident_id = entities[3].incident = 703;
        if (mode == 1) entities[3].shooting = 1;
        if (mode == 2) entities[3].victim = frame.player_ref;
        if (mode == 3) task_blocked_slot = 3;
        if (mode == 4) entities[3].fleeing = 1;
        tick(0);
        assert(!tasks && !entities[3].task_clears && !mod_police_ai_responding(3));
    }
    reset();
    add(3, 10, 0);
    add(4, 0, 1);
    add(5, 3, 1);
    wanted(2, 3, 702);
    wanted(3, 3, 703);
    entities[2].armed = entities[3].armed = entities[2].spotted = entities[3].spotted = 1;
    entities[4].shooting = entities[5].shooting = 1;
    entities[4].fighting = entities[5].fighting = 2;
    tick(0);
    assert(!tasks && !entities[4].task_clears && !entities[5].task_clears);

    /* Both prior assignments disappear during release. The distance order
     * changes by 10cm. Recover the pairings without retaining missing actors. */
    PeoPedSnap *a = report_case(3), *b = add(3, 8, 0);
    frame.now_ms += 250;
    assert(peo_law_report(&frame, b->ref, b->pos, 123, 3, 0));
    wanted(3, 3, 703);
    frame.active_incidents = 2;
    add(4, -10.05f, 1);
    add(5, -10.f, 1);
    entities[2].crew = entities[3].crew = 1;
    ai_routes = 0;
    tick(0);
    assert(ai_routes == 2 && police_assignment_last(entities[5].p->ref, frame.now_ms)->target_slot == 2);
    PeoPedSnap live_a = *a, live_b = *b;
    frame.now_ms += 50;
    peo_law_frame_begin(&frame);
    entities[2].crew = entities[3].crew = 0;
    entities[2].p = &live_a;
    entities[3].p = &live_b;
    *a = *b = (PeoPedSnap){.is_dead = 1, .incident_id = PEO_INCIDENT_NONE};
    entities[4].p->pos.y = -9.95f;
    mod_police_ai_tick(&frame);
    assert(!mod_police_ai_responding(4) && !mod_police_ai_responding(5));
    *a = live_a;
    *b = live_b;
    entities[2].p = a;
    entities[3].p = b;
    tick(50);
    assert(ai_routes == 2 && mod_police_ai_responding(4) && mod_police_ai_responding(5));
    assert(!mod_police_ai_busy_elsewhere(entities[5].p->ref, a->ref));
    assert(!mod_police_ai_busy_elsewhere(entities[4].p->ref, b->ref));

    report_case(3);
    add(3, -12, 1)->incident_id = 702;
    entities[3].occluded = 2;
    ai_routes = 0;
    tick(0);
    entities[3].shooting = 1;
    tick(50);
    entities[3].shooting = 0;
    tick(50);
    assert(ai_routes == 1 && mod_police_ai_responding(3));
    reset();
    add(3, 0, 1);
    entities[2].shooting = 1;
    tick(0);
    --frame.ped_count;
    tick(50);
    ++frame.ped_count;
    tick(50);
    assert(tasks == 1);

    /* A hostile former crew driver cannot be ordered to counterattack while
     * the pursuit module is already issuing a driving task. */
    for (int mode = 0; mode < 3; ++mode) {
        PeoPedSnap *driver = report_case(3);
        entities[2].rel_group = 0x55AA1122U;
        entities[2].armed = entities[2].spotted = hostile = 1;
        driver->in_vehicle = mode != 1;
        if (mode != 2) {
            entities[2].vehicle = car;
            seated = driver->ref;
            entities[2].fleeing = 1;
            car_speed = 10.f;
        }
        add(3, -10, 1);
        tick(0);
        assert(assigned_to(3) == 2 && tasks == 1 && drives == (mode != 2));
    }
    puts("PASS hold first shot, native and module ownership, simultaneous handoff, driver isolation");
}

static void test_stale_group_lead(void) {
    for (int mode = 0; mode < 5; ++mode) {
        reset();
        PeoPedSnap *lead = entities[2].p;
        add(3, 5, 0);
        mock_gang_order_id = 73;
        entities[2].crew = entities[3].crew = 1;
        entities[2].rel_group = entities[3].rel_group = 0x55AA1122U;
        wanted(2, 3, 722);
        peo_law_frame_begin(&frame);
        PeoPedSnap live = *lead;
        entities[2].p = &live;
        if (mode == 1) lead->is_dead = 1;
        if (mode == 2) ++live.ref.hi;
        if (mode == 3) live.slot = 7;
        if (mode == 4) replaced_ptr = 1;
        crime_reports_begin(&frame, &page.cfg, 1);
        crime_group_tick(&frame, &page.cfg);
        crime_reports_flush(&frame, &page.cfg);
        assert(reports == !mode && !tasks);
    }
    puts("PASS reject stale group leaders before associating a nearby member");
}

static void test_unrelated_cop_assault(void) {
    reset();
    add(3, 5, 0);
    add(4, 0, 1);
    wanted(2, 5, 702);
    frame.active_incidents = 1;
    entities[2].armed = entities[2].shooting = 1;
    entities[3].armed = 1;
    entities[3].fighting = 4;
    tick(0);
    assert(dispatches[3] && entities[3].stars == page.cfg.ai_cop_attack_gun_stars);
    assert(entities[3].stars < 5);
    puts("PASS unrelated assault on an officer does not inherit a stranger's five stars");
}

static void test_cordon_handoff(void) {
    for (int mode = 0; mode < 6; ++mode) {
        reset();
        anchor = 1;
        page.cfg.ai_max_engaged_cops = 1;
        entities[2].p->pos.y = 24.f;
        add(3, 19.f, 1);
        tick(0);
        entities[2].p->pos.y = 21.f;
        tick(500);
        assert(assigned_to(3) == 2 && tasks == 1);
        add(4, 32.f, 0);
        entities[4].armed = entities[4].shooting = 1;
        if (mode == 1) entities[3].fighting = 2;
        if (mode == 2) entities[3].occluded = 4;
        if (mode == 3) entities[3].fighting = 1;
        if (mode == 4) entities[3].shooting = 1;
        if (mode == 5) anchor = 0;
        tick(50);
        int switched = mode == 0 || mode == 5;
        assert((assigned_to(3) == 4) == switched && tasks == 1 + switched);
        assert(!entities[3].task_clears && !area_tasks);
    }
    puts("PASS idle cordon gives way to a visible shooter without hijacking native combat");
}

static void test_shared_assignments(void) {
    /* Losing the old suspect releases the seat without erasing its cooldown.
     * A new identity, a confirmed replacement case or a death releases it immediately. */
    for (int mode = 0; mode < 5; ++mode) {
        PeoPedSnap *a = report_case(2), *b = add(3, 12.f, 0);
        frame.now_ms += 250;
        assert(peo_law_report(&frame, b->ref, b->pos, 123, 2, 0));
        wanted(3, 2, 703);
        frame.active_incidents = 2;
        PeoPedSnap *cop = add(4, -20.f, 1);
        ai_routes = 0;
        tick(0);
        assert(ai_routes == 1 && mod_police_ai_engaged_with(cop->ref, a->ref));
        PeoPedSnap saved = *a;
        if (mode == 1) ++a->ref.hi;
        if (mode == 2) wanted(2, 2, 704);
        if (mode == 3) a->is_dead = 1;
        if (mode == 4) ++cop->ref.hi;
        if (!mode || mode == 4) {
            entities[2].p = &saved;
            *a = (PeoPedSnap){.is_dead = 1};
        }
        frame.now_ms += AI_RETASK_MS - 1U;
        mod_police_ai_tick(&frame);
        if (!mode) {
            assert(ai_routes == 1 && !mod_police_ai_responding(4));
            assert(!mod_police_ai_busy_elsewhere(cop->ref, b->ref));
            ++frame.now_ms;
            mod_police_ai_tick(&frame);
        }
        assert(ai_routes == 2 && mod_police_ai_engaged_with(cop->ref, b->ref));
        assert(!tasks && !entities[4].task_clears);
    }

    PeoPedSnap *p = report_case(2), *cop = add(3, 1.f, 1), *other = add(4, 1.f, 0);
    wanted(4, 2, 704);
    assert(!officers_in_sight(&frame, p->ref, p->pos, 85.f, AVAILABLE, 1));
    assert(officers_in_sight(&frame, other->ref, other->pos, 85.f, AVAILABLE, 1));
    cop->in_vehicle = 1;
    seated = cop->ref;
    entities[3].vehicle = car;
    assert(police_assignment_intercept(cop, NULL, p->ref, p->slot, p->incident_id, frame.now_ms, AI_RETASK_MS));
    assert(mod_police_ai_engaged_with(cop->ref, p->ref) && mod_police_ai_busy_elsewhere(cop->ref, other->ref));
    assert(peo_law_patrol_count(&frame, p, p->pos, 85.f) == 1);
    assert(peo_law_patrol_count(&frame, other, other->pos, 85.f) == 0);
    police_assignment_end_intercept();
    assert(!mod_police_ai_engaged_with(cop->ref, p->ref) &&
           peo_law_patrol_count(&frame, p, p->pos, 85.f) == 0);
    puts("PASS officer cooldown, case and actor replacement, contact and intercept single-case coverage");
}

static void test_police_assignment(void) {
    test_shared_assignments();
    test_direct_report_queue();
    test_direct_report_snapshot_gap();
    test_dispatch_before_binding();
    test_visible_response();
    test_patrol_response();
    test_response_after_withdrawal();
    test_native_travel();
    test_hold_first_shot_ownership();
    test_stale_group_lead();
    test_unrelated_cop_assault();
    test_cordon_handoff();
    test_melee_controls();
    test_reissue_controls();
    test_idle_recruit_and_reassign();
    test_patrol_witness_handoff();
    test_parallel_case_engagement();
    test_armed_suspect_response();
    /* 仅凭目击到一人开火，不得在尚无星级回执时递推同队其他人。 */
    reset();
    mock_gang_order_id = 7;
    add(3, 36, 0);
    add(4, 0, 1);
    entities[2].crew = entities[3].crew = entities[2].shooting = entities[3].armed = 1;
    tick(0);
    tick(250);
    assert(reports == 1 && !dispatches[3] && !area_tasks);
    wanted(2, 3, 711);
    tick(250);
    assert(reports == 2 && dispatches[3] == 1);
    puts("PASS confirmed stars required for nearby gang member without personal evidence");
    test_police_first_attack();
    reset();
    add(3, 32, 0);
    for (int i = 4; i <= 7; ++i) add(i, (float)(i - 5), 1);
    entities[2].shooting = entities[3].shooting = 1;
    hostile = 1;
    tick(0);
    int at_near = 0, at_far = 0;
    for (int i = 4; i <= 7; ++i) {
        at_near += assigned_to(i) == 2;
        at_far += assigned_to(i) == 3;
    }
    assert(at_near == 2 && at_far == 2 && tasks == 4 && !area_tasks);
    tick(1900);
    assert(tasks == 4);

    /* Only cop 4 can reach the far scene. Sending that officer to 2 strands 3. */
    reset();
    add(3, 50, 0);
    add(4, 0, 1);
    add(5, -50, 1);
    entities[2].shooting = entities[3].shooting = 1;
    tick(0);
    assert(assigned_to(4) == 3 && assigned_to(5) == 2);

    /* A witnessed shot outranks closer, unconfirmed blue-circle gunfire. */
    reset();
    add(3, 30, 0);
    add(4, 0, 1);
    frame.active_incidents = 1;
    entities[4].occluded = 2;
    entities[2].shooting = entities[3].shooting = 1;
    page.cfg.ai_max_engaged_cops = 1;
    tick(0);
    assert(tasks == 1 && assigned_to(4) == 3 && !area_tasks);

    /* A late threat can take an idle backup slot at the retry deadline.
     * The officer already fighting must not receive another task. */
    reset();
    add(3, 28, 0);
    add(4, 0, 1);
    add(5, 1, 1);
    entities[2].shooting = 1;
    tick(0);
    assert(assigned_to(4) == 2 && assigned_to(5) == 2);
    entities[4].fighting = 2;
    entities[3].shooting = 1;
    tick(1950);
    assert(tasks == 2);
    tick(50);
    assert(tasks == 3 && assigned_to(4) == 2 && assigned_to(5) == 3);
    entities[5].knocked = 1;
    tick(2100);
    assert(!assigned_to(5) && tasks == 3);
    entities[4].fighting = 1; /* Native task switched to the player. */
    add(6, 5, 1);
    tick(100);
    assert(!assigned_to(4) && assigned_to(6) == 2 && tasks == 4);

    /* A remembered attacker can be defending against a different, later assault. */
    reset();
    add(3, 4, 0);
    add(4, 0, 1);
    entities[2].shooting = 1;
    tick(0);
    assert(assigned_to(4) == 2);
    entities[2].shooting = 0;
    entities[2].victim = frame.player_ref;
    entities[2].damaged_by = 1;
    tick(2100);
    assert(!assigned_to(4) && tasks == 1);

    /* Crew membership and a stale injury alone are not an offence.
     * A witnessed attack is reportable without issuing a task to the crew. */
    reset();
    add(3, 3, 0);
    add(4, 0, 1);
    entities[2].crew = entities[3].crew = 1;
    entities[2].damaged_by = 4;
    entities[4].shooting = 1;
    anchor = hostile = 1;
    tick(0);
    assert(!reports && !tasks && !warnings);
    entities[2].shooting = 1;
    tick(500);
    assert(reports == 1 && dispatches[2] == 1 && !dispatches[3]);
    assert(!assigned_to(4) && !tasks && !warnings); /* Officer is still firing. */
    entities[4].shooting = 0;
    tick(100);
    assert(assigned_to(4) == 2 && target_slot == 2 && tasks == 1 && !area_tasks && !warnings);
    page.cfg.crime_report_gang_members = 0;
    tick(2100);
    assert(!assigned_to(4) && tasks == 1 && !warnings);

    reset();
    add(3, 4, 0);
    add(4, 0, 1);
    entities[2].crew = entities[3].shooting = hostile = 1;
    tick(0);
    assert(!dispatches[2] && dispatches[3] == 1 && target_slot == 3 && !area_tasks);

    /* Direct witnesses classify an actual melee attack, not just a carried weapon. */
    for (int kind = 0; kind < 3; ++kind) {
        reset();
        add(3, 4, 0);
        add(4, 0, 1);
        entities[2].melee_weapon = kind > 0;
        tick(0);
        assert(!reports && !tasks);
        entities[2].armed = kind == 2;
        entities[2].victim = entities[3].p->ref;
        tick(100);
        assert(reports == 1 && entities[2].stars == kind + 1);
        assert(crime == (kind == 0 ? PEO_CRIME_ASSAULT_MELEE : PEO_CRIME_ASSAULT_ARMED));
        assert(assigned_to(4) == (kind ? 2 : 0));
    }
    puts("PASS police coverage, priority, retry handoff, crew isolation and witnessed weapon class");
}
