/*
 * 原厂 SoundBank 音效播放器与双人原版语音发声调度实现
 */
#include "mod_phone_audio.h"

#define PEO_SFX_MIN_POLL_MS   250U
#define PEO_SFX_MAX_ONE_MS    2400U
#define PEO_SFX_MAX_RING_MS   4500U
#define PEO_SFX_BANK_RETRY_MS 3000U
#define PEO_FALLBACK_GANG_VOICE 0x851AB458U

typedef struct SfxSlot {
    int32_t  sound_id;
    uint32_t started_ms;
    uint32_t max_dur_ms;
    uint8_t  active;
    uint8_t  _pad[3];
} SfxSlot;

static struct {
    int32_t bank_id;
    uint32_t bank_failure_ms;
    uint8_t bank_failed;
    uint8_t _pad[3];
    SfxSlot sfx;
    SfxSlot ring;
} g_audio;

static int ensure_phone_bank(uint32_t now_ms) {
    if (g_audio.bank_id >= 0) return 1;
    if (g_audio.bank_failed && now_ms - g_audio.bank_failure_ms < PEO_SFX_BANK_RETRY_MS) return 0;
    int32_t id = peo_audio_sb_create(PEO_SB_PHONE_DEFAULT, 0);
    if (id < 0) {
        g_audio.bank_failed = 1U;
        g_audio.bank_failure_ms = now_ms;
        peo_logf("[PhoneAudio] 创建 Phone_SoundSet_Default 失败");
        return 0;
    }
    g_audio.bank_id = id;
    g_audio.bank_failed = 0U;
    peo_logf("[PhoneAudio] 已就绪原厂电话音效库 bank_id=%d", id);
    return 1;
}

static void release_slot(SfxSlot *slot) {
    if (!slot || !slot->active) return;
    if (slot->sound_id >= 0) {
        peo_audio_sb_sound_stop(slot->sound_id);
        peo_audio_sb_sound_cleanup(slot->sound_id);
    }
    slot->sound_id   = -1;
    slot->started_ms = 0U;
    slot->max_dur_ms = 0U;
    slot->active     = 0U;
}

static int start_slot(SfxSlot *slot, uint32_t sound_hash, uint32_t now_ms, uint32_t max_dur_ms) {
    if (!slot || !sound_hash || !ensure_phone_bank(now_ms)) return 0;
    release_slot(slot);
    if (!peo_audio_sb_check_sound(g_audio.bank_id, sound_hash)) {
        peo_logf("[PhoneAudio] 音效库未找到 cue=0x%X", sound_hash);
        return 0;
    }
    int32_t sid = peo_audio_sb_sound_create(g_audio.bank_id, sound_hash);
    if (sid < 0) return 0;
    peo_audio_sb_sound_prepare(sid);
    peo_audio_sb_sound_play(sid);
    slot->sound_id   = sid;
    slot->started_ms = now_ms;
    slot->max_dur_ms = max_dur_ms;
    slot->active     = 1U;
    return 1;
}

static void poll_slot(SfxSlot *slot, uint32_t now_ms) {
    if (!slot || !slot->active) return;
    uint32_t elapsed = now_ms - slot->started_ms;
    if (elapsed < PEO_SFX_MIN_POLL_MS) return;
    if (elapsed >= slot->max_dur_ms || !peo_audio_sb_sound_is_playing(slot->sound_id)) {
        release_slot(slot);
    }
}

void mod_phone_audio_init(void) {
    peo_memset(&g_audio, 0, sizeof(g_audio));
    g_audio.bank_id       = -1;
    g_audio.sfx.sound_id  = -1;
    g_audio.ring.sound_id = -1;
}

void mod_phone_audio_invalidate(void) {
    mod_phone_audio_init();
}

void mod_phone_audio_tick(uint32_t now_ms) {
    poll_slot(&g_audio.sfx, now_ms);
    poll_slot(&g_audio.ring, now_ms);
}

void mod_phone_audio_stop_ring(void) {
    release_slot(&g_audio.ring);
}

void mod_phone_audio_stop_all(void) {
    release_slot(&g_audio.sfx);
    release_slot(&g_audio.ring);
}

void mod_phone_audio_shutdown(void) {
    mod_phone_audio_stop_all();
    if (g_audio.bank_id >= 0) {
        peo_audio_sb_cleanup(g_audio.bank_id);
        g_audio.bank_id = -1;
    }
    g_audio.bank_failed = 0U;
}

int mod_phone_audio_play_sfx(uint32_t sound_hash, uint32_t now_ms) {
    return start_slot(&g_audio.sfx, sound_hash, now_ms, PEO_SFX_MAX_ONE_MS);
}

int mod_phone_audio_start_ring(uint32_t now_ms) {
    return start_slot(&g_audio.ring, PEO_SFX_PHONE_RING, now_ms, PEO_SFX_MAX_RING_MS);
}

int mod_phone_audio_play_jason_line(const PeoFrameCtx *ctx, int line_index) {
    if (!ctx || !ctx->player_valid || !ctx->player_ptr) return 0;
    uint32_t voice = peo_speech_ensure_protagonist_voice(ctx);

    /* 经 PS5 01.002.001 实证：主角声线 greet_friendly(10变体) / thanks_friendly(2变体) / generic_agree 有声 */
    static const uint32_t k_line0[] = {
        0x9123729AU, /* greet_friendly */
        0x9C023ECAU, /* generic_greet */
        0x8A9AE125U  /* generic_agree */
    };
    static const uint32_t k_line1[] = {
        0x697B520FU, /* thanks_friendly */
        0x8A9AE125U, /* generic_agree */
        0x9123729AU  /* greet_friendly */
    };
    const uint32_t *cands = (line_index == 0) ? k_line0 : k_line1;
    unsigned count = (line_index == 0) ? (unsigned)(sizeof(k_line0) / sizeof(k_line0[0]))
                                       : (unsigned)(sizeof(k_line1) / sizeof(k_line1[0]));

    for (unsigned i = 0; i < count; ++i) {
        if (peo_speech_play_ped_forced(ctx->player_ptr, cands[i], PEO_SPEECH_PARAMS_FORCE)) {
            peo_logf("[PhoneAudio] 主角第%d句原版语音已触发 voice=0x%X ctx=0x%X",
                     line_index + 1, voice, cands[i]);
            return 1;
        }
    }
    peo_logf("[PhoneAudio] 主角第%d句原版语音未触发 voice=0x%X", line_index + 1, voice);
    return 0;
}

int mod_phone_audio_play_gang_line(const PeoFrameCtx *ctx, uint32_t gang_voice, int line_index) {
    if (!ctx || !ctx->player_valid) return 0;
    uint32_t voice = gang_voice ? gang_voice : PEO_FALLBACK_GANG_VOICE;

    /* 对方帮派听筒 2D 清晰发声：第1句接通应答，第2句狠话/收尾 */
    static const uint32_t k_gang0[] = {
        0x8A9AE125U, /* generic_agree */
        0x9C023ECAU, /* generic_greet */
        0x9123729AU  /* greet_friendly */
    };
    static const uint32_t k_gang1[] = {
        0x7544FF0BU, /* challenge_threaten */
        0x9AE2B3FCU, /* goodbye_response */
        0xA2BF3AD2U, /* insult_response */
        0x8A9AE125U  /* generic_agree */
    };
    const uint32_t *cands = (line_index == 0) ? k_gang0 : k_gang1;
    unsigned count = (line_index == 0) ? (unsigned)(sizeof(k_gang0) / sizeof(k_gang0[0]))
                                       : (unsigned)(sizeof(k_gang1) / sizeof(k_gang1[0]));

    for (unsigned i = 0; i < count; ++i) {
        if (peo_speech_play_remote_forced(ctx->player_pos, voice, cands[i],
                                          PEO_SPEECH_PARAMS_FORCE_FRONTEND)) {
            peo_logf("[PhoneAudio] 帮派第%d句原版语音已触发 voice=0x%X ctx=0x%X",
                     line_index + 1, voice, cands[i]);
            return 1;
        }
    }
    peo_logf("[PhoneAudio] 帮派第%d句原版语音未触发 voice=0x%X", line_index + 1, voice);
    return 0;
}
