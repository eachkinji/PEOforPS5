/* 独立测试 arrest_scene.c：验证双人站立逮捕、倒地跪压上铐、超时回退与中断防粘死。 */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "arrest_scene.h"

uint64_t peo_ctrl_page_va;
void *peo_memset(void *dst, int val, size_t n) { return memset(dst, val, n); }
float peo_fabsf(float x) { return fabsf(x); }
float peo_sqrtf(float x) { return sqrtf(x); }
void  peo_logf(const char *fmt, ...) { (void)fmt; }
uint32_t peo_joaat(const char *s) {
    uint32_t h = 0;
    while (*s) {
        unsigned char c = (unsigned char)*s++;
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
        h += c; h += (h << 10); h ^= (h >> 6);
    }
    h += (h << 3); h ^= (h >> 11); h += (h << 15);
    return h;
}

static const PeoEntityRef OFF = {1, 10};
static const PeoEntityRef SUS = {2, 20};

static struct {
    int dict_ready;
    int playing;
    int dead[3];
    int in_veh[3];
    int ragdoll[3];
    int knocked;
    int armed_off;
    int attached;
    int can_ragdoll[3];
    int cuffed;
    int cuffs_calls;
    int holster_calls;
    int wake_calls;
    int attach_calls;
    int detach_calls;
    int no_coll_calls;
    int play_calls;
    int stop_calls;
    int remove_dict_calls;
    PeoVec3 pos[3];
    float heading[3];
    PeoVec3 last_off, last_rot;
} w;

static int idx_of(PeoEntityRef r) { return r.lo == 1 ? 1 : r.lo == 2 ? 2 : 0; }
int peo_ent_exists(PeoEntityRef r) { return idx_of(r) != 0; }
int peo_ent_is_dead(PeoEntityRef r) { return w.dead[idx_of(r)]; }
int peo_ped_is_fatally_injured(PeoEntityRef r) { return w.dead[idx_of(r)]; }
int peo_ped_is_in_any_vehicle(PeoEntityRef r) { return w.in_veh[idx_of(r)]; }
int peo_ped_is_ragdoll(PeoEntityRef r) { return w.ragdoll[idx_of(r)]; }
int peo_ped_was_knocked_out(PeoEntityRef r) { return r.lo == 2 && w.knocked; }
int peo_ped_is_armed(PeoEntityRef r, int mask) { (void)mask; return r.lo == 1 && w.armed_off; }
PeoVec3 peo_ent_coords(PeoEntityRef r) { return w.pos[idx_of(r)]; }
float peo_ent_heading(PeoEntityRef r) { return w.heading[idx_of(r)]; }
void peo_ped_holster(PeoEntityRef r) { assert(r.lo == 1); w.armed_off = 0; ++w.holster_calls; }
void peo_task_clear(PeoEntityRef r) { (void)r; }
void peo_task_wake_knocked_out(PeoEntityRef r) { assert(r.lo == 2); w.knocked = 0; ++w.wake_calls; }
int peo_ped_set_handcuffs(PeoEntityRef r, int en) {
    assert(r.lo == 2 && en == 1);
    w.cuffed = 1;
    ++w.cuffs_calls;
    return 1;
}
int peo_anim_dict_ready(uint32_t d) { assert(d != 0); return w.dict_ready; }
void peo_anim_dict_remove(uint32_t d) { assert(d != 0); ++w.remove_dict_calls; }
int peo_anim_play(PeoEntityRef e, uint32_t d, uint32_t c, float f, float r, float bi, float bo, uint32_t fl, int u) {
    (void)e; (void)f; (void)r; (void)bi; (void)bo; (void)fl; (void)u;
    assert(d != 0 && c != 0);
    ++w.play_calls;
    return 1;
}
int peo_anim_is_playing(PeoEntityRef e, uint32_t d, uint32_t c) {
    (void)e; (void)d; (void)c;
    return w.playing;
}
float peo_anim_current_time(PeoEntityRef e, uint32_t d, uint32_t c) {
    (void)e; (void)d; (void)c;
    return -1.0f;
}
void peo_anim_stop(PeoEntityRef e, uint32_t d, uint32_t c) {
    (void)e; (void)d; (void)c;
    ++w.stop_calls;
}
void peo_ent_attach_to_entity(PeoEntityRef ch, PeoEntityRef pa, int bone, PeoVec3 off, PeoVec3 rot) {
    assert(ch.lo == 1 && pa.lo == 2 && bone == -1);
    w.attached = 1;
    w.last_off = off;
    w.last_rot = rot;
    ++w.attach_calls;
}
void peo_ent_detach(PeoEntityRef e) {
    assert(e.lo == 1);
    w.attached = 0;
    ++w.detach_calls;
}
void peo_ent_set_no_collision(PeoEntityRef a, PeoEntityRef b, int tf) {
    assert(a.lo == 1 && b.lo == 2 && tf == 1);
    ++w.no_coll_calls;
}
void peo_ped_set_can_ragdoll(PeoEntityRef r, int en) {
    w.can_ragdoll[idx_of(r)] = en;
}

#include "arrest_scene.c"

static void reset_world(void) {
    memset(&w, 0, sizeof(w));
    w.dict_ready = 1;
    w.playing = 1;
    w.can_ragdoll[1] = w.can_ragdoll[2] = 1;
    w.pos[1] = (PeoVec3){0.f, -1.4f, 5.f};
    w.pos[2] = (PeoVec3){0.f,  0.0f, 5.f};
    arrest_scene_init();
}

static void test_standing_cuff_full(void) {
    reset_world();
    w.armed_off = 1;
    uint32_t t = 1000;
    assert(arrest_scene_start(OFF, SUS, 1, 0, t));
    assert(w.holster_calls == 1 && w.attached == 1);
    assert(w.can_ragdoll[1] == 0 && w.can_ragdoll[2] == 0);
    assert(arrest_scene_busy(OFF) && arrest_scene_busy(SUS));
    /* 推进 0.967s 抓取 + 3.0s 扭臂上铐前尚未戴铐 */
    for (int i = 0; i < 38; ++i) { t += 100; arrest_scene_tick(t); }
    assert(arrest_scene_state(SUS) == ARREST_SCENE_ACTIVE && !w.cuffed);
    /* 越过 3.0s 上铐节点后自动上铐 */
    for (int i = 0; i < 4; ++i) { t += 100; arrest_scene_tick(t); }
    assert(w.cuffed == 1 && w.cuffs_calls == 1 && arrest_scene_cuffs_applied(SUS));
    /* 继续播完 6.033s 后自动脱附并恢复布娃娃 */
    for (int i = 0; i < 40; ++i) { t += 100; arrest_scene_tick(t); }
    assert(arrest_scene_state(SUS) == ARREST_SCENE_DONE);
    assert(!w.attached && w.detach_calls >= 1);
    assert(w.can_ragdoll[1] == 1 && w.can_ragdoll[2] == 1);
    arrest_scene_consume(SUS);
    assert(arrest_scene_state(SUS) == ARREST_SCENE_NONE);
    puts("PASS arrest_scene standing grab -> cuff at 3.0s -> clean detach");
}

static void test_prone_cuff_and_getup(void) {
    reset_world();
    w.dict_ready = 0;
    w.knocked = 1;
    uint32_t t = 2000;
    assert(arrest_scene_start(OFF, SUS, 0, 1, t));
    t += 100; arrest_scene_tick(t);
    assert(w.wake_calls == 1 && !w.knocked);
    w.dict_ready = 1;
    t += 100; arrest_scene_tick(t);
    assert(w.attached == 1);
    /* 推进跪压(1.4s) + 地上上铐(7.2s) -> 警员提前脱附，嫌犯带铐起身(2.933s) */
    for (int i = 0; i < 90; ++i) { t += 100; arrest_scene_tick(t); }
    assert(w.cuffed == 1 && !w.attached && !arrest_scene_busy(OFF) && arrest_scene_busy(SUS));
    for (int i = 0; i < 35; ++i) { t += 100; arrest_scene_tick(t); }
    assert(arrest_scene_state(SUS) == ARREST_SCENE_DONE && !arrest_scene_busy(SUS));
    assert(w.can_ragdoll[1] == 1 && w.can_ragdoll[2] == 1);
    puts("PASS arrest_scene prone wake -> kneel -> cuff -> officer release -> cuffed getup");
}

static void test_fallback_and_cancel_safety(void) {
    /* 字典超时平滑回退 */
    reset_world();
    w.dict_ready = 0;
    uint32_t t = 3000;
    assert(arrest_scene_start(OFF, SUS, 1, 0, t));
    for (int i = 0; i < 20; ++i) { t += 100; arrest_scene_tick(t); }
    assert(arrest_scene_state(SUS) == ARREST_SCENE_FALLBACK && !w.attached);
    arrest_scene_consume(SUS);

    /* 中途死亡或取消强制脱附不粘人 */
    reset_world();
    t = 5000;
    assert(arrest_scene_start(OFF, SUS, 1, 0, t));
    assert(w.attached == 1);
    arrest_scene_cancel(SUS);
    assert(!w.attached && w.can_ragdoll[1] == 1 && w.can_ragdoll[2] == 1 && !arrest_scene_busy(OFF));

    /* 过陡地形(>0.9m)拒绝启动以走回退 */
    reset_world();
    w.pos[1].z = 6.2f;
    assert(!arrest_scene_start(OFF, SUS, 1, 0, 6000));
    puts("PASS arrest_scene dict timeout fallback, cancel detach safety and slope guard");
}

int main(void) {
    test_standing_cuff_full();
    test_prone_cuff_and_getup();
    test_fallback_and_cancel_safety();
    return 0;
}
