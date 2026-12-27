/* 仅允许 FPV 和执法记录仪的手机应用申请镜头。手柄线程只交付输入，所有镜头和碰撞检查均留在脚本线程。 */
#include "mod_fpv.h"
#include "fpv_camera.h"
#include "bodycam.h"
#include "bodycam_mount.h"
#include "vehicle_cam.h"
#include "police_assignment.h"
#include "fpv_pad.h"
#include "mod_hud_gfx.h"
#include "mod_interact_call.h"

#define FPV_RANGE 100.f
#define FPV_RAD 0.0174532925f

enum { CAMERA_IDLE, CAMERA_SETTLE, CAMERA_STARTING, CAMERA_ACTIVE, CAMERA_WAIT_PHONE };
static struct {
    PeoEntityRef owner;
    PeoVec3 home, pos, velocity;
    float yaw, pitch, roll, angle_scale, lens_fov;
    uint32_t since, last, frame_ms, closed_at;
    PeoBodycamInfo overlay;
    PeoEntityRef observed;
    uint32_t observed_slot, observed_ms, clock_ms;
    uint8_t clock_sampled;
    int cam;
    uint8_t state, alternate, misses, body, closing;
} fpv = {.cam = -1};

static float limit(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static float axis(unsigned sample) {
    int v = (int)sample - 128;
    if (v >= -18 && v <= 18) return 0.f;
    return v > 0 ? (float)(v - 18) / 109.f : (float)(v + 18) / 110.f;
}

static PeoVec3 rotation(void) {
    return (PeoVec3){fpv.pitch * fpv.angle_scale, fpv.roll * fpv.angle_scale, fpv.yaw * fpv.angle_scale};
}

/* The game camera is already in a loaded, unobstructed location. Use its
 * pose for takeoff, never a guessed coordinate above an indoor ceiling. */
static int takeoff_pose(const PeoFrameCtx *ctx) {
    PeoVec3 at = peo_nat_vec3(NAT_CAM_GET_GAMEPLAY_CAM_COORD, NULL, 0);
    uint64_t order = 2;
    PeoVec3 rot = peo_nat_vec3(NAT_CAM_GET_GAMEPLAY_CAM_ROT, &order, 1);
    if (!(peo_dist_sq(at, ctx->player_pos) <= 12.f * 12.f &&
          peo_fabsf(rot.x) <= 180.f && peo_fabsf(rot.z) <= 360.f)) return 0;
    int degrees = peo_fabsf(rot.z) > 6.29f || peo_fabsf(rot.x) > 1.58f;
    /* For near-zero degree readings, compare both forward directions with
     * the third-person camera's horizontal offset from the player. */
    float dx = ctx->player_pos.x - at.x, dy = ctx->player_pos.y - at.y;
    if (!degrees && dx * dx + dy * dy > 1.f) {
        float sr, cr, sd, cd;
        peo_sincosf_rad(rot.z, &sr, &cr);
        peo_sincosf_deg(rot.z, &sd, &cd);
        degrees = dy * cd - dx * sd > dy * cr - dx * sr + .35f;
    }
    fpv.pos = at;
    fpv.angle_scale = degrees ? 1.f / FPV_RAD : 1.f;
    fpv.yaw = rot.z / fpv.angle_scale;
    fpv.pitch = limit(rot.x / fpv.angle_scale, -1.4f, 1.25f);
    return 1;
}

int mod_fpv_active(void) {
    return fpv.state != CAMERA_IDLE;
}

int mod_fpv_is_bodycam(void) {
    return fpv.body;
}

static void end_camera(unsigned pad_mode, uint32_t now) {
    PeoFpvPad unused;
    peo_fpv_pad_poll(&unused, pad_mode, now);
    mod_hud_gfx_set_fpv(PEO_HUD_FPV_NONE, 0, 0);
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_NONE, 0, 0, 0, 0, 0, (PeoBodycamInfo){0});
    bodycam_mount_clear(fpv.cam);
    bodycam_reset();
    vehicle_cam_reset();
    if (fpv.cam >= 0) fpv_cam_release(fpv.cam);
    if (fpv.state) peo_logf(fpv.body ? "[Bodycam] end state=%u cam=%d" : "[FPV] end state=%u cam=%d", (unsigned)fpv.state, fpv.cam);
    peo_memset(&fpv, 0, sizeof(fpv));
    fpv.cam = -1;
}

void mod_fpv_reset(void) {
    end_camera(0, 0);
}

static void camera_unavailable(void) {
    int body = fpv.body, zh = peo_language_chinese();
    end_camera(1, fpv.last);
    if (body) peo_hud_show_text(zh ? "执法记录仪信号中断" : "Bodycam signal lost");
    else peo_hud_show_text(zh ? "FPV 无法启动或已失去信号，已收回" : "FPV unavailable. Flight ended.");
}

static int player_available(const PeoFrameCtx *ctx) {
    PeoEntityRef p = ctx->player_ref;
    return !mod_interact_is_calling() && peo_ref_valid(p) && ctx->player_ptr &&
           peo_resolve_entity_ref(&p) == ctx->player_ptr && !peo_ent_is_dead(p) &&
           !peo_ped_is_in_any_vehicle(p) && !peo_ped_is_ragdoll(p) &&
           !peo_ped_is_being_arrested(p) && !peo_ped_is_cuffed(p) &&
           !peo_uiapp_is_running(PS5_UIAPP_HASH_CELL_CAMERA);
}

static int camera_available(const PeoFrameCtx *ctx) {
    return player_available(ctx) && !peo_ped_is_phone_active(ctx->player_ref);
}

void mod_fpv_phone_publish(const PeoFrameCtx *ctx, PeoPhoneState *state) {
    int32_t *v = state->value;
    v[PH_FPV_START] = v[PH_BODYCAM_START] = 0;
    v[PH_CAMERA_OFFICERS] = 0;
    if (v[PH_SUSPENDED] || !ctx || !ctx->player_valid || ctx->mission_suspended) {
        v[PH_CAMERA_STATE] = PEO_CAMERA_BUSY;
        return;
    }
    v[PH_CAMERA_OFFICERS] = bodycam_count(ctx);
    if (mod_fpv_active() || v[PH_CALLING]) v[PH_CAMERA_STATE] = PEO_CAMERA_BUSY;
    else if (!peo_fpv_pad_supported()) v[PH_CAMERA_STATE] = PEO_CAMERA_NO_PAD;
    else if (!player_available(ctx)) v[PH_CAMERA_STATE] = PEO_CAMERA_ON_FOOT;
    else v[PH_CAMERA_STATE] = PEO_CAMERA_READY;
}

/* An app only arms the camera. Keep normal phone control until the handset
 * has closed and the button used to back out has been released. */
int mod_fpv_phone_request(const PeoFrameCtx *ctx, int bodycam, int options) {
    if ((unsigned)options >= PEO_BODYCAM_OPTIONS || (!bodycam && options)) return 0;
    int position = options & (PEO_BODYCAM_MOUNTS - 1);
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || mod_fpv_active() ||
        !player_available(ctx) || !peo_fpv_pad_supported()) return 0;
    end_camera(0, ctx->now_ms);
    if (bodycam) {
        bodycam_set_mount(position);
        fpv.overlay.mount = (uint8_t)position;
        fpv.overlay.chinese = !!peo_language_chinese();
        fpv.overlay.effects = !(options & PEO_BODYCAM_FX_OFF);
    }
    fpv.owner = ctx->player_ref;
    fpv.body = !!bodycam;
    fpv.state = CAMERA_WAIT_PHONE;
    fpv.since = fpv.last = ctx->now_ms;
    peo_logf("[CameraApp] requested %s mount=%d fx=%u", fpv.body ? "bodycam" : "fpv", position,
             (unsigned)fpv.overlay.effects);
    return 1;
}

static void wait_for_handset(const PeoFrameCtx *ctx, uint32_t now) {
    fpv.last = now;
    if (now - fpv.since >= 12000U || !peo_ref_equal(fpv.owner, ctx->player_ref) ||
        !player_available(ctx)) {
        peo_logf("[CameraApp] canceled before handoff after %u ms", now - fpv.since);
        mod_fpv_reset();
        return;
    }
    if (peo_ped_is_phone_active(fpv.owner) || peo_mobile_get_state(fpv.owner) != -1) {
        fpv.closing = 0;
        return;
    }
    if (!fpv.closing) {
        fpv.closing = 1;
        fpv.closed_at = now;
        return;
    }
    if (now - fpv.closed_at < 160U || now - fpv.since < 300U) return;
    int pad = peo_fpv_pad_from_phone(fpv.body ? 3U : 2U, now);
    if (pad <= 0) {
        if (!pad && now - fpv.closed_at < 2500U) return;
        peo_logf("[CameraApp] controller unavailable (%d)", pad);
        mod_fpv_reset();
        peo_hud_show_text(peo_language_chinese() ? "手柄未就绪，请松开按键后重试" : "Release the controls and try again");
        return;
    }
    fpv.home = ctx->player_pos;
    fpv.since = now;
    fpv.state = CAMERA_SETTLE;
    peo_logf("[CameraApp] handed off %s", fpv.body ? "bodycam" : "fpv");
}

/* Use the same rendering camera across all three groups. The body view
 * contains a pointer into itself in the off-scan case; never copy it. */
typedef struct RecorderFrame {
    BodycamView wearer;
    VehicleView vehicle;
    PeoVec3 pos, rot;
    float fov;
} RecorderFrame;

static int recorder_view(const PeoFrameCtx *ctx, uint32_t now, int group_step, int channel_step,
                         VehicleLook look, RecorderFrame *out) {
    int original = fpv.overlay.feed;
    int dir = group_step < 0 ? -1 : 1;
    int group = group_step ? (original + dir + 3) % 3 : original;
    for (int i=0; i<3; ++i, group=(group + dir + 3) % 3) {
        int step = i == 0 && !group_step ? channel_step : 0;
        if (group == PEO_HUD_FEED_BODY) {
            if (!bodycam_view(ctx, now, step, &out->wearer)) continue;
            out->pos = out->wearer.pos;
            out->rot = out->wearer.rotation;
            out->fov = 94.f;
        } else {
            if (!vehicle_cam_view(ctx, now, group == PEO_HUD_FEED_AIR, step, group != original,
                                  look, &out->vehicle)) continue;
            out->pos = out->vehicle.pos;
            out->rot = out->vehicle.rotation;
            out->fov = out->vehicle.fov;
        }
        if (group_step && group == original)
            peo_hud_show_text(peo_language_chinese() ? "现场暂无其他类型的镜头" : "No other feeds nearby");
        if (group != original) {
            fpv.observed_slot = 0;
            fpv.overlay.feed = (uint8_t)group;
            peo_logf("[Recorder] group=%d", group);
        }
        return 1;
    }
    end_camera(1, now);
    peo_hud_show_text(peo_language_chinese() ? "附近没有可用的执法镜头" : "No police cameras nearby");
    return 0;
}

/* 只查询已核验的当前警员。没有派令时，原生行动另标来源。切人、
 * 丢样或阵亡立即清空旧语音和行动，不跨帧保留任何实体指针。 */
static PeoBodycamInfo bodycam_info(const PeoFrameCtx *ctx, const RecorderFrame *record) {
    PeoBodycamInfo *out = &fpv.overlay;
    /* The world clock can jump forward, rewind, or freeze independently of game ticks. */
    if (!fpv.clock_sampled || ctx->now_ms - fpv.clock_ms >= 100U) {
        fpv.clock_ms = ctx->now_ms;
        fpv.clock_sampled = 1;
        if (!peo_world_clock(&out->clock)) out->clock = (PeoWorldClock){0};
    }
    if (out->feed != PEO_HUD_FEED_BODY) {
        out->model = record->vehicle.officer_model;
        out->speed_kmh = record->vehicle.speed_kmh;
        out->zoom_x10 = record->vehicle.zoom_x10;
        out->speaking = 0;
        out->status = OFFICER_UNKNOWN;
        return *out;
    }
    const BodycamView *view = &record->wearer;
    const PeoPedSnap *p = view->officer;
    out->speed_kmh = out->zoom_x10 = 0;
    out->model = view->model;
    if (view->dead || !p || p->is_dead) {
        fpv.observed_slot = 0;
        out->status = view->dead || (p && p->is_dead) ? OFFICER_FALLEN : OFFICER_UNKNOWN;
        out->speaking = 0;
    } else if (p->slot != fpv.observed_slot || !peo_ref_equal(fpv.observed, p->ref) ||
               ctx->now_ms - fpv.observed_ms >= 125U) {
        fpv.observed = p->ref;
        fpv.observed_slot = p->slot;
        fpv.observed_ms = ctx->now_ms;
        out->speaking = !!peo_speech_is_ped_playing(p->ref);
        out->status = police_assignment_status(ctx, p);
        if (out->status == OFFICER_UNKNOWN) {
            if (peo_ped_is_arresting_any(p->ref)) out->status = OFFICER_ARRESTING;
            else if (peo_ped_is_in_combat(p->ref) || peo_ped_is_shooting(p->ref)) out->status = OFFICER_FIGHTING;
            else if (peo_ped_is_fleeing(p->ref)) out->status = OFFICER_FLEEING;
        }
    }
    return *out;
}

static void start_camera(const PeoFrameCtx *ctx, uint32_t now) {
    /* Give the gameplay camera time to settle after closing the phone. */
    if (now - fpv.since < 120U) return;
    if (!fpv_game_camera()) {
        if (now - fpv.since >= 1000U) camera_unavailable();
        return;
    }
    PeoVec3 pos, rot;
    if (fpv.body) {
        RecorderFrame view;
        if (!recorder_view(ctx, now, 0, 0, (VehicleLook){0}, &view)) return;
        pos = view.pos;
        rot = view.rot;
        fpv.lens_fov = view.fov;
    } else {
        if (!takeoff_pose(ctx)) { camera_unavailable(); return; }
        pos = fpv.pos;
        rot = rotation();
    }
    fpv.cam = fpv_cam_start(pos, rot, fpv.alternate, fpv.body);
    peo_logf(fpv.body ? "[Bodycam] start cam=%d type=%u" : "[FPV] start cam=%d type=%u",
             fpv.cam, (unsigned)fpv.alternate);
    fpv.since = now;
    if (fpv.cam >= 0) {
        fpv.state = CAMERA_STARTING;
        if (fpv.body && fpv.lens_fov != 94.f) fpv_cam_fov(fpv.cam, fpv.lens_fov);
    }
    else if (!fpv.alternate) fpv.alternate = 1;
    else camera_unavailable();
}

/* Auto-level with a short braking ramp. The left stick translates horizontally
 * even while looking down. Never teleport the pilot or write a ped task. */
static int move_camera(const PeoFpvPad *pad, float dt, PeoVec3 pilot) {
    float side = axis(pad->lx), forward = -axis(pad->ly);
    float n = peo_sqrtf(side * side + forward * forward);
    if (n > 1.f) { side /= n; forward /= n; }
    float yaw_rate = axis(pad->rx);
    fpv.yaw -= yaw_rate * 2.6f * dt;
    if (fpv.yaw > 3.14159265f) fpv.yaw -= 6.2831853f;
    if (fpv.yaw < -3.14159265f) fpv.yaw += 6.2831853f;
    fpv.pitch = limit(fpv.pitch - axis(pad->ry) * 1.8f * dt, -1.49f, 1.35f);
    float ease = limit(dt * 6.f, 0.f, 1.f);
    fpv.roll += ((side * .12f + yaw_rate * .08f) - fpv.roll) * ease;
    float s, c;
    peo_sincosf_rad(fpv.yaw, &s, &c);
    PeoVec3 *v = &fpv.velocity;
    v->x += ((side * c - forward * s) * 11.f - v->x) * ease;
    v->y += ((side * s + forward * c) * 11.f - v->y) * ease;
    float lift = (float)((int)pad->r2 - (int)pad->l2) / 255.f;
    v->z += ((peo_fabsf(lift) > .07f ? lift * 6.f : 0.f) - v->z) * ease;
    PeoVec3 dest = {fpv.pos.x + v->x * dt, fpv.pos.y + v->y * dt, fpv.pos.z + v->z * dt};
    float radius = peo_dist(dest, pilot);
    if (radius > FPV_RANGE) {
        float scale = FPV_RANGE / radius;
        dest.x = pilot.x + (dest.x - pilot.x) * scale;
        dest.y = pilot.y + (dest.y - pilot.y) * scale;
        dest.z = pilot.z + (dest.z - pilot.z) * scale;
    }
    float step = peo_dist(dest, fpv.pos);
    if (step > .001f) {
        /* Probe slightly beyond the proposed position for rotor clearance. */
        float margin = .25f / step;
        PeoVec3 sensor = {dest.x + (dest.x - fpv.pos.x) * margin,
                          dest.y + (dest.y - fpv.pos.y) * margin,
                          dest.z + (dest.z - fpv.pos.z) * margin};
        int clear = fpv_clear_path(fpv.pos, sensor, fpv.owner);
        if (clear > 0) fpv.pos = dest;
        else *v = (PeoVec3){0};
        if (clear >= 0) fpv.misses = 0;
        else if (++fpv.misses >= 3) return 0;
    }
    fpv_cam_pose(fpv.cam, fpv.pos, rotation());
    float height = fpv.pos.z - pilot.z;
    mod_hud_gfx_set_fpv(PEO_HUD_FPV_FLIGHT, (unsigned)(peo_dist(fpv.pos, pilot) + .5f),
                        (int)(height + (height < 0.f ? -.5f : .5f)));
    return 1;
}

void mod_fpv_tick(const PeoFrameCtx *ctx, uint32_t now) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ref_valid(ctx->player_ref)) {
        mod_fpv_reset();
        return;
    }
    if (mod_fpv_active() && fpv.last == now) return;
    if (fpv.state == CAMERA_WAIT_PHONE) {
        wait_for_handset(ctx, now);
        return;
    }
    PeoFpvPad pad = {0};
    if (!mod_fpv_active()) {
        /* Only drain buttons held on exit. Idle input never requests a camera. */
        peo_fpv_pad_poll(&pad, 1U, now);
        return;
    }
    peo_fpv_pad_poll(&pad, fpv.body ? 3U : 2U, now);
    uint32_t elapsed = now - fpv.last;
    fpv.last = now;
    if (!pad.connected || elapsed > 500U || !peo_ref_equal(ctx->player_ref, fpv.owner) ||
        !(peo_dist_sq(fpv.home, ctx->player_pos) <= 16.f) ||
        (fpv.frame_ms != ctx->now_ms && !camera_available(ctx))) {
        mod_fpv_reset();
        return;
    }
    if (pad.cancel) { end_camera(1, now); return; }
    fpv.frame_ms = ctx->now_ms;
    if (fpv.state == CAMERA_SETTLE) {
        start_camera(ctx, now);
        return;
    }
    if (!fpv_cam_exists(fpv.cam)) { camera_unavailable(); return; }
    if (!fpv_rendering(fpv.cam)) {
        if (fpv.state == CAMERA_STARTING && now - fpv.since < 450U) return;
        if (fpv.state == CAMERA_STARTING && !fpv.alternate && fpv_game_camera()) {
            fpv_cam_release(fpv.cam);
            fpv.cam = -1;
            fpv.alternate = 1;
            fpv.state = CAMERA_SETTLE;
            fpv.since = now;
        } else camera_unavailable();
        return;
    }
    if (fpv.body) {
        RecorderFrame frame;
        int group = pad.group_next ? 1 : pad.group_previous ? -1 : 0;
        int direction = pad.next ? 1 : pad.previous ? -1 : 0;
        float zoom = ((int)pad.r2 - (int)pad.l2) / 255.f;
        VehicleLook look = {axis(pad.rx), axis(pad.ry), peo_fabsf(zoom) > .07f ? zoom : 0.f,
                            (elapsed > 66U ? 66U : elapsed)*.001f};
        if (!recorder_view(ctx, now, group, direction, look, &frame)) return;
        if (frame.fov != fpv.lens_fov) {
            fpv.lens_fov = frame.fov;
            fpv_cam_fov(fpv.cam, frame.fov);
        }
        if (fpv.overlay.feed == PEO_HUD_FEED_BODY) {
            BodycamView *v = &frame.wearer;
            bodycam_mount_apply(fpv.cam, v);
            mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, v->slot, v->index, v->count,
                                    v->elapsed_s, v->in_vehicle, bodycam_info(ctx, &frame));
        } else {
            VehicleView *v = &frame.vehicle;
            bodycam_mount_clear(fpv.cam);
            fpv_cam_pose(fpv.cam, v->pos, v->rotation);
            mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_ACTIVE, v->slot, v->index, v->count,
                                    v->elapsed_s, 1, bodycam_info(ctx, &frame));
        }
        if (fpv.state == CAMERA_STARTING) {
            fpv.state = CAMERA_ACTIVE;
            peo_hud_show_text(peo_language_chinese() ? "↑↓ 切类型   L1 / R1 或 ←→ 切频道   ○ 退出"
                                                    : "Up/Down Type   L1/R1 Channel   ○ Exit");
        }
        return;
    }
    if (fpv.state == CAMERA_STARTING) {
        fpv.state = CAMERA_ACTIVE;
        peo_logf("[FPV] flight cam=%d", fpv.cam);
        peo_hud_show_text(peo_language_chinese() ? "左摇杆平移   右摇杆视角   R2 上升   L2 下降   ○ 收回"
                                                : "Move L   Look R   Up R2   Down L2   ○ Recall");
    }
    if (!move_camera(&pad, (elapsed > 66U ? 66U : elapsed) * .001f, ctx->player_pos)) camera_unavailable();
}
