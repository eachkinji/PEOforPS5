/*
 * 原版双人逮捕动画场景实现（无 libc 依赖）
 * 使用 GTA VI 本体 gameplay@grapple@unarmed@arrest 系列剪辑，
 * 通过逐帧相对坐标与实体附着实现警员/玩家与嫌犯精准贴合上铐。
 */
#include "arrest_scene.h"
#include "crt_mini.h"

#define AS_MAX_SLOTS       4
#define AS_ANIM_HOLD_END   2U     /* 剪辑播完停在末帧等待下一段衔接 */
#define AS_DEG2RAD         0.0174532925f
#define AS_RAD2DEG         57.2957795f
#define AS_LOAD_TIMEOUT_MS 1800U
#define AS_CLIP_LOSS_MS    650U
#define AS_CUFF_AT_SEC     3.0f
#define AS_GROUND_CUFF_SEC 3.2f
#define AS_GETUP_SEC       2.933f

typedef struct AsAt {
    float x;
    float y;
    float yaw; /* 相对嫌犯朝向的逆时针角度 */
} AsAt;

typedef struct AsMove {
    const char *officer_clip;
    const char *suspect_clip;
    float       seconds;
    float       full;
    const AsAt *path;
    int         count;
} AsMove;

/* 站立四方向抓取轨迹（0.1 秒步长） */
static const AsAt k_back_path[] = {
    {-0.17f, -1.55f, 0.f}, {-0.16f, -1.52f, 0.f}, {-0.14f, -1.40f, 0.f}, {-0.14f, -1.08f, 0.f},
    {-0.14f, -0.68f, 0.f}, {-0.21f, -0.37f, -37.f}, {-0.27f, -0.33f, -68.f}, {-0.24f, -0.30f, -63.f},
    {-0.21f, -0.25f, -67.f}, {-0.16f, -0.18f, -84.f}, {-0.16f, -0.16f, -90.f}
};
static const AsAt k_front_path[] = {
    {0.17f, 1.60f, 173.f}, {0.15f, 1.47f, 173.f}, {0.08f, 1.23f, 173.f}, {-0.13f, 0.87f, 173.f},
    {-0.26f, 0.56f, 177.f}, {-0.31f, 0.36f, -160.f}, {-0.35f, 0.21f, -134.f}, {-0.38f, 0.11f, -116.f},
    {-0.40f, 0.05f, -108.f}, {-0.41f, 0.01f, -101.f}, {-0.40f, -0.02f, -88.f}, {-0.37f, -0.08f, -78.f},
    {-0.34f, -0.11f, -82.f}, {-0.29f, -0.15f, -88.f}, {-0.24f, -0.16f, -90.f}, {-0.20f, -0.16f, -90.f},
    {-0.16f, -0.16f, -90.f}
};
static const AsAt k_left_path[] = {
    {-1.42f, 0.12f, -96.f}, {-1.34f, 0.10f, -97.f}, {-1.25f, 0.05f, -98.f}, {-1.04f, -0.02f, -100.f},
    {-0.75f, -0.10f, -101.f}, {-0.41f, -0.17f, -99.f}, {-0.31f, -0.04f, -99.f}, {-0.30f, 0.09f, -96.f},
    {-0.30f, 0.05f, -91.f}, {-0.28f, -0.05f, -83.f}, {-0.27f, -0.09f, -80.f}, {-0.26f, -0.12f, -82.f},
    {-0.22f, -0.16f, -87.f}, {-0.17f, -0.16f, -90.f}, {-0.16f, -0.16f, -90.f}, {-0.16f, -0.16f, -90.f},
    {-0.16f, -0.16f, -90.f}
};
static const AsAt k_right_path[] = {
    {1.70f, -0.20f, 90.f}, {1.61f, -0.20f, 90.f}, {1.44f, -0.23f, 90.f}, {1.13f, -0.25f, 89.f},
    {0.78f, -0.43f, 78.f}, {0.30f, -0.55f, 54.f}, {-0.07f, -0.43f, 25.f}, {-0.28f, -0.46f, -33.f},
    {-0.44f, -0.11f, -108.f}, {-0.39f, 0.13f, -147.f}, {-0.33f, 0.18f, -130.f}, {-0.35f, 0.04f, -99.f},
    {-0.29f, -0.07f, -90.f}, {-0.20f, -0.14f, -90.f}, {-0.16f, -0.16f, -90.f}
};

/* 站立背手扭臂上铐轨迹（6.033 秒，3.0 秒双腕合拢上铐） */
static const AsAt k_cuff_path[] = {
    {-0.17f, -0.16f, -91.f}, {-0.15f, -0.20f, -74.f}, {-0.11f, -0.24f, -55.f}, {-0.10f, -0.25f, -37.f},
    {-0.09f, -0.30f, -22.f}, {-0.04f, -0.32f, -14.f}, {-0.04f, -0.29f, -15.f}, {-0.05f, -0.29f, -22.f},
    {-0.09f, -0.28f, -33.f}, {-0.07f, -0.28f, -32.f}, {-0.05f, -0.27f, -19.f}, {-0.06f, -0.32f, -13.f},
    {-0.12f, -0.35f, -10.f}, {-0.23f, -0.30f, -17.f}, {-0.27f, -0.28f, -23.f}, {-0.18f, -0.29f, -17.f},
    {-0.17f, -0.30f, -17.f}, {-0.22f, -0.32f, -24.f}, {-0.24f, -0.33f, -30.f}, {-0.29f, -0.33f, -31.f},
    {-0.32f, -0.32f, -31.f}, {-0.34f, -0.29f, -29.f}, {-0.30f, -0.28f, -21.f}, {-0.28f, -0.31f, -12.f},
    {-0.29f, -0.30f, -12.f}, {-0.33f, -0.27f, -19.f}, {-0.35f, -0.28f, -27.f}, {-0.37f, -0.30f, -33.f},
    {-0.37f, -0.36f, -33.f}, {-0.28f, -0.48f, -21.f}, {-0.13f, -0.55f, -3.f}, {-0.04f, -0.55f, 9.f},
    {-0.04f, -0.53f, 12.f}, {-0.09f, -0.48f, 6.f}, {-0.12f, -0.40f, -4.f}, {-0.13f, -0.34f, -20.f},
    {-0.20f, -0.27f, -44.f}, {-0.25f, -0.24f, -64.f}, {-0.23f, -0.28f, -68.f}, {-0.16f, -0.30f, -63.f},
    {-0.06f, -0.31f, -58.f}, {0.04f, -0.32f, -49.f}, {0.08f, -0.35f, -50.f}, {0.04f, -0.38f, -58.f},
    {-0.02f, -0.39f, -62.f}, {-0.03f, -0.38f, -57.f}, {-0.05f, -0.37f, -50.f}, {-0.04f, -0.37f, -35.f},
    {0.02f, -0.38f, -18.f}, {0.12f, -0.37f, 1.f}, {0.16f, -0.33f, 13.f}, {0.13f, -0.37f, 13.f},
    {0.09f, -0.40f, 10.f}, {0.07f, -0.40f, 7.f}, {0.05f, -0.39f, 4.f}, {0.03f, -0.37f, 2.f},
    {0.05f, -0.36f, 0.f}, {0.09f, -0.35f, 0.f}, {0.15f, -0.35f, 0.f}, {0.17f, -0.34f, 0.f},
    {0.17f, -0.33f, 0.f}, {0.17f, -0.34f, 0.f}
};

/* 倒地跪压与俯卧上铐轨迹（1.4 秒跪压 + 7.2 秒地上上铐，3.2 秒戴铐） */
static const AsAt k_kneel_path[] = {
    {0.16f, -1.48f, 0.f}, {0.17f, -1.46f, 0.f}, {0.21f, -1.44f, 0.f}, {0.25f, -1.32f, 0.f},
    {0.33f, -1.07f, 0.f}, {0.40f, -0.80f, 0.f}, {0.41f, -0.53f, 0.f}, {0.39f, -0.30f, 2.f},
    {0.40f, -0.13f, 9.f}, {0.43f, -0.06f, 19.f}, {0.46f, -0.04f, 30.f}, {0.49f, -0.06f, 39.f},
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}
};
static const AsAt k_ground_path[] = {
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f},
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f},
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f},
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f},
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f},
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f},
    {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.50f, -0.07f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f}, {0.49f, -0.06f, 42.f},
    {0.49f, -0.06f, 42.f}, {0.50f, -0.07f, 42.f}, {0.52f, -0.08f, 39.f}, {0.56f, -0.10f, 36.f},
    {0.61f, -0.13f, 33.f}, {0.66f, -0.16f, 30.f}, {0.73f, -0.20f, 27.f}, {0.80f, -0.23f, 26.f},
    {0.87f, -0.27f, 25.f}, {0.95f, -0.31f, 25.f}, {1.01f, -0.35f, 28.f}, {1.08f, -0.38f, 31.f},
    {1.13f, -0.41f, 34.f}, {1.17f, -0.43f, 36.f}, {1.21f, -0.44f, 37.f}, {1.22f, -0.45f, 38.f},
    {1.22f, -0.45f, 38.f}
};

#define AS_ARR(p) p, (int)(sizeof(p) / sizeof(p[0]))
static const AsMove k_grabs[4] = {
    {"enter_back_att",  "enter_back_vic",  0.967f, 0.967f, AS_ARR(k_back_path)},
    {"enter_front_att", "enter_front_vic", 1.600f, 1.600f, AS_ARR(k_front_path)},
    {"enter_left_att",  "enter_left_vic",  1.600f, 1.600f, AS_ARR(k_left_path)},
    {"enter_right_att", "enter_right_vic", 1.367f, 1.367f, AS_ARR(k_right_path)},
};
static const AsMove k_cuff_move   = {"stand_arrest_v1_att", "stand_arrest_v1_vic", 6.033f, 6.033f, AS_ARR(k_cuff_path)};
static const AsMove k_kneel_move  = {"enter_crouch_back_att", "enter_crouch_back_vic", 1.400f, 3.233f, AS_ARR(k_kneel_path)};
static const AsMove k_ground_move = {"prone_arrest_v1_att", "prone_arrest_v1_vic", 7.200f, 12.233f, AS_ARR(k_ground_path)};

enum AsStage {
    AS_STAGE_LOAD = 0,
    AS_STAGE_GRAB = 1,
    AS_STAGE_CUFF = 2,
    AS_STAGE_KNEEL = 3,
    AS_STAGE_GROUND = 4,
    AS_STAGE_GETUP = 5,
    AS_STAGE_OVER = 6
};

typedef struct ArrestScene {
    uint8_t          active;
    uint8_t          is_player;
    uint8_t          prone;
    uint8_t          stage;
    uint8_t          result;
    uint8_t          held;
    uint8_t          stiff_off;
    uint8_t          stiff_sus;
    uint8_t          cuffs_applied;
    uint8_t          wake_sent;
    PeoEntityRef     officer;
    PeoEntityRef     suspect;
    const AsMove    *move;
    uint32_t         off_dict, off_clip;
    uint32_t         sus_dict, sus_clip;
    uint32_t         started_ms, stage_ms, lost_ms, over_ms;
    float            t, full;
    AsAt             from, base;
    float            from_z;
} ArrestScene;

static ArrestScene g_scenes[AS_MAX_SLOTS];
static uint32_t    g_last_tick_ms;
static uint32_t    g_dict_grab, g_dict_cuff, g_dict_kneel, g_dict_ground, g_dict_getup;
static uint8_t     g_hashes_ready;
static uint8_t     g_dicts_requested;

static void ensure_hashes(void) {
    if (g_hashes_ready) return;
    g_dict_grab   = peo_joaat("gameplay@grapple@unarmed@arrest@noncombat");
    g_dict_cuff   = peo_joaat("gameplay@grapple@unarmed@arrest@combat");
    g_dict_kneel  = peo_joaat("gameplay@grapple@unarmed@arrest_pt2@noncombat");
    g_dict_ground = peo_joaat("gameplay@grapple@unarmed@arrest_pt2@combat");
    g_dict_getup  = peo_joaat("gameplay@ai_getup@_legacy@cuffed@base");
    g_hashes_ready = 1;
}

static float as_clamp(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static float as_turn(float deg) {
    while (deg > 180.f) deg -= 360.f;
    while (deg < -180.f) deg += 360.f;
    return deg;
}

static float as_ease(float s) {
    s = as_clamp(s, 0.f, 1.f);
    return s * s * (3.f - 2.f * s);
}

static float as_hypot(float x, float y) {
    return peo_sqrtf(x * x + y * y);
}

/* 无 libc 依赖的近似 atan2（误差小于 0.004 弧度，用于轨迹平滑绕行插值） */
static float as_atan2(float y, float x) {
    const float pi = 3.14159265f;
    const float half_pi = 1.57079632f;
    float ax = peo_fabsf(x), ay = peo_fabsf(y);
    if (ax < 1e-6f && ay < 1e-6f) return 0.f;
    float a = ax > ay ? ay / ax : ax / ay;
    float s = a * a;
    float r = ((-0.04649647f * s + 0.15931422f) * s - 0.32762276f) * s * a + a;
    if (ay > ax) r = half_pi - r;
    if (x < 0.f) r = pi - r;
    if (y < 0.f) r = -r;
    return r;
}

static AsAt as_along_raw(const AsMove *m, float t) {
    int last = m->count - 1;
    if (t >= m->seconds || last <= 0) return m->path[last];
    float at = t < 0.f ? 0.f : t * 10.f;
    int i = (int)at;
    if (i >= last) i = last - 1;
    float span = (i == last - 1) ? (m->seconds * 10.f - (float)i) : 1.f;
    if (span < 0.01f) span = 0.01f;
    float k = as_clamp((at - (float)i) / span, 0.f, 1.f);
    AsAt a = m->path[i], b = m->path[i + 1];
    AsAt out = {
        a.x + (b.x - a.x) * k,
        a.y + (b.y - a.y) * k,
        as_turn(a.yaw + as_turn(b.yaw - a.yaw) * k)
    };
    return out;
}

static AsAt as_along_blend(const AsMove *m, float t, AsAt from, AsAt base, float place_k, float face_k) {
    AsAt r = as_along_raw(m, t);
    float over = 1.f - as_ease(place_k);
    float is_r = as_hypot(r.x, r.y);
    float was_r = as_hypot(from.x, from.y);
    float base_r = as_hypot(base.x, base.y);
    float min_r = is_r < was_r ? is_r : was_r;
    if (min_r > 0.35f) min_r = 0.35f;
    float off = is_r + (was_r - base_r) * over;
    if (off < min_r) off = min_r;
    float ang_r = as_atan2(r.y, r.x) * AS_RAD2DEG;
    float ang_f = as_atan2(from.y, from.x) * AS_RAD2DEG;
    float ang_b = as_atan2(base.y, base.x) * AS_RAD2DEG;
    float way_rad = (ang_r + as_turn(ang_f - ang_b) * over) * AS_DEG2RAD;
    float sn, cs;
    peo_sincosf_rad(way_rad, &sn, &cs);
    r.x = off * cs;
    r.y = off * sn;
    r.yaw = as_turn(r.yaw + as_turn(from.yaw - base.yaw) * (1.f - as_ease(face_k)));
    return r;
}

static AsAt as_seen_from(PeoEntityRef suspect, PeoEntityRef officer) {
    PeoVec3 o = peo_ent_coords(suspect);
    PeoVec3 p = peo_ent_coords(officer);
    float sh = peo_ent_heading(suspect);
    float oh = peo_ent_heading(officer);
    float sn, cs;
    peo_sincosf_rad(sh, &sn, &cs);
    float dx = p.x - o.x, dy = p.y - o.y;
    AsAt out = {
        dx * cs + dy * sn,
        -dx * sn + dy * cs,
        as_turn((oh - sh) * AS_RAD2DEG)
    };
    return out;
}

static int as_pick_grab(AsAt from) {
    int best = 0;
    float best_fit = -2.f;
    float d = as_hypot(from.x, from.y);
    if (d < 0.01f) d = 0.01f;
    for (int i = 0; i < 4; ++i) {
        AsAt a = k_grabs[i].path[0];
        float ad = as_hypot(a.x, a.y);
        if (ad < 0.01f) ad = 0.01f;
        float fit = (a.x * from.x + a.y * from.y) / (d * ad);
        if (fit > best_fit) {
            best_fit = fit;
            best = i;
        }
    }
    return best;
}

static void as_stiffen(ArrestScene *s, int officer, int on) {
    uint8_t *flag = officer ? &s->stiff_off : &s->stiff_sus;
    if (*flag == (uint8_t)!!on) return;
    *flag = (uint8_t)!!on;
    PeoEntityRef ref = officer ? s->officer : s->suspect;
    if (peo_ref_valid(ref) && peo_ent_exists(ref))
        peo_ped_set_can_ragdoll(ref, on ? 0 : 1);
}

static void as_stop_clip(ArrestScene *s, int officer) {
    uint32_t *dict = officer ? &s->off_dict : &s->sus_dict;
    uint32_t *clip = officer ? &s->off_clip : &s->sus_clip;
    PeoEntityRef ref = officer ? s->officer : s->suspect;
    if (*dict && *clip && peo_ref_valid(ref) && peo_ent_exists(ref))
        peo_anim_stop(ref, *dict, *clip);
    *dict = *clip = 0U;
}

static void as_play_clip(ArrestScene *s, int officer, uint32_t dict, uint32_t clip,
                         float blend_in, float from_phase) {
    PeoEntityRef ref = officer ? s->officer : s->suspect;
    peo_anim_play(ref, dict, clip, from_phase, 1.f, blend_in, 0.3f, AS_ANIM_HOLD_END, 0);
    if (officer) { s->off_dict = dict; s->off_clip = clip; }
    else         { s->sus_dict = dict; s->sus_clip = clip; }
}

static void as_release_officer(ArrestScene *s) {
    as_stop_clip(s, 1);
    if (s->held && peo_ref_valid(s->officer) && peo_ent_exists(s->officer))
        peo_ent_detach(s->officer);
    s->held = 0;
    as_stiffen(s, 1, 0);
}

static void as_release_all(ArrestScene *s) {
    as_release_officer(s);
    as_stop_clip(s, 0);
    as_stiffen(s, 0, 0);
}

static void as_place(ArrestScene *s) {
    AsAt at;
    float high = 0.f;
    if (s->stage == AS_STAGE_GRAB) {
        high = 1.f - as_ease(s->t / (0.65f * s->move->seconds));
        at = as_along_blend(s->move, s->t, s->from, s->base,
                            s->t / (0.75f * s->move->seconds),
                            s->t / (0.40f * s->move->seconds));
    } else if (s->stage == AS_STAGE_KNEEL) {
        high = 1.f - as_ease(s->t / 0.8f);
        at = as_along_blend(s->move, s->t, s->from, s->base, s->t / 1.0f, s->t / 0.8f);
    } else {
        at = as_along_raw(s->move, s->t);
    }
    s->held = 1;
    peo_ent_set_no_collision(s->officer, s->suspect, 1);
    PeoVec3 off = { at.x, at.y, s->from_z * high };
    PeoVec3 rot = { 0.f, 0.f, at.yaw * AS_DEG2RAD };
    peo_ent_attach_to_entity(s->officer, s->suspect, -1, off, rot);
}

static void as_finish(ArrestScene *s, uint32_t now_ms, ArrestSceneState res, const char *why) {
    as_release_all(s);
    if (res == ARREST_SCENE_DONE && !s->cuffs_applied &&
        peo_ref_valid(s->suspect) && peo_ent_exists(s->suspect) && !peo_ent_is_dead(s->suspect)) {
        if (peo_ped_set_handcuffs(s->suspect, 1)) s->cuffs_applied = 1;
    }
    s->stage = AS_STAGE_OVER;
    s->result = (uint8_t)res;
    s->over_ms = now_ms;
    peo_logf("[ArrestScene] 动作结束 player=%u prone=%u res=%u cuffs=%u why=%s",
             (unsigned)s->is_player, (unsigned)s->prone, (unsigned)res,
             (unsigned)s->cuffs_applied, why ? why : "done");
}

static int as_dicts_ready(int prone) {
    ensure_hashes();
    g_dicts_requested = 1;
    if (prone) {
        int a = peo_anim_dict_ready(g_dict_kneel);
        int b = peo_anim_dict_ready(g_dict_ground);
        int c = peo_anim_dict_ready(g_dict_getup);
        return a && b && c;
    }
    int a = peo_anim_dict_ready(g_dict_grab);
    int b = peo_anim_dict_ready(g_dict_cuff);
    return a && b;
}

static void as_begin_action(ArrestScene *s, uint32_t now_ms) {
    PeoVec3 o = peo_ent_coords(s->officer);
    PeoVec3 p = peo_ent_coords(s->suspect);
    s->from = as_seen_from(s->suspect, s->officer);
    s->from_z = as_clamp(o.z - p.z, -0.6f, 0.6f);
    if (peo_ped_is_armed(s->officer, 7)) peo_ped_holster(s->officer);
    if (!s->is_player) peo_task_clear(s->officer);
    peo_task_clear(s->suspect);
    as_stiffen(s, 1, 1);
    as_stiffen(s, 0, 1);
    s->t = 0.f;
    s->lost_ms = 0U;
    s->stage_ms = now_ms;
    if (s->prone) {
        s->move = &k_kneel_move;
        s->base = k_kneel_move.path[0];
        s->full = k_kneel_move.full;
        s->stage = AS_STAGE_KNEEL;
        as_play_clip(s, 1, g_dict_kneel, peo_joaat(k_kneel_move.officer_clip), 0.25f, 0.f);
    } else {
        int dir = as_pick_grab(s->from);
        s->move = &k_grabs[dir];
        s->base = s->move->path[0];
        s->full = s->move->full;
        s->stage = AS_STAGE_GRAB;
        as_play_clip(s, 0, g_dict_grab, peo_joaat(s->move->suspect_clip), 0.2f, 0.f);
        as_play_clip(s, 1, g_dict_grab, peo_joaat(s->move->officer_clip), 0.2f, 0.f);
    }
    as_place(s);
    peo_logf("[ArrestScene] 开始双人逮捕 player=%u prone=%u", (unsigned)s->is_player, (unsigned)s->prone);
}

static int as_advance(ArrestScene *s, int officer_leads, int both, float until, uint32_t now_ms, float dt) {
    s->t += dt;
    PeoEntityRef lead = officer_leads ? s->officer : s->suspect;
    uint32_t ldict = officer_leads ? s->off_dict : s->sus_dict;
    uint32_t lclip = officer_leads ? s->off_clip : s->sus_clip;
    float phase = peo_anim_current_time(lead, ldict, lclip);
    if (phase > 0.f && phase <= 1.f) {
        float at = phase * s->full;
        if (peo_fabsf(at - s->t) < 0.6f) s->t = at;
    }
    int ok = peo_anim_is_playing(lead, ldict, lclip);
    if (ok && both) {
        PeoEntityRef other = officer_leads ? s->suspect : s->officer;
        uint32_t odict = officer_leads ? s->sus_dict : s->off_dict;
        uint32_t oclip = officer_leads ? s->sus_clip : s->off_clip;
        ok = peo_anim_is_playing(other, odict, oclip);
    }
    if (ok) {
        s->lost_ms = 0U;
    } else if (!s->lost_ms) {
        s->lost_ms = now_ms;
    } else if (now_ms - s->lost_ms >= AS_CLIP_LOSS_MS && s->t < until - 0.1f) {
        return 0;
    }
    return 1;
}

static const char *as_check_actors(const ArrestScene *s) {
    if (!peo_ref_valid(s->suspect) || !peo_ent_exists(s->suspect)) return "suspect_gone";
    if (peo_ent_is_dead(s->suspect) || peo_ped_is_fatally_injured(s->suspect)) return "suspect_dead";
    if (peo_ped_is_in_any_vehicle(s->suspect)) return "suspect_vehicle";
    if (s->stage != AS_STAGE_GETUP) {
        if (!peo_ref_valid(s->officer) || !peo_ent_exists(s->officer)) return "officer_gone";
        if (peo_ent_is_dead(s->officer) || peo_ped_is_fatally_injured(s->officer)) return "officer_dead";
        if (peo_ped_is_in_any_vehicle(s->officer)) return "officer_vehicle";
        if (peo_ped_is_ragdoll(s->officer) && s->stage != AS_STAGE_LOAD) return "officer_ragdoll";
    }
    return NULL;
}

static void as_step_one(ArrestScene *s, uint32_t now_ms, float dt) {
    if (s->stage == AS_STAGE_OVER) {
        if (now_ms - s->over_ms >= 4000U) peo_memset(s, 0, sizeof(*s));
        return;
    }
    const char *bad = as_check_actors(s);
    if (bad) {
        as_finish(s, now_ms, s->cuffs_applied ? ARREST_SCENE_DONE : ARREST_SCENE_FALLBACK, bad);
        return;
    }
    if (s->stage == AS_STAGE_LOAD) {
        if (s->prone && peo_ped_was_knocked_out(s->suspect) && !s->wake_sent) {
            s->wake_sent = 1;
            peo_task_wake_knocked_out(s->suspect);
        }
        if (as_dicts_ready(s->prone)) {
            as_begin_action(s, now_ms);
            return;
        }
        if (now_ms - s->started_ms >= AS_LOAD_TIMEOUT_MS) {
            as_finish(s, now_ms, ARREST_SCENE_FALLBACK, "dict_timeout");
        }
        return;
    }
    if (s->stage == AS_STAGE_GETUP) {
        if (!as_advance(s, 0, 0, AS_GETUP_SEC, now_ms, dt)) {
            as_finish(s, now_ms, ARREST_SCENE_DONE, "getup_interrupted");
            return;
        }
        if (s->t >= AS_GETUP_SEC - 0.05f) as_finish(s, now_ms, ARREST_SCENE_DONE, "prone_done");
        return;
    }

    int kneeling = (s->stage == AS_STAGE_KNEEL);
    if (!as_advance(s, kneeling, !kneeling, s->move->seconds, now_ms, dt)) {
        as_finish(s, now_ms, s->cuffs_applied ? ARREST_SCENE_DONE : ARREST_SCENE_FALLBACK, "clip_stopped");
        return;
    }
    as_place(s);

    /* 在手腕背后合拢节点正式施加手铐 */
    if (!s->cuffs_applied &&
        ((s->stage == AS_STAGE_CUFF && s->t >= AS_CUFF_AT_SEC) ||
         (s->stage == AS_STAGE_GROUND && s->t >= AS_GROUND_CUFF_SEC))) {
        if (peo_ped_set_handcuffs(s->suspect, 1)) s->cuffs_applied = 1;
    }
    if (s->t < s->move->seconds - 0.03f) return;

    if (s->stage == AS_STAGE_GRAB) {
        s->stage = AS_STAGE_CUFF;
        s->move = &k_cuff_move;
        s->t = 0.f;
        s->full = k_cuff_move.full;
        s->lost_ms = 0U;
        s->stage_ms = now_ms;
        as_play_clip(s, 0, g_dict_cuff, peo_joaat(k_cuff_move.suspect_clip), 0.1f, 0.f);
        as_play_clip(s, 1, g_dict_cuff, peo_joaat(k_cuff_move.officer_clip), 0.1f, 0.f);
        as_place(s);
    } else if (s->stage == AS_STAGE_KNEEL) {
        s->stage = AS_STAGE_GROUND;
        s->move = &k_ground_move;
        s->t = 0.f;
        s->full = k_ground_move.full;
        s->from_z = 0.f;
        s->lost_ms = 0U;
        s->stage_ms = now_ms;
        as_play_clip(s, 0, g_dict_ground, peo_joaat(k_ground_move.suspect_clip), 0.25f, 0.f);
        as_play_clip(s, 1, g_dict_ground, peo_joaat(k_ground_move.officer_clip), 0.25f, 0.f);
        as_place(s);
    } else if (s->stage == AS_STAGE_GROUND) {
        if (!s->cuffs_applied && peo_ped_set_handcuffs(s->suspect, 1)) s->cuffs_applied = 1;
        as_release_officer(s);
        s->stage = AS_STAGE_GETUP;
        s->t = 0.f;
        s->full = AS_GETUP_SEC;
        s->lost_ms = 0U;
        s->stage_ms = now_ms;
        as_play_clip(s, 0, g_dict_getup, peo_joaat("front_to_default"), 0.35f, 0.f);
    } else {
        as_finish(s, now_ms, ARREST_SCENE_DONE, "stand_done");
    }
}

void arrest_scene_init(void) {
    peo_memset(g_scenes, 0, sizeof(g_scenes));
    g_last_tick_ms = 0U;
    g_dicts_requested = 0;
    ensure_hashes();
}

void arrest_scene_shutdown(void) {
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        if (g_scenes[i].active && g_scenes[i].stage != AS_STAGE_OVER)
            as_release_all(&g_scenes[i]);
    }
    peo_memset(g_scenes, 0, sizeof(g_scenes));
    if (g_dicts_requested && g_hashes_ready) {
        peo_anim_dict_remove(g_dict_grab);
        peo_anim_dict_remove(g_dict_cuff);
        peo_anim_dict_remove(g_dict_kneel);
        peo_anim_dict_remove(g_dict_ground);
        peo_anim_dict_remove(g_dict_getup);
        g_dicts_requested = 0;
    }
}

void arrest_scene_tick(uint32_t now_ms) {
    float dt = 0.033f;
    if (g_last_tick_ms && now_ms >= g_last_tick_ms) {
        uint32_t diff = now_ms - g_last_tick_ms;
        dt = diff > 100U ? 0.1f : (float)diff * 0.001f;
    }
    g_last_tick_ms = now_ms;
    int any_active = 0;
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        if (!g_scenes[i].active) continue;
        as_step_one(&g_scenes[i], now_ms, dt);
        if (g_scenes[i].active) any_active = 1;
    }
    if (!any_active && g_dicts_requested && g_hashes_ready) {
        peo_anim_dict_remove(g_dict_grab);
        peo_anim_dict_remove(g_dict_cuff);
        peo_anim_dict_remove(g_dict_kneel);
        peo_anim_dict_remove(g_dict_ground);
        peo_anim_dict_remove(g_dict_getup);
        g_dicts_requested = 0;
    }
}

int arrest_scene_start(PeoEntityRef officer, PeoEntityRef suspect,
                       int is_player, int prone, uint32_t now_ms) {
    if (!peo_ref_valid(officer) || !peo_ref_valid(suspect) || peo_ref_equal(officer, suspect)) return 0;
    if (arrest_scene_busy(officer) || arrest_scene_busy(suspect)) return 0;
    if (!peo_ent_exists(officer) || !peo_ent_exists(suspect) ||
        peo_ent_is_dead(officer) || peo_ent_is_dead(suspect) ||
        peo_ped_is_in_any_vehicle(officer) || peo_ped_is_in_any_vehicle(suspect)) return 0;
    PeoVec3 op = peo_ent_coords(officer), sp = peo_ent_coords(suspect);
    if (peo_fabsf(op.z - sp.z) > 0.9f || peo_dist_sq(op, sp) > 9.0f) return 0;

    ArrestScene *slot = NULL;
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        if (!g_scenes[i].active || (g_scenes[i].stage == AS_STAGE_OVER &&
            peo_ref_equal(g_scenes[i].suspect, suspect))) {
            slot = &g_scenes[i];
            break;
        }
    }
    if (!slot) {
        for (int i = 0; i < AS_MAX_SLOTS; ++i) {
            if (g_scenes[i].stage == AS_STAGE_OVER) { slot = &g_scenes[i]; break; }
        }
    }
    if (!slot) return 0;
    peo_memset(slot, 0, sizeof(*slot));
    slot->active = 1;
    slot->is_player = (uint8_t)!!is_player;
    slot->prone = (uint8_t)!!prone;
    slot->stage = AS_STAGE_LOAD;
    slot->result = ARREST_SCENE_ACTIVE;
    slot->officer = officer;
    slot->suspect = suspect;
    slot->started_ms = slot->stage_ms = now_ms;
    if (as_dicts_ready(slot->prone)) as_begin_action(slot, now_ms);
    return 1;
}

ArrestSceneState arrest_scene_state(PeoEntityRef suspect) {
    if (!peo_ref_valid(suspect)) return ARREST_SCENE_NONE;
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        if (g_scenes[i].active && peo_ref_equal(g_scenes[i].suspect, suspect))
            return (ArrestSceneState)g_scenes[i].result;
    }
    return ARREST_SCENE_NONE;
}

int arrest_scene_cuffs_applied(PeoEntityRef suspect) {
    if (!peo_ref_valid(suspect)) return 0;
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        if (g_scenes[i].active && peo_ref_equal(g_scenes[i].suspect, suspect))
            return (int)g_scenes[i].cuffs_applied;
    }
    return 0;
}

int arrest_scene_busy(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return 0;
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        const ArrestScene *s = &g_scenes[i];
        if (!s->active || s->stage == AS_STAGE_OVER) continue;
        if (peo_ref_equal(s->suspect, ped)) return 1;
        if (peo_ref_equal(s->officer, ped) && s->stage != AS_STAGE_GETUP) return 1;
    }
    return 0;
}

void arrest_scene_cancel(PeoEntityRef ped) {
    if (!peo_ref_valid(ped)) return;
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        ArrestScene *s = &g_scenes[i];
        if (!s->active || s->stage == AS_STAGE_OVER) continue;
        if (peo_ref_equal(s->suspect, ped) || peo_ref_equal(s->officer, ped)) {
            as_release_all(s);
            peo_memset(s, 0, sizeof(*s));
        }
    }
}

void arrest_scene_consume(PeoEntityRef suspect) {
    if (!peo_ref_valid(suspect)) return;
    for (int i = 0; i < AS_MAX_SLOTS; ++i) {
        if (g_scenes[i].active && g_scenes[i].stage == AS_STAGE_OVER &&
            peo_ref_equal(g_scenes[i].suspect, suspect)) {
            peo_memset(&g_scenes[i], 0, sizeof(g_scenes[i]));
        }
    }
}
