/* Changing the mock between readers exposes accidental duplicate native queries. */
static void test_evidence_cases(void) {
    reset();
    PeoPedSnap *p = entities[2].p, *other = add(3, 4.f, 0);
    PeoEntityRef target = {0};
    crime_evidence_begin(&frame);
    assert(!crime_evidence_attack(&frame, p));
    assert(!crime_evidence_jacking(&frame, p));
    entities[2].shooting = entities[2].jacking = 1;
    entities[2].victim = other->ref;
    assert(!crime_evidence_shooting(&frame, p) && !crime_evidence_melee_active(&frame, p));
    assert(!crime_evidence_jacking(&frame, p) && !crime_evidence_attack(&frame, p));

    /* A paused timer must not turn a one-frame shot into stale evidence. */
    crime_evidence_begin(&frame);
    const CrimeEvidence *a = crime_evidence_attack(&frame, p);
    assert(a && a->shooting && !peo_ref_valid(a->victim));
    assert(a->time == frame.now_ms && a->slot == p->slot && peo_ref_equal(a->actor, p->ref));
    assert(!crime_evidence_peek(&frame, p) && !crime_evidence_pending());
    entities[2].shooting = 0;
    assert(crime_evidence_shooting(&frame, p) && !crime_evidence_defense(&frame, p));
    assert(crime_evidence_melee_active(&frame, p) && !crime_evidence_melee(&frame, p, &target));
    entities[2].jacking = 0;
    assert(crime_evidence_jacking(&frame, p) && !crime_evidence_melee(&frame, p, NULL));
    entities[1].victim = entities[2].victim = other->ref;
    entities[2].nonhuman = 1;
    assert(peo_ref_equal(crime_evidence_melee_target_raw(&frame, entities[1].p), other->ref));
    assert(peo_ref_equal(crime_evidence_melee_target_raw(&frame, p), other->ref));
    entities[2].nonhuman = 0;
    entities[1].victim = (PeoEntityRef){0};
    crime_evidence_begin(&frame);
    assert(crime_evidence_melee(&frame, p, &target) && peo_ref_equal(target, other->ref));
    entities[2].victim = frame.player_ref;
    a = crime_evidence_attack(&frame, p);
    assert(a && !a->shooting && peo_ref_equal(a->victim, other->ref));
    assert(!crime_evidence_defense(&frame, p));
    entities[2].victim = other->ref;
    entities[3].victim = p->ref;
    crime_evidence_begin(&frame);
    assert(crime_evidence_defense(&frame, other));
    entities[3].melee_weapon = 1;
    assert(crime_evidence_defense(&frame, other));
    crime_evidence_begin(&frame);
    assert(!crime_evidence_defense(&frame, other));
    other->pos.y = 100.f;
    assert(!crime_evidence_attack(&frame, p));
    assert(!crime_evidence_melee(&frame, p, &target) && !peo_ref_valid(target));
    assert(!reports && !tasks && !raises && !clears);

    reset();
    p = entities[2].p;
    other = add(3, 4.f, 0);
    crime_evidence_begin(&frame);
    assert(!crime_evidence_note(&frame, p, 0, p->ref));
    assert(!crime_evidence_note(&frame, p, 0, (PeoEntityRef){0}));
    assert(crime_evidence_note(&frame, p, 0, frame.player_ref));
    assert(!crime_evidence_note(&frame, p, 0, frame.player_ref));
    assert(crime_evidence_pending() == 1 && crime_evidence_participant(frame.player_ref));
    assert(crime_evidence_participant(p->ref) && !crime_evidence_participant(other->ref));
    assert(!crime_evidence_attack(&frame, p) && !crime_evidence_melee_active(&frame, p));
    assert(peo_ref_equal(crime_evidence_peek(&frame, p)->victim, frame.player_ref));
    assert(crime_evidence_note(&frame, p, 1, (PeoEntityRef){0}));
    assert(!crime_evidence_note(&frame, p, 0, other->ref));
    assert(crime_evidence_pending() == 1 && crime_evidence_peek(&frame, p)->shooting);
    assert(!crime_evidence_participant(frame.player_ref) && !crime_evidence_shooting(&frame, p));

    /* A bucket collision is independent. A new identity in the same slot is not. */
    other->slot = p->slot + 256U;
    assert(crime_evidence_note(&frame, other, 0, frame.player_ref));
    assert(crime_evidence_pending() == 2);
    ++p->ref.hi;
    entities[2].shooting = 1;
    assert(!crime_evidence_peek(&frame, p) && crime_evidence_shooting(&frame, p));
    assert(crime_evidence_pending() == 1 && crime_evidence_peek(&frame, other));
    other->slot = 3;
    assert(!crime_evidence_peek(&frame, other));
    crime_evidence_consume();
    entities[2].shooting = 0;
    assert(!crime_evidence_pending() && crime_evidence_shooting(&frame, p));

    assert(crime_evidence_note(&frame, p, 1, (PeoEntityRef){0}));
    ++frame.player_ref.hi;
    assert(!crime_evidence_peek(&frame, p) && !crime_evidence_shooting(&frame, p));
    assert(crime_evidence_note(&frame, p, 0, other->ref));
    frame.now_ms = 0;
    assert(!crime_evidence_peek(&frame, p) && !crime_evidence_pending());
    assert(crime_evidence_note(&frame, p, 0, other->ref));
    frame.mission_suspended = 1;
    valid_world = 0;
    assert(!crime_evidence_attack(&frame, p) && !crime_evidence_pending());
    /* Notice-only paths must work up to the scan limit with no game calls. */
    frame.mission_suspended = 0;
    crime_evidence_begin(&frame);
    PeoPedSnap synthetic = *p;
    for (unsigned i = 0; i < PEO_MAX_SCANNED_PEDS; ++i) {
        synthetic.slot = 2U + i * 256U;
        synthetic.ref.hi = p->ref.hi + i;
        assert(crime_evidence_note(&frame, &synthetic, 0, frame.player_ref));
    }
    assert(crime_evidence_pending() == PEO_MAX_SCANNED_PEDS);
    assert(!crime_evidence_note(&frame, other, 1, (PeoEntityRef){0}));
    assert(crime_evidence_peek(&frame, p) && crime_evidence_peek(&frame, &synthetic));
    crime_evidence_begin(NULL);
    assert(!crime_evidence_pending());
    valid_world = 1;
    assert(!reports && !tasks && !raises && !clears);
    puts("PASS per-frame crime evidence, shared action checks, defense, notices and identity changes");
}
