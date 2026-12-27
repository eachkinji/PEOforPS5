/* In-world police vehicle feeds. Read poses only. The shared controller owns
 * the camera, input, player and HUD lifecycle. Never move streaming focus. */
#include "vehicle_cam.h"
#include "fpv_camera.h"

typedef struct Recorder {
    PeoCameraVehicle id;
    uint32_t since, crew_ms;
    uint64_t officer_model;
    int glass, driver, passenger, sensor;
    float yaw, pitch, zoom;
    VehicleView last;
} Recorder;

static struct {
    PeoCameraVehicle found[PEO_CAMERA_VEHICLES];
    Recorder channel[2];
    uint32_t refreshed;
    int count, valid;
} fleet;

void vehicle_cam_reset(void) {
    peo_memset(&fleet, 0, sizeof(fleet));
}

static float clampf_cam(float f, float lo, float hi) {
    return f < lo ? lo : f > hi ? hi : f;
}

static int same_vehicle(PeoCameraVehicle a, PeoCameraVehicle b) {
    return a.slot && a.slot == b.slot && a.model == b.model && a.air == b.air &&
           peo_ref_equal(a.ref, b.ref);
}

/* One shared snapshot even if a single up/down press skips a missing class. */
static void discover(PeoVec3 center, uint32_t now, int force) {
    uint32_t age = now - fleet.refreshed;
    if (fleet.valid && age < (force ? 150U : 1000U)) return;
    int n = peo_camera_vehicles(center, fleet.found, PEO_CAMERA_VEHICLES);
    fleet.count = n >= 0 && n <= PEO_CAMERA_VEHICLES ? n : 0;
    fleet.refreshed = now;
    fleet.valid = 1;
}

static int joint(PeoEntityRef ref, const char *name) {
    uint64_t args[] = {ref.lo, ref.hi, peo_joaat(name)};
    int i = peo_nat_i32(NAT_ENTITY_GET_ENTITY_BONE_INDEX_BY_NAME, args, 3);
    return i > 0 && i < 4096 ? i : -1;
}

static int bone(PeoEntityRef ref, int i, PeoVec3 center, float range, PeoVec3 *out) {
    if (i < 0) return 0;
    uint64_t args[] = {ref.lo, ref.hi, (uint32_t)i};
    *out = peo_nat_vec3(NAT_ENTITY_GET_WORLD_POSITION_OF_ENTITY_BONE, args, 3);
    float d2 = peo_dist_sq(center, *out);
    return d2 > .01f && d2 < range * range;
}

/* Use the game's local-to-world transform so cabin offsets also follow
 * slopes and bank. Discard invalid transforms, including a zero return. */
static int offset(PeoEntityRef ref, PeoVec3 center, PeoVec3 anchor, PeoVec3 local, PeoVec3 *out) {
    uint64_t args[] = {ref.lo, ref.hi, peo_pack_xy(local.x, local.y), peo_pack_z(local.z)};
    PeoVec3 point = peo_nat_vec3(NAT_ENTITY_GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS, args, 4);
    float d2 = peo_dist_sq(center, point);
    float want = peo_dist_sq(local, (PeoVec3){0});
    if (!(d2 >= want * .60f && d2 <= want * 1.45f)) return 0;
    *out = (PeoVec3){anchor.x + (point.x-center.x), anchor.y + (point.y-center.y),
                     anchor.z + (point.z-center.z)};
    return 1;
}

static uint64_t crew_model(PeoEntityRef v) {
    for (int seat = -1; seat <= 0; ++seat) {
        PeoEntityRef p = peo_veh_ped_in_seat(v, seat);
        if (!peo_ref_valid(p) || !peo_ent_exists(p) || !peo_ped_is_cop_fast(NULL, p)) continue;
        uint64_t model = peo_ent_model(p);
        if (model && peo_ref_equal(p, peo_veh_ped_in_seat(v, seat))) return model;
    }
    return 0;
}

static int dash(Recorder *r, PeoVec3 center, PeoVec3 rot, VehicleView *v) {
    PeoEntityRef ref = r->id.ref;
    PeoVec3 a, b;
    /* Mount just behind the glass, with the mirror and headliner above.
     * No front glass joint on some armored cars. Use front seats instead. */
    if (bone(ref, r->glass, center, 3.5f, &a)) {
        if (!offset(ref, center, a, (PeoVec3){0,-.17f,.065f}, &v->pos)) return 0;
    } else if (bone(ref, r->driver, center, 2.8f, &a)) {
        float side = .36f;
        if (bone(ref, r->passenger, center, 2.8f, &b) && peo_dist_sq(a,b) < 4.f) {
            a = (PeoVec3){(a.x+b.x)*.5f, (a.y+b.y)*.5f, (a.z+b.z)*.5f};
            side = 0.f;
        }
        if (!offset(ref, center, a, (PeoVec3){side,.48f,.64f}, &v->pos)) return 0;
    } else if (!offset(ref, center, center, (PeoVec3){0,.47f,.61f}, &v->pos)) return 0;
    v->rotation = (PeoVec3){rot.x-.065f,rot.y,rot.z};
    v->fov = 88.f;
    float speed = peo_ent_speed(ref);
    v->speed_kmh = speed >= 0 && speed < 277.64f ? (unsigned)(speed * 3.6f + .5f) : UINT32_MAX;
    return 1;
}

/* atan in [0,pi/2], no libc in the resident build. */
static float elevation(float vertical, float horizontal) {
    int steep = vertical > horizontal;
    float den = steep ? vertical : horizontal;
    float x = den > .0001f ? (steep ? horizontal : vertical) / den : 0.f;
    float x2 = x*x;
    float a = x*(.995354f - x2*(.28869f - .07934f*x2));
    return steep ? 1.57079633f-a : a;
}

static int aerial(Recorder *r, PeoVec3 center, PeoVec3 rot, PeoVec3 focus, VehicleLook look,
                  VehicleView *v) {
    PeoEntityRef ref = r->id.ref;
    PeoVec3 a, desired;
    if (bone(ref, r->sensor, center, 5.f, &a) && a.z < center.z-.25f) {
        if (!offset(ref, center, a, (PeoVec3){0,.06f,-.18f}, &desired)) return 0;
    } else {
        /* Under the nose. The Buzzard's airframe is shorter. */
        int small = r->id.model == 0x964E35F77D2E6F77ULL;
        PeoVec3 local = small ? (PeoVec3){0,1.62f,-.84f} : (PeoVec3){0,2.17f,-1.13f};
        if (!offset(ref, center, center, local, &desired)) return 0;
    }
    /* Keep the lens above the ground on landing. Ignore the helicopter. */
    PeoVec3 hit;
    if (camera_probe_path(center, desired, ref, &hit) == 0) {
        float d = peo_dist(center,desired), h = peo_dist(center,hit);
        if (!(h > .12f && h <= d+.03f && h + peo_dist(hit,desired) <= d+.04f)) return 0;
        float t = (h-.1f)/d;
        desired = (PeoVec3){center.x+(desired.x-center.x)*t, center.y+(desired.y-center.y)*t,
                            center.z+(desired.z-center.z)*t};
    }
    v->pos = desired;
    /* Initially look towards the player. Pan in world space independently
     * of pilot turns. No repeated locking to the player. */
    if (!r->last.slot) {
        float dx = focus.x-v->pos.x, dy = focus.y-v->pos.y;
        float flat = peo_sqrtf(dx*dx + dy*dy);
        float a = elevation(peo_fabsf(dx),peo_fabsf(dy));
        if (dy < 0) a = 3.14159265f-a;
        r->yaw = flat < .1f ? rot.z : dx > 0 ? -a : a;
        float height = v->pos.z-focus.z;
        r->pitch = height > 0 ? -elevation(height,flat) : -.42f;
        r->zoom = 1.f;
    }
    r->zoom = clampf_cam(r->zoom + look.zoom * 2.5f * look.dt, 1.f, 6.f);
    float sensitivity = look.dt * 1.95f / r->zoom;
    r->yaw -= look.pan * sensitivity;
    if (r->yaw > 3.14159265f) r->yaw -= 6.2831853f;
    if (r->yaw < -3.14159265f) r->yaw += 6.2831853f;
    r->pitch = clampf_cam(r->pitch - look.tilt * sensitivity, -1.55f, -.055f);
    v->rotation = (PeoVec3){r->pitch,0,r->yaw};
    /* Vertical FOV = 2 atan(tan(34 degrees) / optical magnification). */
    v->fov = elevation(.6745085f,r->zoom)*114.59156f;
    v->zoom_x10 = (unsigned)(r->zoom*10.f+.5f);
    return 1;
}

static int read_view(Recorder *current, PeoCameraVehicle id, const PeoFrameCtx *ctx,
                     uint32_t now, VehicleLook look, VehicleView *v) {
    /* The continuing channel was verified just before the local sort. */
    int changed = !same_vehicle(current->id, id);
    if (changed && !peo_camera_vehicle_current(&id)) return 0;
    Recorder r = changed ? (Recorder){.id=id, .since=now} : *current;
    if (changed) {
        if (id.air) {
            r.sensor = joint(id.ref, "searchlight_base");
            if (r.sensor < 0) r.sensor = joint(id.ref, "searchlight");
        } else {
            r.glass = joint(id.ref, "windscreen");
            r.driver = joint(id.ref, "seat_dside_f");
            r.passenger = joint(id.ref, "seat_pside_f");
        }
    }
    if (changed || now-r.crew_ms >= 500U) {
        r.officer_model = crew_model(id.ref);
        r.crew_ms = now;
    }
    PeoVec3 center = peo_ent_coords(id.ref);
    uint64_t args[] = {id.ref.lo,id.ref.hi,2U};
    PeoVec3 rot = peo_nat_vec3(NAT_ENTITY_GET_ENTITY_ROTATION,args,3);
    *v = (VehicleView){.slot=id.slot, .officer_model=r.officer_model, .elapsed_s=(now-r.since)/1000U};
    int ok = __builtin_isfinite(peo_dist_sq(center,ctx->player_pos)) &&
             peo_fabsf(rot.x) <= 3.15f && peo_fabsf(rot.y) <= 3.15f && peo_fabsf(rot.z) <= 6.29f &&
             (id.air ? aerial(&r,center,rot,ctx->player_pos,look,v) : dash(&r,center,rot,v));
    if (!peo_camera_vehicle_current(&id)) return 0;
    if (!ok) {
        if (changed || !current->last.slot) return 0;
        *v = current->last;
        return 1;
    }
    if (changed) peo_logf("[Recorder] %s slot=0x%X glass=%d seat=%d sensor=%d",
                          id.air ? "air" : "dash",id.slot,r.glass,r.driver,r.sensor);
    r.last = *v;
    *current = r;
    return 1;
}

int vehicle_cam_view(const PeoFrameCtx *ctx, uint32_t now, int air, int step, int entering,
                     VehicleLook look, VehicleView *out) {
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !out || (unsigned)air > 1U) return 0;
    Recorder *r = &fleet.channel[air];
    discover(ctx->player_pos, now, entering || step);
    int held = r->id.slot && peo_camera_vehicle_current(&r->id);
    if (!held && r->id.slot) {
        *r = (Recorder){0};
        discover(ctx->player_pos, now, 1);
    }
    /* Preserve a live selected vehicle across scan range and pool changes.
     * Sort by the full slot so two crossing patrols don't exchange buttons. */
    PeoCameraVehicle list[PEO_CAMERA_VEHICLES+1];
    int n = 0, at = -1, extra = held;
    for (int i=0; i<fleet.count; ++i) {
        PeoCameraVehicle id = fleet.found[i];
        if (id.air != air || !id.slot || !peo_ref_valid(id.ref)) continue;
        if (held && id.slot == r->id.slot) {
            if (same_vehicle(id,r->id)) extra = 0;
            continue;
        }
        int j=0;
        while (j<n && list[j].slot<id.slot) ++j;
        if (j<n && list[j].slot==id.slot) continue;
        for (int k=n++; k>j; --k) list[k]=list[k-1];
        list[j]=id;
    }
    if (held) {
        at=0;
        while (at<n && list[at].slot<r->id.slot) ++at;
        for (int k=n++; k>at; --k) list[k]=list[k-1];
        list[at]=r->id;
    }
    int cycle = step && held;
    int dir = step < 0 ? -1 : 1;
    int i = cycle ? (at+dir+n)%n : at;
    while (n) {
        if (i < 0) {
            float best = 0;
            for (int j=0; j<n; ++j) {
                if (!peo_camera_vehicle_current(&list[j])) continue;
                float d = peo_dist_sq(ctx->player_pos, peo_ent_coords(list[j].ref));
                if (__builtin_isfinite(d) && (i<0 || d<best)) {best=d; i=j;}
            }
            if (i<0) break;
        }
        uint32_t old = r->id.slot;
        if (read_view(r,list[i],ctx,now,look,out)) {
            int drop = extra && old != out->slot;
            out->index = (unsigned)(i+1-(drop && old < out->slot));
            out->count = (unsigned)(n-drop);
            return 1;
        }
        if (old == list[i].slot) extra = 0;
        for (int j=i+1; j<n; ++j) list[j-1]=list[j];
        --n;
        i = cycle && n ? (i-(dir<0)+n)%n : -1;
    }
    *r = (Recorder){0};
    return 0;
}
