/* 以完整引用确认警员。本模块只读骨骼和场景；镜头的挂载与释放归控制器管理。 */
#include "bodycam.h"
#include "fpv_camera.h"

#define BODY_RANGE 100.f
#define PI_F 3.14159265f

typedef struct OfficerMount {
    PeoEntityRef ref;
    uint32_t slot, since;
    uint64_t model;
    int left, right, head, chest, clavicle, left_eye, right_eye, chin, rig_mount;
    uint8_t seated, dead;
    PeoVec3 pos, rotation;
} OfficerMount;

static OfficerMount mount;
static int position = PEO_BODYCAM_CHEST;

void bodycam_reset(void) {
    peo_memset(&mount, 0, sizeof(mount));
    position = PEO_BODYCAM_CHEST;
}

void bodycam_set_mount(int next) {
    if ((unsigned)next >= PEO_BODYCAM_MOUNTS) next = PEO_BODYCAM_CHEST;
    position = next;
}

static int same_officer(const PeoPedSnap *p) {
    return mount.slot && p->slot == mount.slot && peo_ref_equal(p->ref, mount.ref);
}

static int eligible(const PeoFrameCtx *ctx, const PeoPedSnap *p, int follow) {
    int selected = follow && same_officer(p);
    return p->is_cop && !p->is_player && !p->is_partner &&
           (selected || p->is_dead || (!p->is_cuffed && !p->is_being_arrested)) &&
           p->ptr && p->ptr != ctx->player_ptr &&
           p->slot && peo_ref_valid(p->ref) && !peo_ref_equal(p->ref, ctx->player_ref) &&
           !peo_ref_equal(p->ref, ctx->partner_ref) &&
           (selected || peo_dist_sq(ctx->player_pos, p->pos) <= BODY_RANGE * BODY_RANGE) &&
           !peo_is_virtual_anchor_slot(p->slot) && !peo_is_gang_member_slot(p->slot);
}

static int scan_size(const PeoFrameCtx *ctx) {
    if (ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS ||
        ctx->witness_cop_count < 0 || ctx->witness_cop_count > PEO_MAX_SCANNED_PEDS - ctx->ped_count ||
        (ctx->witness_cop_count && !ctx->witness_cops) ||
        ctx->fallen_cop_count < 0 || ctx->fallen_cop_count > PEO_MAX_SCANNED_PEDS - ctx->ped_count - ctx->witness_cop_count ||
        (ctx->fallen_cop_count && !ctx->fallen_cops)) return -1;
    return ctx->ped_count + ctx->witness_cop_count + ctx->fallen_cop_count;
}

static const PeoPedSnap *scanned(const PeoFrameCtx *ctx, int i) {
    if (i < ctx->ped_count) return &ctx->peds[i];
    i -= ctx->ped_count;
    return i < ctx->witness_cop_count ? &ctx->witness_cops[i] : &ctx->fallen_cops[i - ctx->witness_cop_count];
}

/* 独立于派警名单。只读警员和阵亡警员均可观看。按槽号稳定排序，
 * 仅初次按距离选人，警员交错跑动和快照顺序变化不应让左右键反复跳人。 */
static int collect(const PeoFrameCtx *ctx, const PeoPedSnap **list, int follow) {
    int total = scan_size(ctx);
    if (total < 0) return -1;
    int n = 0;
    for (int i = 0; i < total; ++i) {
        const PeoPedSnap *p = scanned(ctx, i);
        if (!eligible(ctx, p, follow)) continue;
        int j = 0;
        while (j < n && list[j]->slot < p->slot) ++j;
        if (j < n && list[j]->slot == p->slot) continue;
        for (int k = n; k > j; --k) list[k] = list[k - 1];
        list[j] = p;
        ++n;
    }
    return n;
}

/* Same filter as a real switch. Preview does not read live bones or reserve a target. */
int bodycam_count(const PeoFrameCtx *ctx) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended) return 0;
    const PeoPedSnap *list[PEO_MAX_SCANNED_PEDS];
    int count = collect(ctx, list, 0);
    return count < 0 ? 0 : count;
}

static float cap(float v, float limit) {
    return v > limit ? limit : v < -limit ? -limit : v;
}

/* The input is bounded to +/- 2 pi before any trig or normalization. */
static float wrap(float x) {
    if (x > PI_F) x -= 2.f * PI_F;
    if (x < -PI_F) x += 2.f * PI_F;
    return x;
}

static int joint(PeoEntityRef ref, const char *name) {
    uint64_t args[] = {ref.lo, ref.hi, peo_joaat(name)};
    int index = peo_nat_i32(NAT_ENTITY_GET_ENTITY_BONE_INDEX_BY_NAME, args, 3);
    return index > 0 && index < 4096 ? index : -1;
}

static int joint_at(PeoEntityRef ref, int index, PeoVec3 origin, PeoVec3 *point) {
    if (index < 0) return 0;
    uint64_t args[] = {ref.lo, ref.hi, (uint32_t)index};
    *point = peo_nat_vec3(NAT_ENTITY_GET_WORLD_POSITION_OF_ENTITY_BONE, args, 3);
    float d2 = peo_dist_sq(*point, origin);
    return d2 > .01f && d2 < 2.56f && point->z > origin.z - .3f;
}

/* Both ends follow this frame's skeleton. Leave the near plane and a
 * small margin in front of the lens, including on diagonal mounts. */
static PeoVec3 fit_lens(PeoEntityRef wearer, PeoVec3 base, PeoVec3 delta, float forward, int *free_path) {
    float margin = (BODYCAM_NEAR_CLIP_M + .015f) / forward;
    PeoVec3 tip = {base.x + (1.f + margin) * delta.x,
                   base.y + (1.f + margin) * delta.y, base.z + (1.f + margin) * delta.z};
    PeoVec3 hit;
    int clear = camera_probe_path(base, tip, wearer, &hit);
    *free_path = clear > 0;
    float scale = 1.f;
    if (clear < 0) {
        /* An unavailable query must not strand the camera where the officer
         * used to be. Pull it in by one near-plane distance for this frame. */
        scale -= BODYCAM_NEAR_CLIP_M / forward;
    } else if (!clear) {
        float x = hit.x - base.x, y = hit.y - base.y, z = hit.z - base.z;
        float t = (x * delta.x + y * delta.y + z * delta.z) /
                  (delta.x * delta.x + delta.y * delta.y + delta.z * delta.z);
        PeoVec3 check = {base.x + t * delta.x, base.y + t * delta.y, base.z + t * delta.z};
        /* Reject invalid or off-ray contact coordinates before using them. */
        scale = t > margin && t <= 1.f + margin + .01f && peo_dist_sq(check, hit) <= .0004f
              ? cap(t - margin, 1.f) : 0.f;
    }
    return (PeoVec3){base.x + scale * delta.x, base.y + scale * delta.y, base.z + scale * delta.z};
}

/* Angle for a vector in the forward half plane. Reducing to half the angle
 * bounds the polynomial argument even for a nearly sideways glance. */
static float joint_angle(float side, float front) {
    float h = side / (peo_sqrtf(side * side + front * front) + front);
    float h2 = h * h;
    return 2.f * h * (.995354f - h2 * (.28869f - .07934f * h2));
}

/* Facial bones are optional and vary by rig / LOD. Only use distinct eyes
 * near the verified head and a lower facial landmark below their midpoint.
 * Neither eye animation nor the direction of a weapon is a gaze target. */
static void face_angles(const OfficerMount *cur, PeoVec3 origin, PeoVec3 head,
                        float *yaw, float *pitch) {
    PeoVec3 left, right, chin;
    if (!joint_at(cur->ref, cur->left_eye, origin, &left) ||
        !joint_at(cur->ref, cur->right_eye, origin, &right)) return;
    float dx = right.x - left.x, dy = right.y - left.y;
    float sn, cs;
    peo_sincosf_rad(*yaw, &sn, &cs);
    float front = dx * cs + dy * sn;
    float span2 = dx * dx + dy * dy;
    PeoVec3 mid = {(left.x+right.x)*.5f, (left.y+right.y)*.5f, (left.z+right.z)*.5f};
    if (!(front > .003f && span2 > .0009f && span2 < .015f &&
          peo_fabsf(right.z - left.z) < .05f && peo_dist_sq(head, mid) < .04f)) return;
    *yaw = wrap(*yaw + joint_angle(dy * cs - dx * sn, front));
    if (!joint_at(cur->ref, cur->chin, origin, &chin)) return;
    float rise = mid.z - chin.z;
    if (!(rise > .035f && peo_dist_sq(mid, chin) < .04f)) return;
    peo_sincosf_rad(*yaw, &sn, &cs);
    float offset = (chin.y - mid.y) * cs - (chin.x - mid.x) * sn;
    *pitch = cap(joint_angle(offset, rise), .95f);
}

/* Follow the current shoulder axis even while strafing. The eye mount
 * follows the head directly. No offsets or angles come from older poses. */
static int target_pose(const OfficerMount *cur, PeoVec3 origin, float yaw, int seated,
                       PeoVec3 *base, PeoVec3 *delta, PeoVec3 *rotation, float *depth,
                       BodycamAnchor *anchor) {
    const int eyes = position == PEO_BODYCAM_EYES;
    const int fallen = cur->dead && !seated;
    const float heading = yaw;
    float sn, cs;
    peo_sincosf_rad(yaw, &sn, &cs);
    PeoVec3 left, right, head;
    /* A grounded body with no usable skeleton should not get a standing
     * camera. Valid bones still take precedence throughout the fall. */
    PeoVec3 center = {0.f, 0.f, fallen ? .16f : seated ? .525f : .53f};
    float width = .4f, turn = 0.f, slope = 0.f;
    int have_center = joint_at(cur->ref, cur->left, origin, &left) &&
                      joint_at(cur->ref, cur->right, origin, &right);
    int shoulders = 0;
    if (have_center) {
        float dx = right.x - left.x, dy = right.y - left.y;
        float span = peo_sqrtf(dx * dx + dy * dy);
        shoulders = span >= .18f && span <= .75f && dx * cs + dy * sn > .08f &&
                    peo_fabsf(right.z - left.z) < .35f;
        /* A ragdoll may be on its side. Keep the chest position even when
         * that shoulder axis would turn the image upside down. */
        have_center = shoulders || (fallen && span <= .75f);
        if (have_center) {
            center.x = (left.x + right.x) * .5f - origin.x;
            center.y = (left.y + right.y) * .5f - origin.y;
            center.z = (left.z + right.z) * .5f - origin.z;
        }
        if (shoulders) {
            width = span;
            turn = joint_angle(dy * cs - dx * sn, dx * cs + dy * sn);
            slope = cap((right.z - left.z) / width, .19f);
        }
    }
    /* A missing joint does not change the requested mount. Infer shoulder
     * and eye heights from one another, or use body-relative defaults. */
    float neck = fallen && center.z < .3f ? .045f : seated ? .105f : .15f;
    int have_head = (eyes || !have_center) && joint_at(cur->ref, cur->head, origin, &head);
    if (have_head) {
        if (fallen) neck = head.z - origin.z < .3f ? .045f : .15f;
        center = (PeoVec3){head.x - origin.x, head.y - origin.y, head.z - origin.z - neck};
    }
    float lateral, forward, pitch;
    if (eyes) {
        /* Approximate the midpoint of both eyes from SKEL_Head. Keep the
         * lens just ahead of the face, with no lateral bias or body roll. */
        lateral = 0.f;
        forward = .13f;
        center.z += neck + .035f;
        pitch = 0.f;
    } else if (position == PEO_BODYCAM_LEFT) {
        /* Stay inside the car and clear the upper arm during an aim pose. */
        lateral = -(.18f + cap(width * .5f - .18f, .035f));
        if (seated) lateral = cap(lateral, .145f);
        forward = seated ? .16f : .22f;
        center.z += .035f + lateral * slope * .25f;
        pitch = seated ? -.015f : -.04f;
    } else {
        lateral = position == PEO_BODYCAM_LEFT_CHEST ? -.10f : 0.f;
        forward = seated ? .19f : .26f;
        center.z -= seated ? .015f : .07f;
        pitch = seated ? -.03f : -.065f;
    }
    if (fallen && center.z < .065f) center.z = .065f;
    yaw = wrap(yaw + turn);
    if (eyes && have_head) face_angles(cur, origin, head, &yaw, &pitch);
    peo_sincosf_rad(yaw, &sn, &cs);
    *base = (PeoVec3){origin.x + center.x, origin.y + center.y, origin.z + center.z};
    float vertical = 0.f, horizontal = 1.f;
    if (eyes) peo_sincosf_rad(pitch, &vertical, &horizontal);
    *delta = (PeoVec3){cs * lateral - sn * forward * horizontal,
                       sn * lateral + cs * forward * horizontal, forward * vertical};
    *depth = forward;
    *rotation = (PeoVec3){pitch, eyes ? 0.f : slope * (seated ? .07f : .18f), yaw};

    /* Anchor the chest on the spine, shoulder on the clavicle and eyes on
     * the skull. Rigs with no named clavicle can still use the shoulder.
     * Do not attach to a moving arm as a substitute for a missing spine. */
    PeoVec3 joint_pos;
    int bone = 0;
    if (eyes && have_head) {
        joint_pos = head;
        bone = cur->head;
    } else if (!eyes) {
        int shoulder = position == PEO_BODYCAM_LEFT;
        int idx = shoulder ? cur->clavicle : cur->chest;
        if (joint_at(cur->ref, idx, origin, &joint_pos) && peo_dist_sq(*base, joint_pos) < .09f)
            bone = idx;
        else if (shoulder && shoulders) {
            joint_pos = left;
            bone = cur->left;
        }
    }
    if (bone > 0) {
        float x = base->x + delta->x - joint_pos.x, y = base->y + delta->y - joint_pos.y;
        peo_sincosf_rad(heading, &sn, &cs);
        anchor->offset = (PeoVec3){cs*x + sn*y, cs*y - sn*x, base->z + delta->z - joint_pos.z};
        anchor->bone = bone;
        anchor->position = position;
    }
    return shoulders;
}

/* Never retain a frame pointer, including when preserving a pose through
 * a failed read. Only the complete generation, geometry and status persist. */
static void publish_pose(uint32_t now, BodycamView *out) {
    out->pos = mount.pos;
    out->rotation = mount.rotation;
    out->slot = mount.slot;
    out->model = mount.model;
    out->in_vehicle = mount.seated;
    out->dead = mount.dead;
    out->elapsed_s = (now - mount.since) / 1000U;
}

/* Read live coordinates even between the 50 ms police snapshots. */
static int sample(const PeoFrameCtx *ctx, const PeoPedSnap *p, uint32_t now, BodycamView *out) {
    if (!p->ptr || p->ptr == ctx->player_ptr || peo_ref_equal(p->ref, ctx->player_ref) ||
        peo_ref_equal(p->ref, ctx->partner_ref) || !peo_ped_snapshot_current(p)) return 0;
    int continuing = same_officer(p);
    int dead = p->is_dead || peo_ent_is_dead(p->ref);
    if (!dead && !peo_ped_is_human(p->ref)) return 0;
    PeoVec3 origin = peo_ent_coords(p->ref);
    float yaw = peo_ent_heading(p->ref);
    float d2 = peo_dist_sq(origin, ctx->player_pos);
    if (!(__builtin_isfinite(d2) && (continuing || d2 <= BODY_RANGE * BODY_RANGE) &&
          (p == &out->direct || peo_dist_sq(origin, p->pos) <= 12.f * 12.f) &&
          yaw >= -6.283186f && yaw <= 6.283186f)) return 0;
    yaw = wrap(yaw);
    int seated = !!peo_ped_is_in_any_vehicle(p->ref);
    uint64_t model = peo_ent_model(p->ref);
    int changed = !continuing || mount.model != model;
    OfficerMount cur = mount;
    if (changed) {
        cur = (OfficerMount){.slot=p->slot, .ref=p->ref, .model=model,
                             .since=continuing ? mount.since : now, .left=-1, .right=-1, .head=-1,
                             .chest=-1, .clavicle=-1, .left_eye=-1, .right_eye=-1, .chin=-1, .rig_mount=-1};
        if (model) {
            cur.left = joint(p->ref, "SKEL_L_UpperArm");
            cur.right = joint(p->ref, "SKEL_R_UpperArm");
            cur.head = joint(p->ref, "SKEL_Head");
        }
    }
    /* Only query rig-specific landmarks for the requested mount. Unknown
     * names remain unavailable until a new model or mount is selected. */
    if (model && cur.rig_mount != position) {
        cur.rig_mount = position;
        if (position == PEO_BODYCAM_EYES) {
            cur.left_eye = joint(p->ref, "FACIAL_L_Eye");
            cur.right_eye = joint(p->ref, "FACIAL_R_Eye");
            cur.chin = joint(p->ref, "FACIAL_C_Chin");
        } else if (position == PEO_BODYCAM_LEFT) {
            cur.clavicle = joint(p->ref, "SKEL_L_Clavicle");
        } else {
            cur.chest = joint(p->ref, "SKEL_Spine3");
        }
    }
    cur.dead = (uint8_t)dead;
    PeoVec3 base, delta;
    float forward;
    BodycamAnchor anchor = {0};
    int free_path;
    int shoulders = target_pose(&cur, origin, yaw, seated, &base, &delta, &cur.rotation, &forward, &anchor);
    if (!peo_ped_snapshot_current(p)) return 0;
    cur.pos = fit_lens(cur.ref, base, delta, forward, &free_path);
    if (!peo_ped_snapshot_current(p)) return 0;
    cur.seated = (uint8_t)seated;
    mount = cur;
    if (p == &out->direct) {
        out->direct.pos = origin;
        out->direct.is_dead = cur.dead;
        out->direct.in_vehicle = cur.seated;
    }
    out->officer = p;
    publish_pose(now, out);
    if (free_path) out->anchor = anchor;
    if (changed) peo_logf("[Bodycam] unit=0x%X vehicle=%d shoulders=%d mount=%d", p->slot, seated, shoulders, position);
    return 1;
}

static int nearest_officer(const PeoFrameCtx *ctx, const PeoPedSnap **list, int count) {
    float nearest = 0.f;
    int best = 0;
    for (int i = 0; i < count; ++i) {
        float d2 = peo_dist_sq(ctx->player_pos, list[i]->pos);
        if (!i || list[i]->is_dead < list[best]->is_dead ||
            (list[i]->is_dead == list[best]->is_dead && d2 < nearest)) { best = i; nearest = d2; }
    }
    return best;
}

/* A missing scan, a failed bone read or a single disagreeing identity
 * check never authorizes a switch. Require both disappearance checks
 * or a verified different generation occupying the same ref / slot. */
static int retired(const PeoFrameCtx *ctx) {
    if (!peo_ent_exists(mount.ref) && !peo_resolve_entity_ref(&mount.ref)) return 1;
    int total = scan_size(ctx);
    for (int i = 0; i < total; ++i) {
        const PeoPedSnap *p = scanned(ctx, i);
        int slot_match = p->slot == mount.slot;
        int ref_match = peo_ref_equal(p->ref, mount.ref);
        if (slot_match != ref_match && peo_ped_snapshot_current(p)) return 1;
    }
    return 0;
}

/* The range applies to discovery, never to the selected officer. If the
 * shared scan loses them, re-resolve their ref in this frame and insert one
 * extra channel at its ordinary slot position. Do not retain the pointer. */
static int selected(const PeoFrameCtx *ctx, const PeoPedSnap **list, int *count, BodycamView *out) {
    if (!mount.slot) return -1;
    int i = 0;
    while (i < *count && list[i]->slot < mount.slot) ++i;
    if (i < *count && same_officer(list[i])) return i;
    if (retired(ctx)) return -1;
    out->direct = (PeoPedSnap){.slot=mount.slot, .ref=mount.ref, .is_cop=1,
                               .ptr=peo_resolve_entity_ref(&mount.ref), .incident_id=PEO_INCIDENT_NONE};
    if (i == *count || list[i]->slot != mount.slot) {
        for (int j = *count; j > i; --j) list[j] = list[j-1];
        ++*count;
    }
    list[i] = &out->direct;
    return i;
}

int bodycam_view(const PeoFrameCtx *ctx, uint32_t now, int direction, BodycamView *out) {
    if (!out) return 0;
    *out = (BodycamView){0};
    if (!ctx || !ctx->player_valid || ctx->mission_suspended) return 0;
    const PeoPedSnap *list[PEO_MAX_SCANNED_PEDS + 1];
    int count = collect(ctx, list, 1);
    if (count < 0) {
        if (!mount.slot) return 0;
        publish_pose(now, out);
        out->index = out->count = 1;
        return 1;
    }
    int index = selected(ctx, list, &count, out), step = direction < 0 ? -1 : 1;
    /* Manual cycling skips stale slots in order. On launch or signal loss,
     * search again by distance if a candidate disappears during sampling. */
    int cycling = direction && index >= 0;
    /* An out-of-range feed only belongs to the list while selected. Drop
     * it from the count immediately on a successful manual switch. */
    uint32_t extra = cycling && (list[index] == &out->direct || !eligible(ctx, list[index], 0)) ? mount.slot : 0;
    if (cycling) index = (index + step + count) % count;
    while (count) {
        if (index < 0) index = nearest_officer(ctx, list, count);
        const PeoPedSnap *p = list[index];
        int valid = sample(ctx, p, now, out);
        if (valid || (same_officer(p) && !retired(ctx))) {
            if (!valid) {
                if (p->is_dead && peo_ped_snapshot_current(p)) mount.dead = 1;
                publish_pose(now, out);
            }
            out->index = (unsigned)index + 1;
            out->count = (unsigned)count;
            if (extra && extra != p->slot) {
                --out->count;
                if (extra < p->slot) --out->index;
            }
            return 1;
        }
        for (int i = index + 1; i < count; ++i) list[i-1] = list[i];
        --count;
        index = cycling && count ? (index - (step < 0) + count) % count : -1;
    }
    return 0;
}
