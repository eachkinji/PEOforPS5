/* Actual shots by the same mutually engaged pair. No civilian, no hit,
 * no police LOS. A case may start without making the suspect visible. */
static void hidden_shooter_fixture(void) {
    reset();
    frame.now_ms=UINT32_MAX-150;
    frame.player_pos.x=300;
    page.cfg.crime_fallback_report=0;
    add(3,-10,1);
    entities[3].occluded=entities[3].fighting=2;
    entities[2].fighting=3;
}

static void test_fire_exchange(void) {
    enum { BOTH, COP_FIRST, ACTOR_FIRST, LATE_COP, LATE_ACTOR, OTHER_OBSERVER, VISIBLE };
    for (int mode=BOTH;mode<=VISIBLE;++mode) {
        hidden_shooter_fixture();
        if (mode==OTHER_OBSERVER) {
            frame.witness_cops=entities[3].p;
            frame.witness_cop_count=1;
            --frame.ped_count;
        }
        if (mode==VISIBLE) entities[3].occluded=0;
        int officer_led=mode==COP_FIRST || mode==LATE_ACTOR;
        int actor_led=mode==ACTOR_FIRST || mode==LATE_COP;
        if (mode==LATE_ACTOR) entities[2].fighting=0;
        if (mode==LATE_COP) entities[3].fighting=0;
        entities[2].shooting=!officer_led;
        entities[3].shooting=!actor_led;
        tick(0);
        if (officer_led || actor_led) {
            assert(!reports && !crime_reports_pending());
            entities[2].p->pos.y=9.f;
            entities[2].fighting=3;
            entities[3].fighting=2;
            entities[2].shooting=officer_led;
            entities[3].shooting=actor_led;
            tick(300);
        }
        assert(reports==1 && dispatches[2]==1 && crime==PEO_CRIME_DISCHARGE_GUN);
        assert(entities[2].initial_report_mode==(mode==VISIBLE ? REPORT_SPOTTED : REPORT_SEARCH));
        if (mode!=VISIBLE) {
            LawCase *c=find_case(entities[2].p->ref);
            assert(c && !c->visible && !peo_law_witnessed_now(entities[2].p));
            assert(c->last_seen_pos.y==(officer_led ? 9.f : 2.f));
        }
        tick(300);
        assert(reports==1);
    }
    enum { COP_ONLY, ACTOR_ONLY, COP_OTHER, ACTOR_OTHER, WRONG_SPACE, STALE,
           SWAP_COP, SWAP_ACTOR, DIFFERENT_COP, DISABLED, SUSPENDED, OFFICER_DOWN,
           ACTIVE_CASE, SHIELDED, CORDON, UNRELATED_HIT };
    for (int mode=COP_ONLY;mode<=UNRELATED_HIT;++mode) {
        hidden_shooter_fixture();
        entities[3].shooting=mode!=ACTOR_ONLY;
        if (mode==COP_OTHER) entities[3].fighting=1;
        if (mode==ACTOR_OTHER) entities[2].fighting=1;
        if (mode==WRONG_SPACE) entities[3].interior=2;
        if (mode==DISABLED) page.cfg.ai_cop_attack_create_bc=0;
        if (mode==SUSPENDED) frame.mission_suspended=1;
        if (mode==OFFICER_DOWN) entities[3].ragdoll=1;
        if (mode==ACTIVE_CASE) wanted(2,2,987);
        if (mode==SHIELDED) entities[2].damaged_by=1;
        if (mode==UNRELATED_HIT) {
            entities[2].damaged_by=3;
            entities[3].fighting=1;
        }
        if (mode==CORDON) {
            g_ai_player=frame.player_ref;
            CopHistory *h=cop_history(entities[3].p->ref,frame.now_ms,1);
            h->cordon_target=entities[2].p->ref;
            h->cordon_ms=frame.now_ms;
        }
        tick(0);
        assert(!reports);
        frame.mission_suspended=0;
        if (mode==SWAP_COP) ++entities[3].p->ref.hi;
        if (mode==SWAP_ACTOR) ++entities[2].p->ref.hi;
        if (mode==DIFFERENT_COP) {
            add(4,-8,1);
            entities[4].occluded=entities[4].fighting=2;
            entities[2].fighting=4;
        }
        entities[3].shooting=0;
        entities[2].shooting=mode!=COP_ONLY && mode!=UNRELATED_HIT;
        tick(mode==STALE ? AI_EXCHANGE_MS+1 : 300);
        assert(!reports && !crime_reports_pending() && !intake_count);
    }

    /* The actual shot is eligible for the established delayed intake path
     * when components are missing. It must never claim a case prematurely. */
    hidden_shooter_fixture();
    page.cfg.pursuit_response_mode=PEO_RESPONSE_ASSISTED;
    missing_component=1;
    prepare_fault=17;
    entities[2].shooting=entities[3].shooting=1;
    tick(0);
    assert(crime_reports_pending() && !intake_count && !reports);
    entities[2].shooting=entities[3].shooting=0;
    tick(LAW_PREPARE_RETRY_MS);
    assert(intake_count==1 && !reports && !dispatches[2] && !crime_reports_pending());
    assert(peo_law_report_pending(entities[2].p->ref));
    assert(!peo_law_case_owned(entities[2].p->ref,555));
    puts("PASS covered fire exchange, alternating shots, identities, real sight, defence and delayed intake");
}
