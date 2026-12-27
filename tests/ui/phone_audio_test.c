/* Exercise the real phone audio lifecycle against a simulated sound bank. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "mod_phone_audio.c"

enum State { NEW, PREPARED, PLAYING, STOPPED, CLEANED };
static enum State state[16];
static int bank = -1, attempts, releases, next_sound, finished = -1, invalid;

void *peo_memset(void *dst, int v, size_t n) { return memset(dst, v, n); }
void peo_logf(const char *fmt, ...) {}
uint32_t peo_speech_ensure_protagonist_voice(const PeoFrameCtx *ctx) { return 0; }
int peo_speech_play_ped_forced(void *p, uint32_t cue, uint32_t params) { return 0; }
int peo_speech_play_remote_forced(PeoVec3 p, uint32_t v, uint32_t cue, uint32_t params) { return 0; }

int32_t peo_audio_sb_create(uint32_t hash, int flags) {
    assert(!invalid && bank == -1 && hash == PEO_SB_PHONE_DEFAULT && flags == 0);
    if (++attempts == 1) return -1;
    bank = attempts - 2; /* Zero is a valid bank ID. */
    return bank;
}
void peo_audio_sb_cleanup(int32_t id) {
    assert(!invalid && id >= 0 && id == bank);
    bank = -1;
    ++releases;
}
int peo_audio_sb_check_sound(int32_t id, uint32_t cue) {
    assert(!invalid && id >= 0 && id == bank);
    return cue == PEO_SFX_PHONE_RING || cue == PEO_SFX_NOTIFICATION;
}
int32_t peo_audio_sb_sound_create(int32_t id, uint32_t cue) {
    assert(peo_audio_sb_check_sound(id, cue) && next_sound < 16);
    return next_sound++;
}
static void expect_state(int32_t id, enum State expected) {
    assert(!invalid && bank >= 0 && id >= 0 && id < next_sound && state[id] == expected);
}
void peo_audio_sb_sound_prepare(int32_t id) { expect_state(id, NEW); state[id] = PREPARED; }
void peo_audio_sb_sound_play(int32_t id) { expect_state(id, PREPARED); state[id] = PLAYING; }
int peo_audio_sb_sound_is_playing(int32_t id) { expect_state(id, PLAYING); return id != finished; }
void peo_audio_sb_sound_stop(int32_t id) { expect_state(id, PLAYING); state[id] = STOPPED; }
void peo_audio_sb_sound_cleanup(int32_t id) { expect_state(id, STOPPED); state[id] = CLEANED; }

static void start_both(uint32_t now) {
    assert(mod_phone_audio_start_ring(now));
    assert(mod_phone_audio_play_sfx(PEO_SFX_NOTIFICATION, now));
}

int main(void) {
    mod_phone_audio_init();
    uint32_t t = UINT32_MAX - 1500U;
    assert(!mod_phone_audio_start_ring(t));
    assert(!mod_phone_audio_play_sfx(PEO_SFX_NOTIFICATION, t + 2999U));
    assert(attempts == 1 && !next_sound);
    start_both(t + 3000U);
    assert(attempts == 2 && next_sound == 2);
    mod_phone_audio_stop_ring();
    mod_phone_audio_stop_ring();
    assert(state[0] == CLEANED && state[1] == PLAYING);
    finished = 1;
    mod_phone_audio_tick(t + 3249U);
    assert(state[1] == PLAYING);
    mod_phone_audio_tick(t + 3250U);
    assert(state[1] == CLEANED);
    mod_phone_audio_shutdown();
    mod_phone_audio_shutdown();
    assert(releases == 1);

    start_both(t);
    mod_phone_audio_tick(t + 2399U);
    assert(state[2] == PLAYING && state[3] == PLAYING);
    mod_phone_audio_tick(t + 2400U);
    assert(state[2] == PLAYING && state[3] == CLEANED);
    mod_phone_audio_tick(t + 4499U);
    assert(state[2] == PLAYING);
    mod_phone_audio_tick(t + 4500U);
    assert(state[2] == CLEANED);
    start_both(t + 5000U);
    mod_phone_audio_shutdown();
    mod_phone_audio_shutdown();
    assert(state[4] == CLEANED && state[5] == CLEANED && releases == 2);

    start_both(100U);
    invalid = 1;
    mod_phone_audio_invalidate();
    mod_phone_audio_tick(10000U);
    mod_phone_audio_shutdown();
    assert(releases == 2 && state[6] == PLAYING && state[7] == PLAYING);
    invalid = 0;
    bank = -1;
    start_both(11000U);
    mod_phone_audio_stop_all();
    mod_phone_audio_stop_all();
    mod_phone_audio_shutdown();
    assert(state[8] == CLEANED && state[9] == CLEANED && attempts == 5 && releases == 3);
    puts("PASS phone bank retry, independent sound lifetimes, clock wrap and world invalidation");
    return 0;
}
