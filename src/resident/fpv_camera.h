/* Private camera adapter. All calls use the current script context.
 * Vectors in this build occupy two argument slots. Never move the player
 * or change the global streaming focus for a short-range flight. */
#pragma once
#include "game_api.h"
#include "ps5_natives.h"

#define BODYCAM_NEAR_CLIP_M .065f

static inline int fpv_game_camera(void) {
    return peo_nat_bool(NAT_CAM_IS_GAMEPLAY_CAM_RENDERING, NULL, 0);
}

static inline int fpv_cam_exists(int id) {
    uint64_t a[] = {(uint32_t)id};
    return id >= 0 && peo_nat_bool(NAT_CAM_DOES_CAM_EXIST, a, 1);
}

static inline int fpv_rendering(int id) {
    uint64_t a[] = {(uint32_t)id};
    return peo_nat_bool(NAT_CAM_IS_CAM_RENDERING, a, 1);
}

static inline void fpv_cam_rotate(int id, PeoVec3 rot) {
    uint64_t look[] = {(uint32_t)id, peo_pack_xy(rot.x, rot.y), peo_pack_z(rot.z), 2, 0};
    peo_nat_void(NAT_CAM_SET_CAM_ROT, look, 5);
}

static inline void fpv_cam_pose(int id, PeoVec3 p, PeoVec3 rot) {
    uint64_t at[] = {(uint32_t)id, peo_pack_xy(p.x, p.y), peo_pack_z(p.z), 0};
    peo_nat_void(NAT_CAM_SET_CAM_COORD, at, 4);
    fpv_cam_rotate(id, rot);
}

static inline void fpv_cam_fov(int id, float fov) {
    uint64_t lens[] = {(uint32_t)id, peo_f2u(fov)};
    peo_nat_void(NAT_CAM_SET_CAM_FOV, lens, 2);
}

static inline int fpv_cam_start(PeoVec3 pos, PeoVec3 rot, int alternate, int bodycam) {
    uint64_t args[] = {peo_joaat(alternate ? "DEFAULT_SCRIPTED_FLY_CAMERA" : "DEFAULT_SCRIPTED_CAMERA"), 0};
    int id = peo_nat_i32(NAT_CAM_CREATE_CAMERA, args, 2);
    if (!fpv_cam_exists(id)) return -1;
    uint64_t active[] = {(uint32_t)id, 1};
    uint64_t render[] = {1, 0, 0, 1, 0, 0};
    peo_nat_void(NAT_CAM_SET_CAM_ACTIVE, active, 2);
    fpv_cam_pose(id, pos, rot);
    fpv_cam_fov(id, bodycam ? 94.f : 76.f);
    if (bodycam) {
        uint64_t near_clip[] = {(uint32_t)id, peo_f2u(BODYCAM_NEAR_CLIP_M)};
        peo_nat_void(NAT_CAM_SET_CAM_NEAR_CLIP, near_clip, 2);
    }
    peo_nat_void(NAT_CAM_RENDER_SCRIPT_CAMS, render, 6);
    return id;
}

static inline void fpv_cam_release(int id) {
    if (!fpv_cam_exists(id)) return;
    int visible = fpv_rendering(id);
    uint64_t off[] = {(uint32_t)id, 0};
    peo_nat_void(NAT_CAM_SET_CAM_ACTIVE, off, 2);
    peo_nat_void(NAT_CAM_DESTROY_CAM, off, 2);
    /* A cutscene or another camera may already have replaced this one. */
    if (visible) {
        uint64_t render[] = {0, 0, 0, 1, 0, 0};
        peo_nat_void(NAT_CAM_RENDER_SCRIPT_CAMS, render, 6);
    }
}

/* One scenery/vehicle/object probe. Ignore the pilot or camera wearer.
 * A contact point is meaningful only for a completed hit. Never dereference
 * the entity returned by the physics query. */
static inline int camera_probe_path(PeoVec3 from, PeoVec3 to, PeoEntityRef ignore, PeoVec3 *contact) {
    uint64_t ray[] = {peo_pack_xy(from.x, from.y), peo_pack_z(from.z),
                      peo_pack_xy(to.x, to.y), peo_pack_z(to.z), 1U | 2U | 16U,
                      ignore.lo, ignore.hi, 7U};
    int probe = peo_nat_i32(NAT_SHAPETEST_START_EXPENSIVE_SYNCHRONOUS_SHAPE_TEST_LOS_PROBE, ray, 8);
    if (probe <= 0) return -1;
    _Alignas(16) uint64_t hit[4] = {1}, normal[4] = {0}, entity[4] = {0};
    _Alignas(16) float point[8] = {from.x, from.y, from.z};
    uint64_t result[] = {(uint32_t)probe, (uintptr_t)hit, (uintptr_t)point,
                         (uintptr_t)normal, (uintptr_t)entity, 0};
    if (peo_nat_i32(NAT_SHAPETEST_GET_SHAPE_TEST_RESULT, result, 6) != 2) return -1;
    if (!(uint32_t)hit[0]) return 1;
    if (contact) *contact = (PeoVec3){point[0], point[1], point[2]};
    return 0;
}

static inline int fpv_clear_path(PeoVec3 from, PeoVec3 to, PeoEntityRef pilot) {
    return camera_probe_path(from, to, pilot, NULL);
}
