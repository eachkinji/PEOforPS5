/* Included by law_test.c. The real model catalogue is shared with gang spawning. */
static int mock_group_faction = PEO_FACTION_M7;
int mod_gang_hit_faction(void) { return mock_gang_order_id ? mock_group_faction : 0; }
int mod_gang_hit_known_faction(const PeoPedSnap *p) {
    MockPed *actor = entity(p->ref);
    if (!actor->crew) return actor->released_faction;
    return actor->crew == 1 && (mock_gang_order_id || mock_gang_active) && mock_group_faction ?
           mock_group_faction : -1;
}

uint64_t peo_ent_model(PeoEntityRef ref) {
    MockPed *actor = entity(ref);
    assert(peo_ped_snapshot_current(actor->p));
    ++actor->model_reads;
    if (actor->invalidate_on_model) invalidated_slot = actor->p->slot;
    return actor->gang_model;
}

static int group_test_shared(const PeoPedSnap *a, const PeoPedSnap *b) {
    uint32_t id = crime_group_scene(a);
    return id && id == crime_group_scene(b);
}

static void group_test_start(void) {
    reset();
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    assert(page.cfg.crime_group_radius == 40.f);
    mock_group_faction = PEO_FACTION_M7;
    mock_gang_order_id = 73;
    entities[2].crew = 1;
    entities[2].rel_group = 0x55AA1122u;
    wanted(2, 3, 401);
}

static PeoPedSnap *group_test_add(int id, float y) {
    PeoPedSnap *p = add(id, y, 0);
    entities[id].crew = 1;
    entities[id].rel_group = entities[2].rel_group;
    return p;
}

static void group_test_tick(uint32_t advance) {
    frame.now_ms += advance;
    peo_law_frame_begin(&frame);
    crime_reports_begin(&frame, &page.cfg, 1);
    crime_group_tick(&frame, &page.cfg);
    crime_reports_flush(&frame, &page.cfg);
}

static void test_civilian_group_exclusion(void) {
    /* Manual report in a crowd. Unknown hashes, common vehicles and an
     * unrelated live order must never turn neighbours into accomplices. */
    for (int mode = 0; mode < 4; ++mode) {
        reset();
        if (mode) mock_gang_order_id = 73;
        PeoPedSnap *root = entities[2].p;
        for (int i = 2; i <= 14; ++i) {
            PeoPedSnap *p = i == 2 ? root : add(i, 2.f + i, 0);
            entities[i].rel_group = mode == 3 ? peo_joaat("PEO_GANG_CREW") : 0x55AA1122u;
            entities[i].crew = mode == 1 ? i == 2 : mode == 2 ? i > 2 : 0;
            if (i < 5) {
                p->in_vehicle = 1;
                entities[i].vehicle = car;
            }
        }
        peo_law_frame_begin(&frame);
        assert(peo_law_submit_manual(&frame, root->ref, root->pos, 123, 4, 0) != PEO_LAW_REJECTED);
        wanted(2, 4, 401);
        for (int i = 0; i < 12; ++i) group_test_tick(250);
        assert(reports == 1 && raises == 1 && !crime_reports_pending());
        for (int i = 3; i <= 14; ++i) {
            assert(!entities[i].stars && !peo_law_is_accomplice(entities[i].p));
            assert(!crime_group_scene(entities[i].p));
        }
        if (mode != 1) assert(!crime_group_scene(root));
        /* A second independent civilian case keeps its own lower star count. */
        entities[3].crew = 0;
        wanted(3, 1, 402);
        group_test_tick(250);
        assert(!group_test_shared(root, entities[3].p) && entities[3].stars == 1);
        assert(reports == 1 && raises == 1);
    }
    /* The order number is not a credential. A changed faction or a stale
     * registered slot invalidates the prior scene even before the next scan. */
    group_test_start();
    PeoPedSnap *mate = group_test_add(3, 12.f);
    wanted(3, 3, 402);
    group_test_tick(0);
    assert(group_test_shared(entities[2].p, mate));
    uint32_t scene = crime_group_scene(mate);
    ++mock_gang_order_id;
    assert(crime_group_scene(mate) == scene);
    mock_group_faction = PEO_FACTION_KOLT;
    assert(!crime_group_scene(mate));
    mock_group_faction = PEO_FACTION_M7;
    entities[3].crew = 2;
    entities[3].gang_model = g_faction_peds[PEO_FACTION_M7][0];
    assert(!crime_group_scene(mate));
    wanted(2, 5, 401);
    group_test_tick(1);
    assert(!raises && entities[3].stars == 3 && !entities[3].model_reads);
    mock_gang_order_id = 0;
    assert(!crime_group_scene(entities[2].p));
    group_test_tick(1);
    assert(!reports && !raises);
    puts("PASS manual report in a crowd, same-car and same-group civilians, mixed crews and revoked membership");
}

/* A case receipt timeout must not resubmit the same association.
 * Fresh evidence or a new identity can still open a case. */
static void test_group_missing_receipt(void) {
    for (int mode = 0; mode < 4; ++mode) {
        group_test_start();
        PeoPedSnap *mate = group_test_add(3, 8.f);
        delay_dispatch = 1;
        group_test_tick(0);
        assert(reports == 1 && raises == 1 && peo_law_report_pending(mate->ref));
        wanted(3, 0, PEO_INCIDENT_NONE);
        for (int i = 0; i < 31; ++i) group_test_tick(4018);
        assert(!peo_law_report_pending(mate->ref) && reports == 1 && raises == 1);
        /* Fresh direct evidence is independent, including on the old subject. */
        if (mode == 0) {
            add(4, 7.f, 1);
            entities[3].shooting = 1;
            tick(300);
        } else {
            if (mode == 1) ++mate->ref.hi;
            if (mode == 2) {
                ++mock_gang_order_id;
                entities[3].crew = 0;
                entities[3].released_faction = PEO_FACTION_M7;
            }
            if (mode == 3) {
                wanted(2, 0, PEO_INCIDENT_NONE);
                group_test_tick(250);
                wanted(2, 3, 405);
            }
            group_test_tick(250);
        }
        if (mode == 2) assert(reports == 1 && raises == 1 && !entities[3].stars);
        else assert(reports == 2 && raises == 2 && entities[3].stars == 3);
    }
    puts("PASS no replay on timeout or order change, fresh shot, new actor and new scene");
}

static void test_faction_association(void) {
    /* No order, no shared relationship: compare full model keys. The goods
     * encounter pair is only a spawn choice, not evidence of PTT membership. */
    for (int faction = 1; faction <= PEO_GANG_FACTION_MAX; ++faction) {
        reset();
        wanted(2, 3, 401);
        add(3, 10.f, 0);
        entities[2].gang_model = g_faction_peds[faction][0];
        entities[3].gang_model = g_faction_peds[faction][1];
        entities[3].rel_group = 0xABCD;
        group_test_tick(0);
        int expected = faction != PEO_FACTION_PTT;
        assert(reports == expected && entities[3].stars == 3 * expected);
        assert(entities[2].model_reads == 1 && entities[3].model_reads == expected);
        assert(!!crime_group_scene(entities[2].p) == expected);
        assert(entities[2].model_reads == 1);
    }
    /* Named native variants, including crews outside the order menu. */
    assert(gang_model_faction(0x6EE1534010E24B98ULL) == PEO_FACTION_M7);
    assert(gang_model_faction(0x7905F33CCFC2E4E3ULL) == PEO_FACTION_BLACK_MOTH);
    reset();
    wanted(2, 3, 401);
    add(3, 8.f, 0);
    add(4, 9.f, 0);
    entities[2].gang_model = 0x60EF4825CE79BDFEULL;
    entities[3].gang_model = 0x2565FF1B35C166F7ULL;
    entities[4].gang_model = 0x89EA2441B3E2733EULL;
    group_test_tick(0);
    assert(reports == 1 && !entities[3].stars && entities[4].stars == 3);
    /* Two independent cases overlap. Choose a farther same-faction case
     * over a nearer rival. Do not apply one group's peak to the other. */
    reset();
    PeoPedSnap *rival = add(3, 9.f, 0);
    PeoPedSnap *mate = add(4, 10.f, 0);
    add(5, 100.f, 0);
    wanted(2, 2, 401);
    wanted(3, 5, 402);
    entities[2].gang_model = g_faction_peds[PEO_FACTION_M7][0];
    entities[3].gang_model = g_faction_peds[PEO_FACTION_KOLT][0];
    entities[4].gang_model = entities[5].gang_model = g_faction_peds[PEO_FACTION_M7][2];
    group_test_tick(0);
    assert(reports == 1 && raises == 1 && entities[4].stars == 2 && entities[2].stars == 2);
    assert(!group_test_shared(entities[2].p, rival) && !entities[5].model_reads);
    assert(entities[4].model_reads == 1);
    wanted(4, 2, 403);
    group_test_tick(250);
    assert(group_test_shared(entities[2].p, mate) && !group_test_shared(mate, rival));
    uint32_t scene = crime_group_scene(mate);
    wanted(2, 4, 401);
    group_test_tick(1);
    assert(raises == 2 && entities[4].stars == 4 && entities[3].stars == 5);
    entities[4].gang_model = g_faction_peds[PEO_FACTION_KOLT][1];
    wanted(4, 4, 403);
    group_test_tick(250);
    assert(crime_group_scene(mate) != scene && group_test_shared(mate, rival));
    assert(entities[4].stars == 5 && entities[2].stars == 4);

    /* Current, released and naturally spawned members can associate in
     * either direction. Closing or replacing an order alone changes nothing. */
    for (int mode = 0; mode < 4; ++mode) {
        group_test_start();
        mate = group_test_add(3, 10.f);
        int native = mode == 0 ? 2 : 3;
        entities[native].crew = 0;
        if (mode < 2) entities[native].gang_model = g_faction_peds[PEO_FACTION_M7][2];
        else {
            mock_group_faction = PEO_FACTION_PTT;
            entities[native].released_faction = PEO_FACTION_PTT;
            if (mode == 3) {
                mock_gang_order_id = 0;
                mock_gang_active = 1;  /* exiting */
            }
        }
        group_test_tick(0);
        assert(reports == 1 && entities[3].stars == 3);
        wanted(3, 3, 402);
        group_test_tick(250);
        scene = crime_group_scene(mate);
        assert(scene && group_test_shared(entities[2].p, mate));
        for (int i = 2; i <= 3; ++i) {
            if (entities[i].crew) entities[i].released_faction = mock_group_faction;
            entities[i].crew = 0;
        }
        mock_gang_order_id = mock_gang_active = 0;
        group_test_tick(250);
        assert(crime_group_scene(mate) == scene && group_test_shared(entities[2].p, mate));
        mock_group_faction = PEO_FACTION_GUARDIA;
        mock_gang_order_id = 74;
        group_test_add(4, 3.f);
        group_test_tick(250);
        assert(crime_group_scene(mate) == scene && reports == 1 && !entities[4].stars);
    }

    for (int mode = 0; mode < 6; ++mode) {
        reset();
        add(3, 10.f, 0);
        wanted(2, 3, mode == 0 ? 0 : 401);
        entities[2].gang_model = g_faction_peds[PEO_FACTION_M7][0];
        entities[3].gang_model = g_faction_peds[PEO_FACTION_M7][1];
        if (mode == 1) entities[3].gang_model &= UINT32_MAX;
        if (mode == 2) entities[3].gang_model = g_faction_peds[PEO_FACTION_KOLT][1];
        if (mode == 3) entities[2].invalidate_on_model = 1;
        if (mode == 4) entities[3].invalidate_on_model = 1;
        if (mode == 5) entities[3].p->slot = 0;
        group_test_tick(0);
        assert(!raises && !reports);
        if (!mode) assert(!entities[2].model_reads && !entities[3].model_reads);
    }
    puts("PASS same-faction association across orders, ambient models, rival peaks, invalid models and actors");
}

static void test_group_cases(void) {
    test_group_missing_receipt();
    test_civilian_group_exclusion();
    test_faction_association();
    /* An unarmed member at exactly 40 m qualifies even inside a car or building. */
    for (int mode = 0; mode < 26; ++mode) {
        group_test_start();
        PeoPedSnap *p = group_test_add(3, 42.f);
        if (mode == 0) {
            p->in_vehicle = 1;
            entities[3].vehicle = car;
            entities[3].interior = 1;
        }
        if (mode == 1) entities[3].rel_group = 0;
        if (mode == 2) entities[3].crew = 2;
        if (mode == 3) page.cfg.crime_report_gang_members = 0;
        if (mode == 4) p->pos.y += .01f;
        if (mode == 5) page.cfg.crime_group_radius = 0.f;
        if (mode == 6) entities[2].crew = 2;
        if (mode == 7) {
            entities[2].crew = entities[3].crew = 0;
            entities[2].rel_group = entities[3].rel_group = PEO_REL_CIVFEMALE;
            entities[2].vehicle = entities[3].vehicle = car;
            entities[2].p->in_vehicle = p->in_vehicle = 1;
        }
        if (mode == 8) p->is_cuffed = 1;
        if (mode == 9) p->is_cop = 1;
        if (mode == 10) invalidated_slot = 3;
        if (mode == 11) entities[2].owner = 0;
        if (mode == 12) wanted(2, 3, PEO_INCIDENT_NONE);
        if (mode == 13) wanted(2, 0, 401);
        if (mode == 14) frame.partner_ref = p->ref;
        if (mode == 15) entities[3].knocked = 1;
        if (mode == 16) p->is_dead = 1;
        if (mode == 17) p->is_being_arrested = 1;
        if (mode == 18) page.cfg.ai_enabled = 0;
        if (mode == 19) entities[2].incident++;
        if (mode == 20) mock_gang_order_id = 0;
        if (mode == 21) entities[3].nonhuman = 1;
        if (mode == 22) entities[3].crew = 0;
        if (mode == 23) entities[2].crew = 0;
        if (mode == 24) mock_group_faction = PEO_FACTION_RANDOM;
        if (mode == 25) mock_group_faction = PEO_GANG_FACTION_MAX + 1;
        group_test_tick(0);
        assert(reports == (mode <= 1));
        if (mode > 1) continue;
        PeoDutyCase c;
        assert(entities[3].stars == 3 && entities[3].initial_report_mode == REPORT_SEARCH);
        assert(peo_law_is_accomplice(p) && peo_law_duty_case(p, &c));
        assert(!c.visible && c.last_seen.y == 2.f);
    }

    /* Use the case's last known scene even when both actors have moved. */
    group_test_start();
    wanted(2, 0, PEO_INCIDENT_NONE);
    PeoPedSnap *suspect = entities[2].p;
    PeoPedSnap *member = group_test_add(3, 18.f);
    peo_law_frame_begin(&frame);
    PeoVec3 known_scene = {.y=10.f};
    assert(peo_law_submit(&frame, suspect->ref, known_scene, 123, 3, 0) != PEO_LAW_REJECTED);
    wanted(2, 3, 401);
    group_test_tick(250);
    PeoDutyCase associated;
    assert(peo_law_duty_case(member, &associated));
    assert(associated.last_seen.y == known_scene.y && associated.crime == 123 && !associated.visible);

    /* Only an independent offence can start a second radius. */
    group_test_start();
    PeoPedSnap *mid = group_test_add(3, 37.f);
    PeoPedSnap *far = group_test_add(4, 72.f);
    tick(0);
    assert(reports == 1 && entities[3].stars == 3);
    wanted(3, 3, 402);
    group_test_tick(250);
    assert(group_test_shared(entities[2].p, mid));
    assert(!group_test_shared(mid, far) && reports == 1);
    peo_law_note_offence(mid);
    group_test_tick(250);
    assert(reports == 2 && entities[4].stars == 3);
    wanted(4, 3, 403);
    group_test_tick(250);
    assert(group_test_shared(mid, far));

    /* A first rise is applied once. Natural decay must survive the next scan. */
    group_test_start();
    mid = group_test_add(3, 40.f);
    PeoPedSnap *root = entities[2].p;
    wanted(2, 4, 401);
    wanted(3, 2, 402);
    group_test_tick(0);
    assert(raises == 1 && !reports && entities[3].stars == 4);
    assert(entities[3].initial_report_mode == REPORT_SEARCH);
    wanted(3, 4, 402);
    group_test_tick(250);
    wanted(3, 2, 402);
    group_test_tick(250);
    group_test_tick(5000);
    assert(raises == 1 && entities[3].stars == 2);
    wanted(2, 5, 401);
    group_test_tick(250);
    assert(raises == 2 && entities[3].stars == 5);
    wanted(3, 5, 402);
    mid->pos.y = 63.f;
    group_test_tick(250);
    group_test_tick(4999);
    assert(group_test_shared(root, mid));
    group_test_tick(250);
    assert(!group_test_shared(root, mid));
    wanted(3, 2, 402);
    group_test_tick(250);
    assert(raises == 2);

    /* Two people leaving together must not turn a prior drop into a fresh rise. */
    group_test_start();
    mid = group_test_add(3, 20.f);
    far = group_test_add(4, 23.f);
    wanted(3, 3, 402);
    wanted(4, 3, 403);
    group_test_tick(0);
    mid->pos.y = 90.f;
    far->pos.y = 95.f;
    wanted(4, 1, 403);
    group_test_tick(250);
    group_test_tick(5000);
    assert(!group_test_shared(entities[2].p, mid));
    assert(group_test_shared(mid, far) && !raises);

    /* Closing one case leaves the others open and cannot recreate the old case. */
    group_test_start();
    mid = group_test_add(3, 20.f);
    wanted(3, 3, 402);
    group_test_tick(0);
    wanted(3, 0, PEO_INCIDENT_NONE);
    group_test_tick(250);
    group_test_tick(5000);
    assert(!raises && !group_test_shared(entities[2].p, mid));
    ++mid->ref.hi;
    group_test_tick(250);
    assert(reports == 1);

    /* Serial offers retry without any change to the source. */
    group_test_start();
    for (int id = 3; id <= 14; ++id) group_test_add(id, 4.f + id);
    group_test_tick(0);
    for (int id = 3; id <= 14; ++id) {
        assert(reports == id - 2 && entities[id].stars == 3);
        wanted(id, 3, 400 + id);
        group_test_tick(100);
        assert(reports == id - 2);
        group_test_tick(150);
    }
    assert(reports == 12 && raises == 12);

    /* A direct report beats an indirect lead. No delayed replay after separation. */
    group_test_start();
    mid = group_test_add(3, 20.f);
    far = add(4, 70.f, 0);
    peo_law_frame_begin(&frame);
    crime_reports_begin(&frame, &page.cfg, 1);
    crime_group_tick(&frame, &page.cfg);
    CrimeReport shot = {.source=CR_OFFICER, .stars=4, .crime=PEO_CRIME_ASSAULT_ARMED,
                        .scene=far->pos, .seen_ms=frame.now_ms};
    crime_reports_offer(&frame, &page.cfg, far, shot, NULL);
    crime_reports_flush(&frame, &page.cfg);
    assert(reports == 1 && entities[4].stars == 4 && !entities[3].stars);
    mid->pos.y = 90.f;
    group_test_tick(250);
    assert(reports == 1);
    puts("PASS confirmed group cases, guarded search, one-hop links, split, decay and fair serial admission");
}
