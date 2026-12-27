/* Private to the script camera owner. Only attachment metadata survives a
 * frame, never a pointer to an actor, a frame snapshot or a game object. */
#pragma once
#include "bodycam.h"
#include "fpv_camera.h"

typedef struct BodycamBinding {
    PeoEntityRef ref;
    uint64_t model;
    uint32_t slot;
    int cam, position, bone, seated;
    uint8_t active, rejected;
    PeoVec3 last;
} BodycamBinding;
static BodycamBinding body_binding;

/* Detach by camera handle alone. The wearer might already be gone. Pass
 * -1 when the camera itself no longer exists (handle zero is valid). */
static inline void bodycam_mount_clear(int cam) {
    if (cam >= 0 && body_binding.active && body_binding.cam == cam && fpv_cam_exists(cam)) {
        uint64_t args[] = {(uint32_t)cam};
        peo_nat_void(NAT_CAM_DETACH_CAM, args, 1);
    }
    body_binding = (BodycamBinding){0};
}

static inline void bodycam_mount_apply(int cam, const BodycamView *v) {
    BodycamBinding *link = &body_binding;
    const PeoPedSnap *p = v->officer;
    const BodycamAnchor *a = &v->anchor;
    if (cam < 0) { bodycam_mount_clear(-1); return; }
    int same = link->cam == cam && p && v->slot == link->slot && v->model == link->model &&
               peo_ref_equal(link->ref, p->ref) && a->position == link->position &&
               link->bone == a->bone && link->seated == v->in_vehicle;
    if (!same || !link->slot) bodycam_mount_clear(cam);

    /* Missing, clipped or unconfirmed poses are never attachment targets.
     * The selector has already computed a collision-safe scripted position. */
    if (!p || a->bone <= 0 || a->bone >= 4096 || !v->model || !v->slot ||
        v->slot != p->slot || !peo_ped_snapshot_current(p)) {
        bodycam_mount_clear(cam);
        fpv_cam_pose(cam, v->pos, v->rotation);
        return;
    }
    if (link->rejected) {
        fpv_cam_pose(cam, v->pos, v->rotation);
        return;
    }
    if (!link->active) {
        /* Seed a correct position before attachment, including when switching
         * between distant officers on the same rendering camera. */
        fpv_cam_pose(cam, v->pos, v->rotation);
        *link = (BodycamBinding){.ref=p->ref, .model=v->model, .slot=v->slot, .cam=cam,
                                 .position=a->position, .bone=a->bone, .seated=v->in_vehicle,
                                 .last=v->pos, .active=1};
        uint64_t bind[] = {(uint32_t)cam, p->ref.lo, p->ref.hi, (uint32_t)a->bone,
                           peo_pack_xy(a->offset.x, a->offset.y), peo_pack_z(a->offset.z), 1};
        peo_nat_void(NAT_CAM_ATTACH_CAM_TO_PED_BONE, bind, 7);
        peo_logf("[Bodycam] attached unit=0x%X bone=%d mount=%d", v->slot, a->bone, a->position);
    }
    /* A rig may interpret the local offset differently, or the attachment
     * may silently fail. Accept a one-frame lag in sampling the native lens,
     * but reject nonfinite coordinates and drift. Do not rebind every tick. */
    uint64_t args[] = {(uint32_t)cam};
    PeoVec3 actual = peo_nat_vec3(NAT_CAM_GET_CAM_COORD, args, 1);
    if (!(peo_dist_sq(actual, v->pos) < .0064f || peo_dist_sq(actual, link->last) < .0064f)) {
        BodycamBinding rejected = *link;
        bodycam_mount_clear(cam);
        rejected.active = 0;
        rejected.rejected = 1;
        *link = rejected;
        fpv_cam_pose(cam, v->pos, v->rotation);
        peo_logf("[Bodycam] attachment fallback unit=0x%X bone=%d", v->slot, a->bone);
        return;
    }
    link->last = v->pos;
    /* Native attachment owns translation. The verified eye/shoulder axis
     * drives rotation irrespective of each rig's bone-local axes. */
    fpv_cam_rotate(cam, v->rotation);
}
