/* Run the actual duty module against the real case, dispatch and police ledgers. */
static int32_t *duty_model(void) {
    mod_duty_publish(&frame, &page.tel.phone);
    return page.tel.phone.value;
}

static void duty_start(void) {
    page.cfg.fruitbasket_enabled = page.cfg.vcpd_phone_app_enabled = page.cfg.vcpd_enabled = 1;
    int key = duty_model()[PH_DUTY_KEY];
    assert((key & 1) && mod_duty_command(&frame, PH_DUTY_SET, key));
    assert(!mod_duty_command(&frame, PH_DUTY_SET, key));
    assert(frame.player_on_duty && duty_model()[PH_DUTY_ACTIVE]);
}

static void duty_permissions(void) {
    reset();
    page.cfg.fruitbasket_enabled = page.cfg.vcpd_phone_app_enabled = page.cfg.vcpd_enabled = 1;
    assert(!duty_model()[PH_DUTY_ACTIVE] && !frame.player_on_duty);
    int old_key = duty_model()[PH_DUTY_KEY];
    ++frame.player_ref.hi;
    assert(!mod_duty_command(&frame, PH_DUTY_SET, old_key));
    --frame.player_ref.hi;
    assert(!mod_duty_command(&frame, PH_DUTY_SET, old_key));
    assert(duty_model()[PH_DUTY_KEY] != old_key);
    assert(!mod_duty_command(&frame, PH_DUTY_SET, 2));
    int key = duty_model()[PH_DUTY_KEY];
    mock_gang_active = 1;
    assert(!mod_duty_command(&frame, PH_DUTY_SET, key) && duty_model()[PH_DUTY_REASON] == DUTY_GANG);
    mock_gang_active = 0;
    duty_gang_call = 81;
    assert(duty_model()[PH_DUTY_REASON] == DUTY_GANG);
    duty_gang_call = 0;
    key = duty_model()[PH_DUTY_KEY];
    duty_phone_busy = 1;
    assert(!mod_duty_command(&frame, PH_DUTY_SET, key) && duty_model()[PH_DUTY_REASON] == DUTY_CALL);
    duty_phone_busy = 0;
    key = duty_model()[PH_DUTY_KEY];
    entities[1].native_case = 1; /* Native ID zero is a real incident. */
    assert(!mod_duty_command(&frame, PH_DUTY_SET, key) && duty_model()[PH_DUTY_REASON] == DUTY_PLAYER_CASE);
    entities[1].native_case = 0;
    duty_start();
    duty_phone_busy = 1; /* Ordinary VCPD remains usable during a shift. */
    mod_duty_update(&frame);
    assert(frame.player_on_duty);
    duty_phone_busy = 0;
    frame.player_wanted_level = 1;
    mod_duty_update(&frame);
    assert(!frame.player_on_duty && duty_model()[PH_DUTY_REASON] == DUTY_WANTED);
    assert(!shield_clears && !shield_ignore && !shield_suppress && !shield_action);
    for (int i = 0; i < 8; ++i) {
        reset();
        duty_start();
        switch (i) {
            case 0: frame.player_valid = 0; valid_world = 0; break;
            case 1: ++frame.player_ref.hi; break;
            case 2: entities[1].p->is_dead = 1; break;
            case 3: frame.mission_suspended = 1; break;
            case 4: page.cfg.fruitbasket_enabled = 0; break;
            case 5: page.shutdown_req = 1; break;
            case 6: entities[1].native_case = 78; break;
            case 7: page.cfg.vcpd_enabled = 0; break;
        }
        mod_duty_update(&frame);
        assert(!frame.player_on_duty && !duty_model()[PH_DUTY_ACTIVE]);
        assert(!reports && !tasks && !clears);
    }
    puts("PASS duty entry/exit guards, ordinary calls, native player incident 0 and player generation");
}

static void duty_concurrent_cases(void) {
    PeoPedSnap *a = report_case(3);
    PeoPedSnap *b = add(3, 30, 0);
    frame.now_ms += 300;
    assert(peo_law_submit_officer(&frame, b->ref, b->pos, PEO_CRIME_CARJACK, 2, 0));
    duty_start();
    int32_t *v = duty_model();
    assert(v[PH_DUTY_COUNT] == 2 && !v[PH_DUTY_SELECTED]);
    int first = v[PH_DUTY_AT(0, DUTY_TOKEN)], second = v[PH_DUTY_AT(1, DUTY_TOKEN)];
    assert(first > 0 && second > 0 && first != second);
    assert(v[PH_DUTY_AT(1, DUTY_STATE)] == DUTY_PENDING && v[PH_DUTY_AT(1, DUTY_KIND)] == 4);
    assert(!mod_duty_command(&frame, PH_DUTY_FOCUS, second));
    assert(!report_notices);
    page.cfg.crime_notify_detail = 1;
    wanted(3, 2, 703);
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_AT(1, DUTY_TOKEN)] == second);
    assert(report_notices == 1 && strstr(last_report_notice, "劫车") && strstr(last_report_notice, "北 30米"));
    assert(mod_duty_command(&frame, PH_DUTY_FOCUS, second));
    assert(duty_model()[PH_DUTY_AT(0, DUTY_TOKEN)] == second && v[PH_DUTY_SELECTED] == second);
    assert(!mod_duty_command(&frame, PH_DUTY_LEAVE, first));
    assert(mod_duty_command(&frame, PH_DUTY_FOCUS, first));
    assert(duty_model()[PH_DUTY_SELECTED] == first);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, second));
    assert(reports == 2 && raises == 2 && dispatches[2] == 1 && dispatches[3] == 1 && !tasks);
    entities[2].on_screen = 1;
    a->pos = (PeoVec3){-30, 40, 0};
    frame.now_ms += 500;
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_VISIBLE);
    assert(v[PH_DUTY_AT(0, DUTY_METERS)] == 50 && v[PH_DUTY_AT(0, DUTY_BEARING)] == 7);
    assert(report_notices == 1);
    entities[1].occluded = 2;
    a->pos = (PeoVec3){200, 0, 0};
    frame.now_ms += LAW_REINFORCE_GAP_MS;
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_SEARCH);
    assert(report_notices == 2 && strstr(last_report_notice, "最后目击") && strstr(last_report_notice, "西北 50米"));
    assert(v[PH_DUTY_AT(0, DUTY_METERS)] == 50 && v[PH_DUTY_AT(0, DUTY_BEARING)] == 7);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first));
    entities[1].occluded = 0;
    page.cfg.law_dynamic_backup = 0;
    page.cfg.vcpd_max_reinforce = 1;
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_AT(0, DUTY_METERS)] == 200);
    alternate_target = 3;
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first));
    alternate_target = 0;
    assert(mod_duty_command(&frame, PH_DUTY_BACKUP, first));
    assert(duty_model()[PH_DUTY_AT(0, DUTY_SUPPORT)] == DUTY_REQUESTED);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first));
    frame.now_ms += LAW_REINFORCE_GAP_MS;
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first)); /* shared per-case cap */
    assert(dispatches[2] == 2 && dispatches[3] == 1);
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){.active=1, .suspect_slot=a->slot,
        .suspect_ref=a->ref, .cop_slot=9};
    assert(duty_model()[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_CUSTODY);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first));
    assert(mod_duty_command(&frame, PH_DUTY_LEAVE, first));
    assert(!duty_model()[PH_DUTY_SELECTED] && v[PH_DUTY_COUNT] == 2);
    assert(mod_duty_command(&frame, PH_DUTY_SET, v[PH_DUTY_KEY]));
    assert(!duty_model()[PH_DUTY_COUNT] && !v[PH_DUTY_AT(0, DUTY_TOKEN)]);
    assert(peo_law_case_owned(a->ref, 702) && peo_law_case_owned(b->ref, 703));
    duty_start();
    assert(!mod_duty_command(&frame, PH_DUTY_FOCUS, second));
    assert(!clears && !tasks && reports == 2);
    puts("PASS individual duty cases, delayed binding, focus pinning, LOS, backup budget and custody");
}

static void duty_stale_controls(void) {
    for (int i = 0; i < 7; ++i) {
        PeoPedSnap *p = report_case(3);
        duty_start();
        int id = duty_model()[PH_DUTY_AT(0, DUTY_TOKEN)];
        assert(mod_duty_command(&frame, PH_DUTY_FOCUS, id));
        LawCase *original = find_case(p->ref);
        switch (i) {
            case 0: ++p->ref.hi; break;
            case 1: entities[2].owner = 0; break;
            case 2: ++p->slot; break;
            case 3: original->reported_ms++; break; /* same person, new report */
            case 4: wanted(2, 3, 790); original->incident = 790; break;
            case 5: original->closed = 1; break;
            case 6:
                frame.ped_count = 1;
                assert(duty_model()[PH_DUTY_SELECTED] == id);
                assert(duty_model()[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_SEARCH);
                assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, id));
                frame.ped_count = 2;
                assert(duty_model()[PH_DUTY_SELECTED] == id);
                frame.ped_count = 1;
                entities[2].p = NULL;
                break;
        }
        assert(!mod_duty_command(&frame, PH_DUTY_FOCUS, id));
        assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, id));
        assert(!duty_model()[PH_DUTY_SELECTED]);
        assert(duty_model()[PH_DUTY_AT(0, DUTY_TOKEN)] != id);
        assert(reports == 1 && dispatches[2] == 1 && !tasks && !clears);
    }
    puts("PASS stale duty buttons rejected after generation, component, slot, report, incident or stream changes");
}

static void duty_response_status(void) {
    PeoPedSnap *p = report_case(3);
    PeoPedSnap *cop = add(4, 3, 1);
    duty_start();
    int at = PH_DUTY_AT(0, DUTY_SUPPORT);
    assert(duty_model()[at] == DUTY_INITIAL); /* a passing police officer */
    assert(mod_duty_command(&frame, PH_DUTY_FOCUS, duty_model()[PH_DUTY_AT(0, DUTY_TOKEN)]));
    report_chinese = 0;
    cop->incident_id = 711;
    assert(duty_model()[at] == DUTY_INITIAL);
    cop->incident_id = PEO_INCIDENT_NONE;
    g_responses[0].cop = cop->ref;
    g_responses[0].target = p->ref;
    cop->pos.y = 180;
    assert(duty_model()[at] == DUTY_INITIAL);
    frame.now_ms += 800;
    find_case(p->ref)->last_seen_pos.y = 40; /* suspect, not officer, moved */
    assert(duty_model()[at] == DUTY_INITIAL);
    cop->pos.y = 155;
    frame.now_ms += 800;
    assert(duty_model()[at] == DUTY_APPROACHING);
    assert(report_notices == 1 && strstr(last_report_notice, "Backup en route"));
    cop->pos.y = 61;
    assert(duty_model()[at] == DUTY_ARRIVED);
    assert(report_notices == 1); /* do not repeat HUD updates inside the cooldown */
    cop->is_dead = 1;
    frame.now_ms += 3000;
    assert(duty_model()[at] == DUTY_LOST);
    frame.now_ms += 5000;
    page.cfg.crime_notify = 0;
    cop->is_dead = 0;
    assert(duty_model()[at] == DUTY_ARRIVED && report_notices == 1);
    assert(dispatches[2] == 1 && !tasks);
    puts("PASS backup tracks a responding pair, not passing police or suspect motion");
}

static void test_player_duty(void) {
    duty_permissions();
    duty_concurrent_cases();
    duty_stale_controls();
    duty_response_status();
    reset();
}
