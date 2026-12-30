static unsigned vr_stars_total(const unsigned *stars) {
    unsigned n=0;
    for (unsigned i=0;i<5;i++) n+=stars[i];
    return n;
}

/* White-box checks on the production quad batches, including transition frames. */
static unsigned role_tiles(unsigned tile) {
    unsigned count=0;
    for (unsigned i=0;i<vr.n;++i) {
        const VrQuad *q=&vr.batch[i];
        if (q->page==DUTY_SHEETS-1 && (unsigned)(q->u/21.f)==tile%12 &&
            (unsigned)(q->v/21.f)==tile/12) ++count;
    }
    return count;
}

static void role_frame(uint32_t ms) {
    radio_card_tick(ms);
    assert(radio_ready(ms));
    assert(radio_requested_cost()==vr.n && vr.n<=400);
    check_budget(400);
}

static void check_panel_corners(unsigned layer,unsigned expected) {
    const VrLayer l=vr.layers[layer];
    unsigned fill=0,stroke=0;
    assert(l.cost && l.begin+l.cost<=vr.n);
    for (unsigned i=l.begin;i<l.begin+l.cost;++i) {
        const VrQuad *q=&vr.batch[i];
        if (q->page!=DUTY_SHEETS-1) continue;
        unsigned tile=(unsigned)(q->v/21)*12+(unsigned)(q->u/21);
        if (tile<120 || tile>131) continue;
        assert(q->w==VR_PANEL_RADIUS && q->h==VR_PANEL_RADIUS);
        if (tile<124) ++fill;
        else if (q->color!=VR_RED_LIGHT && q->color!=VR_BLUE_LIGHT) ++stroke;
    }
    assert(fill==expected && stroke==(layer==VR_CARD?0:expected));
}

/* Read back the rendered emitters from left to right, independent of
 * submission order. A dark beat must cost exactly as much as a peak. */
static void check_roof_sequence(float height) {
    const unsigned peaks[]={55,216,405,566};
    const unsigned pairs[]={0x03,0x06,0x30,0x18};
    unsigned prev[18]={0};
    for (unsigned t=0;t<=2800;++t) {
        vr.n=0;
        vr_begin(VR_CARD,32,140,VR_CARD_WIDTH,height);
        vr_lights(VR_ASSIGNED,PEO_PHASE_PURSUIT,t,32,140,VR_CARD_WIDTH,height);
        assert(vr.n==18 && vr.layers[VR_CARD].cost==18);
        unsigned present=0,bright=0,wide=0,spill=0;
        for (unsigned j=0;j<vr.n;++j) {
            const VrQuad *q=&vr.batch[j];
            unsigned side=q->x<182?1:2;
            if (t) assert(q->alpha<=prev[j]+9 && prev[j]<=q->alpha+9U);
            prev[j]=q->alpha;
            /* Below the upper bends neither vertical corner band
             * outside [x+r, x+w-r] can receive roof spill light. */
            if (q->y+q->h/2>140+VR_PANEL_RADIUS) {
                assert(q->x-q->w/2>=48 && q->x+q->w/2<=316);
                assert(q->y+q->h/2<=140+height);
            }
            if (q->h>46) {
                assert(q->x==182 && q->w==268 && q->y-q->h/2==140 && q->y+q->h/2==140+height);
                assert(q->color==VR_BLUE_LIGHT || q->color==VR_RED_LIGHT);
                if (q->alpha>55) spill|=q->color==VR_BLUE_LIGHT?1:2;
            }
            if (q->h==42 && q->w==134 && q->alpha>210) wide|=side;
            if (q->h!=46) continue;
            assert(q->w>=69 && q->x-q->w/2>=48 && q->x+q->w/2<=316);
            unsigned pos=(unsigned)((q->x-48)/45);
            assert(pos<6 && q->color==(pos<3?VR_BLUE_LIGHT:VR_RED_LIGHT));
            present|=1U<<pos;
            if (q->alpha>210) bright|=1U<<pos;
        }
        assert(present==0x3f);
        if (t<1400) {
            assert(!bright);
            if (t%700==157) assert(wide==1 && spill==1);
            if (t%700==507) assert(wide==2 && spill==2);
        } else {
            for (unsigned p=0;p<4;++p) if (t%700==peaks[p]) {
                assert(!wide && bright==pairs[p] && spill==(p<2?1:2));
            }
        }
        if (t%350==147 || t%350==0) assert(!bright);
    }
}

static void check_lamps(unsigned mode,unsigned phase) {
    VrPhaseAnim pa=vr_phase_anim(phase);
    unsigned period=mode==VR_WANTED?pa.wanted_ms:pa.duty_ms;
    for (unsigned t=0;t<period;++t) {
        float left=vr_lamp(mode,phase,t,0),right=vr_lamp(mode,phase,t,1);
        assert(left==vr_lamp(mode,phase,t+period,0));
        assert(left==vr_lamp(mode,phase,t+period/2,1));
        assert(vr_lamp(mode,phase,t,2)==0);
        assert(left+right>.24f && left+right<1.25f);
    }
    int duty=mode==VR_ASSIGNED;
    unsigned halos=0,cores=0,glows=0;
    const VrLayer l=vr.layers[VR_CARD];
    for (unsigned i=l.begin;i<l.begin+l.cost;++i) {
        const VrQuad *q=&vr.batch[i];
        if (q->page!=DUTY_SHEETS-1) continue;
        unsigned tile=(unsigned)(q->v/21)*12+(unsigned)(q->u/21);
        int left=q->x<182, blue=left==duty;
        unsigned side=left?1:2;
        if (tile<VR_LEFT || tile>VR_ROOF) continue;
        if (duty) {
            assert(tile==VR_ROOF && q->y-q->h/2==140);
            if (q->x==182) {
                assert(q->w>=128 && q->w<=268);
                glows|=q->color==VR_BLUE_LIGHT?1:2;
                continue;
            }
        } else {
            assert(tile==(left?VR_LEFT:VR_RIGHT));
            assert(left?q->x-q->w/2==32:q->x+q->w/2==332);
            if (q->w<50) glows|=side;
        }
        if (q->color==VR_RED_CORE || q->color==VR_BLUE_CORE) {
            assert(q->color==(blue?VR_BLUE_CORE:VR_RED_CORE));
            assert(duty?(q->h>=10 && q->h<=15):q->w>=10);
            cores|=side;
        } else {
            assert(q->color==(blue?VR_BLUE_LIGHT:VR_RED_LIGHT));
            halos|=side;
        }
    }
    assert(halos==3 && cores==3 && glows==3);
}

static void check_six_phases(void) {
    static const unsigned order[6]={
        PEO_PHASE_REPORTED, PEO_PHASE_HEAT_UNKNOWN, PEO_PHASE_RESPONDING,
        PEO_PHASE_HEAT_KNOWN, PEO_PHASE_LOST, PEO_PHASE_PURSUIT
    };
    unsigned prev_duty_ms=10000, prev_want_ms=10000, prev_sweep_ms=10000;
    unsigned prev_duty_a=0, prev_want_a=0, prev_sweep_a=0;
    float prev_duty_area=0, prev_want_area=0, prev_sweep_area=0;
    for (unsigned i=0;i<6;++i) {
        unsigned ph=order[i];
        VrPhaseAnim pa=vr_phase_anim(ph);
        assert(pa.duty_ms<prev_duty_ms && pa.wanted_ms<prev_want_ms && pa.sweep_cycle<prev_sweep_ms);
        prev_duty_ms=pa.duty_ms; prev_want_ms=pa.wanted_ms; prev_sweep_ms=pa.sweep_cycle;

        /* 1. Assigned roof lightbar: peak alpha and roof+wash footprint grow strictly. */
        vr.n=0;
        vr_begin(VR_CARD,32,140,VR_CARD_WIDTH,220);
        vr_lights(VR_ASSIGNED,ph,pa.duty_ms*224/1000,32,140,VR_CARD_WIDTH,220);
        assert(vr.n==18);
        unsigned max_a=0; float max_area=0;
        for (unsigned j=0;j<vr.n;++j) {
            if (vr.batch[j].alpha>max_a) max_a=vr.batch[j].alpha;
            float area=vr.batch[j].w*vr.batch[j].h;
            if (area>max_area) max_area=area;
        }
        assert(max_a>prev_duty_a && max_area>prev_duty_area);
        prev_duty_a=max_a; prev_duty_area=max_area;

        /* 2. Wanted side sirens: peak alpha and side glow area grow strictly. */
        vr.n=0;
        vr_begin(VR_CARD,32,140,VR_CARD_WIDTH,220);
        vr_lights(VR_WANTED,ph,pa.wanted_ms*150/1000,32,140,VR_CARD_WIDTH,220);
        assert(vr.n==6);
        max_a=0; max_area=0;
        for (unsigned j=0;j<vr.n;++j) {
            if (vr.batch[j].alpha>max_a) max_a=vr.batch[j].alpha;
            float area=vr.batch[j].w*vr.batch[j].h;
            if (area>max_area) max_area=area;
        }
        assert(max_a>prev_want_a && max_area>prev_want_area);
        prev_want_a=max_a; prev_want_area=max_area;

        /* 3. Listen scanner sweep: peak alpha and beam area grow strictly. */
        vr.n=0;
        vr_begin(VR_CARD,32,140,VR_CARD_WIDTH,220);
        vr_sweep(ph,46,180,272,pa.sweep_span/2);
        assert(vr.n>=1 && vr.n<=3);
        max_a=0; max_area=0;
        for (unsigned j=0;j<vr.n;++j) {
            if (vr.batch[j].alpha>max_a) max_a=vr.batch[j].alpha;
            float area=vr.batch[j].w*vr.batch[j].h;
            if (area>max_area) max_area=area;
        }
        assert(max_a>prev_sweep_a && max_area>prev_sweep_area);
        prev_sweep_a=max_a; prev_sweep_area=max_area;
    }
    vr.n=0;
    vr_begin(VR_CARD,32,140,VR_CARD_WIDTH,220);
    vr_lights(VR_ASSIGNED,PEO_PHASE_INACTIVE,100,32,140,VR_CARD_WIDTH,220);
    vr_lights(VR_WANTED,PEO_PHASE_INACTIVE,100,32,140,VR_CARD_WIDTH,220);
    vr_sweep(PEO_PHASE_INACTIVE,46,180,272,100);
    assert(vr.n==0);
}

static void check_borderless_panel(void) {
    for (unsigned role=VR_LISTEN;role<=VR_ASSIGNED;++role) {
        intel_clear();
        card.role=role;
        for (unsigned p=PEO_PHASE_REPORTED;p<=PEO_PHASE_INACTIVE;++p) {
            intel.report.phase=p;
            vr.n=0;
            vr_begin(VR_CARD,32,140,300,200);
            vr_police_panel(1000,32,140,300,200,0);
            unsigned lamps=0,base=0;
            for (unsigned i=0;i<vr.n;++i) {
                const VrQuad *q=&vr.batch[i];
                unsigned tile=q->page==DUTY_SHEETS-1?
                    (unsigned)(q->v/21)*12+(unsigned)(q->u/21):0;
                assert(q->w>=10 && q->h>=10);
                if (q->color==VR_SURFACE) {
                    assert(!tile || (tile>=120 && tile<124));
                    ++base;
                    continue;
                }
                assert(tile>=VR_LEFT && tile<=VR_ROOF && q->du>10 && q->dv>10);
                assert(q->x-q->w*.5f>=32 && q->x+q->w*.5f<=332);
                assert(q->y-q->h*.5f>=140 && q->y+q->h*.5f<=340);
                ++lamps;
            }
            assert(lamps==((role==VR_LISTEN || p==PEO_PHASE_INACTIVE)?0u:role==VR_WANTED?6u:18u));
            assert(base==7);
            unsigned before=vr.n;
            vr_phase_label(318,161,p,255);
            assert(vr.n>=before+3 && vr.batch[before].page==DUTY_SHEETS-1);
        }
    }
    intel.has_case=1;
    intel.cases.groups=2;
    intel.report.phase=PEO_PHASE_HEAT_UNKNOWN;
    assert(vr_police_phase(PEO_SEEN)==PEO_PHASE_PURSUIT);
    assert(vr_police_phase(PEO_LOST)==PEO_PHASE_LOST);
    card.pending_end=1;
    assert(vr_police_phase(PEO_SEEN)==PEO_PHASE_INACTIVE);
    intel_clear();
}

static void check_roles(FILE *file) {
    check_borderless_panel();
    check_six_phases();
    check_roof_sequence(86);
    check_roof_sequence(264);
    mod_hud_radio_update(NULL);
    mod_hud_radio_intel(NULL,0);
    allow_pages=1;
    PeoRadioFrame f={.channels=4,.size=1,.police_count=1,
        .police={"调度中心  各单位请注意，目标正驾车逃离。"},
        .intel={{.role=6,.track=29,.cue=2,.sight=PEO_SEEN}}};
    PeoRadioCase c={.player_wanted=1,.player_vehicle=1,.key=29};
    mod_hud_radio_intel(&f,100);
    mod_hud_radio_update(&f);
    mod_hud_radio_case(&c,100);
    for (unsigned t=100;t<=2600;t+=20) {
        c.player_wanted=1+(t-100)/550;
        mod_hud_radio_case(&c,t);
        role_frame(t);
        assert(card.role==VR_WANTED && !role_tiles(VR_STAR) && !role_tiles(VR_ROOF));
        if (t>=540) assert(role_tiles(VR_AIM) && role_tiles(VR_LEFT) && role_tiles(VR_RIGHT));
        if (t==1800) {
            check_lamps(VR_WANTED,PEO_PHASE_PURSUIT);
            check_panel_corners(VR_CARD,4);
            assert(voices[vr_order[0]].width==VR_CARD_WIDTH && card.w.value==VR_CARD_WIDTH);
            capture(file,t);
        }
    }
    assert(vr_lamp(VR_WANTED,PEO_PHASE_PURSUIT,200,0)>vr_lamp(VR_WANTED,PEO_PHASE_PURSUIT,200,1));
    assert(vr_lamp(VR_WANTED,PEO_PHASE_PURSUIT,620,0)<vr_lamp(VR_WANTED,PEO_PHASE_PURSUIT,620,1));
    c=(PeoRadioCase){0};
    mod_hud_radio_case(&c,2700);
    role_frame(2850);
    assert(card.role==VR_CLEARED && !role_tiles(VR_STAR) && !role_tiles(VR_LEFT));
    capture(file,2850);
    mod_hud_radio_update(NULL);
    radio_card_tick(5350);
    assert(!card_pages && !intel.has_case);
    c=(PeoRadioCase){.key=32,.count=2,.groups=1};
    for (unsigned i=0;i<14;++i) {
        c.people[i]=(PeoRadioPerson){.slot=i+1,.incident=32,.reported_ms=5000+i,
            .visible=1,.in_vehicle=i?1:2,.crime=i?0x0BADC882:0x201B821E,.stars=1+i%5};
        c.faction[i]=i<8?PEO_FACTION_KINGFISHERS:PEO_FACTION_BLACK_MOTH;
    }
    f.intel[0]=(PeoRadioIntel){.role=7,.track=30,.cue=3,.sight=PEO_SEEN};
    strcpy(f.police[0],"警员  有两名嫌犯，正向北逃离。");
    mod_hud_radio_intel(&f,6000);
    mod_hud_radio_case(&c,6000);
    mod_hud_radio_update(&f);
    role_frame(6000);
    role_frame(6550);
    assert(card.role==VR_LISTEN && role_tiles(VR_GLINT)==3 && role_tiles(VR_RECEIVE)==1);
    assert(role_tiles(VR_STAR)==3 && !role_tiles(VR_ROOF) && !role_tiles(VR_LEFT));
    capture(file,6550);
    mod_hud_radio_intel(&f,7000);
    role_frame(7100);
    assert(!role_tiles(VR_GLINT)); /* a heartbeat must not restart the glint */
    c.assigned=1; c.count=14; c.groups=3; c.other_count=2;
    c.other[0]=(PeoRadioSummary){33,0x6A1ADE3D,2,0,1};
    c.other[1]=(PeoRadioSummary){34,0x6B981F4C,0,1,0};
    c.other_stars[1]=1; c.other_stars[2]=1;
    f.intel[0]=(PeoRadioIntel){.role=8,.track=31,.cue=4,.support={PEO_ARRIVED}};
    strcpy(f.police[0],"空中支援  已抵达现场，确认有多个目标。");
    mod_hud_radio_intel(&f,7200);
    mod_hud_radio_update(&f);
    mod_hud_radio_case(&c,7200);
    role_frame(7200);
    assert(vr_other.progress[0]>0.f && vr_other.progress[0]<1.f);
    role_frame(7800);
    assert(vr_other.progress[0]==1.f && vr_other.progress[1]==1.f);
    assert(card.role==VR_ASSIGNED && role_tiles(VR_SHIELD)==1);
    intel_report(&(PeoRadioIntel){.role=7,.track=311,.sight=PEO_STOPPED},7800);
    assert(intel.report.sight!=PEO_STOPPED && !card.pending_end && roster.active==14);
    check_lamps(VR_ASSIGNED,PEO_PHASE_PURSUIT);
    check_panel_corners(VR_CARD,4);
    check_panel_corners(0,0);
    check_panel_corners(VR_OTHER,0);
    assert(!role_tiles(VR_GLINT) && vr.layers[VR_OTHER].cost);
    assert(roster.rows==4 && roster.pages==4 && !roster.team[0].id && roster.active==14);
    capture(file,7800);
    c.other[0].held=1;
    c.sides=2;
    c.people[1].custody=c.people[2].custody=1;
    c.people[9].killed=1;
    mod_hud_radio_case(&c,8200);
    role_frame(8200);
    assert(vr_other.pulse_ms[0]==8200 && vr_other.pulse_color[0]==0x93e8ce);
    role_frame(9610);
    role_frame(10070);
    assert(roster.team[0].active==6 && roster.team[0].held==2 && roster.team[0].killed==0);
    assert(roster.team[1].active==5 && roster.team[1].held==0 && roster.team[1].killed==1);
    assert(roster.held==2 && roster.killed==1 && roster.total==14);
    assert(vr_stars_total(roster.stars)==11 && vr_stars_total(intel.cases.other_stars)==2);
    capture(file,10070);
    for (unsigned i=0;i<14;i++) {
        int keep_free=i==0 || i==5 || i==10 || i==13;
        c.people[i].killed=!keep_free && (i%2==1);
        c.people[i].custody=!keep_free && (i%2==0);
    }
    mod_hud_radio_case(&c,10500);
    role_frame(11299);
    assert(roster.settling && !roster.rows);
    role_frame(11300);
    assert(roster.rows==4 && roster.index[0]==0 && roster.index[1]==5 &&
           roster.index[2]==10 && roster.index[3]==13);
    c.people[10].visible=0; c.other_count=0; c.groups=1; c.other_stars[1]=c.other_stars[2]=0;
    mod_hud_radio_case(&c,11400);
    role_frame(11400);
    role_frame(11520);
    assert(vr_other.progress[0]>0.f && vr_other.progress[0]<1.f && vr.layers[VR_OTHER].cost);
    role_frame(11950);
    assert(role_tiles(VR_STAR)==1+1+1+4 && !vr.layers[VR_OTHER].cost);
    capture(file,11950);
    c.people[5].killed=1;
    mod_hud_radio_case(&c,12000);
    role_frame(12500);
    assert(roster.rows==4 && role_tiles(VR_STAR)==6 && roster.killed==6 && roster.held==5);
    /* The first reporter drops out of a confirmed group. F/K/N retain IDs. */
    c.people[5].incident=33;
    c.key=33;
    c.count=3;
    c.people[0]=c.people[5];c.people[1]=c.people[10];c.people[2]=c.people[13];
    c.sides=0;
    mod_hud_radio_case(&c,12700);
    role_frame(13200);
    assert(roster.id[1]==10 && roster.id[2]==13 && roster.active==2 && roster.killed==1);
    c.people[1].custody=1;
    c.people[2].killed=1;
    mod_hud_radio_case(&c,13500);
    role_frame(13900);
    assert(!role_tiles(VR_STAR) && card.pending_end && roster.killed==2 && roster.held==1);
    mod_hud_radio_update(NULL);
    radio_card_tick(16200);
    mod_hud_radio_case(&c,16400);
    radio_card_tick(16500);
    assert(!card_pages && !intel.has_case);
    c=(PeoRadioCase){.key=45,.count=160};
    for (unsigned i=0;i<160;++i) c.people[i]=(PeoRadioPerson){.incident=45,.slot=i+1,.stars=1+i%5};
    mod_hud_radio_case(&c,17000);
    role_frame(17000);
    mod_hud_radio_case(&c,48500);
    role_frame(48500);
    assert(card.progress==1 && roster.rows==4 && roster.pages==40 && roster.active==160);
    assert(roster.page==7 && roster.index[0]==28 && roster.index[3]==31);
    for (unsigned i=0;i<5;i++) assert(roster.stars[i]==32);
    mod_hud_radio_case(&(PeoRadioCase){0},48600);
    role_frame(48700);
    mod_hud_radio_case(&(PeoRadioCase){0},49800);
    radio_card_tick(50200);
    assert(!card_pages);
    mod_hud_radio_intel(NULL,51000);
    mod_hud_radio_update(NULL);
    page_requests=allow_pages=0;
    puts("PASS Radio role lamps, no player stars, group summary, stable four, other cases, closure and 160-person budget");
}
