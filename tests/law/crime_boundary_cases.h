/* Use the public module lifecycle in the same order as entry.c. */
static void test_crime_boundaries(void) {
    PeoPedSnap *suspect = report_case(2);
    assert(!page.cfg.crime_blip_live);
    frame.player_on_duty = 1;
    page.cfg.crime_tick_ms = 500;
    suspect->pos.y = 7;
    tick(0);
    assert(created == 1 && blip_pos.y == 2 && !g_blips[0].spotted);
    entities[2].on_screen = 1;
    tick(50);
    assert(g_blips[0].spotted && blip_pos.y == 2 && peo_law_search_center(suspect).y == 7);
    suspect->pos.y = 7.125f;
    tick(50);
    assert(peo_law_search_center(suspect).y == 7.125f && blip_pos.y == 2 && !position_updates);
    entities[1].occluded = 2;
    suspect->pos.y = 26;
    tick(399);
    assert(peo_law_search_center(suspect).y == 7.125f && g_blips[0].spotted);
    assert(blip_pos.y == 2 && !position_updates);
    tick(1);
    assert(blip_pos.y == 7.125f && updated_pos.y == 7.125f && g_blips[0].spotted && position_updates == 1);
    entities[1].occluded = 0;
    entities[2].on_screen = 0;
    tick(1600);
    assert(blip_pos.y == 7.125f && !g_blips[0].spotted);
    entities[2].on_screen = 1;
    tick(50);
    assert(blip_pos.y == 26 && g_blips[0].spotted && created == 1);
    puts("PASS default sight-only core, per-frame player sight and immediate loss of coordinates");

    reset();
    frame.player_on_duty = 1;
    PeoPedSnap *a = entities[2].p, *b = add(3, 14, 0);
    tick(0);
    delay_dispatch = 1;
    assert(peo_law_submit_manual(&frame, a->ref, a->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
    assert(peo_law_submit_manual(&frame, b->ref, b->pos, 123, 3, 0) == PEO_LAW_DISPATCH_QUEUED);
    mod_npc_crime_tick(&frame);
    assert(created == 2 && radii[1] == 22.5f && radii[2] == 22.5f && !removed);
    wanted(2, 2, PEO_INCIDENT_NONE);
    wanted(3, 3, PEO_INCIDENT_NONE);
    entities[2].on_screen = 1;
    a->pos.y = 5;
    b->pos.y = 23;
    tick(50);
    assert(circle_pos[1].y == 2 && circle_pos[2].y == 14);
    entities[2].on_screen = 0;
    entities[3].on_screen = 1;
    a->pos.y = 9;
    tick(50);
    assert(circle_pos[1].y == 2 && circle_pos[2].y == 14);
    entities[3].on_screen = 0;
    b->pos.y = 29;
    wanted(2, 2, 731);
    wanted(3, 3, 732);
    frame.active_incidents = 2;
    tick(50);
    assert(created == 2 && !removed && circle_pos[1].y == 2 && circle_pos[2].y == 14);
    tick(350);
    assert(created == 2 && !removed && circle_pos[1].y == 5 && circle_pos[2].y == 23);
    puts("PASS two simultaneous unbound reports with separate sightings bind their original rings");

    suspect = report_case(2);
    page.cfg.crime_blip_live = 1; /* legacy INI must not reveal hidden coordinates */
    page.cfg.law_last_seen_search = 0;
    entities[2].on_screen=entities[2].spotted=1;
    refused_circles = 1;
    tick(0);
    assert(!created);
    suspect->pos.y = 22;
    tick(500);
    assert(created == 1 && blip_pos.y == 2 && !g_blips[0].spotted);
    suspect->pos.y = 47;
    tick(499);
    assert(created == 1 && blip_pos.y == 2);
    tick(1);
    assert(created == 1 && blip_pos.y == 2 && color == PEO_BLIP_MOD_BLUE);
    assert(peo_law_search_center(suspect).y == 2 && !position_updates);
    circle_live[1] = 0;
    suspect->pos.y = 55;
    tick(500);
    assert(created == 2 && circle_live[2] && blip_pos.y == 2 && !position_updates);
    add(3,40,1);
    tick(500);
    assert(blip_pos.y==55 && updated_pos.y==55 && g_blips[0].spotted);
    entities[3].occluded=2;
    suspect->pos.y=60;
    tick(600);
    assert(blip_pos.y==55 && updated_pos.y==55 && !g_blips[0].seen);
    suspect->pos.y=180;
    tick(2200);
    assert(blip_pos.y==55 && !g_blips[0].spotted && updated_pos.y==55);
    page.cfg.crime_wanted_blip_enabled = 0;
    tick(500);
    assert(!circle_live[2]);
    puts("PASS lost handle, stale native flag, off-duty camera, legacy settings and police LOS");

    reset();
    page.cfg.crime_tick_ms = 500;
    entities[2].p->pos.y = 20;
    add(3, 22, 0);
    add(4, 23, 0);
    tick(0);
    entities[2].victim = entities[3].p->ref;
    entities[3].damaged_by = 2;
    tick(50);
    entities[2].victim = (PeoEntityRef){0};
    tick(4100);
    assert(reports == 1 && dispatches[2] == 1);
    puts("PASS single-frame civilian assault between ordinary scans");

    reset();
    for (int i = 3; i <= 7; ++i) {
        add(i, (float)i, 0);
        entities[i].fighting = i < 7;
    }
    entities[2].shooting = 1;
    tick(0);
    entities[2].shooting = 0;
    tick(4100);
    assert(reports == 1 && dispatches[2] == 1);
    puts("PASS four busy witnesses cannot crowd out a safe eyewitness");

    for (int visible = 0; visible <= 1; ++visible) {
        reset();
        page.cfg.crime_wanted_blip_enabled = visible;
        page.cfg.law_dynamic_backup = page.cfg.pursuit_enabled = 0;
        page.cfg.ai_enabled = 0;
        frame.active_incidents = 1;
        wanted(2, 2, 42);
        add(3, 0, 1);
        tick(0);
        assert(dispatches[2] == 1 && created == visible && !reports);
        page.cfg.crime_wanted_blip_enabled = !visible;
        tick(100);
        assert(dispatches[2] == 1 && created - removed == !visible);
        mod_npc_crime_shutdown(&frame);
        mod_npc_crime_shutdown(&frame);
        assert(created == removed && !g_blips[0].spotted);
    }
    /* A mission pause discards incomplete evidence but does not repeat a
     * finished report. A reload can reuse every ref, including the player. */
    reset();
    page.cfg.crime_fallback_ms = 0;
    page.cfg.crime_retry_ms = page.cfg.crime_notify_cd_ms = 30000;
    add(3, 3.f, 0);
    entities[2].shooting = 1;
    tick(0);
    assert(reports == 1 && report_notices == 1);
    entities[2].shooting = 0;
    frame.mission_suspended = 1;
    tick(100);
    frame.mission_suspended = 0;
    wanted(2, 0, 0);
    peo_law_frame_begin(NULL); /* no pending LAW case to hide a second submission */
    entities[2].shooting = 1;
    tick(100);
    assert(reports == 1 && report_notices == 1);
    frame.player_valid = 0;
    peo_law_frame_begin(&frame);
    frame.player_valid = 1;
    mod_npc_crime_shutdown(&frame); /* first valid frame after world loss */
    tick(100);
    assert(reports == 2 && report_notices == 2 && mod_npc_crime_report_total() == 2);
    puts("PASS map-independent recognition, pause, same-player reload and cleanup");
}
