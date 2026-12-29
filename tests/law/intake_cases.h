/* Replay a first shot when the actor's law components fail to prepare.
 * No game process or real interfaces participate in these fixtures. */
static CrimeReport intake_scene(int no_law, int no_arrest) {
    reset();
    page.cfg.pursuit_response_mode = PEO_RESPONSE_ASSISTED;
    frame.now_ms = UINT32_MAX - 300;
    missing_component = no_law;
    prepare_fault = no_arrest ? 17 : 1;
    peo_law_frame_begin(&frame);
    crime_reports_begin(&frame, &page.cfg, 1);
    return (CrimeReport){.source=CR_OFFICER, .crime=PEO_CRIME_DISCHARGE_GUN,
                         .stars=3, .seen_ms=frame.now_ms, .scene=entities[2].p->pos};
}

static void intake_flush(uint32_t advance) {
    frame.now_ms += advance;
    peo_law_frame_begin(&frame);
    crime_reports_begin(&frame, &page.cfg, 1);
    crime_reports_flush(&frame, &page.cfg);
}

static void test_intake_cases(void) {
    /* A caller saw a shot. The officer arriving later saw only the carried
     * weapon. Keep the real testimony unless that officer sees a fresh shot. */
    for (int fresh=0; fresh<2; ++fresh) {
        reset();
        page.cfg.crime_fallback_ms=1000;
        add(3,4,0);
        entities[2].shooting=entities[2].armed=1;
        tick(0);
        assert(!reports && mod_npc_crime_pending());
        entities[2].shooting=fresh;
        add(4,0,1);
        tick(300);
        assert(reports==fresh && !crime_reports_pending());
        entities[2].shooting=0;
        tick(700);
        assert(reports==1 && crime==PEO_CRIME_DISCHARGE_GUN);
        assert(entities[2].initial_report_mode==(fresh ? REPORT_SPOTTED : REPORT_SEARCH));
    }
    /* Reuse a slot across 31 independently confirmed cases, then lose the
     * preparation on the next actor. A repeat may recover, not claim a prior
     * actor, and must not block the following independent case. */
    reset();
    page.cfg.pursuit_response_mode=PEO_RESPONSE_ASSISTED;
    PeoPedSnap *original=entities[2].p;
    for (unsigned i=0; i<33; ++i) {
        wanted(2,0,0);
        entities[2].native_case=0;
        ++original->ref.hi;
        frame.now_ms+=350;
        peo_law_frame_begin(&frame);
        crime_reports_begin(&frame,&page.cfg,1);
        CrimeReport r={.source=CR_OFFICER,.crime=PEO_CRIME_DISCHARGE_GUN,.stars=3,
                       .seen_ms=frame.now_ms,.scene=original->pos};
        if (i==31) { missing_component=1; prepare_fault=17; }
        crime_reports_offer(&frame,&page.cfg,original,r,NULL);
        crime_reports_flush(&frame,&page.cfg);
        if (i==31) {
            assert(crime_reports_pending() && !peo_law_report_pending(original->ref));
            intake_flush(500);
            assert(intake_count==1 && dispatches[2]==31);
            missing_component=prepare_fault=0;
        }
        wanted(2,3,1000+i);
        entities[2].native_case=1+(int)i;
        intake_flush(300);
        assert(peo_law_case_owned(original->ref,1000+i) && dispatches[2]==(int)i+1);
    }
    assert(reports==32 && intake_count==1);
    /* The suspect's own case handle can arrive first, with both star level
     * and native LAW number delayed past the initial four-second window. */
    for (int replace=0; replace<3; ++replace) {
        CrimeReport shot=intake_scene(1,1);
        PeoPedSnap *p=entities[2].p;
        crime_reports_offer(&frame,&page.cfg,p,shot,NULL);
        crime_reports_flush(&frame,&page.cfg);
        intake_flush(500);
        assert(intake_count==1 && !raises && !dispatches[2]);
        missing_component=prepare_fault=0;
        wanted(2,0,325);
        intake_flush(500);
        intake_flush(LAW_REPORT_WAIT_MS);
        assert(peo_law_report_pending(p->ref) && !peo_law_case_owned(p->ref,325));
        assert(!dispatches[2]);
        if (replace==2) {
            intake_flush(LAW_BIND_WAIT_MS);
            assert(!peo_law_report_pending(p->ref) && !dispatches[2]);
            continue;
        }
        wanted(2,3,replace?326:325);
        entities[2].native_case=1;
        intake_flush(100);
        assert(peo_law_case_owned(p->ref,325)==!replace && !peo_law_case_owned(p->ref,326));
        assert(intake_count==1 && !raises && dispatches[2]==!replace);
    }
    /* No acknowledgement at all. The original testimony may not be played
     * back but a newly witnessed shot must not inherit a 30s case cooldown. */
    for (int fresh=0; fresh<2; ++fresh) {
        reset();
        page.cfg.pursuit_response_mode=PEO_RESPONSE_ASSISTED;
        page.cfg.crime_fallback_ms=0;
        page.cfg.crime_retry_ms=30000;
        add(3,4,0);
        missing_component=1;
        prepare_fault=17;
        entities[2].shooting=1;
        tick(0);
        entities[2].shooting=0;
        tick(500);
        assert(intake_count==1 && !raises && !dispatches[2]);
        missing_component=prepare_fault=0;
        tick(LAW_REPORT_WAIT_MS);
        assert(!peo_law_report_pending(entities[2].p->ref) && !dispatches[2]);
        entities[2].shooting=fresh;
        tick(100);
        assert(intake_count==1 && raises==fresh);
    }
    for (int mode=0; mode<6; ++mode) {
        CrimeReport shot = intake_scene(mode!=1, mode!=0);
        PeoPedSnap *p = entities[2].p;
        assert(crime_reports_offer(&frame, &page.cfg, p, shot, NULL).deferred);
        crime_reports_flush(&frame, &page.cfg);
        assert(crime_reports_pending() && prepare_count==1 && !peo_law_report_pending(p->ref));
        p->pos.y = 11; /* The original witness location must survive. */
        intake_flush(499);
        assert(prepare_count==1 && !intake_count && !raises && !dispatches[2]);
        if (mode==2) missing_component = prepare_fault = 0;
        if (mode==3) ++p->ref.hi;
        if (mode==4) entities[2].native_case = 1;
        if (mode==5) p->is_cuffed = 1;
        intake_flush(1);
        assert(!crime_reports_pending());
        if (mode>=2) {
            assert(!intake_count && raises==(mode==2) && prepare_count==(mode==2 ? 2 : 1));
            continue;
        }
        assert(intake_count==1 && prepare_count==2 && !raises && !dispatches[2]);
        PeoLawResponse response;
        PeoDutyCase duty;
        assert(!peo_law_response(p,&response) && !peo_law_duty_case(p,&duty));
        intake_flush(LAW_CASE_RECOVERY_MS);
        assert(intake_count==1 && !recovery && !raises && !dispatches[2]);
        if (!mode) {
            /* Real LAW id zero arrives first. Wait for this actor's own case. */
            entities[2].native_case = 1;
            intake_flush(250);
            assert(peo_law_report_pending(p->ref) && !dispatches[2]);
            missing_component = prepare_fault = 0;
            wanted(2,3,827);
            intake_flush(250);
            assert(peo_law_case_owned(p->ref,827) && dispatches[2]==1 && !raises);
        } else {
            intake_flush(LAW_REPORT_WAIT_MS - LAW_CASE_RECOVERY_MS);
            assert(!peo_law_report_pending(p->ref) && !dispatches[2] && intake_count==1);
        }
    }

    /* The original civilian must still be eligible on the delayed attempt. */
    for (int swap=0; swap<2; ++swap) {
        CrimeReport shot = intake_scene(1,1);
        PeoPedSnap *p=entities[2].p, *w=add(3,4,0);
        shot.source=CR_CIVILIAN;
        shot.testimony=1;
        assert(crime_reports_offer(&frame,&page.cfg,p,shot,w).deferred);
        assert(!crime_reports_pending() && !intake_count);
        intake_flush(500);
        if (swap) w->is_cop=1;
        CrimeDecision result=crime_reports_offer(&frame,&page.cfg,p,shot,w);
        assert(!result.deferred && result.result==(swap?PEO_LAW_REJECTED:PEO_LAW_SUBMITTED));
        assert(intake_count==!swap && !raises && !dispatches[2]);
    }
    /* Passive carry, inferred related people and modes A/B/C must not use
     * this recovery. Repeated passive failures back off, yet a shot gets in. */
    CrimeReport shot=intake_scene(1,1);
    PeoPedSnap *p=entities[2].p;
    CrimeReport carry=shot;
    carry.source=CR_OPEN_GUN;
    carry.crime=PEO_CRIME_ASSAULT_ARMED;
    for (int i=0; i<3; ++i) {
        frame.now_ms += i==0 ? 0 : 1000;
        crime_reports_begin(&frame,&page.cfg,1);
        carry.seen_ms=frame.now_ms;
        crime_reports_offer(&frame,&page.cfg,p,carry,NULL);
        crime_reports_flush(&frame,&page.cfg);
    }
    assert(prepare_count==2 && !intake_count && !crime_reports_pending());
    shot.seen_ms=++frame.now_ms;
    crime_reports_begin(&frame,&page.cfg,1);
    crime_reports_offer(&frame,&page.cfg,p,shot,NULL);
    crime_reports_flush(&frame,&page.cfg);
    assert(prepare_count==3 && crime_reports_pending());
    for (int mode=PEO_RESPONSE_NATIVE; mode<=PEO_RESPONSE_ASSISTED; ++mode) {
        shot=intake_scene(1,1);
        page.cfg.pursuit_response_mode=mode;
        p=entities[2].p;
        if (mode==PEO_RESPONSE_ASSISTED) {
            shot.source=CR_ACCOMPLICE;
            shot.group_scene=17;
        }
        crime_reports_offer(&frame,&page.cfg,p,shot,NULL);
        crime_reports_flush(&frame,&page.cfg);
        assert(!intake_count && !crime_reports_pending() && !raises);
    }
    puts("PASS delayed intake, missing components, identity and witness recheck, no false dispatch or duplicate");
}
