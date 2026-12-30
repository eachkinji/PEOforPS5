/* The same per-player LAW setters are used by two independent features.
 * Exercise duty with the legacy cordon option disabled unless explicitly set. */
static void duty_shield_start(void) {
    static uint64_t generation = 100;
    peo_law_release_player_shield(&frame);
    reset();
    frame.player_ref.hi = ++generation;
    entities[1].p->ref = frame.player_ref;
    peo_law_frame_begin(&frame);
    duty_start();
    entities[1].armed = 1;
    assert(!page.cfg.law_player_cordon_shield);
}

static void test_duty_shield(void) {
    duty_shield_start();
    assert(shield_ignore && shield_suppress && shield_action); /* Same frame as sign-in. */
    assert(mock_max_wanted == 0 && mock_police_ignore == 1 && mock_rel_affects_wanted == 0 &&
           mock_suppress_crime >= 1);
    entities[1].armed = 0;
    frame.active_incidents = 1;
    frame.now_ms += PLAYER_SHIELD_REFRESH_MS - 1;
    peo_law_update_player_shield(&frame);
    assert(shield_reaction_calls == 1 && shield_ignore && shield_action);
    frame.now_ms++;
    entities[1].shooting = 1;
    peo_law_update_player_shield(&frame);
    assert(shield_reaction_calls == 2 && shield_ignore && shield_action);

    /* First entry into a hot scene, even before the player selects a case. */
    entities[2].native_case = 412;
    entities[1].native_case = 1; /* Incident id 0, no visible star yet. */
    mod_duty_update(&frame);
    assert(frame.player_on_duty && shield_clears == 1 && !clears);
    frame.player_wanted_level = 3;
    mod_duty_update(&frame);
    assert(!frame.player_wanted_level && frame.player_on_duty && shield_clears == 1);
    frame.now_ms += 500;
    mod_duty_update(&frame);
    assert(shield_clears == 2 && entities[2].native_case == 412 && !clears && !tasks);
    entities[1].native_case = entities[1].shooting = 0;
    assert(mod_duty_command(&frame, PH_DUTY_SET, duty_model()[PH_DUTY_KEY]));
    assert(!frame.player_on_duty && !shield_ignore && !shield_action && !shield_suppress);
    assert(mock_max_wanted == 5 && mock_police_ignore == 0 && mock_rel_affects_wanted == 1);
    frame.player_wanted_level = 1;
    mod_duty_update(&frame);
    peo_law_update_player_shield(&frame);
    assert(frame.player_wanted_level == 1 && shield_clears == 2);

    duty_shield_start();
    PeoEntityRef previous = frame.player_ref;
    frame.player_ref = entities[2].p->ref;
    frame.player_ptr = entities[2].p->ptr;
    frame.player_wanted_level = 2;
    mod_duty_update(&frame);
    assert(peo_ref_equal(previous, shield_removed) && !shield_ignore && !shield_action);
    assert(!frame.player_on_duty && !shield_clears && frame.player_wanted_level == 2);

    duty_shield_start();
    frame.mission_suspended = 1;
    frame.player_wanted_level = 1;
    mod_duty_update(&frame);
    assert(!shield_suppress && !shield_ignore && !shield_action && !shield_clears);

    /* On-duty cop relationship-group Companion binding, hostile cop de-escalation & restore. */
    duty_shield_start();
    entities[1].rel_group = PEO_REL_PLAYER;
    mock_rel_cop_to_player = 3;
    mock_rel_calls = mock_damage_clears = 0;
    PeoPedSnap *cop = add(3, 8.f, 1);
    entities[3].rel_group = 0xC0900001U;
    entities[3].damaged_by = 1;
    entities[3].fighting = 1; /* hostile toward player */
    peo_law_update_player_shield(&frame);
    assert(mock_rel_cop_to_player == 0 && mock_damage_clears >= 1 && entities[3].damaged_by == 0);
    assert(entities[3].task_clears == 1);
    /* Signing out must cleanly restore the original cop-player relationship. */
    assert(mod_duty_command(&frame, PH_DUTY_SET, duty_model()[PH_DUTY_KEY]));
    assert(!frame.player_on_duty && mock_rel_cop_to_player == 3);
    (void)cop;
    reset();
    puts("PASS duty from sign-in to sign-out, cop rel immunity, de-escalation, native incident, cooldown, actor change, mission isolation");
}
