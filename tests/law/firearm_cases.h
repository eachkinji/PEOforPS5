/* Exercise the actual evidence, police, report and LAW passes through tick(). */
static void firearm_scene(int order, float distance) {
    reset();
    mock_hold_mode = order == 2;
    mock_gang_active = order != 0;
    mock_gang_order_id = order ? 6 : 0;
    entities[2].crew = order != 0;
    entities[2].armed = 1;
    entities[2].p->pos.y = distance;
    add(3, 0.f, 1); /* heading zero faces +Y */
}

static void test_firearm_cases(void) {
    firearm_scene(0, 12.f);
    frame.duty_buddy = entities[3].p->ref;
    tick(0);
    assert(reports == 1 && officer_submit == 1 && !tasks && !mod_police_ai_engaged_count());

    /* No shots, damage, combat or existing cases. Same rule for a passerby,
     * a normal hit order and a hold order, including the exact boundary. */
    for (int order = 0; order < 3; ++order) {
        firearm_scene(order, 35.f);
        tick(0);
        assert(reports == 1 && raises == 1 && entities[2].stars == 3);
        assert(crime == PEO_CRIME_ASSAULT_ARMED && entities[2].initial_report_mode == REPORT_SPOTTED);
        assert(!mod_npc_crime_report_total() && !report_notices);
        tick(100);
        wanted(2, 3, 901);
        tick(250);
        tick(250);
        assert(reports == 1 && raises == 1 && peo_law_case_owned(entities[2].p->ref, 901));

        for (int reason = 0; reason < 5; ++reason) {
            firearm_scene(order, 12.f);
            if (reason == 0) entities[2].p->pos.y = 35.01f;
            if (reason == 1) entities[3].p->is_dead = 1;
            if (reason == 2) entities[3].occluded = 2;
            if (reason == 3) page.cfg.ai_fix_cop_direct_witness = 0;
            if (reason == 4) entities[3].interior = 77;
            tick(0);
            tick(250);
            assert(!reports && !raises && !crime_reports_pending() && !tasks);
        }
    }

    for (int reason = 0; reason < 9; ++reason) {
        firearm_scene(0, 8.f);
        PeoPedSnap *p = entities[2].p;
        if (reason == 0) p->is_cop = 1;
        if (reason == 1) p->is_dead = 1;
        if (reason == 2) p->is_cuffed = 1;
        if (reason == 3) p->is_being_arrested = 1;
        if (reason == 4) entities[2].nonhuman = 1;
        if (reason == 5) entities[3].stunned = 1;
        if (reason == 6) { entities[2].armed = 0; entities[2].melee_weapon = 1; }
        if (reason == 7) { p->in_vehicle = 1; entities[2].vehicle = car; }
        if (reason == 8) { p->is_partner = 1; frame.partner_ref = p->ref; }
        tick(0);
        assert(!reports && !raises && !crime_reports_pending());
    }

    /* LOS plus distance is sufficient even if body heading still
     * reflects the car or a previous task. Keep scanning past a blocked cop. */
    for (int order = 0; order < 3; ++order) {
        firearm_scene(order, 35.f);
        page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
        mock_heading = 3.14159265f;
        entities[3].p->in_vehicle = 1;
        add(4, 32.f, 1);
        entities[4].occluded = 2;
        tick(0);
        assert(officer_submit == 1 && reports == 1 && !tasks);
        assert(entities[2].initial_report_mode == REPORT_SPOTTED);
    }
    /* A script-managed police observer must never receive an assignment. */
    for (int mode = 0; mode < 6; ++mode) {
        firearm_scene(1, 10.f);
        frame.witness_cops = entities[3].p;
        frame.witness_cop_count = 1;
        --frame.ped_count;
        frame.cop_count = 0;
        if (mode == 5) frame.witness_cop_count = PEO_MAX_SCANNED_PEDS;
        if (mode == 1) entities[3].occluded = 2;
        if (mode == 2) frame.mission_suspended = 1;
        if (mode == 3) ++entities[3].interior;
        if (mode == 4) entities[2].shooting = 1;
        tick(0);
        assert(reports == (mode == 0 || mode == 4) && !tasks && !mod_police_ai_engaged_count());
        assert(officer_submit == (unsigned)reports);
    }
    for (int bound = 0; bound < 2; ++bound) {
        firearm_scene(1, 33.f);
        page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
        peo_law_frame_begin(&frame);
        PeoPedSnap *p = entities[2].p;
        prepare_fault = 16;
        assert(peo_law_submit_accomplice(&frame, p->ref, (PeoVec3){.y=60.f}, 123, 1, 1) ==
               PEO_LAW_DISPATCH_REQUESTED);
        if (bound) wanted(2, 1, 933);
        tick(300);
        assert(reports == 1 && raises == 1 + bound && !peo_law_is_accomplice(p));
        assert(peo_law_witnessed_now(p) && find_case(p->ref)->last_seen_pos.y == 33.f);
        if (!bound) { wanted(2, 1, 933); tick(300); }
        assert(raises == 2 && entities[2].stars == 3);
        wanted(2, 3, 933);
        tick(600);
        assert(reports == 1 && raises == 2 && dispatches[2] == 1 && !tasks);
    }
    /* Actual gunfire must retain its own crime, even at close range. */
    firearm_scene(1, 10.f);
    entities[2].shooting = 1;
    tick(0);
    assert(reports == 1 && crime == PEO_CRIME_DISCHARGE_GUN && !crime_reports_pending());

    /* A failed component attach backs off only passive carry. A fresh shot
     * must still be reportable next frame, before that cooldown expires. */
    firearm_scene(1, 8.f);
    prepare_fault = 1;
    tick(0);
    tick(100);
    assert(prepare_count == 1 && !reports && !crime_reports_pending());
    prepare_fault = 0;
    entities[2].shooting = 1;
    tick(100);
    assert(prepare_count == 2 && reports == 1 && crime == PEO_CRIME_DISCHARGE_GUN);
    firearm_scene(1, 8.f);
    prepare_fault = 1;
    tick(0);
    prepare_fault = 0;
    tick(999);
    assert(!reports);
    tick(1);
    assert(reports == 1 && prepare_count == 2);

    /* The targeted officer reports immediately and draws under
     * native control. A second officer is still free to engage. */
    for (int support = 0; support < 2; ++support) {
        firearm_scene(1, 12.f);
        entities[2].shooting = 1;
        entities[2].fighting = 3;
        entities[3].damaged_by = 2;
        if (support) add(4, -1.f, 1);
        tick(0);
        assert(reports == 1 && crime == PEO_CRIME_COP_DEADLY && !assigned_to(3));
        assert(tasks == support && (!support || assigned_to(4) == 2));
        tick(499);
        assert(!assigned_to(3) && tasks == support && reports == 1);
        if (support) entities[3].fighting = 2;
        tick(1);
        assert(tasks == 1 && assigned_to(3) == (support ? 0 : 2));
    }

    /* After case binding and re-identification, passive carry must not turn
     * a second idle member beyond both radii into a jointly witnessed shooter. */
    firearm_scene(1, 10.f);
    add(4, 51.f, 0);
    entities[4].armed = entities[4].crew = 1;
    tick(0);
    assert(reports == 1 && !tasks);
    wanted(2, 3, 903);
    tick(250);
    tick(250);
    assert(reports == 1 && !entities[4].stars && !crime_reports_pending());
    entities[4].p->pos.y = 35.f;
    tick(250);
    assert(reports == 2 && entities[4].stars == 3);

    /* A native case belongs to the game. Mere visibility cannot file another. */
    firearm_scene(0, 15.f);
    wanted(2, 3, 902);
    tick(0);
    tick(300);
    assert(!reports && !raises && !peo_law_case_owned(entities[2].p->ref, 902));

    /* Two witnesses and two unrelated suspects. Replacing just the second
     * actor while waiting must not transfer the original witness's evidence. */
    for (int replace = 0; replace <= 1; ++replace) {
        firearm_scene(0, 10.f);
        PeoPedSnap *second = add(4, 14.f, 0);
        entities[4].armed = 1;
        add(5, -1.f, 1);
        tick(0);
        assert(reports == 1 && entities[2].stars == 3 && crime_reports_pending());
        entities[4].armed = 0;
        if (replace) ++second->ref.hi;
        tick(249);
        assert(reports == 1);
        tick(1);
        assert(reports == 2 - replace && raises == reports && !crime_reports_pending());
        assert(entities[4].stars == (replace ? 0 : 3));
    }
    puts("PASS visible firearms at 35m, independent of orders, sight, identity and case isolation");
}
