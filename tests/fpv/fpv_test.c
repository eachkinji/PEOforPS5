/* Pure script-side simulation. No real camera, pad, player writes or phone. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "mod_fpv.c"

static PeoFrameCtx frame;
static PeoFpvPad pad;
static int available, acquired, handset, calling;
static unsigned attempts;
int peo_fpv_pad_supported(void) { return available; }
int peo_mobile_get_state(PeoEntityRef ref) { return handset; }
static unsigned pad_mode, item, distance_m, created, releases, restored, poses, probes;
static int height_m, dead, phone, car, substituted, fail_create, game_cam, visible, valid, blocked;
static PeoVec3 initial, angles, camera_pos, camera_rot;
static int current_id;
static unsigned feed, officer, channel, channels, seconds, inside, clips, bone_reads;
static int bad_slot, lost_on_read, no_joints, flat_shoulders, bad_pose;
static float heading, lean, twist;
static PeoVec3 joint_jitter;
static int missing_head;
static unsigned rig_variant, joint_lookups;
static unsigned lens_probes, lens_wearer;
static PeoVec3 lens_origin, lens_tip;
static float lens_hit; /* fraction along short probe, 0 clear, -1 incomplete */
static int retire_on_probe;
static PeoPedSnap witnesses[3], fallen[3], offscan;
static int failed_exists, failed_resolve;

static PeoPedSnap *by_ref(PeoEntityRef ref) {
    for (int i = 0; i < frame.ped_count; ++i)
        if (peo_ref_equal(frame.peds[i].ref, ref)) return &frame.peds[i];
    for (int i = 0; i < frame.witness_cop_count && i < 3 && frame.witness_cops; ++i)
        if (peo_ref_equal(frame.witness_cops[i].ref, ref)) return &witnesses[i];
    for (int i = 0; i < frame.fallen_cop_count && i < 3 && frame.fallen_cops; ++i)
        if (peo_ref_equal(frame.fallen_cops[i].ref, ref)) return &fallen[i];
    if (offscan.ptr && peo_ref_equal(offscan.ref, ref)) return &offscan;
    return NULL;
}
#include "vehicle_cam_mock.h"
void *peo_resolve_entity_ref(const PeoEntityRef *ref) {
    if (peo_ref_equal(*ref, frame.player_ref)) return substituted ? NULL : frame.player_ptr;
    const PeoPedSnap *p = by_ref(*ref);
    return p && (int)p->slot != bad_slot && !failed_resolve ? p->ptr : NULL;
}
int peo_ent_exists(PeoEntityRef ref) {
    if (peo_ref_equal(ref, frame.player_ref)) return !substituted;
    const PeoPedSnap *p = by_ref(ref);
    return p && (int)p->slot != bad_slot && !failed_exists;
}
int peo_ped_snapshot_current(const PeoPedSnap *p) {
    return p && p->ptr && peo_ent_exists(p->ref) && peo_resolve_entity_ref(&p->ref) == p->ptr &&
           by_ref(p->ref)->slot == p->slot;
}
int peo_ped_is_human(PeoEntityRef ref) { return 1; }
int peo_ped_is_fatally_injured(PeoEntityRef ref) { return 0; }
int peo_is_virtual_anchor_slot(uint32_t slot) { return slot == 91; }
int peo_is_gang_member_slot(uint32_t slot) { return slot == 92; }
uint64_t peo_ent_model(PeoEntityRef ref) { return 0xAA00000500000000ULL + by_ref(ref)->slot + rig_variant; }
float peo_ent_heading(PeoEntityRef ref) { return bad_pose ? INFINITY : heading; }
PeoVec3 peo_ent_coords(PeoEntityRef ref) {
    SimVehicle *v = vehicle(ref);
    return v ? v->pos : by_ref(ref)->pos;
}
uint64_t peo_ctrl_page_va;
PeoSharedArrestSlot g_peo_shared_arrests[PEO_MAX_ARREST_SLOTS];
static PeoBodycamInfo shown;
static PeoWorldClock sample_time;
static unsigned time_checks;
int peo_world_clock(PeoWorldClock *out) {
    ++time_checks;
    *out = sample_time;
    return !!out->year;
}
static unsigned speaker, speech_checks;
static OfficerStatus native_activity;
int peo_speech_is_ped_playing(PeoEntityRef ref) { ++speech_checks; return ref.lo == speaker; }
int peo_ped_is_fleeing(PeoEntityRef ref) { return native_activity == OFFICER_FLEEING; }
int peo_ped_is_in_combat(PeoEntityRef ref) { return native_activity == OFFICER_FIGHTING; }
int peo_ped_is_arresting_any(PeoEntityRef ref) { return native_activity == OFFICER_ARRESTING; }
int peo_ped_is_shooting(PeoEntityRef ref) { return 0; }
void mod_hud_gfx_set_bodycam(unsigned m, unsigned id, unsigned i, unsigned n, unsigned t, int v, PeoBodycamInfo info) {
    shown = info;
    feed = m; officer = id; channel = i; channels = n; seconds = t; inside = v;
}

void *peo_memset(void *dst, int val, size_t n) { return memset(dst, val, n); }
float peo_sqrtf(float x) { return sqrtf(x); }
float peo_fabsf(float x) { return fabsf(x); }
int peo_language_chinese(void) { return 1; }
void peo_logf(const char *fmt, ...) {}
void peo_hud_show_text(const char *text) { assert(*text); }
int peo_ent_is_dead(PeoEntityRef ref) {
    return peo_ref_equal(ref, frame.player_ref) ? dead : by_ref(ref)->is_dead;
}
int peo_ped_is_in_any_vehicle(PeoEntityRef ref) {
    return peo_ref_equal(ref, frame.player_ref) ? car : by_ref(ref)->in_vehicle;
}
int peo_ped_is_ragdoll(PeoEntityRef ref) { return 0; }
int peo_ped_is_being_arrested(PeoEntityRef ref) { return 0; }
int peo_ped_is_cuffed(PeoEntityRef ref) { return 0; }
int peo_ped_is_phone_active(PeoEntityRef ref) { return phone; }
int peo_uiapp_is_running(uint32_t app) { return 0; }
int mod_interact_is_calling(void) { return calling; }
int peo_fpv_pad_from_phone(unsigned mode, uint32_t now) {
    assert(!phone && handset == -1 && (mode == 2 || mode == 3));
    ++attempts;
    if (acquired == 1) pad_mode = mode;
    return acquired;
}
void mod_hud_gfx_set_fpv(unsigned mode, unsigned d, int h) {
    item = mode;
    distance_m = d;
    height_m = h;
}
void peo_fpv_pad_poll(PeoFpvPad *out, unsigned mode, uint32_t now) {
    pad_mode = mode;
    *out = pad;
    pad.cancel = pad.previous = pad.next = pad.group_previous = pad.group_next = 0;
}
#include "bodycam_mount_cases.h"
uint32_t peo_joaat(const char *s) {
    uint32_t name=mock_mount_joint(s);
    if (name) return name;
    name=vehicle_joint(s);
    if (name) return name;
    if (!strcmp(s, "SKEL_L_UpperArm")) return 1;
    if (!strcmp(s, "SKEL_R_UpperArm")) return 2;
    if (!strcmp(s, "SKEL_Head")) return 3;
    if (!strcmp(s, "DEFAULT_SCRIPTED_CAMERA")) return 15;
    assert(!strcmp(s, "DEFAULT_SCRIPTED_FLY_CAMERA"));
    return 16;
}
PeoVec3 peo_nat_vec3(uint32_t rva, uint64_t *a, int n) {
    if (rva == NAT_CAM_GET_CAM_COORD) return mock_mount_coord(a,n);
    if (rva == NAT_ENTITY_GET_ENTITY_ROTATION || rva == NAT_ENTITY_GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS ||
        (rva == NAT_ENTITY_GET_WORLD_POSITION_OF_ENTITY_BONE && a[2]>=200)) return vehicle_point(rva,a,n);
    if (rva == NAT_ENTITY_GET_WORLD_POSITION_OF_ENTITY_BONE) {
        if (a[2]>=100 && a[2]<110) return mock_mount_point(a);
        assert(n == 3 && a[2] >= 1 && a[2] <= 3);
        PeoPedSnap *p = by_ref((PeoEntityRef){a[0], a[1]});
        PeoVec3 q = p->pos;
        q.x += joint_jitter.x;
        q.y += joint_jitter.y;
        q.z += joint_jitter.z;
        ++bone_reads;
        if (lost_on_read == (int)p->slot) bad_slot = lost_on_read;
        if (a[2] == 3 && missing_head) return (PeoVec3){0, 0, NAN};
        if (a[2] == 3) { q.z += .74f; return q; }
        if (flat_shoulders) return (PeoVec3){NAN, 0, 0};
        float side = a[2] == 1 ? -.2f : .2f;
        q.x += cosf(heading + twist) * side;
        q.y += sinf(heading + twist) * side;
        q.z += .53f + lean * side;
        return q;
    }
    if (rva == NAT_CAM_GET_GAMEPLAY_CAM_COORD) { assert(!a && !n); return initial; }
    assert(rva == NAT_CAM_GET_GAMEPLAY_CAM_ROT && n == 1 && *a == 2);
    return angles;
}
int peo_nat_bool(uint32_t rva, uint64_t *a, int n) {
    if (rva == NAT_CAM_IS_GAMEPLAY_CAM_RENDERING) { assert(!n); return game_cam; }
    assert(n == 1 && a[0] == (unsigned)current_id);
    if (rva == NAT_CAM_DOES_CAM_EXIST) return valid;
    assert(rva == NAT_CAM_IS_CAM_RENDERING && valid);
    return visible;
}
int32_t peo_nat_i32(uint32_t rva, uint64_t *a, int n) {
    if (rva == NAT_ENTITY_GET_ENTITY_BONE_INDEX_BY_NAME) {
        if (a[2]>=100 && a[2]<110) return mock_mount_index(a);
        if (a[2]>=200 && a[2]<=204) {
            SimVehicle *v=vehicle((PeoEntityRef){a[0],a[1]});
            assert(v && n==3);
            return v->missing & (1 << (a[2]-200)) ? -1 : (int)a[2];
        }
        assert(n == 3 && a[2] >= 1 && a[2] <= 3);
        by_ref((PeoEntityRef){a[0], a[1]});
        ++joint_lookups;
        return no_joints ? -1 : (int)a[2];
    }
    if (rva == NAT_CAM_CREATE_CAMERA) {
        assert(!valid && n == 2 && a[0] == 15U + fpv.alternate && !a[1] && game_cam);
        ++created;
        if (fail_create) return -1;
        valid = 1;
        return current_id = (int)created - 1; /* Zero is also a valid camera. */
    }
    if (rva == NAT_SHAPETEST_START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE) {
        assert(n == 8 && a[4] == 19 && a[7] == 7);
        PeoEntityRef ignored = {a[5], a[6]};
        if (vehicle(ignored)) {
            assert(vehicle(ignored)->id.air);
            ++air_probes;
            lens_origin=(PeoVec3){peo_u2f(a[0]),peo_u2f(a[0]>>32),peo_u2f(a[1])};
            lens_tip=(PeoVec3){peo_u2f(a[2]),peo_u2f(a[2]>>32),peo_u2f(a[3])};
            return 97;
        }
        if (!peo_ref_equal(ignored, frame.player_ref)) {
            PeoPedSnap *p = by_ref(ignored);
            assert(p && p->is_cop && peo_ped_snapshot_current(p));
            ++lens_probes;
            lens_wearer = p->slot;
            lens_origin = (PeoVec3){peo_u2f(a[0]), peo_u2f(a[0] >> 32), peo_u2f(a[1])};
            lens_tip = (PeoVec3){peo_u2f(a[2]), peo_u2f(a[2] >> 32), peo_u2f(a[3])};
            assert(peo_dist_sq(lens_origin, lens_tip) < .25f && fabsf(lens_origin.z - lens_tip.z) < .3f);
            return 98;
        }
        assert(valid && visible);
        ++probes;
        return 99;
    }
    assert(rva == NAT_SHAPETEST_GET_SHAPE_TEST_RESULT && n == 6 && !a[5]);
    for (int i = 1; i <= 4; ++i) assert(a[i] && !(a[i] & 15));
    if (a[0] == 97) {
        *(uint32_t *)(uintptr_t)a[1] = !!air_contact;
        float *p=(float *)(uintptr_t)a[2];
        p[0]=(lens_origin.x+lens_tip.x)*.5f;
        p[1]=(lens_origin.y+lens_tip.y)*.5f;
        p[2]=(lens_origin.z+lens_tip.z)*.5f;
        return 2;
    }
    if (a[0] == 98) {
        if (retire_on_probe) bad_slot = (int)lens_wearer;
        *(uint32_t *)(uintptr_t)a[1] = lens_hit != 0;
        float *point = (float *)(uintptr_t)a[2];
        point[0] = lens_origin.x + lens_hit * (lens_tip.x - lens_origin.x);
        point[1] = lens_origin.y + lens_hit * (lens_tip.y - lens_origin.y);
        point[2] = lens_origin.z + lens_hit*(lens_tip.z-lens_origin.z);
        return lens_hit < 0 ? 1 : 2;
    }
    assert(a[0] == 99);
    *(uint32_t *)(uintptr_t)a[1] = blocked != 0;
    return blocked < 0 ? 1 : 2;
}
static PeoVec3 unpack(uint64_t *a) {
    return (PeoVec3){peo_u2f((uint32_t)a[1]), peo_u2f((uint32_t)(a[1] >> 32)), peo_u2f((uint32_t)a[2])};
}
void peo_nat_void(uint32_t rva, uint64_t *a, int n) {
    if (rva == NAT_CAM_RENDER_SCRIPT_CAMS) {
        assert(n == 6 && a[3] == 1 && !a[1] && !a[2] && !a[4] && !a[5]);
        if (!a[0]) { assert(visible); ++restored; visible = 0; }
        return;
    }
    assert(valid && a[0] == (unsigned)current_id);
    if (rva==NAT_CAM_ATTACH_CAM_TO_PED_BONE || rva==NAT_CAM_DETACH_CAM) {
        mock_mount_native(rva,a,n);
        return;
    }
    switch (rva) {
    case NAT_CAM_SET_CAM_COORD: assert(n == 4 && !a[3]); camera_pos = unpack(a); ++poses; break;
    case NAT_CAM_SET_CAM_ROT: assert(n == 5 && a[3] == 2 && !a[4]); camera_rot = unpack(a); break;
    case NAT_CAM_SET_CAM_FOV:
        fov = peo_u2f((uint32_t)a[1]);
        assert(n==2 && (mod_fpv_is_bodycam() ? fov>=12.f && fov<=94.f : fov==76.f));
        break;
    case NAT_CAM_SET_CAM_NEAR_CLIP:
        assert(n == 2 && mod_fpv_is_bodycam() && peo_u2f((uint32_t)a[1]) == .065f);
        ++clips;
        break;
    case NAT_CAM_SET_CAM_ACTIVE: assert(n == 2); break;
    case NAT_CAM_DESTROY_CAM: assert(n == 2 && !a[1]); ++releases; valid = 0; break;
    default: assert(0);
    }
}
static void tick(unsigned dt) { frame.now_ms += dt; mod_fpv_tick(&frame, frame.now_ms); }
static void reset(void) {
    mod_fpv_reset();
    mock_mount_reset();
    ncars = scans = air_probes = air_contact = 0;
    fov = 0;
    pad = (PeoFpvPad){.connected=1, .lx=128, .ly=128, .rx=128, .ry=128};
    frame = (PeoFrameCtx){.player_ref={12,34}, .player_ptr=&frame, .player_valid=1, .now_ms=0xffffff00U};
    created = releases = restored = poses = probes = dead = phone = car = substituted = 0;
    fail_create = visible = valid = blocked = 0;
    available = acquired = 1;
    speaker = speech_checks = time_checks = 0;
    sample_time = (PeoWorldClock){2019, 8, 4, 23, 58, 45};
    native_activity = OFFICER_UNKNOWN;
    attempts = calling = 0;
    handset = -1;
    bad_slot = lost_on_read = no_joints = flat_shoulders = bad_pose = 0;
    heading = lean = twist = 0.f;
    joint_jitter = (PeoVec3){0};
    missing_head = 0;
    rig_variant = joint_lookups = 0;
    lens_probes = lens_wearer = 0;
    lens_hit = 0.f;
    retire_on_probe = 0;
    clips = bone_reads = 0;
    memset(witnesses, 0, sizeof(witnesses));
    memset(fallen, 0, sizeof(fallen));
    offscan = (PeoPedSnap){0};
    failed_exists = failed_resolve = 0;
    game_cam = 1;
    initial = (PeoVec3){0,-2,2};
    angles = (PeoVec3){0};
}
static void launch_camera_at(int body, int mount) {
    phone = 1;
    handset = PEO_PHONE_APP;
    assert(mod_fpv_phone_request(&frame, body, mount));
    tick(180);
    assert(!created && !pad_mode && !item && !feed);
    phone = 0;
    handset = -1;
    tick(30); tick(160);
    assert(mod_fpv_active() && !created && pad_mode == (body ? 3U : 2U));
    tick(119);
    assert(!created);
    tick(1);
}
static void launch_camera(int body) { launch_camera_at(body, 0); }
static void launch(void) { launch_camera(0); }
static void fly(void) {
    launch();
    assert(created == 1 && valid && !visible && !item);
    visible = 1;
    game_cam = 0;
    tick(30);
    assert(item == PEO_HUD_FPV_FLIGHT && !probes && pad_mode == 2);
}
static void test_phone_only(void) {
    reset();
    /* Travel and channel inputs cannot arm the camera outside a session. */
    for (int i = 0; i < 50; ++i) {
        pad.cancel = pad.previous = pad.next = 1;
        pad.l2 = pad.r2 = 255;
        pad.lx = pad.rx = 0;
        tick(50);
        assert(!mod_fpv_active() && !created && !item && !feed && !attempts && pad_mode == 1);
    }
    for (int i = 0; i < 6; ++i) {
        reset();
        switch (i) {
        case 0: frame.mission_suspended = 1; break;
        case 1: car = 1; break;
        case 2: calling = 1; break;
        case 3: dead = 1; break;
        case 4: substituted = 1; break;
        case 5: available = 0; break;
        }
        assert(!mod_fpv_phone_request(&frame, 0, 0) && !mod_fpv_phone_request(&frame, 1, 0));
        tick(50); tick(200);
        assert(!created && !item && !feed && !mod_fpv_active());
    }
}
static void test_motion(void) {
    reset(); fly();
    unsigned before = poses;
    tick(0);
    assert(before == poses);
    pad.ly = 0;
    blocked = 1;
    tick(30);
    assert(probes == 1 && camera_pos.y == -2.f);
    blocked = 0;
    for (int i = 0; i < 400; ++i) tick(33);
    assert(distance_m == 100 && peo_dist(camera_pos, frame.player_pos) < 100.01f && camera_pos.y > 99.f);
    pad.ly = 255; pad.rx = 255; pad.ry = 0; pad.r2 = 255;
    for (int i = 0; i < 20; ++i) tick(33);
    assert(camera_rot.z < 0.f && camera_rot.x > 0.f && camera_rot.y > 0.f && height_m > 2);
    pad.r2 = 0; pad.l2 = 255;
    for (int i = 0; i < 60; ++i) tick(33);
    assert(height_m < 0 && camera_rot.x <= 1.35f);
    assert(!peo_dist_sq(frame.player_pos, (PeoVec3){0}));
    pad.cancel = 1; tick(30);
    assert(restored == 1 && releases == 1 && pad_mode == 1 && !item && !mod_fpv_active());
    mod_fpv_reset();
    assert(releases == 1);
    reset(); angles.z = 90; fly();
    pad.ly = 0; tick(50);
    assert(camera_pos.x < 0 && fabsf(camera_rot.z - 90.f) < .01f);
}
static void test_recovery(void) {
    for (int i = 0; i < 11; ++i) {
        reset(); fly();
        switch (i) {
        case 0: frame.mission_suspended = 1; break;
        case 1: ++frame.player_ref.hi; break;
        case 2: frame.player_valid = 0; break;
        case 3: pad.connected = 0; break;
        case 4: visible = 0; break; /* another camera took over */
        case 5: valid = 0; break; /* handle already gone */
        case 6: phone = 1; break;
        case 7: frame.player_pos.x = 30; break;
        case 8: mod_fpv_reset(); break;
        case 9: blocked = -1; pad.r2 = 255; tick(20); tick(20); break;
        case 10: tick(501); break;
        }
        tick(35);
        assert(!mod_fpv_active() && !item && pad_mode != 2);
        assert(releases == (unsigned)(i != 5) && restored == (unsigned)(i != 4 && i != 5));
    }
    reset(); game_cam = 0; launch(); tick(450); tick(450);
    assert(!mod_fpv_active() && !created);
    reset(); fail_create = 1; launch(); tick(150);
    assert(!mod_fpv_active() && created == 2 && !releases && !restored);
    reset(); launch(); tick(451); tick(150);
    assert(created == 2 && releases == 1 && !restored);
    visible = 1;
    tick(25);
    assert(item == PEO_HUD_FPV_FLIGHT);
    mod_fpv_reset();
    reset(); angles.z = NAN; launch();
    assert(!created && !mod_fpv_active());
}
#include "bodycam_cases.h"
#ifndef PEO_TEST_CAMERA_APP
#include "vehicle_cam_cases.h"
static void test_officer_status(void) {
    reset();
    assert(!mod_fpv_phone_request(&frame, 0, 1));
    assert(!mod_fpv_phone_request(&frame, 1, -1));
    assert(!mod_fpv_phone_request(&frame, 1, PEO_BODYCAM_OPTIONS));
    assert(!mod_fpv_phone_request(&frame, 0, PEO_BODYCAM_FX_OFF));
    PeoPedSnap *a = cop(17, 4.f, 0), *b = cop(21, 6.f, 0), *t = cop(30, 9.f, 0);
    t->is_cop = 0;
    t->incident_id = 42;
    speaker = 17;
    launch_camera_at(1, PEO_BODYCAM_LEFT);
    visible = 1; game_cam = 0; tick(16);
    assert(shown.mount == PEO_BODYCAM_LEFT && fabsf(camera_pos.x - 3.8f) < .01f);
    assert(shown.effects && shown.status == OFFICER_UNKNOWN && shown.speaking);
    assert(shown.model == peo_ent_model(a->ref) && time_checks == 1);
    assert(!memcmp(&shown.clock, &sample_time, sizeof sample_time));
    assert(speech_checks == 1);
    tick(20);
    assert(speech_checks == 1 && time_checks == 1);
    pad.next = 1; tick(16);
    assert(officer == 21 && speech_checks == 2 && !shown.speaking);
    native_activity = OFFICER_FIGHTING;
    pad.previous = 1; tick(16);
    assert(officer == 17 && shown.status == OFFICER_FIGHTING && shown.speaking);
    speaker = 21;
    PatrolResponse *r = &g_police_roster.responses[0];
    *r = (PatrolResponse){.cop=a->ref, .cop_slot=a->slot, .target=t->ref, .target_slot=t->slot,
                          .sent_ms=frame.now_ms, .incident=42, .order=POLICE_RESPOND};
    tick(130);
    assert(!shown.speaking && shown.status == OFFICER_RESPOND);
    r->order = POLICE_APPROACH;
    assert(police_assignment_status(&frame, a) == OFFICER_APPROACH);
    t->incident_id = 43;
    assert(police_assignment_status(&frame, a) == OFFICER_UNKNOWN);
    assert(r->incident == 42);
    t->incident_id = 42;
    r->sent_ms -= POLICE_APPROACH_MS;
    assert(police_assignment_status(&frame, a) == OFFICER_UNKNOWN);
    g_police_roster.recent[0] = *r;
    *r = (PatrolResponse){0};
    assert(police_assignment_status(&frame, a) == OFFICER_UNKNOWN);
    AiEngagedCop *e = &g_police_roster.engaged[0];
    *e = (AiEngagedCop){.cop=a->ref,.cop_slot=a->slot,.target=t->ref,.target_slot=t->slot,.incident=42};
    assert(police_assignment_status(&frame, a) == OFFICER_COMBAT);
    e->cordon = 1;
    assert(police_assignment_status(&frame, a) == OFFICER_CORDON);
    ++e->cop.hi;
    assert(police_assignment_status(&frame, a) == OFFICER_UNKNOWN);
    police_assignment_reset_foot();
    assert(police_assignment_intercept(a, b, t->ref, t->slot, 42, frame.now_ms, 0));
    assert(police_assignment_status(&frame, b) == OFFICER_INTERCEPT);
    PeoEntityRef none = {0};
    PeoSharedArrestSlot *s = &g_peo_shared_arrests[0];
    *s = (PeoSharedArrestSlot){.active=1, .cop_slot=a->slot, .cop_ref=a->ref, .suspect_ref=t->ref,
                               .suspect_slot=t->slot, .transport_driver_slot=b->slot};
    police_assignment_custody(0, t->ref, a->ref, b->ref, none);
    assert(police_assignment_status(&frame, a) == OFFICER_ARREST);
    assert(police_assignment_status(&frame, b) == OFFICER_ESCORT);
    s->cuffed = 1;
    assert(police_assignment_status(&frame, a) == OFFICER_ESCORT);
    police_assignment_custody(0, none, none, none, none);
    *s = (PeoSharedArrestSlot){0};
    assert(police_assignment_status(&frame, a) == OFFICER_UNKNOWN);
    for (int i = 0; i < 5; ++i) tick(125);
    assert(!memcmp(&shown.clock, &sample_time, sizeof sample_time)); /* frozen */
    sample_time = (PeoWorldClock){2020, 1, 1, 0, 0, 1};
    tick(110);
    assert(!memcmp(&shown.clock, &sample_time, sizeof sample_time));
    sample_time = (PeoWorldClock){0}; tick(110);
    assert(!shown.clock.year && !shown.clock.hour);
    mod_fpv_reset();
    reset();
    cop(17, 4.f, 0);
    launch_camera_at(1, PEO_BODYCAM_FX_OFF | PEO_BODYCAM_LEFT_CHEST);
    visible = 1; game_cam = 0; tick(16);
    assert(!shown.effects && shown.mount == PEO_BODYCAM_LEFT_CHEST && shown.clock.hour == 23);
    mod_fpv_reset();
    puts("PASS per-officer speech, current orders vs native activity, transfer, identity, date and release");
}

static void test_handset(void) {
    for (int body = 0; body <= 1; ++body) {
        reset();
        PeoPhoneState state = {0};
        phone = 1;
        handset = PEO_PHONE_APP;
        cop(77, 10, 0);
        cop(54, 3, 1);
        cop(55, 115, 0);
        mod_fpv_phone_publish(&frame, &state);
        assert(state.value[PH_CAMERA_OFFICERS] == 2 && !state.value[PH_CAMERA_STATE] && !bone_reads);
        assert(mod_fpv_phone_request(&frame, body, 0));
        assert(!mod_fpv_phone_request(&frame, !body, 0));
        mod_fpv_phone_publish(&frame, &state);
        assert(state.value[PH_CAMERA_STATE] == PEO_CAMERA_BUSY);
        tick(500);
        phone = 0;
        tick(300);
        assert(!attempts && !created && !pad_mode);
        handset = -1;
        tick(30); tick(155);
        assert(!attempts);
        acquired = 0;
        tick(50);
        assert(attempts == 1 && !pad_mode && !created);
        acquired = 1;
        tick(25);
        assert(attempts == 2 && pad_mode == 2U + body && !created);
        tick(125);
        assert(created == 1 && valid);
        visible = 1; game_cam = 0; tick(33);
        if (body) assert(feed == PEO_HUD_BODYCAM_ACTIVE && officer == 54);
        else assert(item == PEO_HUD_FPV_FLIGHT);
        pad.cancel = 1;
        tick(20);
        assert(!mod_fpv_active() && restored == 1 && !item && !feed);
    }
    for (int i = 0; i < 8; ++i) {
        reset();
        phone = 1;
        assert(mod_fpv_phone_request(&frame, 1, 0));
        tick(100);
        switch (i) {
        case 0: tick(11900); break;
        case 1: ++frame.player_ref.hi; break;
        case 2: frame.mission_suspended = 1; break;
        case 3: car = 1; break;
        case 4: calling = 1; break;
        case 5: phone = 0; acquired = 0; tick(10); tick(2510); break;
        case 6: phone = 0; acquired = -1; tick(10); tick(500); break;
        case 7: dead = 1; break;
        }
        tick(30);
        assert(!created && !mod_fpv_active());
    }
    reset();
    PeoPhoneState state = {0};
    available = 0;
    mod_fpv_phone_publish(&frame, &state);
    assert(state.value[PH_CAMERA_STATE] == PEO_CAMERA_NO_PAD && !mod_fpv_phone_request(&frame, 0, 0));
    available = 1; car = 1;
    mod_fpv_phone_publish(&frame, &state);
    assert(state.value[PH_CAMERA_STATE] == PEO_CAMERA_ON_FOOT && !mod_fpv_phone_request(&frame, 1, 0));
    puts("PASS both camera apps, close delay, neutral input, release, phone timeout, duplicate and invalidated launch");
}

int main(void) {
    test_handset();
    test_bodycam();
    test_officer_status();
    test_vehicle_feeds();

    test_phone_only();
    puts("PASS FPV and bodycam launch only through accepted app requests");
    test_motion();
    puts("PASS FPV analog flight, rotation, braking, 100 m limit, collision and recall");
    test_recovery();
    puts("PASS FPV camera fallback, handoff, disconnect, task, identity, time wrap and unload");
    return 0;
}
#endif
