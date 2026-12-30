/* Spans rollover. The timestamps of unrelated evidence must not advance
 * when a fresh report has a different unit or the same spoken identifier. */
static void check_radio_observers(void) {
    const uint32_t t=UINT32_MAX-500;
    intel_clear();
    intel.enabled=1;
    intel_report(&(PeoRadioIntel){.track=1,.role=6,.phase=PEO_PHASE_REPORTED},t);
    assert(!strcmp(vr_report_title(PEO_LOST,PEO_PHASE_REPORTED),"接到报案"));
    assert(!strcmp(card_person(&(PeoRadioPerson){0}),"未目视"));
    assert(!strcmp(card_person(&(PeoRadioPerson){.last_sight_ms=t}),"失去目视"));
    assert(!strcmp(card_person(&(PeoRadioPerson){.killed=1}),"已击毙"));
    assert(!strcmp(card_person(&(PeoRadioPerson){.custody=1,.killed=1}),"已击毙"));
    intel_report(&(PeoRadioIntel){.track=2,.role=7,.sight=PEO_SEEN,.unit="2-1"},t+100);
    intel_report(&(PeoRadioIntel){.track=3,.role=8,.sight=PEO_SEEN,.unit="Air 1"},t+200);
    intel_report(&(PeoRadioIntel){.track=4,.role=6,.phase=PEO_PHASE_REPORTED},t+300);
    assert(intel.report.phase==PEO_PHASE_PURSUIT && intel.sight_ms==t+200);
    intel_report(&(PeoRadioIntel){.track=5,.role=7,.sight=PEO_LOST,.unit="2-1"},t+350);
    assert(intel.partial && intel.report.sight==PEO_SEEN && intel.sight_ms==t+200);
    intel_report(&(PeoRadioIntel){.track=6,.role=8,.sight=PEO_LOST},t+400);
    assert(!intel.partial && intel.report.sight==PEO_LOST);
    intel_report(&(PeoRadioIntel){.track=7,.role=7,.sight=PEO_SEEN},t+500);
    intel_report(&(PeoRadioIntel){.track=8,.role=7,.sight=PEO_SEEN,.unit="2-1"},t+600);
    intel_report(&(PeoRadioIntel){.track=9,.role=7,.sight=PEO_LOST,.unit="2-1"},t+700);
    assert(intel.report.sight==PEO_LOST);
    intel_report(&(PeoRadioIntel){.track=10,.role=7,.sight=PEO_SEEN,.unit="1"},t+800);
    intel_report(&(PeoRadioIntel){.track=11,.role=7,.sight=PEO_SEEN,.unit="2"},t+900);
    intel_report(&(PeoRadioIntel){.track=12,.role=7,.sight=PEO_LOST,.unit="2"},t+1000);
    assert(intel.partial && intel.sight_ms==t+800);
    intel_report(&(PeoRadioIntel){.track=13,.role=7,.vehicle="SUV",.source=PEO_LOC_TRACKER},t+1100);
    intel_report(&(PeoRadioIntel){.track=14,.role=7,.vehicle="SUV"},t+1200);
    assert(intel.report.source==PEO_LOC_TRACKER);
    intel_report(&(PeoRadioIntel){.track=15,.role=7,.vehicle="Truck"},t+1300);
    assert(!intel.report.source);
    intel_report(&(PeoRadioIntel){.track=16,.role=7,.source=PEO_LOC_TRACKER},t+1400);
    intel_report(&(PeoRadioIntel){.track=17,.role=7,.on_foot=1},t+1500);
    assert(!intel.report.source && !intel.report.vehicle[0]);
    intel_report(&(PeoRadioIntel){.track=18,.role=7,.source=PEO_LOC_TRACKER},t+1600);
    intel_report(&(PeoRadioIntel){.track=19,.role=7,.source=PEO_LOC_LOST},t+1700);
    assert(!intel.report.source);
    intel_report(&(PeoRadioIntel){.track=20,.role=7,.source=PEO_LOC_CCTV},t+1800);
    intel_report(&(PeoRadioIntel){.track=21,.role=7,.source=PEO_LOC_LOST},t+1900);
    assert(intel.report.source==PEO_LOC_CCTV);
    radio_card_tick(t+31100);
    assert(!intel.partial && intel.report.sight==PEO_LOST && intel.sight_ms==t+1000);
    radio_card_tick(t+31300);
    assert(!intel.report.sight && !intel.report.phase);
    intel_report(&(PeoRadioIntel){.track=22,.role=6,.sight=PEO_SEEN},t+31400);
    intel_report(&(PeoRadioIntel){.track=23,.role=7,.sight=PEO_SEEN,.unit="1"},t+31500);
    intel_report(&(PeoRadioIntel){.track=24,.role=7,.sight=PEO_SEEN,.unit="2"},t+31600);
    intel_report(&(PeoRadioIntel){.track=25,.role=7,.sight=PEO_LOST},t+31700);
    assert(intel.partial && intel.report.sight==PEO_SEEN);
    intel_report(&(PeoRadioIntel){.track=26,.role=7,.sight=PEO_LOST,.unit="1"},t+31800);
    intel_report(&(PeoRadioIntel){.track=27,.role=7,.sight=PEO_LOST,.unit="2"},t+31900);
    assert(!intel.partial && intel.report.sight==PEO_LOST);
}

static void check_radio_dense(unsigned language) {
    intel_clear();
    PeoRadioFrame f={.size=1,.channels=4,.police_count=1,.language=language,
        .police={"警员  调度中心请注意，嫌疑人最后出现在沿河公路。\nDispatch, two suspects last seen on River Road. Requesting backup."},
        .intel={{.role=7,.track=2,.cue=1,.phase=PEO_PHASE_LOST,.search=PEO_SEARCH_ACTIVE,.sight=PEO_LOST,
          .threat=PEO_THREAT_GUN,.suspected=1,.split=1,.source=PEO_LOC_CCTV,.traits=1,.identified=1,
          .support={PEO_ARRIVED,PEO_EN_ROUTE,PEO_ARRIVED,PEO_EN_ROUTE},
          .vehicle="Sport utility vehicle",.color="Silver",.location="Southbound River Road",
          .looks={{.subject=PEO_SUBJECT_A,.identified=1,.description="Tall with blond hair",
                   .clothing={"Black baseball cap","Long sleeve shirt","Dark blue jeans"}},
                  {.subject=PEO_SUBJECT_B,.identified=1,.description="Medium build, brown hair",
                   .clothing={"Red baseball cap","Yellow leather jacket","Brown pants"}}},
          .clothing={"Dark baseball cap","Long sleeve shirt","Blue jeans"}}}};
    PeoRadioCase c={.key=321,.assigned=1,.groups=1,.count=4};
    for (unsigned i=0;i<c.count;++i)
        c.people[i]=(PeoRadioPerson){.slot=i,.incident=c.key,.stars=5,.visible=1,
                                      .in_vehicle=2,.crime=0x123B539FU};
    mod_hud_radio_intel(&f,500);
    mod_hud_radio_case(&c,500);
    mod_hud_radio_update(&f);
    unsigned peak=0;
    for (unsigned ms=500;ms<19600;ms+=25) {
        radio_card_tick(ms);
        assert(radio_ready(ms));
        unsigned sum=radio_primary_cost()+radio_intel_cost();
        assert(card.dense && radio_intel_cost() && sum<=400);
        if (ms>=1000) {
            assert(radio_primary_cost());
            check_budget(400);
            assert(left_count>=sum);
        }
        if (peak<sum) peak=sum;
    }
    printf("PASS dense police card (%s): peak %u/400 including primary voice\n",language==2?"EN":"ZH",peak);
    mod_hud_radio_update(NULL);
    intel_clear();
}

static void check_radio_facts(void) {
    check_radio_observers();
    const uint32_t t=UINT32_MAX-2500;
    intel_clear();
    intel.enabled=1;
    intel_report(&(PeoRadioIntel){.track=1,.role=7,.phase=PEO_PHASE_REPORTED},t);
    assert(intel.report.phase==PEO_PHASE_REPORTED);
    intel_report(&(PeoRadioIntel){.track=2,.role=7,.traits=1,.identified=1,
        .looks={{.subject=PEO_SUBJECT_B,.identified=1,.name="Lee",.description="Tall",.clothing={"Cap","Coat"}},
                {.subject=PEO_SUBJECT_A,.known=1,.clothing={"Hat","Shirt","Jeans"}}},
        .clothing={"Visor","Tee"},.threat=PEO_THREAT_POSSIBLE,.split=1},t+10);
    assert(intel.report.phase==PEO_PHASE_RESPONDING);
    assert(vr_appearance(0,272,0)==24+3*21+24+2*21);
    intel_report(&(PeoRadioIntel){.track=3,.role=7,.phase=PEO_PHASE_HEAT_UNKNOWN,.threat=PEO_THREAT_GUN,
        .looks={{.subject=PEO_SUBJECT_A,.removed=1,.clothing={"","Jacket"}},
                {.subject=PEO_SUBJECT_UNKNOWN,.removed=2,.description="Black hair"}}},t+400);
    assert(intel.report.phase==PEO_PHASE_HEAT_KNOWN);
    assert(!strcmp(intel.report.looks[0].name,"Lee") && !strcmp(intel.report.looks[0].clothing[0],"Cap"));
    assert(!intel.report.looks[1].clothing[0][0] && !strcmp(intel.report.looks[1].clothing[1],"Jacket"));
    assert(!strcmp(intel.report.looks[1].clothing[2],"Jeans"));
    assert(!strcmp(intel.report.clothing[0],"Visor") && !intel.report.clothing[1][0]);
    assert(!strcmp(intel.description,"Black hair") && intel.report.threat==PEO_THREAT_GUN);
    radio_card_tick(t+400);
    assert(radio_ready(t+400) && radio_ready(t+880));
    assert(radio_intel_cost()>40 && radio_intel_cost()<=400);
    intel_report(&(PeoRadioIntel){.track=4,.role=7,.source=PEO_LOC_CCTV,.location="Road",
        .sight=PEO_SEARCH,.search=PEO_SEARCH_ORDERED,.threat=PEO_THREAT_CLEAR},t+900);
    assert(!intel.report.threat && !strcmp(vr_location_label(),"监控定位"));
    assert(!strcmp(vr_report_title(PEO_SEARCH,PEO_PHASE_LOST),"下令搜索"));
    intel_report(&(PeoRadioIntel){.track=5,.role=7,.search=PEO_SEARCH_ACTIVE,.suspected=1},t+1000);
    assert(intel.report.suspected && intel.report.sight==PEO_SEARCH);
    intel_report(&(PeoRadioIntel){.track=6,.role=7,.sight=PEO_SEEN},t+1200);
    assert(!intel.report.suspected && !intel.report.search && intel.report.regained);
    intel_report(&(PeoRadioIntel){.track=7,.role=7,.plan={PEO_PLAN_REQUEST}},t+1300);
    assert(!vr_notice_phase(0) && intel.queued==1);
    radio_card_tick(t+3600);
    assert(!intel.deployed[0] && !intel.queued && !intel.report.plan[0]);
    intel_report(&(PeoRadioIntel){.track=8,.role=8,.support={PEO_ARRIVED}},t+3700);
    radio_card_tick(t+6000);
    assert(intel.deployed[0]==PEO_ARRIVED);
    intel_report(&(PeoRadioIntel){.track=9,.role=8,.plan={PEO_PLAN_RETURN_REQUEST}},t+6100);
    radio_card_tick(t+8400);
    assert(!intel.queued && intel.deployed[0]==PEO_ARRIVED && !intel.report.regained);
    intel_report(&(PeoRadioIntel){.track=10,.role=8,.plan={PEO_PLAN_REFUEL}},t+8500);
    radio_card_tick(t+10800);
    assert(!intel.deployed[0] && !intel.report.support[0]);
    intel_report(&(PeoRadioIntel){.track=11,.role=8,.support={0,PEO_ARRIVED}},t+10900);
    radio_card_tick(t+13200);
    assert(intel.deployed[1]==PEO_ARRIVED);
    radio_card_tick(t+30311);
    assert(!intel.report.looks[0].subject && !intel.report.looks[1].clothing[2][0]);
    assert(!strcmp(intel.report.looks[1].clothing[1],"Jacket"));
    assert(!intel.report.split && !intel.report.identified && !intel.report.traits);
    radio_card_tick(t+30900);
    assert(!intel.deployed[1] && !intel.report.looks[1].subject && !intel.description[0]);
    intel_report(&(PeoRadioIntel){.track=12,.role=6,.phase=PEO_PHASE_INACTIVE},t+31000);
    assert(intel.report.phase==PEO_PHASE_INACTIVE && !intel.report.location[0] && !intel.report.sight);
    radio_card_tick(t+33600);
    assert(!card_pages && !intel.valid);
    check_radio_dense(1);
    check_radio_dense(2);
    intel_clear();
    puts("PASS independent police observers, search, tracking, clothing, support plans and expiry");
}
