/* Standalone link test. No AI tasks, sighting writer, case creation or gang state. */
#include <assert.h>
#include <stdio.h>
#include "crime_reports.h"
#include "law_events.h"

static PeoConfig cfg = {.ai_enabled=1, .ai_fix_cop_direct_witness=1};
static PeoFrameCtx world;
static int busy, sent, associations, reject_group;
static unsigned sent_slots[CRIME_REPORT_CAPACITY + 1];
static float last_y;
static uint32_t last_crime;
static int last_stars, civilian, indirect_count, missing;
PeoLawResult peo_law_submit_exchange(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos, int stars) {
    return peo_law_submit(ctx,ref,pos,PEO_CRIME_DISCHARGE_GUN,stars,0);
}
void peo_logf(const char *fmt, ...) { (void)fmt; }
int peo_law_auto_allowed(const PeoFrameCtx *ctx, int one) { return !one; }
PeoLawResult peo_law_submit(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                            uint32_t crime, int stars, int nonlethal) {
    ++indirect_count;
    return PEO_LAW_SUBMITTED;
}
PeoLawResult peo_law_submit_accomplice(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                       uint32_t crime, int stars, int nonlethal) {
    ++associations;
    if (reject_group) return PEO_LAW_REJECTED;
    return PEO_LAW_NATIVE_HANDOFF;
}
PeoLawResult peo_law_submit_witness(const PeoFrameCtx *ctx, const PeoPedSnap *p, const PeoPedSnap *w,
                                    PeoVec3 pos, uint32_t crime, int stars) {
    assert(w && w != p);
    ++civilian;
    return PEO_LAW_DISPATCH_QUEUED;
}
static CrimeDecision offer(int index, CrimeSource source, uint32_t crime, int stars) {
    PeoPedSnap *p = &world.peds[index];
    return crime_reports_offer(&world, &cfg, p, (CrimeReport){
        .source=source, .crime=crime, .stars=stars, .scene=p->pos, .seen_ms=world.now_ms,
        .testimony=source==CR_CIVILIAN, .group_scene=source == CR_ACCOMPLICE ? 12U : 0U
    }, source==CR_CIVILIAN ? &world.peds[2] : NULL);
}

static void setup(void) {
    crime_reports_reset();
    world = (PeoFrameCtx){.player_valid=1, .player_ref={100, 1},
                          .ped_count=CRIME_REPORT_CAPACITY + 1};
    for (int i = 0; i < world.ped_count; ++i) {
        PeoPedSnap *p = &world.peds[i];
        *p = (PeoPedSnap){.ptr=p, .slot=i+1, .ref={i+1, 1}, .pos={.y=i+1}};
    }
    busy = 1;
    sent = civilian = indirect_count = missing = 0;
    cfg = (PeoConfig){.ai_enabled=1, .ai_fix_cop_direct_witness=1, .crime_enabled=1,
                      .crime_fallback_report=1, .crime_report_hit_and_run=1};
}

PeoDirectState peo_law_direct_state(const PeoFrameCtx *ctx, PeoEntityRef ref, void *actor, uint32_t slot) {
    assert(ref.lo && ref.lo <= CRIME_REPORT_CAPACITY + 1);
    const PeoPedSnap *p = &world.peds[ref.lo-1];
    if (!peo_ref_equal(ref, p->ref) || actor != p->ptr || slot != p->slot) return PEO_DIRECT_INVALID;
    if (ref.lo == (unsigned)missing || ref.lo > (unsigned)ctx->ped_count) return PEO_DIRECT_MISSING;
    return busy ? PEO_DIRECT_BUSY : PEO_DIRECT_READY;
}
PeoLawResult peo_law_submit_officer(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                    uint32_t crime, int stars, int nonlethal) {
    assert(!busy && sent < CRIME_REPORT_CAPACITY + 1);
    sent_slots[sent++] = (unsigned)ref.lo;
    last_y = pos.y;
    last_crime = crime;
    last_stars = stars;
    busy = 1; /* a successful submission throttles the rest of this frame */
    return PEO_LAW_DISPATCH_REQUESTED;
}

static void retry(uint32_t dt) {
    world.now_ms += dt;
    busy = 0;
    crime_reports_begin(&world, &cfg, 1);
    crime_reports_flush(&world, &cfg);
}

static void test_crowded_direct_queue(void) {
    /* 250 ms intake throttle, ticks every 60 ms. A single volley should
     * reach the last shooter, including across UINT32_MAX. */
    for (int wrap=0; wrap<=1; ++wrap) {
        setup();
        world.now_ms = wrap ? UINT32_MAX-3950U : 0U;
        crime_reports_begin(&world,&cfg,1);
        for (int i=0; i<CRIME_REPORT_CAPACITY; ++i)
            offer(i,CR_OFFICER,PEO_CRIME_DISCHARGE_GUN,3);
        crime_reports_flush(&world,&cfg);
        for (int t=60; t<=CRIME_REPORT_CAPACITY*300; t+=60) {
            world.now_ms+=60;
            busy=t%300!=0;
            crime_reports_begin(&world,&cfg,1);
            crime_reports_flush(&world,&cfg);
        }
        assert(sent==CRIME_REPORT_CAPACITY && !crime_reports_pending());
        for (int i=0; i<sent; ++i) assert(sent_slots[i]==(unsigned)i+1);
    }
    /* No extra time for missing people, passive signs, a frozen tick or
     * a queue which never drains. Recheck identity throughout the grace. */
    for (int mode=0; mode<5; ++mode) {
        setup();
        offer(0, mode==0 ? CR_OPEN_GUN : CR_OFFICER,
              mode==0 ? PEO_CRIME_ASSAULT_ARMED : PEO_CRIME_DISCHARGE_GUN,3);
        if (mode==1) missing=1;
        int until=mode==2 ? 6000 : mode==3 ? 3000 : 4000;
        for (int t=0; t<until; t+=100) {
            world.now_ms+=100;
            crime_reports_begin(&world,&cfg,1);
            crime_reports_flush(&world,&cfg);
        }
        if (mode==4) ++world.peds[0].slot;
        missing=0;
        retry(mode==3 ? 1001 : 1);
        assert(!sent && !crime_reports_pending());
    }
}

int main(void) {
    test_crowded_direct_queue();
    /* Both the direct lane and a separately tracked attack on the player
     * can hold an older club or gun-butt assault at the same star level. */
    for (int player=0;player<2;++player) {
        setup();
        crime_reports_begin(&world,&cfg,1);
        CrimeReport melee={.source=CR_OFFICER, .crime=PEO_CRIME_ASSAULT_ARMED, .stars=3,
                           .player_melee=player, .seen_ms=world.now_ms, .scene=world.peds[0].pos};
        crime_reports_offer(&world,&cfg,&world.peds[0],melee,NULL);
        crime_reports_flush(&world,&cfg);
        world.now_ms+=100;
        world.peds[0].pos.y=15;
        crime_reports_begin(&world,&cfg,1);
        offer(0,CR_OFFICER,PEO_CRIME_DISCHARGE_GUN,3);
        busy=0;
        crime_reports_flush(&world,&cfg);
        assert(sent==1 && last_y==15 && last_crime==PEO_CRIME_DISCHARGE_GUN);
        assert(!crime_reports_pending());
    }
    /* Sixteen visible weapons cannot discard the only witnessed shooting. */
    setup();
    crime_reports_begin(&world,&cfg,1);
    for (int i=0; i<CRIME_REPORT_CAPACITY; ++i)
        offer(i,CR_OPEN_GUN,PEO_CRIME_ASSAULT_ARMED,3);
    assert(offer(CRIME_REPORT_CAPACITY,CR_OFFICER,PEO_CRIME_DISCHARGE_GUN,3).deferred);
    busy=0;
    crime_reports_flush(&world,&cfg);
    assert(sent==1 && sent_slots[0]==CRIME_REPORT_CAPACITY+1 && last_crime==PEO_CRIME_DISCHARGE_GUN);
    retry(250);
    assert(sent==2 && sent_slots[1]==1);
    /* A witnessed offence beats an incidental higher-star carry in either
     * scan order. Direct reports remain FIFO with respect to each other. */
    for (int reverse=0;reverse<2;++reverse) {
        setup();
        crime_reports_begin(&world,&cfg,1);
        offer(0,CR_OPEN_GUN,PEO_CRIME_ASSAULT_ARMED,3);
        if (reverse) offer(1,CR_OPEN_GUN,PEO_CRIME_ASSAULT_ARMED,3);
        offer(1,CR_DUTY,PEO_CRIME_ASSAULT_MELEE,1);
        if (!reverse) offer(1,CR_OPEN_GUN,PEO_CRIME_ASSAULT_ARMED,3);
        offer(2,CR_OFFICER,PEO_CRIME_DISCHARGE_GUN,3);
        busy=0;
        crime_reports_flush(&world,&cfg);
        assert(sent==1 && sent_slots[0]==2 && last_crime==PEO_CRIME_ASSAULT_MELEE);
        retry(250);
        assert(sent==2 && sent_slots[1]==3);
        retry(250);
        assert(sent==3 && sent_slots[2]==1 && !crime_reports_pending());
    }
    for (int mode = 0; mode < 5; ++mode) {
        setup();
        cfg.callout_mask = 1U << CO_VEHICLE;
        CrimeReport road = {.source=CR_OFFICER, .crime=PEO_CRIME_DANGEROUS_DRIVING,
                            .stars=1, .nonlethal=1, .observed_driving=1, .scene=world.peds[0].pos};
        assert(crime_reports_offer(&world, &cfg, &world.peds[0], road, NULL).deferred);
        assert(crime_reports_direct_pending(&world.peds[0]));
        if (mode == 1) cfg.callout_mask = 0;
        if (mode == 2) cfg.crime_enabled = 0;
        if (mode == 3) offer(0, CR_OFFICER, PEO_CRIME_DISCHARGE_GUN, 3);
        if (mode == 4) offer(0, CR_OFFICER, PEO_CRIME_ASSAULT_MELEE, 1);
        retry(250);
        assert(sent == (mode != 1 && mode != 2) && !crime_reports_pending());
        if (!mode) assert(last_crime == PEO_CRIME_DANGEROUS_DRIVING && last_stars == 1);
        if (mode == 3) assert(last_crime == PEO_CRIME_DISCHARGE_GUN);
        if (mode == 4) assert(last_crime == PEO_CRIME_ASSAULT_MELEE);
    }
    for (int i = 0; i < 2; ++i) {
        setup();
        offer(0, CR_OPEN_GUN, PEO_CRIME_ASSAULT_ARMED, 3);
        assert(crime_reports_direct_pending(&world.peds[0]));
        assert(!crime_reports_direct_pending(&world.peds[1]));
        world.now_ms = 120;
        offer(0, i ? CR_OFFICER_HIT : CR_OFFICER, i ? PEO_CRIME_COP_DEADLY : PEO_CRIME_DISCHARGE_GUN, 3);
        offer(0, CR_OPEN_GUN, PEO_CRIME_ASSAULT_ARMED, 3);
        retry(130);
        assert(sent == 1 && last_crime == (i ? PEO_CRIME_COP_DEADLY : PEO_CRIME_DISCHARGE_GUN));
        assert(!crime_reports_direct_pending(&world.peds[0]));
    }
    setup();
    for (int i = 0; i < world.ped_count; ++i)
        offer(i, CR_OFFICER, PEO_CRIME_ASSAULT_MELEE, 1);
    world.peds[0].pos.y = 22;
    offer(0, CR_OFFICER, PEO_CRIME_ASSAULT_MELEE, 1);
    world.peds[1].pos.y = 33;
    offer(1, CR_OFFICER, PEO_CRIME_DISCHARGE_GUN, 3);
    for (int i = 0; i < CRIME_REPORT_CAPACITY; ++i) {
        retry(250);
        assert(sent == i + 1 && sent_slots[i] == (unsigned)i + 1);
        if (i == 0) assert(last_y == 1 && last_stars == 1);
        if (i == 1) assert(last_y == 33 && last_stars == 3);
    }
    assert(world.now_ms == CRIME_REPORT_TTL_MS);
    retry(250);
    assert(sent == CRIME_REPORT_CAPACITY);

    for (int mode = 0; mode < 7; ++mode) {
        setup();
        world.now_ms = UINT32_MAX - 100;
        offer(0, CR_OFFICER, PEO_CRIME_DISCHARGE_GUN, 3);
        if (mode == 1) ++world.player_ref.hi;
        if (mode == 2) world.mission_suspended = 1;
        if (mode == 3) world.peds[0].ptr = &world.peds[1];
        if (mode == 4) ++world.peds[0].slot;
        if (mode == 5) crime_reports_reset();
        if (mode == 6) world.ped_count = 0;
        retry(250);
        world.ped_count = 1;
        retry(CRIME_REPORT_TTL_MS - 249);
        assert(sent == !mode);
    }
    setup();
    offer(0, CR_DUTY, PEO_CRIME_ASSAULT_MELEE, 1);
    world.now_ms = 250;
    busy = 0;
    crime_reports_begin(&world, &cfg, 1);
    offer(0, CR_OFFICER, PEO_CRIME_DISCHARGE_GUN, 3);
    crime_reports_flush(&world, &cfg);
    assert(sent == 1 && last_stars == 3 && !crime_reports_pending());
    busy = 0;
    offer(0, CR_CIVILIAN, PEO_CRIME_ASSAULT_MELEE, 1);
    assert(!civilian);
    busy = 1;
    assert(offer(1, CR_CIVILIAN, PEO_CRIME_ASSAULT_MELEE, 1).deferred && !crime_reports_pending());
    retry(250);
    assert(!civilian);
    assert(offer(1, CR_CIVILIAN, PEO_CRIME_ASSAULT_MELEE, 1).result == PEO_LAW_DISPATCH_QUEUED);
    assert(civilian == 1);

    setup();
    offer(0, CR_OFFICER, PEO_CRIME_HIT_AND_RUN_COP, 3);
    offer(0, CR_DUTY, PEO_CRIME_DISCHARGE_GUN, 3);
    offer(1, CR_OFFICER, PEO_CRIME_DISCHARGE_GUN, 3);
    cfg.crime_report_hit_and_run = 0;
    missing = 1;
    retry(250);
    assert(sent == 1 && sent_slots[0] == 2 && crime_reports_pending());
    missing = 0;
    retry(250);
    assert(sent == 2 && sent_slots[1] == 1 && !crime_reports_pending());

    setup();
    cfg.ai_cop_attack_create_bc = 1;
    cfg.ai_fix_cop_direct_witness = 0;
    offer(0, CR_CROSSFIRE, PEO_CRIME_DISCHARGE_GUN, 3);
    retry(250);
    assert(!sent && indirect_count == 1);
    cfg.crime_one_circle = 1;
    assert(offer(1, CR_CROSSFIRE, PEO_CRIME_DISCHARGE_GUN, 3).result == PEO_LAW_REJECTED);
    assert(indirect_count == 1);
    setup();
    cfg.crime_group_radius = 40.f;
    cfg.crime_report_gang_members = 1;
    busy = 0;
    crime_reports_begin(&world, &cfg, 1);
    assert(offer(0, CR_ACCOMPLICE, PEO_CRIME_DISCHARGE_GUN, 3).deferred);
    offer(1, CR_OFFICER, PEO_CRIME_DISCHARGE_GUN, 3);
    crime_reports_flush(&world, &cfg);
    assert(sent == 1 && !associations);
    retry(250);
    assert(!associations); /* No delayed attribution without fresh membership. */
    crime_reports_begin(&world, &cfg, 1);
    offer(0, CR_ACCOMPLICE, PEO_CRIME_DISCHARGE_GUN, 3);
    offer(2, CR_ACCOMPLICE, PEO_CRIME_DISCHARGE_GUN, 3);
    crime_reports_flush(&world, &cfg);
    assert(associations == 1 && !crime_reports_pending());
    setup();
    cfg.crime_group_radius = 40.f;
    cfg.crime_report_gang_members = 1;
    busy = 0;
    reject_group = 1;
    world.now_ms = UINT32_MAX - 500;
    crime_reports_begin(&world, &cfg, 1);
    offer(0, CR_ACCOMPLICE, PEO_CRIME_DISCHARGE_GUN, 3);
    crime_reports_flush(&world, &cfg);
    assert(associations == 2 && !crime_reports_pending());
    world.now_ms += 1000;
    crime_reports_begin(&world, &cfg, 1);
    assert(!offer(0, CR_ACCOMPLICE, PEO_CRIME_DISCHARGE_GUN, 3).deferred);
    assert(offer(1, CR_ACCOMPLICE, PEO_CRIME_DISCHARGE_GUN, 3).deferred);
    crime_reports_flush(&world, &cfg);
    assert(associations == 3);
    crime_reports_begin(&world, &cfg, 1);
    offer(0, CR_OPEN_GUN, PEO_CRIME_ASSAULT_ARMED, 3);
    crime_reports_flush(&world, &cfg);
    assert(sent == 1 && last_crime == PEO_CRIME_ASSAULT_ARMED);
    busy = 0;
    ++world.peds[1].ref.hi; /* New occupant at the same address and slot. */
    crime_reports_begin(&world, &cfg, 1);
    assert(offer(1, CR_ACCOMPLICE, PEO_CRIME_ASSAULT_ARMED, 3).deferred);
    crime_reports_flush(&world, &cfg);
    assert(associations == 4);
    world.now_ms += 5000;
    reject_group = 0;
    crime_reports_begin(&world, &cfg, 1);
    assert(offer(0, CR_ACCOMPLICE, PEO_CRIME_ASSAULT_ARMED, 3).deferred);
    crime_reports_flush(&world, &cfg);
    assert(associations == 5 && !crime_reports_pending());
    /* Turning off order member reports while collecting cancels even a valid offer. */
    setup();
    busy = 0;
    cfg.crime_group_radius = 40.f;
    cfg.crime_report_gang_members = 1;
    crime_reports_begin(&world, &cfg, 1);
    assert(offer(1, CR_ACCOMPLICE, PEO_CRIME_ASSAULT_ARMED, 3).deferred);
    cfg.crime_report_gang_members = 0;
    crime_reports_flush(&world, &cfg);
    assert(associations == 5 && !crime_reports_pending());
    puts("PASS automatic reports, source arbitration, FIFO, expiry, identity, testimony and timer wrap");
}
