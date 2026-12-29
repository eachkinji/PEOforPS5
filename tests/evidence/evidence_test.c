#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "duty_evidence.h"
#include "peo_callout.h"

static PeoFrameCtx ctx;
static PeoPedSnap a, b;
static const PeoEntityRef car = {.lo=10, .hi=17};
static int32_t v[PH_COUNT];

static void begin(int id, unsigned seed) {
    duty_evidence_reset();
    ctx = (PeoFrameCtx){.player_on_duty=1, .now_ms=0xffffff00U};
    a = (PeoPedSnap){.ref={5,13}, .ptr=&a, .slot=7, .incident_id=PEO_INCIDENT_NONE};
    b = (PeoPedSnap){.ref={5,14}, .ptr=&b, .slot=8, .incident_id=PEO_INCIDENT_NONE};
    duty_evidence_begin(&ctx, &a, id, seed);
    assert(duty_evidence_subject(&a) && !duty_evidence_subject(&b));
}

static void isolation(void) {
    begin(CO_DUI, 16);
    duty_evidence_publish(a.ref, v);
    assert(v[PH_DUTY_CHARGES] == DE_DUI && !v[PH_DUTY_EVIDENCE] && !v[PH_DUTY_FACTS]);
    DutyFinding f, again;
    PeoPedSnap stale = a;
    stale.ptr = &b;
    duty_evidence_begin(&ctx, &stale, CO_DUI, 11);
    assert(!duty_evidence_subject(&stale) && duty_evidence_subject(&a));
    stale = a; ++stale.slot;
    assert(!duty_evidence_subject(&stale));
    stale = a; stale.is_cop = 1;
    assert(!duty_evidence_subject(&stale));
    duty_evidence_begin(&ctx, &b, CO_SUSPICIOUS, 321);
    assert(duty_evidence_subject(&b));
    assert(!duty_evidence_check(a.ref, DE_PLATE, 0, &f));
    assert(!duty_evidence_check(a.ref, DE_LICENSE, 0, &f));
    assert(duty_evidence_driver(a.ref, car));
    assert(!duty_evidence_driver(a.ref, (PeoEntityRef){10,18}));
    assert(duty_evidence_check(a.ref, DE_BREATH, 0, &f));
    for (unsigned i=1; i<20; ++i) {
        duty_evidence_begin(&ctx, &a, CO_FUGITIVE, i);
        assert(duty_evidence_check(a.ref, DE_BREATH, 0, &again));
        assert(f.bac == again.bac && f.facts == again.facts);
    }
    assert(duty_evidence_check(a.ref, DE_PLATE, 0, &f));
    assert(duty_evidence_driver(a.ref, car));
    assert(duty_evidence_check(a.ref, DE_PLATE, 0, &again) && f.number == again.number);
    duty_evidence_publish(b.ref, v);
    assert(!v[PH_DUTY_TESTS] && !v[PH_DUTY_FACTS] && !v[PH_DUTY_EVIDENCE]);
    duty_evidence_publish((PeoEntityRef){0}, v);
    assert(!v[PH_DUTY_CHARGES] && !v[PH_DUTY_PROFILE] && !v[PH_DUTY_VERDICT]);
    assert(duty_evidence_check(b.ref, DE_SEARCH, 1, &f));
    assert(!(f.facts & DE_WEAPON)); /* carrying a legal tool is not a weapons charge */
    duty_evidence_reset();
    assert(!duty_evidence_matches(a.ref) && !duty_evidence_matches(b.ref));
}

static void receipt(void) {
    DutyFinding f;
    int stars, positive = 0, clear = 0;
    for (unsigned seed=0; seed<80; ++seed) {
        begin(CO_DUI, seed);
        assert(duty_evidence_driver(a.ref, car));
        assert(!duty_evidence_crime(a.ref, &stars) && !stars);
        assert(duty_evidence_check(a.ref, DE_BREATH, 0, &f));
        if (f.bac >= 80) {
            ++positive;
            assert(f.facts == DE_DUI && duty_evidence_crime(a.ref, &stars) == 0xAC89C840U && stars == 1);
            assert(!duty_evidence_close(a.ref, 6));
        } else {
            ++clear;
            assert(!f.facts && !duty_evidence_crime(a.ref, &stars) && !stars);
        }
    }
    assert(positive && clear);
    begin(CO_DUI, 19);
    duty_evidence_driver(a.ref, car);
    duty_evidence_fled(a.ref);
    assert(duty_evidence_crime(a.ref, &stars) == 0x4A2F4E5AU);
    duty_evidence_confirm(a.ref, 123);
    assert(!duty_evidence_crime(a.ref, &stars));
    assert(duty_evidence_close(a.ref, 1) == 1);
    assert(!duty_evidence_close(a.ref, 1) && duty_evidence_verdict(a.ref) == 2);
    duty_evidence_publish(a.ref, v);
    assert(v[PH_DUTY_CHARGES] == (DE_DUI | DE_FLIGHT) && v[PH_DUTY_EVIDENCE] == DE_FLIGHT);
    duty_evidence_begin(&ctx, &a, CO_DUI, 20);
    assert(!duty_evidence_matches(a.ref)); /* no duplicate disposition */
    a.wanted_level = 1;
    a.incident_id = 123;
    duty_evidence_begin(&ctx, &a, CO_PURSUIT_JOIN, 5);
    assert(!duty_evidence_matches(a.ref));
    a.incident_id++;
    duty_evidence_begin(&ctx, &a, CO_PURSUIT_JOIN, 5);
    duty_evidence_publish(a.ref, v);
    assert(duty_evidence_matches(a.ref) && v[PH_DUTY_EVIDENCE] == DE_CASE && !v[PH_DUTY_VERDICT]);
    begin(CO_DUI, 19);
    duty_evidence_driver(a.ref, car);
    duty_evidence_fled(a.ref);
    assert(duty_evidence_check(a.ref, DE_BREATH, 0, &f));
    duty_evidence_confirm(a.ref, 123);
    assert(duty_evidence_close(a.ref, 2) == 2 && duty_evidence_verdict(a.ref) == 1);
    begin(CO_DUI, 19);
    assert(duty_evidence_close(a.ref, 1) && duty_evidence_verdict(a.ref) == 3);
    begin(CO_NONE, 2);
    a.wanted_level = 1; a.incident_id = 44;
    duty_evidence_begin(&ctx, &a, CO_NONE, 3);
    assert(!duty_evidence_crime(a.ref, &stars));
    assert(duty_evidence_close(a.ref, 2) && duty_evidence_verdict(a.ref) == 1);
}

static void tests_and_tickets(void) {
    static const struct { int id, test, fact; uint32_t crime; } samples[] = {
        {CO_STOLEN, DE_PLATE, DE_STOLEN, 0x43A9ECA1U},
        {CO_FUGITIVE, DE_ID, DE_WARRANT, 0xF4757C90U},
        {CO_DEALING, DE_SEARCH, DE_CONTRABAND, 0xF4757C90U},
        {CO_DUI, DE_DRUG, DE_DRUG_DRIVING, 0xAC89C840U},
        {CO_WEAPON, DE_SEARCH, DE_WEAPON, 0x3A088B44U}
    };
    DutyFinding f;
    for (unsigned i=0; i<sizeof(samples)/sizeof(*samples); ++i) {
        int seen = 0;
        for (unsigned seed=0; seed<200 && !seen; ++seed) {
            begin(samples[i].id, seed);
            if (peo_callouts[samples[i].id].family == CO_VEHICLE) assert(duty_evidence_driver(a.ref, car));
            assert(!duty_evidence_crime(a.ref, NULL));
            assert(duty_evidence_check(a.ref, samples[i].test, samples[i].id == CO_WEAPON, &f));
            if (!(f.facts & samples[i].fact)) continue;
            assert(duty_evidence_crime(a.ref, NULL) == samples[i].crime);
            assert(!duty_evidence_ticket(a.ref, &f));
            ++seen;
        }
        assert(seen);
    }
    int ticket = 0, warn = 0, clean = 0;
    for (unsigned seed=0; seed<200; ++seed) {
        begin(CO_SUSPENDED, seed);
        duty_evidence_driver(a.ref, car);
        assert(!duty_evidence_close(a.ref, 6));
        assert(duty_evidence_check(a.ref, DE_LICENSE, 0, &f));
        assert(!duty_evidence_ticket(a.ref, &f)); /* ID still missing */
        assert(duty_evidence_check(a.ref, DE_ID, 0, &f));
        duty_evidence_publish(a.ref, v);
        if (v[PH_DUTY_TESTS] & DE_ARRESTABLE) continue;
        if (v[PH_DUTY_TESTS] & DE_CITABLE) {
            if (!warn) { warn = duty_evidence_close(a.ref, 4); continue; }
            assert(duty_evidence_ticket(a.ref, &f) && f.fee == 350);
            assert(!duty_evidence_ticket(a.ref, &f) && !duty_evidence_close(a.ref, 4));
            assert(duty_evidence_check(a.ref, DE_PLATE, 0, &f)); /* ticket leaves investigation open */
            if (!f.facts) ticket = duty_evidence_close(a.ref, 6);
        } else {
            assert(!duty_evidence_close(a.ref, 4));
            clean = duty_evidence_close(a.ref, 6);
        }
    }
    assert(ticket == 5 && warn == 4 && clean == 6);
}

static void stress(void) {
    int flight = 0;
    for (unsigned seed=0; seed<64 && !flight; ++seed) {
        begin(CO_FUGITIVE, seed);
        for (int i=0; i<80; ++i) {
            ctx.now_ms += 1100;
            duty_evidence_tick(&ctx, &a);
            if (!(flight = duty_evidence_resists(a.ref, 1, 0))) continue;
            assert(!duty_evidence_resists(a.ref, 0, 1));
            assert(!duty_evidence_crime(a.ref, NULL)); /* task is not proof */
            duty_evidence_fled(a.ref);
            assert(duty_evidence_crime(a.ref, NULL));
            break;
        }
    }
    assert(flight);
}

static void releases(void) {
    DutyFinding f;
    int complete = 0;
    for (unsigned seed=0; seed<100 && !complete; ++seed) {
        begin(CO_DUI, seed);
        assert(duty_evidence_check(a.ref, DE_ID, 0, &f));
        if (f.facts) continue;
        /* A driver-only lead cannot be investigated against a pedestrian. */
        duty_evidence_publish(a.ref, v);
        assert(!(v[PH_DUTY_TESTS] & DE_UNRESOLVED));
        assert(duty_evidence_close(a.ref, 6) && duty_evidence_verdict(a.ref) == 1);
        begin(CO_DUI, seed);
        assert(duty_evidence_driver(a.ref, car) && duty_evidence_check(a.ref, DE_ID, 0, &f));
        duty_evidence_publish(a.ref, v);
        assert(v[PH_DUTY_TESTS] & DE_UNRESOLVED);
        assert(duty_evidence_close(a.ref, 6) && duty_evidence_verdict(a.ref) == 3);
        begin(CO_DUI, seed);
        assert(duty_evidence_driver(a.ref, car) && duty_evidence_check(a.ref, DE_ID, 0, &f));
        assert(duty_evidence_check(a.ref, DE_BREATH, 0, &f));
        if (f.facts) continue;
        duty_evidence_publish(a.ref, v);
        assert(!(v[PH_DUTY_TESTS] & DE_UNRESOLVED));
        assert(duty_evidence_close(a.ref, 6) && duty_evidence_verdict(a.ref) == 1);
        ++complete;
    }
    assert(complete);
    begin(CO_STOLEN, 301);
    assert(duty_evidence_driver(a.ref, car) && duty_evidence_check(a.ref, DE_PLATE, 0, &f));
    DutyFinding other;
    duty_evidence_begin(&ctx, &b, CO_NONE, 0);
    assert(duty_evidence_driver(b.ref, car) && duty_evidence_check(b.ref, DE_PLATE, 0, &other));
    assert(f.number == other.number && f.facts == other.facts && (f.facts & DE_STOLEN));
}

static void scene_findings(void) {
    DutyFinding f;
    int stars;
    begin(CO_BAG_SNATCH, 7);
    PeoPedSnap stale = a;
    ++stale.slot;
    duty_evidence_scene(&stale, CO_BAG_SNATCH);
    duty_evidence_scene(&a, CO_DEALING);
    assert(!duty_evidence_crime(a.ref, &stars));
    duty_evidence_scene(&a, CO_BAG_SNATCH);
    duty_evidence_publish(a.ref, v);
    assert(!duty_evidence_crime(a.ref, &stars) && !stars);
    assert(v[PH_DUTY_EVIDENCE] == DE_EXCHANGE && (v[PH_DUTY_CHARGES] & DE_TAKING));
    assert(!(v[PH_DUTY_TESTS] & (DE_ARRESTABLE | DE_CITABLE)));
    duty_evidence_confirm(a.ref, 37);
    assert(!duty_evidence_crime(a.ref, &stars));
    begin(CO_DEALING, 13);
    duty_evidence_scene(&a, CO_DEALING);
    duty_evidence_publish(a.ref, v);
    assert(v[PH_DUTY_EVIDENCE] == DE_EXCHANGE && !duty_evidence_crime(a.ref, &stars));
    const int traffic[] = {CO_WRONGWAY, CO_TRAFFIC, CO_RACING, CO_RECKLESS, CO_ROADRAGE};
    for (unsigned i=0; i<sizeof(traffic)/sizeof(*traffic); ++i) {
        for (unsigned seed = 1; seed < 80; ++seed) {
            begin(traffic[i], seed);
            duty_evidence_scene(&a, traffic[i]);
            assert(duty_evidence_driver(a.ref, (PeoEntityRef){3,9}));
            assert(duty_evidence_check(a.ref, DE_ID, 0, &f) && !(f.facts & DE_TRAFFIC));
            assert(!duty_evidence_ticket(a.ref, &f));
            duty_evidence_scene(&a, traffic[i]);
            duty_evidence_publish(a.ref, v);
            assert(v[PH_DUTY_FACTS] & DE_TRAFFIC);
            if (!(v[PH_DUTY_TESTS] & DE_ARRESTABLE))
                assert(duty_evidence_ticket(a.ref, &f) && f.fee==150);
        }
    }
    const int leads[] = {CO_SHOPLIFT, CO_TRESPASS, CO_DISTURBANCE, CO_DRIVEOFF};
    for (unsigned i=0; i<sizeof(leads)/sizeof(*leads); ++i) {
        for (unsigned seed=0; seed<80; ++seed) {
            begin(leads[i], seed);
            duty_evidence_scene(&a, leads[i]);
            assert(duty_evidence_check(a.ref, DE_ID, 0, &f));
            assert(!(f.facts & (DE_DISORDER | DE_TRAFFIC | DE_TAKING)));
            assert(!duty_evidence_ticket(a.ref, &f));
            assert(duty_evidence_check(a.ref, DE_SEARCH, 0, &f) && !(f.facts & DE_TAKING));
        }
    }
}

static void file_pressure(void) {
    begin(CO_STOLEN, 314);
    ctx.player_on_duty = 0;
    ctx.peds[0] = a;
    ctx.ped_count = 1;
    DutyFinding first, later;
    assert(duty_evidence_driver(a.ref,car) && duty_evidence_check(a.ref,DE_PLATE,0,&first));
    for (unsigned i=0; i<145; ++i) {
        ctx.now_ms += 1800U;
        b.ref.lo = b.slot = i + 100;
        duty_evidence_begin(&ctx,&b,CO_TRAFFIC,i);
        assert(duty_evidence_subject(&b));
        assert(duty_evidence_driver(b.ref,(PeoEntityRef){100+i,17}));
    }
    assert(duty_evidence_subject(&a) && duty_evidence_check(a.ref,DE_PLATE,0,&later));
    assert(first.number == later.number && first.facts == later.facts);
    ctx.player_on_duty = 1;
    duty_evidence_begin(&ctx,&a,CO_STOLEN,42);
    duty_evidence_confirm(a.ref,33);
    duty_evidence_fled(a.ref);
    duty_evidence_confirm(a.ref,33);
    duty_evidence_publish(a.ref,v);
    assert(v[PH_DUTY_EVIDENCE] & DE_FLIGHT);
    duty_evidence_confirm(a.ref,34);
    duty_evidence_publish(a.ref,v);
    assert(v[PH_DUTY_EVIDENCE] == DE_CASE && !(v[PH_DUTY_TESTS] & (DE_PLATE | DE_DRIVER)));
    assert(!duty_evidence_crime(a.ref,NULL) && duty_evidence_subject(&b));
}

int main(void) {
    file_pressure();
    scene_findings();
    isolation();
    receipt();
    tests_and_tickets();
    stress();
    releases();
    puts("PASS stable evidence, seed isolation, verified charges, detention verdicts, citations and stress");
}
