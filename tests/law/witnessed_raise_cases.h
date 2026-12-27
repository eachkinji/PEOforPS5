static void test_witnessed_raise_cases(void) {
    /* A single shot between the initial report and the original receipt must
     * survive both native write orders. It cannot become a second report. */
    enum { WAIT_ID, WAIT_LEVEL, COP_HIT, ALSO_IMPACT, ALREADY_RAISED, SAME_REQUEST,
           NEW_ACTOR, NEW_ID, NEW_NATIVE, WRONG_OWNER, CUSTODY, TOO_LATE, DISABLED,
           BLOCKED_VIEW, CASE_COUNT };
    for (int mode = 0; mode < CASE_COUNT; ++mode) {
        reset();
        PeoPedSnap *p = entities[2].p;
        add(3, 0.f, 1);
        peo_law_frame_begin(&frame);
        int first = mode == SAME_REQUEST ? 3 : 1;
        prepare_fault = 16; /* LAW id 0 is a valid dispatch receipt. */
        assert(peo_law_submit_officer(&frame, p->ref, p->pos, 123, first, first == 1));
        if (mode == WAIT_LEVEL || mode == NEW_ID) wanted(2, 0, 717);
        else wanted(2, 1, PEO_INCIDENT_NONE);
        if (mode == COP_HIT) {
            page.cfg.ai_fix_cop_direct_witness = 0;
            page.cfg.ai_cop_attack_create_bc = 1;
            entities[2].fighting = 3;
            entities[3].damaged_by = 2;
        }
        if (mode == BLOCKED_VIEW) entities[3].interior = 77;
        entities[2].shooting = 1;
        tick(100);
        entities[2].shooting = 0;
        assert(raises == 1 && reports == 1 && dispatches[2] == 1);
        int queued = mode != SAME_REQUEST && mode != BLOCKED_VIEW;
        assert(find_case(p->ref)->pending_gun_stars == (queued ? 3 : 0));
        if (mode == ALSO_IMPACT) peo_law_escalate_impact(&frame, p);
        if (mode == NEW_ACTOR) ++p->ref.hi;
        if (mode == NEW_NATIVE) entities[2].native_case = 2;
        if (mode == WRONG_OWNER) entities[2].owner = (uintptr_t)&entities[3];
        if (mode == CUSTODY) p->is_being_arrested = 1;
        if (mode == DISABLED) page.cfg.ai_fix_cop_direct_witness = 0;
        int level = mode == ALREADY_RAISED ? 3 : 1;
        wanted(2, level, mode == NEW_ID ? 718 : 717);
        frame.now_ms += mode == TOO_LATE ? LAW_BIND_WAIT_MS - 100U : 100U;
        peo_law_frame_begin(&frame);
        int applied = mode == WAIT_ID || mode == WAIT_LEVEL || mode == COP_HIT || mode == ALSO_IMPACT;
        assert(raises == 1 + applied && entities[2].stars == (applied ? 3 : level));
        assert(!peo_law_witnessed_now(p) && reports == 1 && dispatches[2] == 1);
        if (applied) {
            LawCase *c = find_case(p->ref);
            assert(c->incident == 717 && !c->pending_impact && !c->pending_gun_stars && !c->arrest_request);
            /* An unchanged one-star snapshot is not permission to replay the shot. */
            wanted(2, 1, 717);
            frame.now_ms += 100U;
            peo_law_frame_begin(&frame);
            assert(raises == 2 && reports == 1 && dispatches[2] == 1);
        }
    }
    /* A disabled or invalid officer must neither see the suspect nor meet a
     * backup quota. Interiority and snapshot identity apply to both roles. */
    for (int mode = 0; mode < 8; ++mode) {
        PeoPedSnap *p = report_case(2);
        PeoPedSnap *cop = add(3, 0.f, 1);
        cop->in_vehicle = 1;
        cop->incident_id = p->incident_id;
        seated = cop->ref;
        entities[3].vehicle = car;
        if (mode == 1) entities[3].interior = 77;
        if (mode == 2) entities[3].arresting = 1;
        if (mode == 3) entities[3].getting_up = 1;
        if (mode == 4) entities[3].grappler = p->ref;
        if (mode == 5) invalidated_slot = cop->slot;
        if (mode == 6) invalidated_slot = p->slot;
        if (mode == 7) entities[3].ragdoll = 1;
        assert(peo_law_cop_nearby(&frame, p, 35.f) == !mode);
        assert(officers_in_sight(&frame, p->ref, p->pos, 35.f, AVAILABLE, 1) == !mode);
        assert(peo_law_patrol_count(&frame, p, p->pos, 35.f) == !mode);
    }
    puts("PASS witnessed gunfire before binding, single escalation, officer sight and patrol identity");
}
