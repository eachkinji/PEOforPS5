/* Host-only tests for on-duty primary-case wanted music state machine (src/resident/duty_music.c). */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "duty_music.h"
#include "law_events.h"
#include "mod_duty.h"
#include "mod_callouts.h"

enum { PLAYER = 1, PLAYER2 = 2, SUSPECT = 3, CALLOUT_SUSP = 4 };
#define REF(n) ((PeoEntityRef){(n), 99U})
#define NONE   ((PeoEntityRef){0})

uint64_t peo_ctrl_page_va;
static PeoControlPage page;
static PeoFrameCtx frame;

static struct {
    int player_dead, shooting, in_combat;
    int external_music_playing;
    int fail_play;
    int plays, stops, invalidates;
    uint8_t last_tier;
    int last_init;
    PeoEntityRef subject;
    PeoDutyCase cases[8];
    PeoCalloutInfo callout;
    int has_callout;
} sim;

void *peo_memset(void *p, int c, size_t n) { return memset(p, c, n); }
void peo_logf(const char *fmt, ...) { (void)fmt; }

int peo_audio_music_is_playing(void) { return sim.external_music_playing; }
int peo_audio_wanted_music_play(uint8_t tier, int init_score) {
    assert(tier >= PEO_WANTED_MUSIC_SEARCH && tier <= PEO_WANTED_MUSIC_STAR5);
    sim.last_tier = tier;
    sim.last_init = init_score;
    ++sim.plays;
    return sim.fail_play ? 0 : 1;
}
int peo_audio_wanted_music_stop(void) {
    ++sim.stops;
    return 1;
}
void peo_audio_wanted_music_invalidate(void) {
    ++sim.invalidates;
}

int peo_ent_is_dead(PeoEntityRef r) { return r.lo == PLAYER && sim.player_dead; }
int peo_ped_is_shooting(PeoEntityRef r) { return r.lo >= SUSPECT && sim.shooting; }
int peo_ped_in_combat_with(PeoEntityRef a, PeoEntityRef b) {
    (void)b;
    return a.lo >= SUSPECT && sim.in_combat;
}
int peo_law_duty_case(const PeoPedSnap *p, PeoDutyCase *out) {
    if (!p || p->ref.lo >= 8U || !sim.cases[p->ref.lo].incident) return 0;
    *out = sim.cases[p->ref.lo];
    return 1;
}
PeoEntityRef mod_duty_subject(void) { return sim.subject; }
const PeoCalloutInfo *mod_callouts_actor(PeoEntityRef ref, uint32_t slot) {
    (void)slot;
    if (sim.has_callout && ref.lo == CALLOUT_SUSP) return &sim.callout;
    return NULL;
}

static void reset(void) {
    memset(&sim, 0, sizeof(sim));
    memset(&page, 0, sizeof(page));
    memset(&frame, 0, sizeof(frame));
    peo_config_set_defaults(&page.cfg);
    page.magic = PEO_CTRL_MAGIC;
    peo_ctrl_page_va = (uint64_t)(uintptr_t)&page;
    frame.player_valid = 1;
    frame.player_ref = REF(PLAYER);
    frame.player_on_duty = 1;
    frame.now_ms = 1000U;
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){
        .ref = REF(SUSPECT), .slot = SUSPECT, .wanted_level = 1, .incident_id = 55U
    };
    sim.subject = REF(SUSPECT);
    sim.cases[SUSPECT] = (PeoDutyCase){.incident = 55U, .stars = 1, .visible = 1};
    duty_music_init();
}

static void tick(uint32_t dt) {
    frame.now_ms += dt;
    duty_music_tick(&frame, &page.cfg);
}

static void test_transitions_tiers_and_hysteresis(void) {
    reset();
    /* Off-duty stays silent */
    frame.player_on_duty = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF && !sim.plays && !sim.stops);

    /* Going on-duty with visible 1-star primary case -> immediate LOW + STAR1 + init_score=1 */
    frame.player_on_duty = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_LOW && duty_music_stars() == 1);
    assert(page.tel.duty_music_state == DUTY_MUSIC_LOW && page.tel.duty_music_stars == 1);
    assert(sim.plays == 1 && sim.last_tier == PEO_WANTED_MUSIC_STAR1 && sim.last_init == 1);

    /* Escalating 1-star -> 2-star inside LOW triggers STAR2 immediately without re-init */
    sim.cases[SUSPECT].stars = 2;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_LOW && duty_music_stars() == 2);
    assert(sim.plays == 2 && sim.last_tier == PEO_WANTED_MUSIC_STAR2 && sim.last_init == 0);

    /* 3-star escalates immediately to HIGH + STAR3 */
    sim.cases[SUSPECT].stars = 3;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && duty_music_stars() == 3);
    assert(sim.plays == 3 && sim.last_tier == PEO_WANTED_MUSIC_STAR3 && sim.last_init == 0);

    /* 4-star and 5-star escalate tier smoothly inside HIGH */
    sim.cases[SUSPECT].stars = 4;
    tick(100);
    assert(sim.plays == 4 && sim.last_tier == PEO_WANTED_MUSIC_STAR4 && sim.last_init == 0);
    sim.cases[SUSPECT].stars = 5;
    tick(100);
    assert(sim.plays == 5 && sim.last_tier == PEO_WANTED_MUSIC_STAR5 && sim.last_init == 0);

    /* Sight lost -> debounced 2000ms before switching to SEARCH */
    sim.cases[SUSPECT].visible = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    tick(1800);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    tick(200);
    assert(duty_music_state() == DUTY_MUSIC_SEARCH);
    assert(sim.plays == 6 && sim.last_tier == PEO_WANTED_MUSIC_SEARCH && sim.last_init == 0);

    /* Sight regained -> immediate re-escalation from SEARCH to HIGH + STAR5 */
    sim.cases[SUSPECT].visible = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    assert(sim.plays == 7 && sim.last_tier == PEO_WANTED_MUSIC_STAR5 && sim.last_init == 0);

    /* Lose sight again -> enter SEARCH -> 30s timeout stops music */
    sim.cases[SUSPECT].visible = 0;
    tick(100);
    tick(2000);
    assert(duty_music_state() == DUTY_MUSIC_SEARCH);
    tick(29000);
    assert(duty_music_state() == DUTY_MUSIC_SEARCH && sim.stops == 0);
    tick(1000);
    assert(duty_music_state() == DUTY_MUSIC_OFF && duty_music_stars() == 0);
    assert(page.tel.duty_music_state == DUTY_MUSIC_OFF && page.tel.duty_music_stars == 0);
    assert(sim.stops == 1);
    puts("PASS duty music 1-5 star tiers, 2s hysteresis and 30s search timeout");
}

static void test_retry_external_music_and_guards(void) {
    reset();
    /* External scripted music playing -> do not stomp or send stray stop on close */
    sim.external_music_playing = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_LOW && sim.plays == 0 && sim.stops == 0);
    /* External music stops -> retry after 1000ms starts native wanted score with init=1 */
    sim.external_music_playing = 0;
    tick(900);
    assert(sim.plays == 0);
    tick(100);
    assert(sim.plays == 1 && sim.last_tier == PEO_WANTED_MUSIC_STAR1 && sim.last_init == 1);

    /* 1-star with duty_threat escalates to HIGH (STAR3) immediately */
    frame.duty_threat = REF(SUSPECT);
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && duty_music_stars() == 1);
    assert(sim.last_tier == PEO_WANTED_MUSIC_STAR3 && sim.last_init == 0);

    /* Clearing duty_threat de-escalates HIGH -> LOW (STAR1) after 2s debounce */
    frame.duty_threat = NONE;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    tick(2000);
    assert(duty_music_state() == DUTY_MUSIC_LOW && sim.last_tier == PEO_WANTED_MUSIC_STAR1);

    /* Custody / arrest stops immediately */
    sim.cases[SUSPECT].custody = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF && sim.stops == 1);

    /* Score not ready retry path + no stray stop if never played */
    reset();
    sim.fail_play = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_LOW && sim.plays == 1);
    sim.cases[SUSPECT].custody = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF && sim.stops == 0);

    /* Accepted callout fallback + player wanted / config / shutdown / invalidate */
    reset();
    sim.subject = NONE;
    frame.ped_count = 1;
    frame.peds[0] = (PeoPedSnap){
        .ref = REF(CALLOUT_SUSP), .slot = CALLOUT_SUSP, .wanted_level = 4, .incident_id = 88U
    };
    sim.cases[CALLOUT_SUSP] = (PeoDutyCase){.incident = 88U, .stars = 4, .visible = 1};
    sim.has_callout = 1;
    sim.callout.accepted = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && duty_music_stars() == 4);
    assert(sim.plays == 1 && sim.last_tier == PEO_WANTED_MUSIC_STAR4 && sim.last_init == 1);

    frame.player_wanted_level = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF && sim.stops == 1);
    frame.player_wanted_level = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && sim.plays == 2 && sim.last_init == 1);

    page.cfg.duty_wanted_music = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF && sim.stops == 2);
    page.cfg.duty_wanted_music = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && sim.plays == 3 && sim.last_init == 1);

    duty_music_shutdown();
    assert(duty_music_state() == DUTY_MUSIC_OFF && sim.stops == 3 && sim.invalidates == 1);

    /* World invalidation must not call stop */
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && sim.plays == 4);
    frame.player_valid = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF && sim.stops == 3 && sim.invalidates == 2);
    puts("PASS duty music retry, external music yield, callout fallback and guards");
}

int main(void) {
    test_transitions_tiers_and_hysteresis();
    test_retry_external_music_and_guards();
    puts("duty_music OK");
    return 0;
}
