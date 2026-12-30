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
    int triggers, cancels;
    char last_trigger[64];
    char last_cancel[64];
    PeoEntityRef subject;
    PeoDutyCase cases[8];
    PeoCalloutInfo callout;
    int has_callout;
} sim;

void *peo_memset(void *p, int c, size_t n) { return memset(p, c, n); }
void peo_logf(const char *fmt, ...) { (void)fmt; }

int peo_audio_music_trigger(const char *event_name) {
    assert(event_name && *event_name);
    snprintf(sim.last_trigger, sizeof(sim.last_trigger), "%s", event_name);
    ++sim.triggers;
    return 1;
}
int peo_audio_music_cancel(const char *event_name) {
    assert(event_name && *event_name);
    snprintf(sim.last_cancel, sizeof(sim.last_cancel), "%s", event_name);
    ++sim.cancels;
    return 1;
}

int32_t peo_audio_sb_create(uint32_t bank_hash, int32_t flag) { (void)bank_hash; (void)flag; return -1; }
void peo_audio_sb_cleanup(int32_t bank_id) { (void)bank_id; }
int peo_audio_sb_check_sound(int32_t bank_id, uint32_t sound_hash) { (void)bank_id; (void)sound_hash; return 0; }
int32_t peo_audio_sb_sound_create(int32_t bank_id, uint32_t sound_hash) { (void)bank_id; (void)sound_hash; return -1; }
void peo_audio_sb_sound_prepare(int32_t sound_id) { (void)sound_id; }
void peo_audio_sb_sound_play(int32_t sound_id) { (void)sound_id; }
void peo_audio_sb_sound_stop(int32_t sound_id) { (void)sound_id; }
void peo_audio_sb_sound_cleanup(int32_t sound_id) { (void)sound_id; }
int peo_audio_sb_sound_is_playing(int32_t sound_id) { (void)sound_id; return 0; }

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
        .ref = REF(SUSPECT), .slot = SUSPECT, .wanted_level = 2, .incident_id = 55U
    };
    sim.subject = REF(SUSPECT);
    sim.cases[SUSPECT] = (PeoDutyCase){.incident = 55U, .stars = 2, .visible = 1};
    duty_music_init();
}

static void tick(uint32_t dt) {
    frame.now_ms += dt;
    duty_music_tick(&frame, &page.cfg);
}

static void test_transitions_and_hysteresis(void) {
    reset();
    /* Off-duty stays silent */
    frame.player_on_duty = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF && !sim.triggers);

    /* Going on-duty with visible 2-star primary case -> immediate LOW */
    frame.player_on_duty = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_LOW && duty_music_stars() == 2);
    assert(page.tel.duty_music_state == DUTY_MUSIC_LOW && page.tel.duty_music_stars == 2);
    assert(sim.triggers == 1 && strcmp(sim.last_trigger, "PEO_DUTY_WANTED_LOW") == 0);

    /* Gunfight / 3-star escalates immediately to HIGH */
    sim.cases[SUSPECT].stars = 3;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && duty_music_stars() == 3);
    assert(sim.triggers == 2 && strcmp(sim.last_trigger, "PEO_DUTY_WANTED_HIGH") == 0);

    /* Sight lost -> debounced 2000ms before switching to SEARCH */
    sim.cases[SUSPECT].visible = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    tick(1800);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    tick(200);
    assert(duty_music_state() == DUTY_MUSIC_SEARCH);
    assert(strcmp(sim.last_trigger, "PEO_DUTY_WANTED_SEARCH") == 0);

    /* Sight regained -> immediate re-escalation from SEARCH to HIGH */
    sim.cases[SUSPECT].visible = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);

    /* Lose sight again -> enter SEARCH -> 30s timeout stops music */
    sim.cases[SUSPECT].visible = 0;
    tick(100);
    tick(2000);
    assert(duty_music_state() == DUTY_MUSIC_SEARCH);
    tick(29000);
    assert(duty_music_state() == DUTY_MUSIC_SEARCH);
    tick(1000);
    assert(duty_music_state() == DUTY_MUSIC_OFF && duty_music_stars() == 0);
    assert(page.tel.duty_music_state == DUTY_MUSIC_OFF && page.tel.duty_music_stars == 0);
    assert(strcmp(sim.last_cancel, "PEO_DUTY_WANTED_SEARCH") == 0);
    assert(strcmp(sim.last_trigger, "PEO_DUTY_WANTED_STOP") == 0);
    puts("PASS duty music LOW/HIGH/SEARCH transitions, 2s hysteresis and 30s search timeout");
}

static void test_gunfight_fallback_and_guards(void) {
    reset();
    /* 1-star with duty_threat escalates to HIGH immediately */
    sim.cases[SUSPECT].stars = 1;
    frame.duty_threat = REF(SUSPECT);
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH && duty_music_stars() == 1);

    /* Clearing duty_threat de-escalates HIGH -> LOW after 2s debounce */
    frame.duty_threat = NONE;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    tick(2000);
    assert(duty_music_state() == DUTY_MUSIC_LOW);

    /* Custody / arrest stops immediately */
    sim.cases[SUSPECT].custody = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF);

    /* Accepted callout fallback when mod_duty_subject() is empty */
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

    /* Player wanted / config off / mission suspend / player switch stop immediately */
    frame.player_wanted_level = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF);
    frame.player_wanted_level = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    page.cfg.duty_wanted_music = 0;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_OFF);
    page.cfg.duty_wanted_music = 1;
    tick(100);
    assert(duty_music_state() == DUTY_MUSIC_HIGH);
    duty_music_shutdown();
    assert(duty_music_state() == DUTY_MUSIC_OFF && page.tel.duty_music_state == DUTY_MUSIC_OFF);
    puts("PASS duty music gunfight, callout fallback, custody and safety guards");
}

int main(void) {
    test_transitions_and_hysteresis();
    test_gunfight_fallback_and_guards();
    puts("duty_music OK");
    return 0;
}
