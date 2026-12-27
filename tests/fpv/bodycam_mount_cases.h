/* Additional rig landmarks and a simulated native camera. The simulator
 * moves the attached camera independently of SET_CAM_COORD so repeated
 * manual positioning and stale attachments are observable in tests. */
static unsigned mount_binds, mount_releases, mount_polls, mount_lookups;
static int mounted_bone, mount_skip, mount_faces, mount_bad_face;
static float mount_yaw, mount_pitch;
static PeoEntityRef mounted_ref;
static PeoVec3 mounted_offset, mount_drift;

static void mock_mount_reset(void) {
    mount_binds = mount_releases = mount_polls = mount_lookups = 0;
    mounted_bone = mount_skip = mount_faces = mount_bad_face = 0;
    mount_yaw = mount_pitch = 0;
    mounted_ref = (PeoEntityRef){0};
    mounted_offset = mount_drift = (PeoVec3){0};
}

static uint32_t mock_mount_joint(const char *s) {
    static const char *names[] = {
        "SKEL_Spine3", "SKEL_L_Clavicle", "FACIAL_L_Eye", "FACIAL_R_Eye", "FACIAL_C_Chin"
    };
    for (unsigned i = 0; i < sizeof(names)/sizeof(names[0]); ++i)
        if (!strcmp(s, names[i])) return 100U+i;
    return 0;
}

static int mock_mount_index(uint64_t *args) {
    assert(by_ref((PeoEntityRef){args[0], args[1]}));
    ++mount_lookups;
    if (no_joints || (int)args[2] == mount_skip || (!mount_faces && args[2] >= 102)) return -1;
    return (int)args[2];
}

static PeoVec3 mock_mount_bone(PeoEntityRef ref, int bone) {
    PeoPedSnap *p = by_ref(ref);
    assert(p);
    PeoVec3 q = {p->pos.x+joint_jitter.x, p->pos.y+joint_jitter.y, p->pos.z+joint_jitter.z};
    float dir = heading+twist;
    if (bone == 3) { q.z += .74f; return q; }
    if (bone >= 102) {
        float lateral = bone==102 ? -.031f : bone==103 ? .031f : 0.f;
        float front = .08f + (bone == 104 ? .11f * sinf(mount_pitch) : 0.f);
        if (mount_bad_face) lateral = 0.f; /* degenerate eye pair */
        dir += mount_yaw;
        q.x += cosf(dir)*lateral - sinf(dir)*front;
        q.y += sinf(dir)*lateral + cosf(dir)*front;
        q.z += .775f - (bone == 104 ? .11f * cosf(mount_pitch) : 0.f);
    } else {
        float side = bone == 1 ? -.2f : bone == 101 ? -.12f : 0.f;
        q.x += cosf(dir)*side;
        q.y += sinf(dir)*side;
        q.z += (bone == 100 ? .46f : .53f) + lean*side;
    }
    return q;
}

static PeoVec3 mock_mount_point(uint64_t *args) {
    return mock_mount_bone((PeoEntityRef){args[0],args[1]},(int)args[2]);
}

static void mock_mount_native(uint32_t native, uint64_t *args, int n) {
    assert(valid && (int)args[0] == current_id);
    if (native == NAT_CAM_DETACH_CAM) {
        assert(n == 1 && mounted_bone);
        ++mount_releases;
        mounted_bone = 0;
        return;
    }
    assert(native == NAT_CAM_ATTACH_CAM_TO_PED_BONE && n == 7 && !mounted_bone && args[6] == 1U);
    mounted_ref = (PeoEntityRef){args[1],args[2]};
    assert(peo_ped_snapshot_current(by_ref(mounted_ref)));
    mounted_bone = (int)args[3];
    mounted_offset = (PeoVec3){peo_u2f(args[4]), peo_u2f(args[4]>>32), peo_u2f(args[5])};
    ++mount_binds;
}

static PeoVec3 mock_mount_coord(uint64_t *args, int n) {
    assert(valid && (int)args[0] == current_id && n == 1 && mounted_bone);
    ++mount_polls;
    PeoVec3 pos = mock_mount_bone(mounted_ref, mounted_bone);
    float sn = sinf(heading), cs = cosf(heading);
    pos.x += cs*mounted_offset.x - sn*mounted_offset.y + mount_drift.x;
    pos.y += sn*mounted_offset.x + cs*mounted_offset.y + mount_drift.y;
    pos.z += mounted_offset.z + mount_drift.z;
    return camera_pos = pos;
}
