/* Host-only tests for dynamic NPC pursuit roadblocks (src/resident/pursuit_roadblock.c). */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "pursuit_roadblock.h"
#include "law_events.h"
#include "mod_duty.h"

#define RB_STANIER_G2  0xBF0A70C52349C98FULL
#define RB_RIOT        0x0BB9FDEFC4BDE3DBULL
#define RB_VC_PATROL   0x905A787467808668ULL
#define RB_VC_TACTICAL 0x805B0BB8D215893FULL

enum {
    PLAYER = 1,
    SUSPECT = 2,
    SUSPECT_CAR = 3,
    SUSPECT2 = 4,
    SUSPECT2_CAR = 5,
    RB_VEH0 = 10,
    RB_VEH1 = 11,
    RB_COP0 = 20,
    RB_COP1 = 21,
    RB_COP2 = 22
};
#define REF(n) ((PeoEntityRef){(n), 77U})
#define NONE   ((PeoEntityRef){0})

uint64_t peo_ctrl_page_va;
static PeoControlPage page;
static PeoFrameCtx frame;

static struct {
    unsigned slots[32];
    uint64_t models[32];
    int dead[32];
    int visible, owned, closed, no_road, blocked;
    int veh_poll_rc, ped_poll_rc, civilian_once;
    int veh_starts, veh_releases, veh_deleted, veh_nlns, veh_halts, veh_unhalts, veh_sirens;
    int ped_starts, ped_cancels, ped_nlns, stands, combats, goes, notices;
    int next_veh_id, next_cop_id, cops_in_combat;
    PeoEntityRef duty_primary;
    uint32_t report_ms;
    PeoVec3 last_veh_pos, last_road_center;
    uint64_t spawned_vehs[4];
    uint64_t spawned_cops[4];
} sim;

void *peo_memset(void *p, int c, size_t n) { return memset(p, c, n); }
float peo_sqrtf(float x) { return sqrtf(x); }
void peo_logf(const char *fmt, ...) { (void)fmt; }
int peo_language_chinese(void) { return 1; }
int peo_hud_try_notice(const char *text) { assert(text && *text); return ++sim.notices; }

int peo_ent_exists(PeoEntityRef r) { return r.hi == 77U && r.lo > 0U && r.lo < 32U; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) {
    return (r && peo_ent_exists(*r)) ? &sim.slots[r->lo] : NULL;
}
uint32_t peo_entity_slot(void *p) { assert(p); return *(unsigned *)p; }
uint64_t peo_ent_model(PeoEntityRef r) { return peo_ent_exists(r) ? sim.models[r.lo] : 0ULL; }
int peo_ent_is_dead(PeoEntityRef r) { return peo_ent_exists(r) ? sim.dead[r.lo] : 1; }
void peo_ent_set_mission(PeoEntityRef r, int v) { assert(peo_ent_exists(r) && v == 1); }

int peo_ped_is_fatally_injured(PeoEntityRef r) { return peo_ent_is_dead(r); }
int peo_ped_incapacitated(const PeoFrameCtx *ctx, PeoEntityRef r) { (void)ctx; return peo_ent_is_dead(r); }
int peo_ped_is_in_any_vehicle(PeoEntityRef r) {
    for (int i = 0; i < frame.ped_count; ++i)
        if (peo_ref_equal(frame.peds[i].ref, r)) return frame.peds[i].in_vehicle;
    return 0;
}
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef r) {
    if (r.lo == SUSPECT && peo_ped_is_in_any_vehicle(r)) return REF(SUSPECT_CAR);
    if (r.lo == SUSPECT2 && peo_ped_is_in_any_vehicle(r)) return REF(SUSPECT2_CAR);
    return NONE;
}
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef v, int seat) {
    if (v.lo == SUSPECT_CAR && seat == -1 && peo_ped_is_in_any_vehicle(REF(SUSPECT))) return REF(SUSPECT);
    if (v.lo == SUSPECT2_CAR && seat == -1 && peo_ped_is_in_any_vehicle(REF(SUSPECT2))) return REF(SUSPECT2);
    return NONE;
}
int peo_veh_seat_free(PeoEntityRef v, int seat) { return !peo_ref_valid(peo_veh_ped_in_seat(v, seat)); }
int peo_veh_is_police_ptr(void *ptr, PeoEntityRef r) {
    (void)ptr;
    assert(r.lo >= RB_VEH0 && r.lo <= RB_VEH1);
    if (sim.civilian_once && sim.models[r.lo] == RB_STANIER_G2) {
        sim.civilian_once = 0;
        return 0;
    }
    return 1;
}
void peo_veh_delete(PeoEntityRef r) { assert(r.lo >= RB_VEH0 && r.lo <= RB_VEH1); ++sim.veh_deleted; }
int peo_veh_set_on_ground(PeoEntityRef r) { assert(peo_ent_exists(r)); return 1; }
void peo_veh_set_doors_locked(PeoEntityRef r, int st) { assert(peo_ent_exists(r) && st == 1); }
void peo_veh_set_siren_ai(PeoEntityRef r, int on) {
    assert(peo_ent_exists(r));
    if (on) ++sim.veh_sirens;
    else --sim.veh_sirens;
}
void peo_veh_halt(PeoEntityRef r, float dist, int sec) {
    assert(peo_ent_exists(r) && dist > 0.f && sec > 0);
    ++sim.veh_halts;
}
void peo_veh_stop_halt(PeoEntityRef r) { assert(peo_ent_exists(r)); ++sim.veh_unhalts; }
void peo_veh_set_no_longer_needed(PeoEntityRef r) { assert(r.lo >= RB_VEH0 && r.lo <= RB_VEH1); ++sim.veh_nlns; }

int peo_ped_is_cop_fast(void *ptr, PeoEntityRef r) { (void)ptr; return r.lo >= RB_COP0 && r.lo <= RB_COP2; }
void peo_ped_set_no_longer_needed(PeoEntityRef r) { assert(r.lo >= RB_COP0 && r.lo <= RB_COP2); ++sim.ped_nlns; }
void peo_ped_set_armour(PeoEntityRef r, int armour) { assert(r.lo >= RB_COP0 && armour >= 50); }
int peo_ped_has_weapon(PeoEntityRef r, uint32_t hash) { (void)r; (void)hash; return 0; }
int peo_weapon_give_finite(PeoEntityRef r, uint32_t hash, int ammo) {
    assert(r.lo >= RB_COP0 && hash != 0U && ammo > 0);
    return 1;
}
void peo_ped_set_flee_attr(PeoEntityRef r, int attr, int enable) {
    assert(r.lo >= RB_COP0 && attr == 0x7FF && enable == 0);
}
void peo_ped_set_combat_ability(PeoEntityRef r, int level) { assert(r.lo >= RB_COP0 && level == 2); }
void peo_ped_set_accuracy(PeoEntityRef r, int acc) { assert(r.lo >= RB_COP0 && acc == 65); }
int peo_ped_in_combat_with(PeoEntityRef a, PeoEntityRef b) { (void)a; (void)b; return sim.cops_in_combat; }
void peo_ped_register_target(PeoEntityRef a, PeoEntityRef b) { assert(a.lo >= RB_COP0 && peo_ent_exists(b)); }
int peo_task_can_issue(PeoEntityRef r) { return r.lo >= RB_COP0 && r.lo <= RB_COP2; }
void peo_task_stand_still(PeoEntityRef r, int ms) { assert(r.lo >= RB_COP0 && ms > 0); ++sim.stands; }
void peo_task_go_to_entity(PeoEntityRef r, PeoEntityRef target, int ms, float d, float spd) {
    assert(r.lo >= RB_COP0 && peo_ent_exists(target) && ms > 0 && d > 0.f && spd >= 2.5f);
    ++sim.goes;
}
void peo_task_combat_ped(PeoEntityRef r, PeoEntityRef target) {
    assert(r.lo >= RB_COP0 && peo_ent_exists(target));
    ++sim.combats;
}

int peo_path_closest_veh_node(PeoVec3 probe, PeoVec3 *out_pos, float *out_heading) {
    if (sim.no_road) return 0;
    *out_pos = probe;
    *out_heading = 0.f; /* north (+Y) */
    sim.last_road_center = probe;
    return 1;
}
int peo_find_police_vehicles(PeoVec3 center, float radius, PeoEntityRef *out, int cap) {
    (void)center; (void)radius; (void)out; (void)cap;
    return sim.blocked;
}
int peo_model_is_ped(uint64_t key) { return key == RB_VC_PATROL || key == RB_VC_TACTICAL; }

void peo_async_veh_start(PeoAsyncVehLoad *q, uint64_t key, PeoVec3 pos, float heading, uint32_t now) {
    assert(!q->model_key);
    (void)heading; (void)now;
    q->model_key = key;
    q->pos = pos;
    q->submitted = 0;
    sim.last_veh_pos = pos;
    if (sim.veh_starts < 4) sim.spawned_vehs[sim.veh_starts] = key;
    ++sim.veh_starts;
}
int peo_async_veh_poll(PeoAsyncVehLoad *q, uint32_t now, PeoEntityRef *out) {
    (void)now;
    assert(q->model_key);
    q->submitted = 1;
    if (sim.veh_poll_rc > 0) {
        int id = RB_VEH0 + (sim.next_veh_id++ % 2);
        sim.models[id] = q->model_key;
        sim.dead[id] = 0;
        *out = REF((uint64_t)id);
    }
    return sim.veh_poll_rc;
}
void peo_async_veh_release(PeoAsyncVehLoad *q) {
    if (q->model_key) ++sim.veh_releases;
    memset(q, 0, sizeof(*q));
}

int peo_async_ped_start(PeoAsyncPedSpawn *q, const PeoFrameCtx *ctx, uint64_t key, PeoVec3 pos,
                        float heading, uint8_t tag, uint8_t extra) {
    (void)ctx; (void)pos; (void)heading; (void)extra;
    assert(!q->active && tag == PEO_DUTY_BUDDY_TAG);
    q->active = 1;
    q->spawn_sent = 0;
    q->model_key = key;
    if (sim.ped_starts < 4) sim.spawned_cops[sim.ped_starts] = key;
    ++sim.ped_starts;
    return 1;
}
int peo_async_ped_poll(PeoAsyncPedSpawn *q, const PeoFrameCtx *ctx, PeoEntityRef *out, void **ptr) {
    (void)ctx;
    assert(q->active);
    q->spawn_sent = 1;
    if (sim.ped_poll_rc != 0) q->active = 0;
    if (sim.ped_poll_rc > 0) {
        int id = RB_COP0 + (sim.next_cop_id++ % 3);
        sim.models[id] = q->model_key;
        sim.dead[id] = 0;
        *out = REF((uint64_t)id);
        *ptr = &sim.slots[id];
    }
    return sim.ped_poll_rc;
}
void peo_async_ped_cancel(PeoAsyncPedSpawn *q) {
    if (q->active) ++sim.ped_cancels;
    memset(q, 0, sizeof(*q));
}

int peo_is_gang_member_slot(uint32_t slot) { (void)slot; return 0; }
int peo_is_suspect_in_arrest_session(uint32_t slot) { (void)slot; return 0; }
int peo_is_cop_in_arrest_session(uint32_t slot) { (void)slot; return 0; }
int peo_law_case_owned(PeoEntityRef r, uint32_t id) { (void)r; return sim.owned && id != 0U; }
int peo_law_case_closed(PeoEntityRef r, uint32_t id) { (void)r; (void)id; return sim.closed; }
int peo_law_response(const PeoPedSnap *p, PeoLawResponse *out) {
    *out = (PeoLawResponse){.visible = sim.visible, .pos = p->pos, .reported_ms = sim.report_ms};
    return sim.owned && p->incident_id != 0U;
}
int peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef r, uint32_t id) {
    (void)ctx; (void)r;
    return sim.visible && id != 0U;
}
PeoEntityRef mod_duty_subject(void) { return sim.duty_primary; }

static void reset(uint8_t stars) {
    memset(&sim, 0, sizeof(sim));
    memset(&page, 0, sizeof(page));
    memset(&frame, 0, sizeof(frame));
    for (unsigned i = 0; i < 32; ++i) sim.slots[i] = i;
    peo_config_set_defaults(&page.cfg);
    page.magic = PEO_CTRL_MAGIC;
    peo_ctrl_page_va = (uint64_t)(uintptr_t)&page;
    sim.owned = 1;
    sim.visible = 1;
    sim.veh_poll_rc = 1;
    sim.ped_poll_rc = 1;
    sim.report_ms = 500U;
    frame.player_valid = 1;
    frame.player_ref = REF(PLAYER);
    frame.player_pos = (PeoVec3){0.f, -20.f, 5.f};
    frame.now_ms = 1000U;
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){
        .ref = REF(SUSPECT), .ptr = &sim.slots[SUSPECT], .slot = SUSPECT,
        .pos = {0.f, 0.f, 5.f}, .wanted_level = stars, .in_vehicle = 1, .incident_id = 101U
    };
    pursuit_roadblock_init();
}

static void tick(uint32_t dt) {
    frame.now_ms += dt;
    pursuit_roadblock_tick(&frame, &page.cfg);
}

static void test_two_star_and_stanier_fallback(void) {
    reset(2);
    sim.civilian_once = 1; /* first STANIER_G2 returns civilian variant -> delete & retry RIOT */
    tick(500); /* sample 1 */
    assert(!pursuit_roadblock_active() && !sim.veh_starts);
    /* Move north at 24 m/s (12m in 500ms) -> lead = 156m ahead -> center y = 168m */
    frame.peds[0].pos.y = 12.f;
    tick(500);
    assert(pursuit_roadblock_active() && sim.veh_starts == 1 && sim.spawned_vehs[0] == RB_STANIER_G2);
    assert(sim.last_road_center.y > 140.f && sim.last_road_center.y < 220.f);
    /* Poll 1: civilian STANIER rejected, deleted, RIOT started */
    tick(100);
    assert(sim.veh_deleted == 1 && sim.veh_starts == 2 && sim.spawned_vehs[1] == RB_RIOT);
    /* Poll 2: RIOT placed, transitions to RB_SPAWN_PED */
    tick(100);
    assert(sim.veh_halts == 1 && sim.veh_sirens == 1 && !sim.ped_starts);
    /* 2 patrol cops spawned */
    tick(100); /* start cop 0 */
    tick(100); /* poll cop 0 */
    tick(100); /* start cop 1 */
    tick(100); /* poll cop 1 -> RB_ACTIVE */
    assert(sim.ped_starts == 2 && sim.stands == 2);
    assert(sim.spawned_cops[0] == RB_VC_PATROL && sim.spawned_cops[1] == RB_VC_PATROL);
    assert(!sim.notices); /* player is off-duty */

    /* Suspect approaches within 60m -> officers engage with combat */
    frame.peds[0].pos.y = sim.last_road_center.y - 40.f;
    tick(100);
    assert(sim.combats == 2 && pursuit_roadblock_active());

    /* Suspect breaches past roadblock (>90m beyond center in away_dir) -> clean release + cooldown */
    frame.peds[0].pos.y = sim.last_road_center.y + 100.f;
    tick(100);
    assert(!pursuit_roadblock_active() && sim.veh_nlns == 1 && sim.ped_nlns == 2);
    assert(sim.veh_unhalts == 1 && sim.veh_sirens == 0);

    /* Cooldown blocks immediate redeploy for 35s */
    frame.peds[0].pos.y += 12.f;
    tick(500);
    frame.peds[0].pos.y += 12.f;
    tick(500);
    assert(!pursuit_roadblock_active());
    puts("PASS roadblock 2-star Stanier->Riot fallback, engagement, breach cleanup and cooldown");
}

static void test_three_star_priority_and_notice(void) {
    reset(4);
    frame.player_on_duty = 1;
    frame.ped_count = 2;
    /* Suspect 0 has 4 stars, Suspect 1 has 2 stars but is the player's primary duty subject */
    frame.peds[1] = (PeoPedSnap){
        .ref = REF(SUSPECT2), .ptr = &sim.slots[SUSPECT2], .slot = SUSPECT2,
        .pos = {200.f, 0.f, 5.f}, .wanted_level = 3, .in_vehicle = 1, .incident_id = 202U
    };
    sim.duty_primary = REF(SUSPECT2);
    tick(500);
    frame.peds[0].pos.y = 15.f;
    frame.peds[1].pos.y = 15.f;
    tick(500);
    assert(pursuit_roadblock_active() && sim.last_road_center.x > 190.f);
    assert(sim.veh_starts == 1 && sim.spawned_vehs[0] == RB_STANIER_G2);
    /* Vehicle 0 ready -> vehicle 1 (RIOT) started */
    tick(100);
    assert(sim.veh_starts == 2 && sim.spawned_vehs[1] == RB_RIOT);
    /* Vehicle 1 ready -> 3 tactical cops */
    tick(100);
    for (int i = 0; i < 6; ++i) tick(100);
    assert(sim.ped_starts == 3 && sim.stands == 3 && sim.notices == 1);
    assert(sim.spawned_cops[0] == RB_VC_TACTICAL && sim.spawned_cops[2] == RB_VC_TACTICAL);
    /* Suspect bails on foot 60m before roadblock -> cops sprint to entity */
    frame.peds[1].in_vehicle = 0;
    frame.peds[1].pos.y = sim.last_road_center.y - 60.f;
    tick(100);
    assert(sim.goes == 3 && sim.combats == 0);
    /* Config disabled or player wanted triggers immediate clean release */
    frame.player_wanted_level = 1;
    tick(100);
    assert(!pursuit_roadblock_active() && sim.veh_nlns == 2 && sim.ped_nlns == 3);
    puts("PASS roadblock 3-star double chevron, primary-case priority, notice and player-wanted guard");
}

static void test_async_drain_and_guards(void) {
    reset(3);
    /* 1-star never deploys roadblock */
    frame.peds[0].wanted_level = 1;
    tick(500);
    frame.peds[0].pos.y = 15.f;
    tick(500);
    assert(!pursuit_roadblock_active() && !sim.veh_starts);

    /* Disabled in config never deploys */
    reset(3);
    page.cfg.pursuit_roadblock_enabled = 0;
    tick(500);
    frame.peds[0].pos.y = 15.f;
    tick(500);
    assert(!pursuit_roadblock_active() && !sim.veh_starts);

    /* Submitted async vehicle request must drain cleanly before returning to IDLE */
    reset(3);
    sim.veh_poll_rc = 0;
    tick(500);
    frame.peds[0].pos.y = 15.f;
    tick(500);
    assert(pursuit_roadblock_active() && sim.veh_starts == 1);
    tick(100); /* marks veh_req.submitted = 1, still pending */
    page.cfg.pursuit_roadblock_enabled = 0;
    tick(100); /* enters RB_DRAIN, still waiting for submitted vehicle */
    assert(pursuit_roadblock_active() && !sim.veh_nlns);
    sim.veh_poll_rc = 1;
    tick(100); /* claims late vehicle and immediately marks NO_LONGER_NEEDED */
    assert(!pursuit_roadblock_active() && sim.veh_nlns == 1 && sim.veh_releases == 1);
    puts("PASS roadblock star/config guards and late async vehicle drain");
}

int main(void) {
    test_two_star_and_stanier_fallback();
    test_three_star_priority_and_notice();
    test_async_drain_and_guards();
    puts("roadblock OK");
    return 0;
}
