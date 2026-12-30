/* Feed captions before the case snapshot, exactly as the script does. */
static void check_case_ownership(void) {
    const uint32_t start=UINT32_MAX-16000;
    PeoRadioCase c={.key=61,.groups=1,.assigned=1,.count=2,
        .people={{.incident=61,.slot=1,.reported_ms=25,.stars=2,.visible=1},
                 {.incident=61,.slot=2,.reported_ms=55,.stars=3,.visible=1}}};
    PeoRadioFrame f={.channels=4,.police_count=1,
        .intel={{.role=7,.track=1,.cue=1,.traits=1,
            .looks={{.subject=PEO_SUBJECT_A,.clothing={"Hat","Coat"}},
                    {.subject=PEO_SUBJECT_B,.description="Dark hair"}},
            .support={PEO_ARRIVED,PEO_EN_ROUTE},.plan={[PEO_PATROL]=PEO_PLAN_REQUEST}}}};
    allow_pages=1;
    intel_clear();
    mod_hud_radio_intel(&f,start);
    mod_hud_radio_case(&c,start);
    for (unsigned ms=0;ms<=120000;ms+=250) {
        mod_hud_radio_case(&c,start+ms);
        role_frame(start+ms);
    }
    assert(!strcmp(intel.report.looks[0].clothing[1],"Coat"));
    assert(!strcmp(intel.report.looks[1].description,"Dark hair"));
    assert(intel.deployed[PEO_AIR]==PEO_ARRIVED && intel.deployed[PEO_TACTICAL]==PEO_EN_ROUTE);
    assert(!intel.deployed[PEO_PATROL] && intel.requested[PEO_PATROL]==PEO_PLAN_REQUEST);
    /* An unnumbered stand-down cannot clear a live case's facts. */
    f.intel[0]=(PeoRadioIntel){.role=6,.track=20,.phase=PEO_PHASE_INACTIVE,.sight=PEO_STOPPED};
    mod_hud_radio_intel(&f,start+120250);
    mod_hud_radio_case(&c,start+120250);
    assert(intel.report.phase!=PEO_PHASE_INACTIVE && intel.deployed[PEO_AIR]);
    uint32_t now=start+121000;
    /* The new cue and second incident arrive on one tick. Regardless of
     * source order it must not change the first suspect's description. */
    f.intel[0]=(PeoRadioIntel){.role=8,.track=2,.looks={{.subject=PEO_SUBJECT_A,.clothing={"Wrong"}}},
                               .support={PEO_WITHDRAWING}};
    mod_hud_radio_intel(&f,now);
    c.groups=2;
    c.other_count=1;
    c.other[0]=(PeoRadioSummary){62,0,9,0,0};
    c.other_stars[4]=9;
    mod_hud_radio_case(&c,now);
    role_frame(now+3000);
    assert(!strcmp(intel.report.looks[0].clothing[0],"Hat") && intel.deployed[PEO_AIR]==PEO_ARRIVED);
    assert(vr.layers[VR_OTHER].cost && role_tiles(VR_STAR)==5);
    assert(roster.id[0]!=roster.id[1] && vr_person_color(roster.id[0])!=vr_person_color(roster.id[1]));
    c.groups=1; c.other_count=0;
    mod_hud_radio_case(&c,now+3100);
    assert(!strcmp(intel.report.looks[0].clothing[0],"Hat"));
    /* A short retraction and a delayed source heartbeat both keep the
     * owner. Neither stale UI nor unconfirmed text may escape on resume. */
    mod_hud_radio_case(&(PeoRadioCase){0},now+4550);
    radio_card_tick(now+4700);
    assert(!card_pages && intel.paused);
    mod_hud_radio_intel(&f,now+5600);
    radio_card_tick(now+5600);
    assert(!card_pages);
    mod_hud_radio_case(&c,now+5800);
    role_frame(now+5800);
    assert(intel.deployed[0] && intel.deployed[1] && !strcmp(intel.report.looks[0].clothing[0],"Hat"));
    f.intel[0]=(PeoRadioIntel){.role=8,.track=3,.looks={{.subject=PEO_SUBJECT_A,.removed=1}},
        .support={PEO_WITHDRAWING},.plan={[PEO_PATROL]=PEO_PLAN_UNAVAILABLE}};
    mod_hud_radio_intel(&f,now+6000);
    mod_hud_radio_case(&c,now+6000);
    role_frame(now+8500);
    role_frame(now+11000);
    assert(!intel.deployed[0] && intel.deployed[1] && !intel.requested[PEO_PATROL]);
    assert(!intel.report.looks[0].clothing[0][0] && !strcmp(intel.report.looks[0].clothing[1],"Coat"));
    mod_hud_radio_pause();
    c.people[0].reported_ms+=100;
    c.people[1].reported_ms+=100;
    mod_hud_radio_case(&c,now+11500);
    role_frame(now+11600);
    assert(!intel.deployed[1] && !intel.report.looks[0].subject);
    /* A player can be wanted before their first incident ID is available.
     * The wanted level and temporary ID gaps do not replace that pursuit. */
    c=(PeoRadioCase){.player_wanted=1};
    mod_hud_radio_case(&c,now+12000);
    f.intel[0]=(PeoRadioIntel){.role=7,.track=4,.clothing={"Cap","Jacket"},
                              .support={PEO_ARRIVED,PEO_ARRIVED}};
    mod_hud_radio_intel(&f,now+12200);
    c.key=95;
    mod_hud_radio_case(&c,now+12250);
    role_frame(now+14600);
    role_frame(now+17000);
    f.intel[0]=(PeoRadioIntel){.role=6,.track=21,.phase=PEO_PHASE_INACTIVE};
    mod_hud_radio_intel(&f,now+18000);
    mod_hud_radio_case(&c,now+18000);
    c.groups=2;
    mod_hud_radio_case(&c,now+18500);
    f.intel[0]=(PeoRadioIntel){.role=7,.track=22,.clothing={"Other","Wrong"}};
    mod_hud_radio_intel(&f,now+19000);
    mod_hud_radio_case(&c,now+19000);
    role_frame(now+19250);
    assert(!strcmp(intel.report.clothing[1],"Jacket") && !role_tiles(VR_STAR));
    c.groups=0;
    c.player_wanted=5;
    c.key=0;
    mod_hud_radio_case(&c,now+98000);
    role_frame(now+98000);
    assert(!role_tiles(VR_STAR) && intel.deployed[0] && intel.deployed[1]);
    assert(!strcmp(intel.report.clothing[1],"Jacket"));
    c.key=96;
    mod_hud_radio_case(&c,now+99000);
    role_frame(now+99000);
    assert(!intel.report.clothing[1][0] && !intel.deployed[0] && !intel.deployed[1]);
    mod_hud_radio_intel(NULL,now+100000);
    assert(!card_pages && !intel.has_case);
    page_requests=allow_pages=0;
    puts("PASS case ownership, ambiguous reports, 120s retention, suspension, replacement and player pursuit");
}
