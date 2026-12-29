/* Exercise the PEO eyewitness timer through the real police, crime and LAW ticks. */
static void assault_fixture(int bystander) {
    reset();
    assert(page.cfg.crime_fallback_report);
    add(3, 4, 0);
    if (bystander) add(4, 7, 0);
    entities[2].victim = entities[3].p->ref;
    entities[3].damaged_by = 2;
}

static void no_direct_report(void) {
    assert(!reports && !raises && !scanner && !clears && !mod_npc_crime_report_total());
    for (unsigned i = 1; i < 16; ++i) assert(!dispatches[i]);
}

static void expect_civilian_report(uint32_t hash, int stars) {
    assert(reports == 1 && raises == 1 && prepare_count == 1);
    assert(entities[2].initial_report_mode == REPORT_SEARCH);
    assert(mod_npc_crime_report_total() == 1 && crime == hash && entities[2].stars == stars);
    for (unsigned i = 1; i < 16; ++i) assert(dispatches[i] == (i == 2));
}

static void test_incident_isolation(void) {
    /* A shot between scans is reportable during another case or its cooldown.
     * Loss of sight after the shot is different from never seeing the shot. */
    enum { OTHER_ACTIVE, OTHER_CLEARED, OTHER_DURING_WAIT, BLOCKED, PLAYER_ONLY };
    for (int mode = OTHER_ACTIVE; mode <= PLAYER_ONLY; ++mode) {
        reset();
        if (mode != PLAYER_ONLY) add(3, 9, 0);
        if (mode == BLOCKED) entities[3].interior = 2;
        frame.active_incidents = mode == OTHER_ACTIVE || mode == OTHER_CLEARED;
        tick(0);
        if (mode == OTHER_CLEARED) frame.active_incidents = 0;
        entities[2].shooting = 1;
        tick(20);
        entities[2].shooting = 0;
        if (mode == PLAYER_ONLY) add(3, 9, 0); /* arrived after the gunshot */
        entities[3].interior = mode == BLOCKED ? 0 : 2;
        if (mode == OTHER_DURING_WAIT) frame.active_incidents = 1;
        tick(80);
        if (mode == OTHER_DURING_WAIT) frame.active_incidents = 0;
        tick(3820);
        assert(!prepare_count);
        no_direct_report();
        tick(100);
        if (mode == BLOCKED || mode == PLAYER_ONLY) {
            tick(4100);
            no_direct_report();
        } else {
            expect_civilian_report(PEO_CRIME_DISCHARGE_GUN, 3);
        }
    }

    /* Any real case or stars on this suspect cancel the pending testimony.
     * The live LAW result can precede the frame's incident and star fields. */
    enum { LAW_ID, SNAPSHOT_ID, STARS, LIVE_ID, LIVE_STARS };
    for (int source = LAW_ID; source <= LIVE_STARS; ++source) {
        reset();
        add(3, 5, 0);
        entities[2].shooting = 1;
        tick(0);
        entities[2].shooting = 0;
        tick(3900);
        switch (source) {
            case LAW_ID: entities[2].native_case = 1; break;
            case SNAPSHOT_ID: wanted(2, 0, 781); break;
            case STARS: wanted(2, 2, 0); break;
            case LIVE_ID: entities[2].incident = 781; break;
            case LIVE_STARS: entities[2].stars = 2; break;
        }
        tick(100);
        assert(!peo_law_case_owned(entities[2].p->ref, 781));
        assert(entities[2].stars == ((source == STARS || source == LIVE_STARS) ? 2 : 0));
        no_direct_report();
        entities[2].native_case = 0;
        wanted(2, 0, 0);
        tick(4100);
        no_direct_report();
    }
    /* A nearby officer busy with another person has not handled this case. */
    reset();
    add(3, 8, 0);
    add(4, 5, 1);
    entities[4].fighting = 1;
    page.cfg.ai_fix_cop_direct_witness = 0;
    entities[2].shooting = 1;
    tick(0);
    entities[2].shooting = 0;
    tick(3900);
    no_direct_report();
    tick(100);
    expect_civilian_report(PEO_CRIME_DISCHARGE_GUN, 3);
    puts("PASS busy officer, brief shot, unrelated incidents and cooldown, existing case and independent stars");
}

static void test_witness_eligibility(void) {
    /* Recheck the original witness throughout the wait. A late arrival cannot
     * inherit testimony even if the original witness becomes eligible again. */
    enum { DEAD_CALLER, CHANGED_CALLER, CUFFED_CALLER, ARRESTED_CALLER, BUSY_CALLER,
           WANTED_CALLER, CREW_CALLER, JACKING_CALLER, NONHUMAN_CALLER, DISTANT_CALLER,
           CHANGED_SUSPECT, SUSPENDED, DISABLED };
    for (int why = DEAD_CALLER; why <= DISABLED; ++why) {
        reset();
        PeoPedSnap *w = add(3, 5, 0);
        entities[2].shooting = 1;
        tick(0);
        entities[2].shooting = 0;
        add(4, 10, 0);
        tick(1000);
        switch (why) {
            case DEAD_CALLER: w->is_dead = 1; break;
            case CHANGED_CALLER: ++w->ref.hi; break;
            case CUFFED_CALLER: w->is_cuffed = 1; break;
            case ARRESTED_CALLER: w->is_being_arrested = 1; break;
            case BUSY_CALLER: w->incident_id = 89; break;
            case WANTED_CALLER: wanted(3, 1, 0); break;
            case CREW_CALLER: entities[3].crew = 1; break;
            case JACKING_CALLER:
                page.cfg.crime_report_carjack = 0;
                entities[3].jacking = 1;
                break;
            case NONHUMAN_CALLER: entities[3].nonhuman = 1; break;
            case DISTANT_CALLER: w->pos.y = 200; break;
            case CHANGED_SUSPECT: ++entities[2].p->ref.hi; break;
            case SUSPENDED: frame.mission_suspended = 1; break;
            case DISABLED: page.cfg.crime_fallback_report = 0; break;
        }
        tick(100);
        w->is_dead = w->is_cuffed = w->is_being_arrested = 0;
        wanted(3, 0, 0);
        entities[3].crew = entities[3].jacking = entities[3].nonhuman = 0;
        w->pos.y = 5;
        frame.mission_suspended = 0;
        page.cfg.crime_fallback_report = 1;
        tick(100);
        tick(4100);
        assert(!prepare_count);
        no_direct_report();
    }
    puts("PASS witness eligibility, late arrivals, identity changes, suspension and opt-out");
}

static void test_assault_witness(void) {
    /* A passive victim needs four consecutive safe seconds after recovering.
     * A renewed attack just before completion resets that person's timer. */
    assault_fixture(0);
    tick(0);
    for (int n = 0; n < 50; ++n) tick(100);
    entities[2].victim = (PeoEntityRef){0};
    entities[3].getting_up = 1;
    tick(200);
    entities[3].getting_up = 0;
    tick(100);
    tick(3800);
    entities[2].victim = entities[3].p->ref;
    tick(100);
    entities[2].victim = (PeoEntityRef){0};
    tick(100);
    tick(3900);
    assert(!prepare_count);
    no_direct_report();
    tick(100);
    expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);

    /* An occupied bystander cannot displace an eligible witness. The original
     * incident position survives movement of the suspect during the wait. */
    assault_fixture(1);
    entities[4].p->incident_id = 22;
    add(5, 8, 0);
    tick(0);
    entities[2].p->pos.y = 3;
    tick(3900);
    no_direct_report();
    tick(100);
    expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);
    LawCase *reported = find_case(entities[2].p->ref);
    assert(reported && reported->last_pos.y == 2);
    wanted(2, 1, 201);
    tick(500);
    assert(position_updates == 1 && updated_pos.y == 2 && !reported->position_pending);

    /* A player can be the victim. Only a bystander can report the assault. */
    for (int seen = 0; seen <= 1; ++seen) {
        reset();
        if (seen) add(3, 4, 0);
        entities[2].victim = frame.player_ref;
        entities[1].damaged_by = 2;
        tick(0);
        entities[2].victim = (PeoEntityRef){0};
        tick(900);
        no_direct_report();
        tick(100);
        if (seen) expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);
        else no_direct_report();
    }

    /* A police sighting before or during the wait takes priority. The civilian
     * must never submit a second case when the four seconds elapse. */
    for (int late = 0; late <= 1; ++late) {
        assault_fixture(1);
        if (late) {
            tick(0);
            tick(3800);
            no_direct_report();
        }
        add(5, 6, 1);
        tick(100);
        assert(reports == 1 && raises == 1 && dispatches[2] == 1);
        assert(crime == PEO_CRIME_ASSAULT_MELEE && !mod_npc_crime_report_total());
        assert(entities[2].initial_report_mode == REPORT_SPOTTED);
        tick(4100);
        assert(reports == 1 && raises == 1 && dispatches[2] == 1);
        assert(!mod_npc_crime_report_total());
    }
    puts("PASS interrupted victim, independent bystander, player victim and police priority");
}

static void test_player_assault_calls(void) {
    /* An eyewitness who saw the punch may call while running away, even
     * after moving a few steps past the original observation radius. */
    reset();
    frame.now_ms = UINT32_MAX - 500U;
    frame.active_incidents = 2;
    PeoPedSnap *w = add(3, 46, 0);
    mock_heading = 3.14159265f; /* Sees the distant assault, then runs away. */
    entities[3].fleeing = 1;
    entities[2].victim = frame.player_ref;
    entities[1].damaged_by = 2;
    tick(0);
    mock_heading = 0;
    w->pos.y += 5;
    tick(900);
    no_direct_report();
    tick(100);
    expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);
    tick(4500);
    expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);

    /* Only a real hit or sustained attack may start testimony. A fleeting swing,
     * a different interior and an old damage flag alone do not qualify. */
    enum { HIT, NO_HIT, OTHER_INTERIOR, OLD_HIT, FAR, FLOOR, CREW, PROVOKED, ALONE };
    for (int mode = HIT; mode <= ALONE; ++mode) {
        reset();
        if (mode != ALONE) {
            w = add(3, 5, 0);
            if (mode == OTHER_INTERIOR) entities[3].interior = 77;
            if (mode == FLOOR) w->pos.z = 6;
            entities[3].crew = mode == CREW;
        }
        if (mode != OLD_HIT) entities[2].victim = frame.player_ref;
        if (mode != NO_HIT) entities[1].damaged_by = 2;
        if (mode == FAR) entities[2].p->pos.y = page.cfg.crime_melee_range + 0.1f;
        if (mode == PROVOKED) entities[2].damaged_by = 1;
        tick(0);
        if (mode == NO_HIT) entities[2].victim = (PeoEntityRef){0};
        tick(1000);
        tick(4000);
        if (mode == HIT) expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);
        else no_direct_report();
    }

    /* A newcomer must see an actual ongoing assault. The new observer
     * cannot inherit the time spent by an injured or occupied one. */
    for (int ongoing = 0; ongoing <= 1; ++ongoing) {
        reset();
        add(3, 5, 0);
        entities[2].victim = frame.player_ref;
        entities[1].damaged_by = 2;
        tick(0);
        tick(800);
        entities[3].fighting = 2;
        if (!ongoing) entities[2].victim = (PeoEntityRef){0};
        add(4, 7, 0);
        tick(100);
        tick(900);
        no_direct_report();
        tick(100);
        if (ongoing) expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);
        else no_direct_report();
    }
    puts("PASS one fleeing roadside caller, verified player hit, blocked assault, no witness and late observer");
}

static void test_case_dispatch_queue(void) {
    for (int direct = 0; direct <= 1; ++direct) {
        reset();
        page.cfg.crime_blip_live = 0;
        tick(0);
        PeoPedSnap *p = entities[2].p;
        delay_dispatch = 1;
        if (direct) peo_law_note_sighting(p);
        assert(peo_law_submit(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
        mod_npc_crime_tick(&frame);
        assert(created == 1 && blip_pos.y == 2 && g_blips[0].spotted == direct);
        wanted(2, 2, 890);
        p->pos.y = 40;
        tick(100);
        assert(created == 1 && g_blips[0].spotted == direct && blip_pos.y == 2);
        assert(modifiers[1] == PEO_BLIP_MOD_BLUE && radii[1] == 22.5f);
    }
    puts("PASS late case preserves a direct police sighting only");
    for (int replaced = 0; replaced < 3; ++replaced) {
        reset();
        tick(0);
        PeoPedSnap *p = entities[2].p;
        delay_dispatch = 1;
        assert(peo_law_submit(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
        assert(reports == 1 && !dispatches[2]);
        wanted(2, 2, 190);
        tick(100);
        if (replaced == 1) wanted(2, 2, 191);
        if (replaced == 2) ++p->ref.hi;
        delay_dispatch = 0;
        tick(200);
        tick(400);
        assert(reports == 1 && dispatches[2] == !replaced);
        assert(!warnings && created - removed == !replaced && !g_blips[0].spotted);
    }
    puts("PASS late LAW id with no coordinate dispatch, stale subject or replacement case");
}

static void test_observed_only_marker(void) {
    for (int legacy = 0; legacy <= 1; ++legacy) {
        reset();
        page.cfg.law_last_seen_search = !legacy;
        page.cfg.crime_blip_live = 0;
        frame.active_incidents = 1;
        wanted(2, 2, 70);
        PeoPedSnap *cop = add(3, 14, 1);
        tick(0);
        assert(!created && !warnings); /* An officer looking away cannot supply a position. */
        mock_heading = 3.14159265f;
        tick(100);
        assert(created == 1 && !removed && blip_pos.y == 2 && g_blips[0].spotted);
        mock_heading = 0;
        entities[2].p->pos.y = 6;
        tick(100);
        assert(blip_pos.y == 2 && !removed);
        assert(styles[1] == PEO_BLIP_STYLE_RADIUS && modifiers[1] == PEO_BLIP_MOD_BLUE && g_blips[0].spotted);
        tick(5000);
        assert(created == 1 && !removed && !warnings && !g_blips[0].spotted && blip_pos.y == 2);
        assert(styles[1] == PEO_BLIP_STYLE_RADIUS && modifiers[1] == PEO_BLIP_MOD_BLUE);
        cop->pos.y = 0;
        tick(800);
        assert(created == 1 && g_blips[0].spotted && blip_pos.y == 6);
        entities[3].occluded = 2;
        entities[2].p->pos.y = 16;
        tick(100);
        assert(blip_pos.y == 6 && !warnings && !position_updates);
        entities[2].spotted = 1;
        tick(2500);
        assert(!removed && !g_blips[0].spotted && blip_pos.y == 6);
        entities[3].occluded = 0;
        tick(350);
        assert(blip_pos.y == 16 && created == 1 && !removed && g_blips[0].spotted);
        assert(modifiers[1] == PEO_BLIP_MOD_BLUE && radii[1] == 22.5f);
        wanted(2, 0, PEO_INCIDENT_NONE);
        tick(10);
        assert(removed == created);
        assert(!crime_search_tracks(entities[2].p->slot));
    }
    puts("PASS blue core ring freezes through sight loss, rejects stale native visibility and resumes in place");
}

static void test_witness_prepare_race(void) {
    /* Preparation may fail, recycle either person, start a real case, replace
     * the component owner, or raise wanted level before the final submission. */
    for (int fault = 1; fault <= 7; ++fault) {
        reset();
        add(3, 4, 0);
        entities[2].shooting = 1;
        tick(0);
        entities[2].shooting = 0;
        prepare_fault = fault;
        tick(4000);
        assert(prepare_count == 1);
        no_direct_report();
    }
    puts("PASS witness and suspect identity, component owner and case rechecked before submission");
}

static void test_report_controls(void) {
    /* Weapon ownership alone cannot trigger a report. An opted-in armed
     * fight uses the gun witness radius and the configured shooting stars. */
    enum { OFF, ARMED_ONLY, NO_GUN, NO_WITNESS, FLEEING, FIGHT, OPT_OUT };
    for (int mode = OFF; mode <= OPT_OUT; ++mode) {
        reset();
        assert(!page.cfg.crime_report_armed);
        page.cfg.crime_report_armed = mode != OFF;
        page.cfg.crime_report_melee = 0;
        page.cfg.crime_stars_shooting = 4;
        page.cfg.crime_fallback_ms = 1300;
        page.cfg.crime_notify_detail = 1;
        if (mode != NO_WITNESS) add(3, 60, 0);
        mock_heading = 3.14159265f; /* distant armed combat, before the first shot */
        entities[2].armed = mode != NO_GUN;
        entities[2].fighting = mode != ARMED_ONLY;
        entities[2].fleeing = mode == FLEEING;
        tick(0);
        entities[2].fighting = 0;
        if (mode == OPT_OUT) page.cfg.crime_report_armed = 0;
        tick(1200);
        no_direct_report();
        tick(100);
        if (mode == FIGHT) {
            expect_civilian_report(PEO_CRIME_ASSAULT_ARMED, 4);
            assert(report_notices == 1 && strstr(last_report_notice, "持枪交战"));
        } else {
            no_direct_report();
            assert(!report_notices);
        }
    }
    for (int strict = 0; strict <= 1; ++strict) {
        for (int blocked = 0; blocked < 3; ++blocked) {
            reset();
            add(3, 10, 0);
            page.cfg.crime_require_los = (uint8_t)strict;
            entities[3].p->pos.z = blocked == 1 ? 5.1f : 5.f;
            entities[3].interior = blocked == 2 ? 2 : 0;
            entities[2].shooting = 1;
            tick(0);
            entities[2].shooting = 0;
            tick(4000);
            assert(reports == (!strict || !blocked));
        }
    }
    /* Looser LOS settings do not let a victim report while under attack. */
    assault_fixture(0);
    page.cfg.crime_require_los = 0;
    page.cfg.crime_fallback_ms = 0;
    tick(0);
    tick(1000);
    no_direct_report();
    entities[2].victim = (PeoEntityRef){0};
    tick(100);
    expect_civilian_report(PEO_CRIME_ASSAULT_MELEE, 1);

    for (int extended = 0; extended <= 1; ++extended) {
        assault_fixture(1);
        entities[3].p->pos.y = 9;
        page.cfg.crime_melee_range = extended ? 8.f : 6.f;
        tick(0);
        tick(4000);
        assert(reports == extended);
    }
    /* A wanted player can opt out of civilian calls. A police witness
     * continues to use the direct channel even while that option is off. */
    for (int mode = 0; mode < 4; ++mode) {
        reset();
        add(3, 5, mode == 3);
        frame.player_wanted_level = mode == 2 ? 0 : 2;
        page.cfg.crime_when_wanted = mode == 1;
        entities[2].shooting = 1;
        tick(0);
        entities[2].shooting = 0;
        frame.player_wanted_level = 2;
        tick(100);
        frame.player_wanted_level = 0;
        tick(4000);
        assert(reports == (mode == 1 || mode == 3));
        assert(!dispatches[1]);
    }
    puts("PASS witness armed combat, line of sight, elevation, safety, melee range and player wanted control");
}

static void test_report_handoffs(void) {
    for (int one = 0; one <= 1; ++one) {
        reset();
        assert(page.cfg.crime_one_circle == 0);
        page.cfg.crime_one_circle = one;
        page.cfg.crime_fallback_ms = 0;
        add(3, 5, 0);
        add(4, 8, 0);
        entities[2].shooting = entities[3].shooting = 1;
        tick(0);
        tick(300);
        assert(reports == 2 - one && dispatches[2] && dispatches[3] == !one);
    }
    reset();
    page.cfg.crime_one_circle = 1;
    page.cfg.crime_post_circle_cd_ms = 1500;
    page.cfg.crime_fallback_ms = 0;
    add(3, 5, 0);
    frame.active_incidents = 1;
    entities[2].shooting = 1;
    tick(0);
    frame.active_incidents = 0;
    tick(100);
    tick(1400);
    no_direct_report();
    tick(100);
    expect_civilian_report(PEO_CRIME_DISCHARGE_GUN, 3);

    reset();
    page.cfg.crime_when_wanted = 0;
    page.cfg.crime_fallback_ms = 0;
    add(3, 5, 0);
    entities[1].native_case = 1; /* The player's incident can precede their stars. */
    entities[2].shooting = 1;
    tick(0);
    no_direct_report();
    entities[1].native_case = 0;
    tick(100);
    expect_civilian_report(PEO_CRIME_DISCHARGE_GUN, 3);

    enum { DISABLED, TOO_FAR, WALL, STUNNED, BUSY, ARREST, IDLE, LEFT, BOUND, TIMEOUT };
    for (int mode = DISABLED; mode <= TIMEOUT; ++mode) {
        reset();
        page.cfg.ai_enabled = 0; /* Isolate a native police response. */
        page.cfg.crime_fallback_ms = 0;
        if (mode == DISABLED) page.cfg.crime_skip_cop_radius = 0.f;
        add(3, 5, 0);
        add(4, mode == TOO_FAR ? 12 : 3, 1);
        entities[2].shooting = 1;
        entities[4].fighting = mode == BUSY ? 3 : mode == IDLE ? 0 : 2;
        entities[4].occluded = mode == WALL ? 2 : 0;
        entities[4].stunned = mode == STUNNED;
        entities[4].arresting = mode == ARREST;
        tick(0);
        entities[2].shooting = 0;
        if (mode < LEFT) {
            expect_civilian_report(PEO_CRIME_DISCHARGE_GUN, 3);
            continue;
        }
        no_direct_report();
        if (mode == LEFT) entities[4].occluded = 2;
        if (mode == BOUND) entities[2].native_case = 1;
        tick(100);
        if (mode == LEFT) expect_civilian_report(PEO_CRIME_DISCHARGE_GUN, 3);
        else {
            tick(800);
            no_direct_report();
            tick(100);
            assert(reports == (mode == TIMEOUT));
        }
    }
    puts("PASS optional single incident, player incident, police line of sight, handoff and timeout");
}

static void test_report_capacity_and_notice(void) {
    for (int mode = 0; mode < 3; ++mode) {
        reset();
        assert(page.cfg.crime_max_tracked == 16);
        int cap = mode==0 ? 1 : 9;
        if (mode<2) page.cfg.crime_max_tracked = (uint8_t)cap;
        for (int i = 2; i <= 10; ++i) {
            if (i != 2) add(i, (float)i, 0);
            entities[i].crew = entities[i].shooting = 1;
        }
        add(11, 11, 0);
        tick(0);
        for (int i = 2; i <= 10; ++i) entities[i].shooting = 0;
        tick(4000);
        for (int t = 1; t < cap; ++t) tick(300);
        assert(reports == cap && dispatches[2] && !dispatches[11]);
        assert(report_notices == 1 && !strcmp(last_report_notice, "他人犯罪行为已上报"));
        assert(dispatches[10] == (cap == 9));
    }
    /* An available fourth witness can report even if the first three are
     * interrupted. Only one notification may consume the HUD interval. */
    reset();
    for (int i = 3; i <= 6; ++i) {
        add(i, (float)i, 0);
        entities[i].fighting = i < 6;
    }
    page.cfg.crime_stars_carjack = 4;
    page.cfg.crime_notify_cd_ms = 2000;
    page.cfg.crime_fallback_ms = 0;
    page.cfg.crime_notify_detail = 1;
    entities[2].jacking = 1;
    tick(0);
    expect_civilian_report(PEO_CRIME_CARJACK, 4);
    assert(report_notices == 1 && strstr(last_report_notice, "抢劫车辆"));
    for (int i = 7; i <= 10; ++i) {
        add(i, (float)i, 0);
        entities[i].shooting = 1;
        if (i == 9) report_hud_busy = 1;
        if (i == 10) { report_hud_busy = 0; page.cfg.crime_notify = 0; }
        tick(i <= 8 ? 1000 : 2000);
        assert(reports == i - 5 && report_notices == (i == 7 ? 1U : 2U));
    }
    assert(strstr(last_report_notice, "开枪"));

    for (int detail = 0; detail <= 1; ++detail) {
        reset();
        report_chinese = 0;
        page.cfg.crime_notify_detail = detail;
        page.cfg.crime_fallback_ms = 0;
        add(3, 5, 0);
        entities[2].shooting = 1;
        tick(0);
        assert(report_notices == 1);
        assert(!strcmp(last_report_notice, detail ? "NPC gunfire reported" : "NPC Crime Reported"));
    }

    reset();
    page.cfg.crime_retry_ms = 1250;
    const PeoPedSnap *s = entities[2].p;
    uint32_t start = UINT32_MAX - 200;
    remember_report(s, start);
    assert(recently_reported(s, start + 1249U));
    assert(!recently_reported(s, start + 1250U));
    PeoPedSnap recycled = *s;
    ++recycled.ref.hi;
    assert(!recently_reported(&recycled, start + 50U));
    page.cfg.crime_retry_ms = 0;
    assert(!recently_reported(s, start));
    puts("PASS witness cap, parallel testimony, carjack stars, HUD priority and cooldown wrap");
}

static void test_peo_witness_cases(void) {
    test_report_controls();
    test_report_handoffs();
    test_report_capacity_and_notice();
    test_witness_prepare_race();
    test_incident_isolation();
    test_witness_eligibility();
    test_assault_witness();
    test_player_assault_calls();
    test_case_dispatch_queue();
    test_observed_only_marker();

    /* Even a safe witness cannot report a hit and run until the driver leaves. */
    PeoPedSnap *p = traffic_fixture();
    tick(0);
    entities[3].damaged_by = (int)car.lo;
    tick(100);
    tick(4000);
    no_direct_report();
    p->pos.y += 18;
    tick(100);
    expect_civilian_report(PEO_CRIME_HIT_AND_RUN, 2);
    LawCase *reported = find_case(p->ref);
    assert(reported && reported->last_pos.y == 16);

    /* Independent witnesses can finish on the same frame. Dispatching the
     * first case must not erase or defer the other person's testimony. */
    reset();
    add(3, 4, 0);
    add(4, 5, 0);
    add(5, 6, 0);
    entities[2].crew = entities[2].shooting = entities[3].jacking = 1;
    entities[4].occluded = 3;
    entities[5].occluded = 2;
    tick(0);
    entities[2].shooting = entities[3].jacking = 0;
    tick(3900);
    no_direct_report();
    tick(100);
    assert(reports == 1 && raises == 1 && prepare_count == 1);
    tick(300);
    assert(reports == 2 && raises == 2 && prepare_count == 2);
    assert(mod_npc_crime_report_total() == 2 && dispatches[2] == 1 && dispatches[3] == 1);
    assert(!dispatches[1] && !dispatches[4] && !dispatches[5]);
    assert(entities[2].stars == 3 && entities[3].stars == 2);
    puts("PASS delayed hit-and-run departure and two independent reports in one frame");
}
