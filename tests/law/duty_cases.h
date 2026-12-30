/* Run the actual duty module against the real case, dispatch and police ledgers. */
static int32_t *duty_model(void) {
    mod_duty_publish(&frame, &page.tel.phone);
    return page.tel.phone.value;
}

static void duty_start(void) {
    page.cfg.fruitbasket_enabled = page.cfg.vcpd_phone_app_enabled = page.cfg.vcpd_enabled = 1;
    PeoVec3 previous = frame.player_pos;
    frame.player_pos = (PeoVec3){-1258.06f, -1411.74f, 5.77f};
    int key = duty_model()[PH_DUTY_KEY];
    assert((key & 1) && mod_duty_command(&frame, PH_DUTY_SET, key));
    assert(!mod_duty_command(&frame, PH_DUTY_SET, key));
    frame.player_pos = previous;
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
    frame.player_wanted_level = 2;
    assert(duty_model()[PH_DUTY_REASON] == DUTY_WANTED && !shield_clears);
    frame.player_wanted_level = 0;
    duty_start();
    duty_phone_busy = 1; /* Ordinary VCPD remains usable during a shift. */
    mod_duty_update(&frame);
    assert(frame.player_on_duty);
    duty_phone_busy = 0;
    frame.player_wanted_level = 1;
    mod_duty_update(&frame);
    assert(frame.player_on_duty && duty_model()[PH_DUTY_REASON] == DUTY_OK);
    assert(shield_clears == 1 && shield_ignore && shield_suppress && shield_action);
    for (int i = 0; i < 8; ++i) {
        reset();
        duty_start();
        switch (i) {
            case 0: frame.player_valid = 0; valid_world = 0; break;
            case 1: ++frame.player_ref.hi; break;
            case 2: entities[1].p->is_dead = 1; break;
            case 3: frame.mission_suspended = 1; break;
            case 4:
                page.cfg.fruitbasket_enabled = page.cfg.vcpd_phone_app_enabled = 0;
                mod_duty_update(&frame);
                assert(frame.player_on_duty && duty_model()[PH_DUTY_ACTIVE]);
                assert(mod_duty_command(&frame, PH_DUTY_SET, duty_model()[PH_DUTY_KEY]));
                frame.player_pos = (PeoVec3){-1258.06f, -1411.74f, 5.77f};
                assert(mod_duty_command(&frame, PH_DUTY_SET, duty_model()[PH_DUTY_KEY]));
                assert(mod_duty_backup_status(&frame, DUTY_BACKUP_CHASE) == DUTY_BACKUP_UNAVAILABLE);
                assert(!mod_duty_backup(&frame, DUTY_BACKUP_POLICE, 42));
                assert(mod_duty_backup(&frame, DUTY_BACKUP_POLICE, 0));
                page.cfg.vcpd_enabled = 0;
                break;
            case 5: page.shutdown_req = 1; break;
            case 6: frame.player_ptr = entities[2].p->ptr; frame.player_wanted_level = 3; break;
            case 7: page.cfg.vcpd_enabled = 0; break;
        }
        mod_duty_update(&frame);
        assert(!frame.player_on_duty && !duty_model()[PH_DUTY_ACTIVE]);
        assert(!reports && !tasks && !clears && !shield_clears);
        if (i == 0) {
            frame.player_valid = valid_world = 1;
            peo_law_update_player_shield(&frame);
            assert(!shield_ignore && !shield_suppress && !shield_action);
        }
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
    /* 免接单直派模式：已有已立案案件 a 时自动绑定首条可受理案件为主案 */
    int first = v[PH_DUTY_AT(0, DUTY_TOKEN)], second = v[PH_DUTY_AT(1, DUTY_TOKEN)];
    assert(v[PH_DUTY_COUNT] == 2 && v[PH_DUTY_SELECTED] == first);
    assert(first > 0 && second > 0 && first != second);
    assert(v[PH_DUTY_AT(1, DUTY_STATE)] == DUTY_PENDING && v[PH_DUTY_AT(1, DUTY_KIND)] == 4);
    assert(!mod_duty_command(&frame, PH_DUTY_FOCUS, second));
    assert(report_notices <= 1);
    unsigned before_notices = report_notices;
    page.cfg.crime_notify_detail = 1;
    wanted(3, 2, 703);
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_AT(1, DUTY_TOKEN)] == second);
    assert(report_notices == before_notices + 1 && strstr(last_report_notice, "劫车") && strstr(last_report_notice, "北 30米"));
    assert(mod_duty_command(&frame, PH_DUTY_FOCUS, second));
    assert(duty_model()[PH_DUTY_AT(0, DUTY_TOKEN)] == second && v[PH_DUTY_SELECTED] == second);
    assert(!mod_duty_command(&frame, PH_DUTY_LEAVE, first));
    assert(mod_duty_command(&frame, PH_DUTY_FOCUS, first));
    assert(duty_model()[PH_DUTY_SELECTED] == first);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, second));
    assert(!mod_duty_backup(&frame, DUTY_BACKUP_POLICE, second));
    assert(reports == 2 && raises == 2 && dispatches[2] == 1 && dispatches[3] == 1 && !tasks);
    entities[2].on_screen = 1;
    a->pos = (PeoVec3){-30, 40, 0};
    frame.now_ms += 500;
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_VISIBLE);
    assert(v[PH_DUTY_AT(0, DUTY_METERS)] == 50 && v[PH_DUTY_AT(0, DUTY_BEARING)] == 7);
    assert(report_notices == before_notices + 1);
    entities[1].occluded = 2;
    a->pos = (PeoVec3){200, 0, 0};
    frame.now_ms += LAW_REINFORCE_GAP_MS;
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_SEARCH);
    assert(mod_duty_backup_status(&frame, DUTY_BACKUP_POLICE) == DUTY_BACKUP_UNAVAILABLE);
    assert(v[PH_DUTY_AGE] == LAW_REINFORCE_GAP_MS / 1000U);
    assert(report_notices == before_notices + 2 && strstr(last_report_notice, "最后目击") && strstr(last_report_notice, "西北 50米"));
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
    assert(mod_duty_backup(&frame, DUTY_BACKUP_POLICE, first));
    assert(duty_model()[PH_DUTY_AT(0, DUTY_SUPPORT)] == DUTY_REQUESTED);
    assert(mod_duty_backup_status(&frame, DUTY_BACKUP_POLICE) == DUTY_BACKUP_COOLDOWN);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first));
    frame.now_ms += LAW_REINFORCE_GAP_MS;
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first)); /* shared per-case cap */
    assert(dispatches[2] == 2 && dispatches[3] == 1);
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){.active=1, .suspect_slot=a->slot,
        .suspect_ref=a->ref, .cop_slot=9};
    assert(duty_model()[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_CUSTODY);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, first));
    assert(mod_duty_command(&frame, PH_DUTY_LEAVE, first));
    /* 离开当前主案后，调度会免接单直派下一条未派发过的活跃案 second */
    assert(duty_model()[PH_DUTY_SELECTED] == second && v[PH_DUTY_COUNT] == 2);
    assert(mod_duty_command(&frame, PH_DUTY_LEAVE, second));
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
        assert(page.tel.phone.value[PH_DUTY_SELECTED] == id);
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
        int32_t *v = duty_model();
        assert(v[PH_DUTY_SELECTED] != id && v[PH_DUTY_AT(0, DUTY_TOKEN)] != id);
        if (i == 3 || i == 4) assert(v[PH_DUTY_SELECTED] == v[PH_DUTY_AT(0, DUTY_TOKEN)] && v[PH_DUTY_SELECTED] > 0);
        else assert(!v[PH_DUTY_SELECTED]);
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
    assert(page.tel.phone.value[PH_DUTY_SELECTED] == page.tel.phone.value[PH_DUTY_AT(0, DUTY_TOKEN)]);
    unsigned before_notices = report_notices;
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
    assert(report_notices == before_notices + 1 && strstr(last_report_notice, "Backup en route"));
    cop->pos.y = 61;
    assert(duty_model()[at] == DUTY_ARRIVED);
    assert(report_notices == before_notices + 1); /* do not repeat HUD updates inside the cooldown */
    cop->is_dead = 1;
    frame.now_ms += 3000;
    assert(duty_model()[at] == DUTY_LOST);
    frame.now_ms += 5000;
    page.cfg.crime_notify = 0;
    cop->is_dead = 0;
    assert(duty_model()[at] == DUTY_ARRIVED && report_notices == before_notices + 1);
    assert(dispatches[2] == 1 && !tasks);
    puts("PASS backup tracks a responding pair, not passing police or suspect motion");
}

static void duty_booking_and_discipline(void) {
    for (unsigned i = 0; i < PEO_CRIME_CATALOG_COUNT; ++i) {
        int kind = crime_kind(g_peo_crimes[i].hash);
        assert(kind > 0 && kind < DUTY_CATALOG_LIMIT);
        assert(*peo_duty_crime(kind, 0) && *peo_duty_crime(kind, 1));
    }
    assert(!strcmp(peo_duty_crime(crime_kind(g_peo_crimes[12].hash), 1), "Kidnapping"));
    PeoPedSnap *p = report_case(3);
    page.career.reputation = 80;
    int32_t *v = duty_model();
    /* 取消警局 30 米限制：任意位置均可直接切换警员或特警上岗 */
    assert(v[PH_DUTY_REASON] == DUTY_OK && v[PH_DUTY_POST] > 0);
    frame.player_pos = (PeoVec3){-1258.06f,-1411.74f,5.77f};
    frame.player_pos.x += 30.1f;
    assert(duty_model()[PH_DUTY_REASON] == DUTY_OK);
    frame.player_pos.x -= .2f;
    assert(duty_model()[PH_DUTY_REASON] == DUTY_OK && v[PH_DUTY_POST] == 6);
    assert(mod_duty_command(&frame, PH_DUTY_SWAT, v[PH_DUTY_KEY]));
    frame.player_pos = (PeoVec3){0};
    /* 免接单直派：SWAT 上岗后直接绑定已立案的 3 星高危案件 */
    int token = duty_model()[PH_DUTY_SELECTED];
    assert(v[PH_DUTY_ROLE] == DUTY_ROLE_SWAT && !v[PH_DUTY_OFFER] && token &&
           token == v[PH_DUTY_AT(0, DUTY_TOKEN)] && v[PH_DUTY_TAKEN] == 1);
    assert(peo_law_case_owned(p->ref, 702));
    entities[2].on_screen = entities[2].shooting = entities[1].shooting = 1;
    peo_law_frame_begin(&frame);
    mod_duty_update(&frame);
    assert(peo_ref_equal(frame.duty_threat, p->ref));
    peo_law_update_player_shield(&frame);
    assert(shield_ignore && shield_suppress && shield_action && !shield_clears);
    add(3, 10, 1);
    entities[3].damaged_by = 1;
    peo_law_update_player_shield(&frame);
    assert(shield_ignore && shield_action && !shield_clears);
    simulated_field_result = 1;
    mod_duty_update(&frame);
    mod_duty_update(&frame);
    assert(duty_model()[PH_DUTY_BOOKED] == 1 && v[PH_DUTY_RESOLVED] == 1);
    assert(v[PH_DUTY_XP] == 80 && v[PH_DUTY_REP] == 81 && v[PH_DUTY_PAY] == 120);
    frame.player_wanted_level = 1;
    mod_duty_update(&frame);
    assert(!frame.player_wanted_level);
    assert(shield_clears == 1);
    assert(duty_model()[PH_DUTY_ACTIVE]);
    assert(v[PH_DUTY_XP] == 80 && v[PH_DUTY_REP] == 81 && v[PH_DUTY_PAY] == 120 && !v[PH_DUTY_SUSPEND]);
    puts("PASS stations, SWAT, expiration, booking and uninterrupted duty");
}

static void duty_inquiry_flow(void) {
    reset();
    duty_start();
    PeoPedSnap *actor=entities[2].p;
    simulated_callout = (PeoCalloutInfo){.serial=33,.stage=2,.noticed=1,.id=CO_STOLEN,
        .target=actor->ref,.slot=actor->slot,.last_seen=actor->pos,.seen_ms=frame.now_ms};
    int32_t *m=duty_model();
    /* 免接单直派：核查目标立即自动成为主案并同步接受该 callout */
    int auto_tok=m[PH_DUTY_SELECTED];
    assert(auto_tok && !m[PH_DUTY_OFFER] && m[PH_CALLOUT_ID]==CO_STOLEN && simulated_callout.accepted);
    peo_law_frame_begin(&frame);
    assert(peo_law_submit_officer(&frame,actor->ref,actor->pos,PEO_CRIME_CARJACK,2,0));
    assert(duty_model()[PH_DUTY_AT(0,DUTY_STATE)]==DUTY_PENDING);
    assert(m[PH_DUTY_SELECTED]==auto_tok && m[PH_DUTY_AT(0,DUTY_TOKEN)]==auto_tok);
    wanted(2,2,702);
    peo_law_frame_begin(&frame);
    assert(duty_model()[PH_DUTY_SELECTED]==auto_tok);
    assert(mod_duty_command(&frame,PH_DUTY_LEAVE,auto_tok) && simulated_callout.declined);
    int count=frame.ped_count;
    frame.ped_count=0;
    assert(!duty_model()[PH_DUTY_COUNT]);
    frame.ped_count=count;
    frame.now_ms+=60000;
    assert(!duty_model()[PH_DUTY_OFFER] && m[PH_DUTY_COUNT]==1);
    int fresh=m[PH_DUTY_AT(0,DUTY_TOKEN)];
    assert(fresh!=auto_tok && !mod_duty_command(&frame,PH_DUTY_FOCUS,auto_tok));
    assert(mod_duty_command(&frame,PH_DUTY_FOCUS,fresh) && simulated_callout.accepted);
    assert(peo_law_case_owned(actor->ref,702) && reports==1);
    puts("PASS auto-dispatched inquiry keeps token across binding, left event stays re-selectable");
    reset();
    duty_start();
    PeoPedSnap *p = entities[2].p;
    entities[2].on_screen = 1;
    simulated_callout = (PeoCalloutInfo){.serial=34, .stage=2, .noticed=1, .id=CO_STOLEN, .target=p->ref,
        .slot=p->slot, .last_seen=p->pos, .seen_ms=frame.now_ms};
    int32_t *v = duty_model();
    int token = v[PH_DUTY_AT(0,DUTY_TOKEN)];
    assert(v[PH_DUTY_COUNT] == 1 && token && !v[PH_DUTY_AT(0,DUTY_STARS)] &&
           v[PH_DUTY_AT(0,DUTY_STATE)] == DUTY_INQUIRY && v[PH_DUTY_SELECTED] == token);
    assert(!mod_duty_command(&frame, PH_DUTY_BACKUP, token));
    tick(100);
    assert(!reports && !dispatches[2] && !pending_count && !peo_law_has_open_cases());
    simulated_crime = PEO_CRIME_CARJACK;
    tick(250);
    assert(reports == 1 && dispatches[2] == 1);
    wanted(2, 1, 702);
    for (int i = 0; i < 3; ++i) { tick(500); duty_model(); }
    assert(v[PH_DUTY_SELECTED] == token && v[PH_DUTY_COUNT] == 1 &&
           v[PH_DUTY_AT(0,DUTY_TOKEN)] == token && v[PH_DUTY_AT(0,DUTY_STARS)] == 1 &&
           v[PH_DUTY_AT(0,DUTY_KIND)] == 4 && reports == 1 && dispatches[2] == 1);
    simulated_field_result = 2;
    simulated_verdict = 2;
    mod_duty_update(&frame);
    assert(duty_model()[PH_DUTY_HISTORY_COUNT] == 1 && v[PH_DUTY_LOG(0,DUTY_LOG_VERDICT)] == 2);
    assert(v[PH_DUTY_XP] == 20 && v[PH_DUTY_PAY] == 30 && !simulated_callout.serial);
    reset();
    duty_start();
    simulated_callout = (PeoCalloutInfo){.serial=41, .id=CO_ACCIDENT, .site=1, .stage=2, .noticed=1};
    token = duty_model()[PH_DUTY_EVENT_ACTIVE];
    assert(token && !v[PH_DUTY_OFFER] && v[PH_DUTY_EVENT] == 4 && simulated_callout.accepted && !v[PH_DUTY_RESOLVED]);
    simulated_callout.resolved = 1;
    v[PH_DUTY_SELECTED] = 93;
    v[PH_DUTY_FIELD] = DUTY_F_TRANSFER;
    duty_board_publish(&frame,v);
    assert(!simulated_callout.serial && v[PH_DUTY_RESOLVED] == 1 && v[PH_DUTY_SELECTED] == 93);
    assert(duty_model()[PH_DUTY_RESOLVED] == 1 && !reports && !v[PH_DUTY_EVENT_ACTIVE]);
    assert(v[PH_DUTY_XP] == 45 && v[PH_DUTY_PAY] == 68);
    assert(duty_model()[PH_DUTY_HISTORY_COUNT] == 1 && v[PH_DUTY_LOG(0,DUTY_LOG_OUTCOME)] == 9);
    puts("PASS zero-star inquiry, verified finding in shared queue, one dispatch/token, partial ruling and incident scene");
}

static void duty_scene_defense(void) {
    reset();
    peo_law_frame_begin(&frame);
    duty_start();
    PeoPedSnap *p = entities[2].p;
    simulated_callout = (PeoCalloutInfo){.id=CO_BANK_ALERT,.serial=401,.site=1,.stage=2,
                                         .target=p->ref,.noticed=1};
    int token=duty_model()[PH_DUTY_EVENT_ACTIVE];
    assert(token && duty_board_active() && simulated_callout.accepted);
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 3, 0));
    wanted(2, 3, 702);
    frame.active_incidents = 1;
    entities[2].on_screen = entities[2].shooting = entities[1].shooting = 1;
    peo_law_frame_begin(&frame);
    mod_duty_update(&frame);
    assert(!shift.selected && peo_ref_equal(frame.duty_threat,p->ref));
    peo_law_update_player_shield(&frame);
    assert(shield_ignore && shield_action && !shield_clears);
    frame.now_ms += LAW_REINFORCE_GAP_MS;
    page.cfg.vcpd_max_reinforce = 1;
    assert(mod_duty_backup(&frame, DUTY_BACKUP_POLICE, 0) && dispatches[2] == 2);
    assert(!mod_duty_backup(&frame, DUTY_BACKUP_POLICE, 0) && dispatches[2] == 2);
    entities[2].on_screen = 0;
    mod_duty_update(&frame);
    peo_law_update_player_shield(&frame);
    assert(!peo_ref_valid(frame.duty_threat) && shield_ignore && shield_action);
    puts("PASS auto-dispatched shootout, task-free on-scene defense, loss of sight");
}

static void duty_account_and_receipts(void) {
    reset();
    int32_t *v = duty_model();
    assert(!v[PH_DUTY_RESULT_SEQ]);
    page.career = (PeoDutyCareer){.pay = 750, .reputation = 80};
    for (int i = 1; i <= 8; ++i) {
        duty_career_taken();
        duty_career_result(3);
        assert(duty_model()[PH_DUTY_RESULT_SEQ] == i && v[PH_DUTY_PAY] == 750 + i * 23);
        duty_career_result(3);
        assert(duty_model()[PH_DUTY_RESULT_SEQ] == i);
    }
    assert(v[PH_DUTY_HISTORY_COUNT] == PEO_DUTY_HISTORY_MAX && v[PH_DUTY_XP] == 120);
    result_seq = INT32_MAX;
    duty_career_taken();
    duty_career_review(0, 1, 3);
    assert(duty_model()[PH_DUTY_RESULT_SEQ] == 1 && v[PH_DUTY_PAY] == 909 && v[PH_DUTY_XP] == 95);
    page.career.pay = 5;
    duty_career_taken();
    duty_career_review(0, 1, 3);
    assert(!duty_model()[PH_DUTY_PAY]);
    page.career.pay = INT32_MAX - 1;
    duty_career_taken();
    duty_career_result(1);
    assert(duty_model()[PH_DUTY_PAY] == INT32_MAX);
    puts("PASS duty balance, half-up rounding, penalties, saturation and unique receipt sequence");
}

#include "radio_cases.h"
static void test_player_duty(void) {
    duty_radio_cases();
    duty_account_and_receipts();
    duty_scene_defense();
    duty_inquiry_flow();
    duty_booking_and_discipline();
    duty_permissions();
    duty_concurrent_cases();
    duty_stale_controls();
    duty_response_status();
    reset();
}
