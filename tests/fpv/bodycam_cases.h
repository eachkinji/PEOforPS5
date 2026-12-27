/* Linked against the actual bodycam selector. Objects and snapshots may
 * move independently; the officer identity includes the complete ref. */
static int actors[100];
static PeoPedSnap *cop(unsigned slot, float x, int witness) {
    assert(slot < 100);
    PeoPedSnap *p = witness ? &witnesses[frame.witness_cop_count++] : &frame.peds[frame.ped_count++];
    frame.witness_cops = witnesses;
    *p = (PeoPedSnap){.is_cop=1, .ptr=&actors[slot], .ref={slot, 0x9000 + slot},
                      .slot=slot, .pos={x, 0, 0}};
    return p;
}

static void open_feed(void) {
    launch_camera(1);
}
static void watch_feed(void) {
    open_feed();
    assert(valid && created == 1 && clips == 1 && !visible);
    visible = 1; game_cam = 0; tick(16);
    assert(feed == PEO_HUD_BODYCAM_ACTIVE && !item && !probes);
    assert(lens_probes == 2 && lens_wearer == officer);
}

static void test_lens_clearance(void) {
    for (int pos = 0; pos < PEO_BODYCAM_MOUNTS; ++pos) {
        reset();
        PeoPedSnap *p = cop(14, 8.f, 0);
        bodycam_set_mount(pos);
        BodycamView v;
        assert(bodycam_count(&frame) == 1 && !lens_probes);
        assert(bodycam_view(&frame, 1000, 0, &v) && lens_probes == 1 && lens_wearer == 14);
        assert(v.model == peo_ent_model(p->ref));
        PeoVec3 wanted = v.pos;
        /* Contact halfway down the ray. Even the near plane should stay
         * behind the wall. Clear space must immediately restore full depth. */
        lens_hit = .5f;
        assert(bodycam_view(&frame, 1016, 0, &v) && lens_probes == 2);
        assert(v.pos.y > lens_origin.y && v.pos.y + BODYCAM_NEAR_CLIP_M < (lens_tip.y + lens_origin.y)*.5f);
        assert(fabsf(v.pos.x - lens_origin.x) <= fabsf(wanted.x - lens_origin.x));
        lens_hit = 0.f;
        assert(bodycam_view(&frame, 1032, 0, &v) && !peo_dist_sq(v.pos, wanted));
        lens_hit = -1.f;
        p->pos.x += 1.f;
        assert(bodycam_view(&frame, 1048, 0, &v) && v.pos.x > wanted.x + .7f);
        assert(v.pos.y > lens_origin.y && v.pos.y < wanted.y);
        lens_hit = NAN;
        assert(bodycam_view(&frame, 1064, 0, &v) && !peo_dist_sq(v.pos, lens_origin));
        lens_hit = 7.f;
        assert(bodycam_view(&frame, 1080, 0, &v) && !peo_dist_sq(v.pos, lens_origin));
        p->in_vehicle = 1;
        heading = 1.570796327f;
        lens_hit = .6f;
        assert(bodycam_view(&frame, 1096, 0, &v) && v.in_vehicle && lens_probes == 7);
        assert(v.pos.x < lens_origin.x && v.pos.x - BODYCAM_NEAR_CLIP_M > .4f*lens_origin.x + .6f*lens_tip.x);
        /* A race during the physics call must not publish an old reference. */
        retire_on_probe = 1;
        assert(!bodycam_view(&frame, 1112, 0, &v) && !v.officer);
    }
    puts("PASS four mounts, short wearer-excluding ray, immediate retraction, near plane and seat clearance");
}

static void test_mounts(void) {
    BodycamView v;
    for (int pos = 0; pos < PEO_BODYCAM_MOUNTS; ++pos) {
        reset();
        PeoPedSnap *p = cop(10, 10.f, 0);
        bodycam_set_mount(pos);
        assert(bodycam_view(&frame, 1000, 0, &v) && v.officer == p);
        float lateral = pos == PEO_BODYCAM_LEFT_CHEST ? -.10f : pos == PEO_BODYCAM_LEFT ? -.20f : 0.f;
        assert(fabsf(v.pos.x - p->pos.x - lateral) < .001f);
        if (pos == PEO_BODYCAM_LEFT) {
            assert(v.pos.z > .54f && v.pos.z < .60f);
        } else if (pos == PEO_BODYCAM_EYES) {
            assert(fabsf(v.pos.z - .775f) < .001f && fabsf(v.pos.y - p->pos.y - .13f) < .001f);
            assert(!v.rotation.x && !v.rotation.y);
        } else {
            assert(fabsf(v.pos.y - p->pos.y - .26f) < .001f && fabsf(v.pos.z - .46f) < .001f);
        }
        /* A running officer on level ground should induce no synthetic bob.
         * The full bone displacement and twist must appear in this frame. */
        PeoVec3 rest = v.pos;
        p->pos.y += .12f;
        assert(bodycam_view(&frame, 1016, 0, &v));
        assert(fabsf(v.pos.y - rest.y - .12f) < .001f && v.pos.z == rest.z && !v.rotation.y);
        joint_jitter = (PeoVec3){.04f, -.03f, .06f};
        lean = .16f;
        twist = .15f;
        assert(bodycam_view(&frame, 1032, 0, &v));
        float lift = pos == PEO_BODYCAM_LEFT ? lateral * lean * .25f : 0.f;
        float depth = rest.y - (p->pos.y - .12f);
        assert(fabsf(v.pos.z - rest.z - joint_jitter.z - lift) < .001f);
        assert(fabsf(v.pos.x - (p->pos.x + joint_jitter.x + lateral * cosf(twist) - depth * sinf(twist))) < .001f);
        assert(fabsf(v.rotation.z - twist) < .001f && joint_lookups == 3);
        if (pos == PEO_BODYCAM_EYES) {
            assert(v.rotation.y == 0.f);
            /* The eye camera should clear the face even during a sudden lean. */
            lean = twist = 0.f;
            joint_jitter = (PeoVec3){0.f, .43f, 0.f};
            assert(bodycam_view(&frame, 1040, 0, &v));
            assert(fabsf(v.pos.y - p->pos.y - joint_jitter.y - .13f) < .001f);
        } else {
            assert(fabsf(v.rotation.y - .18f * lean) < .001f);
        }
        /* Vehicle travel is unfiltered. The lateral offset rotates with the
         * officer, including the first frame after a seat transition. */
        joint_jitter = (PeoVec3){0};
        lean = twist = 0.f;
        p->in_vehicle = 1;
        heading = 1.570796327f;
        assert(bodycam_view(&frame, 1048, 0, &v) && v.in_vehicle);
        if (pos == PEO_BODYCAM_LEFT) lateral = -.145f;
        assert(fabsf(v.pos.y - p->pos.y - lateral) < .001f);
        if (pos == PEO_BODYCAM_EYES) assert(fabsf(v.pos.x - p->pos.x + .13f) < .001f);
        rest = v.pos;
        p->pos.x += 3.f;
        assert(bodycam_view(&frame, 1100, 0, &v) && fabsf(v.pos.x - rest.x - 3.f) < .001f);
        /* A different model in the same slot invalidates all three indices. */
        ++rig_variant;
        heading = 0;
        no_joints = 1;
        assert(bodycam_view(&frame, 1116, 0, &v) && joint_lookups == 6 && v.officer == p);
        assert(v.rotation.z == 0.f && isfinite(v.pos.z));
        assert(fabsf(v.pos.x - p->pos.x - lateral) < .001f);
        if (pos == PEO_BODYCAM_EYES) assert(v.pos.z > .63f);
        p->is_dead = 1;
        assert(bodycam_view(&frame, 1132, 0, &v) && v.officer == p && v.dead);
        p->in_vehicle = 0;
        assert(bodycam_view(&frame, 1148, 0, &v) && v.officer == p && v.dead);
        assert(v.pos.z > .06f && v.pos.z < .25f);
        frame.ped_count = 0;
        assert(!bodycam_view(&frame, 1164, 0, &v) && !v.officer);

        /* Valid torso/head motion is retained when selecting a fallen
         * officer. A missing skeleton alone uses the ground-level fallback. */
        reset();
        cop(12, 8.f, 0);
        cop(13, 12.f, 0)->is_dead = 1;
        bodycam_set_mount(pos);
        assert(bodycam_view(&frame, 1200, 0, &v) && !v.dead);
        rest = v.pos;
        joint_jitter.z = -.28f;
        assert(bodycam_view(&frame, 1216, 1, &v) && v.dead && v.slot == 13);
        assert(fabsf(v.pos.z - (rest.z - .28f)) < .01f);
    }

    reset();
    PeoPedSnap *a = cop(23, -7.f, 0), *b = cop(40, 10.f, 1);
    bodycam_set_mount(PEO_BODYCAM_LEFT);
    assert(bodycam_view(&frame, 100, 0, &v) && v.officer == a && v.pos.x < -7.1f);
    assert(bodycam_view(&frame, 116, 1, &v) && v.officer == b && v.pos.x > 9.7f && v.pos.x < 9.9f);
    bodycam_set_mount(PEO_BODYCAM_EYES);
    missing_head = 1;
    assert(bodycam_view(&frame, 132, 0, &v) && v.officer == b && v.pos.z > .69f);
    bodycam_set_mount(-1);
    assert(bodycam_view(&frame, 148, 0, &v) && fabsf(v.pos.z - .46f) < .01f);
    bodycam_set_mount(PEO_BODYCAM_LEFT_CHEST);
    bodycam_reset();
    assert(bodycam_view(&frame, 164, 0, &v) && v.officer == a && fabsf(v.pos.z - .46f) < .01f);
    assert(fabsf(v.pos.x - a->pos.x) < .001f);
    /* No heading delay even across an immediate reversal. */
    heading = .3f;
    assert(bodycam_view(&frame, 180, 0, &v) && fabsf(v.rotation.z - heading) < .001f);
    heading = -.3f;
    assert(bodycam_view(&frame, 196, 0, &v) && fabsf(v.rotation.z - heading) < .001f);
    a->pos.x -= 10.f;
    heading = 1.4f;
    assert(bodycam_view(&frame, 212, 0, &v) && fabsf(v.rotation.z - heading) < .01f);
    heading = -.8f;
    assert(bodycam_view(&frame, 1212, 0, &v) && fabsf(v.rotation.z - heading) < .01f && v.elapsed_s == 1);
    puts("PASS four direct bodycam mounts, immediate yaw and bone motion, vehicle travel, handoff and model change");
}

static void test_locked_officer(void) {
    BodycamView v;
    reset();
    PeoPedSnap *a = cop(10, 2.f, 0), *b = cop(20, 14.f, 0), *c = cop(40, 18.f, 1);
    a->is_dead = 1;
    fallen[0] = (PeoPedSnap){.slot=30, .ref={30, 0x901e}, .ptr=&actors[30],
                             .is_cop=1, .is_dead=1, .pos={5.f, 0.f, 0.f}};
    frame.fallen_cops = fallen;
    frame.fallen_cop_count = 1;
    assert(bodycam_count(&frame) == 4);
    assert(bodycam_view(&frame, 100, 0, &v) && v.officer == b && !v.dead);
    assert(bodycam_view(&frame, 116, 1, &v) && v.officer == fallen && v.dead);
    assert(bodycam_view(&frame, 132, 1, &v) && v.officer == c && !v.dead);
    assert(bodycam_view(&frame, 148, 1, &v) && v.officer == a && v.dead);
    assert(bodycam_view(&frame, 164, 1, &v) && v.officer == b && !v.dead);
    b->is_dead = 1;
    b->pos.x = 132.f;
    assert(bodycam_count(&frame) == 3);
    assert(bodycam_view(&frame, 1200, 0, &v) && v.officer == b && v.dead && v.elapsed_s == 1);
    assert(v.pos.x > 131.f && v.count == 4 && v.index == 2);

    /* Drop the last main-scan entry. Only the entity lookup can see the
     * original officer now. The output owns this frame's direct sample. */
    offscan = *b;
    frame.ped_count = 1;
    *b = (PeoPedSnap){0};
    offscan.pos.x = 160.f;
    assert(bodycam_view(&frame, 1216, 0, &v) && v.officer == &v.direct && v.dead);
    assert(v.officer->slot == 20 && v.officer->pos.x == 160.f && v.pos.x > 159.f);
    PeoVec3 last = v.pos;
    offscan.pos.x = 190.f;
    failed_resolve = 1;
    assert(bodycam_view(&frame, 1232, 0, &v) && !v.officer && v.pos.x == last.x && v.dead);
    failed_resolve = 0;
    failed_exists = 1;
    assert(bodycam_view(&frame, 1248, 0, &v) && !v.officer && v.pos.x == last.x && v.slot == 20);
    failed_exists = 0;
    assert(bodycam_view(&frame, 1264, 0, &v) && v.officer == &v.direct && v.pos.x > 189.f);
    offscan = (PeoPedSnap){0};
    assert(bodycam_view(&frame, 1280, 0, &v) && v.officer == c && !v.dead && !v.elapsed_s);
    assert(v.count == 3 && v.index == 3);

    /* Keep the ref but change the slot generation. Never inherit the old
     * timer or bone indices, even if the address and model appear unchanged. */
    unsigned lookups = joint_lookups;
    c->slot = 39;
    ++rig_variant;
    assert(bodycam_view(&frame, 2400, 0, &v) && v.slot == 39 && !v.elapsed_s);
    assert(joint_lookups == lookups + 3);
    frame.fallen_cop_count = PEO_MAX_SCANNED_PEDS;
    assert(!bodycam_count(&frame));
    assert(bodycam_view(&frame, 2416, 0, &v) && !v.officer && v.slot == 39);
    frame.fallen_cop_count = 1;
    frame.fallen_cops = NULL;
    assert(!bodycam_count(&frame));
    frame.fallen_cop_count = 0;
    ++c->ref.hi;
    assert(bodycam_view(&frame, 3500, 0, &v) && v.officer == c && !v.elapsed_s);
    assert(joint_lookups == lookups + 6);

    /* A full scan can coexist with one selected officer outside it. */
    reset();
    a = cop(20, 3.f, 0);
    assert(bodycam_view(&frame, 100, 0, &v) && v.officer == a);
    offscan = *a;
    offscan.pos.x = 250.f;
    frame.ped_count = PEO_MAX_SCANNED_PEDS;
    for (unsigned i = 0; i < PEO_MAX_SCANNED_PEDS; ++i)
        frame.peds[i] = (PeoPedSnap){.slot=100+i, .ref={100+i, 0x9020+i}, .ptr=&frame.peds[i],
                                     .is_cop=1, .pos={20.f, 0.f, 0.f}};
    assert(bodycam_view(&frame, 116, 0, &v) && v.slot == 20 && v.index == 1);
    assert(v.count == PEO_MAX_SCANNED_PEDS + 1 && v.officer == &v.direct);
    assert(bodycam_view(&frame, 132, 1, &v) && v.slot == 100 && v.index == 1);
    assert(v.count == PEO_MAX_SCANNED_PEDS && v.officer == &frame.peds[0]);
    puts("PASS Bodycam manual fallen channels, range lock, off-scan tracking, read failures and generation changes");
}

static void test_native_body_mounts(void) {
    static const int expected[] = {100,100,101,3};
    for (int pos = 0; pos < PEO_BODYCAM_MOUNTS; ++pos) {
        reset();
        PeoPedSnap *p = cop(18, 6.f, 0);
        cop(28, 19.f, 1);
        launch_camera_at(1, pos);
        visible = 1; game_cam = 0; tick(16);
        assert(mount_binds == 1 && mounted_bone == expected[pos]);
        assert(peo_ref_equal(mounted_ref,p->ref));
        unsigned pose_count = poses, bindings = mount_binds, lookups = mount_lookups;
        p->pos.x += 3.f;
        heading = .9f;
        tick(16);
        assert(mount_binds == bindings && poses == pose_count && camera_pos.x > 8.f);
        assert(mount_lookups == lookups && mount_polls >= 2);
        p->pos.x = 132.f;
        p->is_dead = 1;
        tick(16);
        assert(mounted_bone == expected[pos] && officer == 18 && camera_pos.x > 131.f);
        assert(mount_binds == bindings && !mount_releases && shown.status == OFFICER_FALLEN);
        /* A wall or incomplete sample must not leave a bone driving the
         * camera through the obstacle. Clear space permits a fresh bind. */
        lens_hit = .4f; tick(16);
        assert(!mounted_bone && mount_releases == 1 && poses == pose_count+1);
        lens_hit = -1.f; tick(16);
        assert(!mounted_bone && mount_releases == 1 && mount_binds == 1);
        lens_hit = 0; tick(16);
        assert(mounted_bone && mount_binds == 2);
        bad_pose = 1; tick(16);
        assert(!mounted_bone && mount_releases == 2 && officer == 18);
        bad_pose = 0; tick(16);
        assert(mounted_bone && mount_binds == 3);
        pad.next = 1; tick(16);
        assert(mounted_bone && mount_binds == 4 && mount_releases == 3 && officer == 28);
        assert(peo_ref_equal(mounted_ref,witnesses[0].ref));
        witnesses[0].in_vehicle = 1; tick(16);
        assert(mount_releases == 4 && mount_binds == 5 && inside);
        ++witnesses[0].ref.hi; tick(16);
        assert(mount_releases == 5 && mount_binds == 6 && mounted_ref.hi == witnesses[0].ref.hi);
        ++rig_variant; tick(16);
        assert(mount_releases == 6 && mount_binds == 7);
        pad.cancel = 1; tick(16);
        assert(!mounted_bone && mount_releases == mount_binds && !mod_fpv_active());
    }

    /* Reject a wrong offset once and hold the fallback for this model.
     * A genuinely new channel can attach again. */
    reset(); cop(24, 4.f, 0); cop(25, 7.f, 0);
    watch_feed();
    mount_drift.z = NAN; tick(16);
    assert(!mounted_bone && mount_releases == 1 && isfinite(camera_pos.z));
    mount_drift.z = 0.f;
    for (int i = 0; i < 8; ++i) tick(16);
    assert(mount_binds == 1);
    pad.next = 1; tick(16);
    assert(officer == 25 && mount_binds == 2 && mounted_bone);
    mount_drift.y = .4f; tick(16);
    assert(!mounted_bone && mount_releases == 2 && camera_pos.y < .3f);
    reset(); cop(24, 4.f, 0);
    mount_skip = 100;
    watch_feed();
    assert(!mounted_bone && !mount_binds && camera_pos.z > .4f);

    /* Eye and chin landmarks move independently of the torso. Check
     * unfiltered yaw/pitch, pitched collision ray and invalid pair fallback. */
    reset(); cop(24, 4.f, 0);
    mount_faces = 1;
    mount_pitch = -.4f;
    mount_yaw = .5f;
    launch_camera_at(1, PEO_BODYCAM_EYES);
    visible = 1; game_cam = 0; tick(16);
    assert(mounted_bone == 3 && fabsf(camera_rot.z-.5f) < .003f);
    assert(fabsf(camera_rot.x+.4f) < .003f && lens_tip.z < lens_origin.z);
    mount_yaw = -.3f; mount_pitch = .3f; tick(16);
    assert(fabsf(camera_rot.z+.3f) < .003f && fabsf(camera_rot.x-.3f) < .003f);
    lens_hit = .6f; tick(16);
    assert(!mounted_bone && camera_pos.z > lens_origin.z && camera_pos.z < lens_tip.z);
    lens_hit = 0; mount_bad_face = 1; tick(16);
    assert(camera_rot.x == 0.f && camera_rot.z == 0.f);
    assert(mounted_bone == 3);
    frame.ped_count = 0; tick(16);
    assert(!mounted_bone && !mod_fpv_active());
    puts("PASS four native body mounts, valid face axes, collision, retirement, drift fallback and teardown");
}

static void test_bodycam(void) {
    test_native_body_mounts();
    test_lens_clearance();
    test_mounts();
    test_locked_officer();
    reset();
    cop(1, 1.f, 0)->is_cop = 0;
    cop(2, 1.f, 0)->is_player = 1;
    cop(3, 1.f, 0)->is_partner = 1;
    cop(5, 1.f, 0)->is_being_arrested = 1;
    cop(6, 1.f, 0)->is_cuffed = 1;
    cop(7, 100.01f, 1);
    cop(91, 1.f, 0);
    cop(92, 1.f, 0);
    open_feed();
    assert(!created && !mod_fpv_active() && !feed && pad_mode == 1 && !bone_reads);

    reset();
    /* Slot 20 vanishes when it is sampled. 10 is closer than 30,
     * despite being behind 20 in the direction of a forward switch. */
    cop(20, 1.f, 0); cop(30, 30.f, 0); cop(10, 4.f, 1);
    lost_on_read = 20;
    watch_feed();
    assert(officer == 10 && camera_pos.x < 5.f);
    pad.next = 1; tick(16);
    assert(officer == 30 && channels == 2);
    pad.previous = 1; tick(16);
    assert(officer == 10 && channels == 2);

    reset();
    PeoPedSnap *a = cop(31, 100.f, 0);
    PeoPedSnap *b = cop(16, 5.f, 1);
    PeoPedSnap *c = cop(7, 15.f, 0);
    b->in_vehicle = 1;
    watch_feed();
    assert(officer == 16 && inside && channel == 2 && channels == 3 && !seconds);
    for (int i = 0; i < 15; ++i) tick(80);
    assert(seconds == 1);
    b->in_vehicle = 0; b->pos.x = 20;
    c->pos.x = 2;
    tick(20);
    assert(officer == 16 && !inside && seconds == 1);
    /* Snapshot order changes while the watched officer leaves the car. */
    PeoPedSnap tmp = *a; *a = *c; *c = tmp;
    tick(16);
    assert(officer == 16 && channel == 2);
    pad.next = 1; tick(20);
    assert(officer == 31 && channel == 3 && !seconds && camera_pos.x > 99.f);
    pad.next = 1; tick(20);
    assert(officer == 7 && channel == 1 && camera_pos.x < 3.f);
    pad.previous = 1; tick(20);
    assert(officer == 31 && channel == 3);
    for (int i = 0; i < 60; ++i) { pad.next = 1; tick(16); }
    assert(officer == 31 && created == 1 && !releases && !restored && !probes);
    c->is_dead = 1; tick(20);
    assert(officer == 31 && channels == 3);
    assert(shown.status == OFFICER_FALLEN && !shown.speaking);
    a->pos.x = 101.f; tick(20);
    assert(officer == 31 && channels == 2);
    pad.previous = 1; tick(20);
    assert(officer == 16 && channel == 1 && channels == 2);
    frame.witness_cop_count = 0; tick(20);
    assert(officer == 31 && channel == 1 && channels == 1);
    frame.ped_count = 0; tick(20);
    assert(!mod_fpv_active() && !feed && releases == 1 && restored == 1);
    puts("PASS Bodycam nearest, passive responders, 100 m boundary, stable order, 60 switches on one camera");

    reset();
    a = cop(11, 9.f, 0); b = cop(22, 17.f, 0);
    twist = .34f; lean = .10f;
    watch_feed();
    assert(officer == 11 && camera_pos.z > .44f && camera_pos.z < .48f);
    assert(camera_rot.z > .3f && camera_rot.y > .005f && camera_rot.y < .025f && camera_rot.x < 0);
    lost_on_read = 11;
    tick(20);
    assert(officer == 22 && channels == 1 && camera_pos.x > 16.f);
    for (int i = 0; i < 12; ++i) tick(100);
    assert(seconds >= 1 && officer == 22);
    ++b->ref.hi; b->ptr = &actors[83]; b->pos.x = -12;
    tick(16);
    assert(!seconds && camera_pos.x < -11.f);
    pad.cancel = 1; tick(20);
    assert(pad_mode == 1 && !feed && !mod_fpv_active() && restored == 1);
    reset();
    a = cop(41, 13.f, 0);
    no_joints = 1;
    heading = 3.12f;
    watch_feed();
    assert(!bone_reads && camera_pos.z > .4f && camera_rot.z > 3.f);
    heading = -3.12f; tick(33);
    assert(fabsf(camera_rot.z) > 3.f);
    a->in_vehicle = 1; a->pos.x = 18.f; tick(30);
    assert(inside && fabsf(camera_pos.x - 18.f) < .3f);
    reset(); cop(42, 7.f, 0);
    flat_shoulders = 1;
    watch_feed();
    assert(fabsf(camera_pos.z - .52f) < .01f && isfinite(camera_rot.x));
    bad_pose = 1; tick(16);
    assert(mod_fpv_active() && officer == 42 && isfinite(camera_rot.z));
    assert(shown.status == OFFICER_UNKNOWN && !shown.speaking);
    frame.ped_count = 0; tick(16);
    assert(!mod_fpv_active() && !feed && restored == 1);
    puts("PASS Bodycam shoulder tilt, yaw wrap, head fallback, stale identity, late despawn and invalid pose");

    for (int i = 0; i < 8; ++i) {
        reset(); cop(14, 15.f, 0); watch_feed();
        switch (i) {
        case 0: frame.mission_suspended = 1; break;
        case 1: phone = 1; break;
        case 2: ++frame.player_ref.hi; break;
        case 3: pad.connected = 0; break;
        case 4: visible = 0; break;
        case 5: valid = 0; break;
        case 6: mod_fpv_reset(); break;
        case 7: frame.ped_count = 0; break;
        }
        tick(20);
        assert(!mod_fpv_active() && !feed && pad_mode != 3 && !probes);
        assert(restored == (unsigned)(i != 4 && i != 5) && releases == (unsigned)(i != 5));
    }
    reset(); cop(21, 8.f, 0);
    assert(mod_fpv_phone_request(&frame, 1, PEO_BODYCAM_CHEST));
    assert(!mod_fpv_phone_request(&frame, 0, 0));
    mod_fpv_reset();
    fly();
    assert(!mod_fpv_is_bodycam() && !feed && !clips && !bone_reads);
    puts("PASS Bodycam cleanup on story, phone, switching players, pad loss, camera handoff and fresh FPV request");
}
