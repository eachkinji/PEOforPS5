/* Exercise the resident's two-step reservation and actual output. */
static void submitted(unsigned left) {
    left_count=right_count=ext_count=0;
    radio_fit_budget(left);
    radio_draw(left);
    assert(radio_sent_count==left_count+right_count && radio_sent_count<=left);
}

static void check_stability(void) {
    const uint32_t start=UINT32_MAX-850;
    PeoRadioFrame f={.channels=5,.size=1,.language=1,.police_count=3,
        .police={"警员  追踪车辆中。\nUnit tracking vehicle.",
                 "调度中心  收到。","空中支援  发现目标。"},
        .intel={{.track=11,.role=7,.sight=PEO_SEEN},
                {.track=12,.role=6},{.track=13,.role=8}},
        .title="Station",.media={"News."},.media_channel=1};
    PeoRadioCase c={.count=2,.groups=1,.key=91,.assigned=1,
        .people={{.slot=1,.incident=91,.visible=1,.stars=4,.crime=0x123B539F},
                 {.slot=2,.incident=91,.visible=1,.stars=2,.crime=0x123B539F}}};
    allow_pages=1;
    mod_hud_radio_intel(&f,start);
    mod_hud_radio_update(&f);
    mod_hud_radio_case(&c,start);
    radio_card_tick(start);
    assert(radio_ready(start)); submitted(400);
    radio_card_tick(start+500);
    assert(radio_ready(start+500)); submitted(400);
    assert(card.progress==1);
    /* Every handoff replaces both the incident and officer's audio track.
     * Never go back to the entrance dot, even at the exact 60 ms swap. */
    for (unsigned dt=600;dt<=1200;dt+=120) {
        c.people[0].incident=c.people[1].incident=++c.key;
        ++f.intel[0].track;
        mod_hud_radio_case(&c,start+dt);
        mod_hud_radio_update(&f);
        for (unsigned k=0;k<=90;k+=30) {
            radio_card_tick(start+dt+k);
            assert(radio_ready(start+dt+k));
            assert(card.progress==1 && voices[vr_order[0]].progress==1);
            assert(card.started==start);
            const VrLayer *l=&vr.layers[0];
            unsigned words=0;
            for (unsigned j=l->begin;j<l->begin+l->cost;++j) {
                const VrQuad *q=&vr.batch[j];
                if (q->x>115 && q->color==VR_MAIN && q->h==16 && q->w>4) {
                    assert(q->alpha>=199);
                    ++words;
                }
            }
            assert(words);
            submitted(400);
            assert((radio_sent_mask&15)==15);
        }
    }
    /* Full detail does not fit on alternating ticks. Only the complete
     * header should remain, with a stable position for the first reply. */
    unsigned summary=0;
    for (unsigned t=0;t<30;++t) {
        radio_card_tick(start+1320+t*16);
        assert(radio_ready(start+1320+t*16));
        unsigned full=radio_intel_cost();
        submitted(t%2?400:full+radio_primary_cost()-1);
        assert(radio_intel_cost()<full);
        if (!t) summary=radio_intel_cost();
        assert(summary==radio_intel_cost() && (radio_sent_mask&9)==9);
        assert(vr.batch[vr.layers[0].begin].y<230);
    }
    /* Recover once stable and cover optional media losing one slot due
     * to an unrelated layer changing its glyph count. */
    for (unsigned t=0;t<36;++t) {
        uint32_t now=start+2700+t*16;
        radio_card_tick(now);
        assert(radio_ready(now));
        unsigned full=radio_requested_cost();
        assert(full<=400 && vr.layers[VR_MEDIA].cost);
        submitted(t%2?400:full-1);
        assert(radio_intel_cost()>summary);
        assert(!(radio_sent_mask&(1U<<VR_MEDIA)));
        assert((radio_sent_mask&15)==15);
    }
    radio_card_tick(start+3900);
    assert(radio_ready(start+3900)); submitted(400);
    assert(radio_sent_mask&(1U<<VR_MEDIA));
    for (unsigned t=0;t<24;++t) {
        uint32_t now=start+3950+t*16;
        radio_card_tick(now);
        assert(radio_ready(now));
        unsigned bare=vr.title_end-vr.title_start+1;
        unsigned need=radio_primary_cost()+bare;
        submitted(t%2?need:need-1);
        assert((radio_sent_mask&9)==9 && radio_intel_cost()==bare);
    }
    /* Exhaustive pressure sweep includes an almost-full game queue. */
    for (unsigned n=0;n<=400;++n) {
        uint32_t now=start+5000+16*n;
        radio_card_tick(now);
        assert(radio_ready(now));
        submitted(n);
        if (n>=6) assert(radio_sent_mask&1U);
        if (n>=40) assert(radio_sent_mask&(1U<<VR_CARD));
    }
    /* A retracting top plate must never own the active speaker's budget. */
    f.police_count=2;
    f.intel[0]=f.intel[1]; strcpy(f.police[0],f.police[1]);
    f.intel[1]=f.intel[2]; strcpy(f.police[1],f.police[2]);
    mod_hud_radio_update(&f);
    assert(radio_ready(start+11440));
    assert(vr.lead==1 && voices[vr_order[vr.lead]].active);
    submitted(radio_primary_cost());
    assert(radio_sent_mask==(1U<<vr.lead));
    mod_hud_radio_intel(NULL,start+11500);
    mod_hud_radio_update(NULL);
    assert(!radio_ready(start+11500) && !radio_sent_count && !radio_sent_mask);
    page_requests=allow_pages=0;
    puts("PASS card handoff, saturated replies, stable recovery, queue sweep and outgoing speaker priority");
}
