/* End-to-end policy checks with the same frame order as the game. */
static PeoPedSnap *native_open(int mode, int stars) {
    reset();
    page.cfg.pursuit_response_mode = (uint8_t)mode;
    prepare_fault = 16; /* The first valid LAW id is zero. */
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, stars, stars == 1));
    wanted(2, stars, 912);
    frame.player_on_duty = 1;
    entities[2].on_screen = 1;
    tick(500);
    assert(peo_law_case_owned(p->ref, 912));
    return p;
}

static void test_native_response_cases(void) {
    for (int mode = 1; mode <= 4; ++mode) {
        reset();
        page.cfg.pursuit_response_mode = (uint8_t)mode;
        prepare_fault = 16;
        PeoPedSnap *p = entities[2].p;
        entities[2].shooting = 1;
        add(3, -4, 1);
        tick(0);
        int first = mode != PEO_RESPONSE_NATIVE;
        assert(reports == 1 && dispatches[2] == first && !tasks && !area_tasks);
        wanted(2, 3, 911);
        entities[2].shooting = 0;
        entities[2].on_screen = 1;
        p->pos.y = 11.f;
        tick(500);
        assert(position_updates == (mode >= PEO_RESPONSE_SIGHT));
        assert(peo_law_search_center(p).y == 11.f && dispatches[2] == first);
        p->pos.y = 12.f;
        tick(250);
        assert(position_updates == (mode >= PEO_RESPONSE_SIGHT));
        tick(250);
        assert(position_updates == 2 * (mode >= PEO_RESPONSE_SIGHT));
        entities[2].on_screen = 0;
        frame.ped_count = 2;
        p->pos.y = 70.f;
        page.cfg.law_last_seen_search = 0;
        tick(61000);
        assert(!tasks && !drives && !area_tasks && !clears && dispatches[2] == first);
        assert(peo_law_search_center(p).y == 12.f && position_updates == 2 * (mode >= PEO_RESPONSE_SIGHT));
        assert(raises == 1 && mod_pursuit_active_count() == 1);
    }
    /* Pure A/B/C do not replay missing reports. Only the guarded fallback may
     * recover a genuine unbound offence. Complicity never invents a crime. */
    for (int variant = 1; variant <= 5; ++variant) {
        reset();
        page.cfg.pursuit_response_mode = variant < 4 ? (uint8_t)variant : PEO_RESPONSE_ASSISTED;
        peo_law_frame_begin(&frame);
        PeoPedSnap *p = entities[2].p;
        if (variant == 5)
            assert(peo_law_submit_accomplice(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
        else assert(peo_law_report(&frame, p->ref, p->pos, 123, 2, 0));
        wanted(2, 2, PEO_INCIDENT_NONE);
        if (variant == 4) recovery = 1;
        tick(LAW_CASE_RECOVERY_MS);
        tick(500);
        assert(!dispatches[2] && raises == 1 && recovery == (variant == 4 ? 2 : 0));
    }
    reset();
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    frame.player_wanted_level = 1;
    entities[1].native_case = 1;
    prepare_fault = 16;
    peo_law_frame_begin(&frame);
    PeoPedSnap *shared_player = entities[2].p;
    assert(peo_law_report(&frame, shared_player->ref, shared_player->pos, 123, 3, 0));
    wanted(2, 3, 915);
    entities[2].on_screen = 1;
    shared_player->pos.y = 22.f;
    tick(2000);
    assert(!dispatches[2] && !position_updates && !tasks && !clears);
    for (int shared = 0; shared <= 1; ++shared) {
        PeoPedSnap *p = native_open(PEO_RESPONSE_SIGHT, 3);
        PeoPedSnap *q = add(3, 6.f, 0);
        prepare_fault = shared ? 16 : 0;
        assert(peo_law_report(&frame, q->ref, q->pos, 123, 3, 0));
        if (!shared) entities[3].native_case = 2; /* late receipt */
        wanted(3, 3, 913);
        tick(2000);
        assert(reports == 2 && dispatches[2] == 1 && dispatches[3] == !shared);
        int updates = position_updates;
        p->pos.y = 13.f;
        tick(600);
        assert(position_updates == updates + !shared);
        entities[2].native_case = 7;
        p->pos.y = 16.f;
        tick(600);
        assert(position_updates == updates + !shared && dispatches[2] == 1 && !clears);
    }
    for (int mode = 1; mode <= 4; ++mode) {
        PeoPedSnap *p = native_open(mode, 3);
        tick(14999);
        assert(dispatches[2] == (mode != PEO_RESPONSE_NATIVE));
        tick(501);
        int expected = (mode != PEO_RESPONSE_NATIVE) + (mode == PEO_RESPONSE_ASSISTED);
        assert(dispatches[2] == expected);
        tick(31000);
        tick(31000);
        assert(dispatches[2] == expected && !clears && !tasks);
        assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 912, 1));
        assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 912, 0));
    }
    for (int same = 0; same <= 1; ++same) {
        PeoPedSnap *p = native_open(PEO_RESPONSE_ASSISTED, 3);
        PeoPedSnap *q = add(3, 15.f, 0);
        entities[2].rel_group = entities[3].rel_group = 0x55AA1122U;
        mock_gang_order_id = 73;
        entities[2].crew = entities[3].crew = same;
        prepare_fault = 0;
        assert(peo_law_report(&frame, q->ref, q->pos, 123, 3, 0));
        entities[3].native_case = 2;
        entities[3].on_screen = 1;
        wanted(3, 3, 913);
        tick(2000);
        assert(group_test_shared(p, q) == same);
        PeoPedSnap other_case = *p;
        ++other_case.incident_id;
        assert(!crime_group_scene(&other_case));
        tick(16000);
        tick(1500);
        tick(32000);
        assert(dispatches[2] + dispatches[3] == 4 - same);
    }
    reset();
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    anchor = 1;
    entities[2].p->pos.y = 24.f;
    add(3, 19.f, 1);
    tick(0);
    entities[2].p->pos.y = 21.f;
    tick(500);
    assert(mod_police_ai_engaged_count() == 1);
    anchor = 0;
    tick(1);
    assert(!mod_police_ai_engaged_count() && !entities[3].task_clears);
    PeoPedSnap *p = native_open(PEO_RESPONSE_ASSISTED, 3);
    tick(8000);
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    tick(32000);
    assert(dispatches[2] == 2);
    p = native_open(PEO_RESPONSE_ASSISTED, 1);
    p->is_cuffed = 1;
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){.active=1, .cuffed=1,
        .suspect_ref=p->ref, .suspect_slot=p->slot};
    tick(17000);
    assert(dispatches[2] == 1 && peo_law_request_transport(&frame, p->ref, p->pos, 912));
    assert(dispatches[2] == 2);
    puts("PASS native modes, real sight, shared and distinct LAW, stall guard, explicit backup and transport");
}
