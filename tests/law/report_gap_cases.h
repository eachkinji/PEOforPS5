/* A later bystander can report a later shot but never inherit another
 * person's observation, its coordinates or the time already waited. */
static void test_repeated_fire_witness(void) {
    /* The next shot and the loss of the first witness can be in the
     * same fast tick, before the first witness's cached safe bit clears. */
    reset();
    PeoPedSnap *old=add(3,5.f,0);
    entities[2].crew=entities[2].shooting=1;
    tick(0);
    assert(mod_npc_crime_pending());
    old->is_dead=1;
    add(4,10.f,0);
    tick(30);
    entities[2].shooting=0;
    tick(3900);
    assert(!reports);
    tick(100);
    assert(reports==1 && dispatches[2]==1);
    for (int mode=0;mode<8;++mode) {
        reset();
        add(3,5.f,0);
        entities[3].ragdoll=mode==5;
        entities[2].crew=entities[2].shooting=1;
        tick(0);
        assert(mod_npc_crime_pending());
        entities[2].shooting=0;
        if (mode!=5) {
            tick(3400);
            entities[3].ragdoll=1;
            tick(100);
        }
        add(4,10.f,0);
        entities[2].p->pos.y=10;
        entities[2].shooting=mode!=0 && mode!=7;
        if (mode==3) entities[4].interior=2;
        if (mode==4) entities[3].p->is_dead=1;
        tick(mode>=6 ? CRIME_WITNESS_LIMIT_MS-3400 : (mode==2 || mode==5 ? 30 : 100));
        entities[2].shooting=0;
        tick(3900);
        assert(!reports);
        tick(100);
        int fired=mode==1 || mode==2 || mode==4 || mode==5 || mode==6;
        assert(reports==fired && dispatches[2]==fired);
        if (fired) {
            assert(crime==PEO_CRIME_DISCHARGE_GUN);
            assert(find_case(entities[2].p->ref)->last_seen_pos.y==10);
        }
    }
    puts("PASS repeat fire resamples only a fresh shot, new civilian and fresh safety window");
}

static void test_witness_snapshot_gaps(void) {
    for (int role=0;role<2;++role) for (int mode=0;mode<4;++mode) {
        reset();
        frame.now_ms=UINT32_MAX-3800;
        PeoPedSnap *w=add(3,4.f,0);
        PeoPedSnap *p=entities[2].p;
        entities[2].shooting=1;
        tick(0);
        entities[2].shooting=0;
        tick(3700);
        /* Either the caller or the suspect falls out of the current scan. */
        PeoPedSnap saved=*p;
        if (role) { *p=*w; entities[3].p=p; }
        --frame.ped_count;
        tick(100);
        assert(!reports);
        ++frame.ped_count;
        *p=saved;
        entities[3].p=w;
        PeoPedSnap *absent=role?p:w;
        if (mode==1) ++absent->ref.hi;
        if (mode==2) absent->is_cuffed=1;
        tick(mode==3?1500:100);
        absent->is_cuffed=0;
        tick(3900);
        assert(!reports);
        tick(100);
        assert(reports==(mode==0));
    }
    puts("PASS bounded civilian and suspect scan gaps, no borrowed safety, replacement, timeout and rollover");
}

static void test_no_receipt_release(void) {
    for (int mode=0;mode<3;++mode) {
        reset();
        page.cfg.pursuit_response_mode=mode ? PEO_RESPONSE_ASSISTED : PEO_RESPONSE_NATIVE;
        page.cfg.crime_retry_ms=30000;
        page.cfg.crime_fallback_ms=0;
        add(3,5.f,0);
        entities[2].shooting=1;
        tick(0);
        assert(reports==1 && !dispatches[2]);
        entities[2].shooting=0;
        if (mode==2) {
            wanted(2,3,135);
            tick(200);
            assert(peo_law_case_owned(entities[2].p->ref,135));
        }
        wanted(2,0,0);
        tick(LAW_REPORT_WAIT_MS);
        assert(reports==1 && !peo_law_report_pending(entities[2].p->ref));
        entities[2].shooting=1;
        tick(100);
        assert(reports==(mode==2?1:2));
    }
    puts("PASS no receipt releases only failed native or queued first reports for independently witnessed new shots");
}

static void test_pending_evidence_priority(void) {
    /* Direct observation is stronger, but queuing it proves no case yet. */
    for (int accepted=0;accepted<2;++accepted) {
        reset();
        add(3,5.f,0);
        entities[2].shooting=1;
        tick(0);
        entities[2].shooting=0;
        const PeoPedSnap *p=entities[2].p;
        missing_component=prepare_fault=1;
        frame.now_ms+=100;
        peo_law_frame_begin(&frame);
        crime_reports_begin(&frame,&page.cfg,1);
        CrimeReport fresh={.source=CR_OFFICER,.crime=PEO_CRIME_DISCHARGE_GUN,.stars=3,
                           .seen_ms=frame.now_ms,.scene=p->pos};
        crime_reports_offer(&frame,&page.cfg,p,fresh,NULL);
        crime_reports_flush(&frame,&page.cfg);
        mod_npc_crime_tick(&frame);
        assert(crime_reports_pending() && !reports && mod_npc_crime_pending());
        missing_component=prepare_fault=0;
        page.cfg.ai_fix_cop_direct_witness=accepted;
        tick(500);
        assert(!crime_reports_pending() && reports==accepted);
        tick(3400);
        assert(reports==1 && dispatches[2]==1 && !mod_npc_crime_pending());
        assert(entities[2].initial_report_mode==(accepted ? REPORT_SPOTTED : REPORT_SEARCH));
    }
    /* Equal stars must not hide a new witnessed shot behind an armed fight. */
    reset();
    page.cfg.crime_report_armed=1;
    mock_heading=3.14159265f;
    add(3,8.f,0);
    entities[2].armed=entities[2].fighting=1;
    tick(0);
    assert(report_slot(entities[2].p)->armed_combat);
    entities[2].shooting=1;
    tick(30);
    entities[2].shooting=entities[2].fighting=0;
    tick(3900);
    assert(!reports);
    tick(100);
    assert(reports==1 && crime==PEO_CRIME_DISCHARGE_GUN);
    puts("PASS pending officer deferral preserves independent testimony and actual shots outrank armed fights");
}
