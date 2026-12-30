/* 执勤主案通缉音乐联动状态机：
 * 根据执勤主案（优先玩家选定的主案对象，次选已接派单嫌犯）的实时通缉星级、警方目击与交火状态，
 * 在 OFF / LOW(1-2星) / HIGH(3-5星或交火) / SEARCH(失视搜寻) 间平滑切换并带防抖滞回。
 * 音频触发支持：1) 可选原生 MusicEvent RVA（未填入本地 eboot RVA 时安全跳过）；
 * 2) 已验证的 SoundBank 接口（配置 bank/cue 哈希时启用）；3) 共享控制页实时遥测输出。 */
#include "duty_music.h"
#include "law_events.h"
#include "mod_duty.h"
#include "mod_callouts.h"
#include "ps5_offsets.h"

#define DUTY_MUSIC_DEESCALATE_MS 2000U
#define DUTY_MUSIC_SEARCH_MAX_MS 30000U
#define DUTY_MUSIC_SB_POLL_MS    500U
#define DUTY_MUSIC_SB_RETRY_MS   5000U

static struct {
    uint8_t  state;
    uint8_t  stars;
    uint8_t  pending;
    uint8_t  sb_failed;
    uint32_t pending_ms;
    uint32_t search_ms;
    uint32_t incident;
    uint32_t sb_fail_ms;
    uint32_t sb_poll_ms;
    int32_t  sb_bank;
    int32_t  sb_sound;
    PeoEntityRef owner;
} g_music;

static const char *event_name_for(uint8_t state) {
    switch (state) {
        case DUTY_MUSIC_LOW:    return "PEO_DUTY_WANTED_LOW";
        case DUTY_MUSIC_HIGH:   return "PEO_DUTY_WANTED_HIGH";
        case DUTY_MUSIC_SEARCH: return "PEO_DUTY_WANTED_SEARCH";
        default:                return "PEO_DUTY_WANTED_STOP";
    }
}

static uint32_t sb_cue_for(uint8_t state) {
    switch (state) {
        case DUTY_MUSIC_LOW:    return PS5_OPT_MUSIC_CUE_LOW;
        case DUTY_MUSIC_HIGH:   return PS5_OPT_MUSIC_CUE_HIGH;
        case DUTY_MUSIC_SEARCH: return PS5_OPT_MUSIC_CUE_SEARCH;
        default:                return 0U;
    }
}

static void sb_stop_sound(void) {
    if (g_music.sb_sound >= 0) {
        peo_audio_sb_sound_stop(g_music.sb_sound);
        peo_audio_sb_sound_cleanup(g_music.sb_sound);
        g_music.sb_sound = -1;
    }
}

static void sb_play_state(uint8_t state, uint32_t now_ms) {
    sb_stop_sound();
    uint32_t bank_hash = PS5_OPT_MUSIC_BANK_HASH;
    uint32_t cue = sb_cue_for(state);
    if (!bank_hash || !cue) return;
    if (g_music.sb_bank < 0) {
        if (g_music.sb_failed && now_ms - g_music.sb_fail_ms < DUTY_MUSIC_SB_RETRY_MS) return;
        int32_t bid = peo_audio_sb_create(bank_hash, 0);
        if (bid < 0) {
            g_music.sb_failed = 1;
            g_music.sb_fail_ms = now_ms;
            return;
        }
        g_music.sb_bank = bid;
        g_music.sb_failed = 0;
    }
    if (!peo_audio_sb_check_sound(g_music.sb_bank, cue)) return;
    int32_t sid = peo_audio_sb_sound_create(g_music.sb_bank, cue);
    if (sid < 0) return;
    peo_audio_sb_sound_prepare(sid);
    peo_audio_sb_sound_play(sid);
    g_music.sb_sound = sid;
    g_music.sb_poll_ms = now_ms;
}

static void publish_telemetry(void) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC) return;
    ctrl->tel.duty_music_state = g_music.state;
    ctrl->tel.duty_music_stars = g_music.stars;
}

static void apply_state(uint8_t next, uint8_t stars, uint32_t incident, uint32_t now_ms, const char *reason) {
    uint8_t prev = g_music.state;
    g_music.state = next;
    g_music.stars = next == DUTY_MUSIC_OFF ? 0U : stars;
    g_music.pending = next;
    g_music.pending_ms = now_ms;
    if (next == DUTY_MUSIC_SEARCH && prev != DUTY_MUSIC_SEARCH) g_music.search_ms = now_ms;
    else if (next != DUTY_MUSIC_SEARCH) g_music.search_ms = 0U;
    g_music.incident = next == DUTY_MUSIC_OFF ? 0U : incident;
    publish_telemetry();
    if (next == prev) return;
    if (next == DUTY_MUSIC_OFF) {
        if (prev != DUTY_MUSIC_OFF) peo_audio_music_cancel(event_name_for(prev));
        peo_audio_music_trigger(event_name_for(DUTY_MUSIC_OFF));
        sb_stop_sound();
    } else {
        peo_audio_music_trigger(event_name_for(next));
        sb_play_state(next, now_ms);
    }
    peo_logf("[DutyMusic] state=%u->%u stars=%u id=0x%X reason=%s t=%u",
             (unsigned)prev, (unsigned)next, (unsigned)g_music.stars,
             incident, reason ? reason : "-", now_ms);
}

void duty_music_init(void) {
    peo_memset(&g_music, 0, sizeof(g_music));
    g_music.sb_bank = -1;
    g_music.sb_sound = -1;
    publish_telemetry();
}

void duty_music_invalidate(void) {
    /* 读档或世界失效后绝不操作旧音频句柄，仅重置本地状态。 */
    duty_music_init();
}

void duty_music_shutdown(void) {
    if (g_music.state != DUTY_MUSIC_OFF) {
        peo_audio_music_cancel(event_name_for(g_music.state));
        peo_audio_music_trigger(event_name_for(DUTY_MUSIC_OFF));
    }
    sb_stop_sound();
    if (g_music.sb_bank >= 0) {
        peo_audio_sb_cleanup(g_music.sb_bank);
        g_music.sb_bank = -1;
    }
    duty_music_init();
}

uint8_t duty_music_state(void) { return g_music.state; }
uint8_t duty_music_stars(void) { return g_music.stars; }

/* 选取当前执勤主案：优先玩家通过执勤面板/电台选定的主案对象，其次为已接派单中的最高星级活跃嫌犯。 */
static int select_primary_case(const PeoFrameCtx *ctx, PeoDutyCase *out_case,
                               const PeoPedSnap **out_ped) {
    *out_case = (PeoDutyCase){0};
    *out_ped = NULL;
    PeoEntityRef subject = mod_duty_subject();
    if (peo_ref_valid(subject)) {
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            if (!peo_ref_equal(p->ref, subject) || p->is_dead || p->is_cop ||
                p->is_player || p->is_partner) continue;
            PeoDutyCase c = {0};
            if (!peo_law_duty_case(p, &c) || !c.stars || c.custody ||
                p->is_cuffed || p->is_being_arrested || !peo_law_has_incident(c.incident))
                return 0;
            *out_case = c;
            *out_ped = p;
            return 1;
        }
        return 0;
    }
    /* 未手动点选主案时，跟进玩家已受理派单中的活跃嫌犯。 */
    const PeoPedSnap *best_p = NULL;
    PeoDutyCase best_c = {0};
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->is_dead || p->is_cop || p->is_player || p->is_partner ||
            p->is_cuffed || p->is_being_arrested || !p->wanted_level ||
            !peo_law_has_incident(p->incident_id)) continue;
        const PeoCalloutInfo *co = mod_callouts_actor(p->ref, p->slot);
        if (!co || !co->accepted) continue;
        PeoDutyCase c = {0};
        if (!peo_law_duty_case(p, &c) || !c.stars || c.custody || !peo_law_has_incident(c.incident))
            continue;
        if (!best_p || c.visible > best_c.visible ||
            (c.visible == best_c.visible && c.stars > best_c.stars)) {
            best_p = p;
            best_c = c;
        }
    }
    if (!best_p) return 0;
    *out_case = best_c;
    *out_ped = best_p;
    return 1;
}

void duty_music_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!ctx || !cfg || !ctx->player_valid || !peo_ref_valid(ctx->player_ref)) {
        if (g_music.state != DUTY_MUSIC_OFF) duty_music_invalidate();
        return;
    }
    if (peo_ref_valid(g_music.owner) && !peo_ref_equal(g_music.owner, ctx->player_ref)) {
        duty_music_shutdown();
    }
    g_music.owner = ctx->player_ref;
    if (!cfg->duty_wanted_music || !ctx->player_on_duty || ctx->mission_suspended ||
        ctx->player_wanted_level || peo_ent_is_dead(ctx->player_ref) ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        if (g_music.state != DUTY_MUSIC_OFF)
            apply_state(DUTY_MUSIC_OFF, 0U, 0U, ctx->now_ms,
                        ctx->player_wanted_level ? "player_wanted" : "inactive");
        return;
    }

    PeoDutyCase c = {0};
    const PeoPedSnap *p = NULL;
    if (!select_primary_case(ctx, &c, &p)) {
        if (g_music.state != DUTY_MUSIC_OFF)
            apply_state(DUTY_MUSIC_OFF, 0U, 0U, ctx->now_ms, "case_closed");
        return;
    }

    uint8_t stars = c.stars > 5 ? 5U : c.stars;
    int combat = peo_ref_valid(ctx->duty_threat) ||
                 (c.visible && (peo_ped_is_shooting(p->ref) ||
                                peo_ped_in_combat_with(p->ref, ctx->player_ref)));
    uint8_t desired = DUTY_MUSIC_OFF;
    const char *reason = "idle";
    if (c.visible) {
        if (stars >= 3 || combat) {
            desired = DUTY_MUSIC_HIGH;
            reason = combat ? "gunfight" : "high_stars";
        } else {
            desired = DUTY_MUSIC_LOW;
            reason = "pursuit";
        }
    } else if (g_music.state == DUTY_MUSIC_LOW || g_music.state == DUTY_MUSIC_HIGH ||
               g_music.state == DUTY_MUSIC_SEARCH) {
        if (g_music.state == DUTY_MUSIC_SEARCH &&
            ctx->now_ms - g_music.search_ms >= DUTY_MUSIC_SEARCH_MAX_MS) {
            desired = DUTY_MUSIC_OFF;
            reason = "search_timeout";
        } else {
            desired = DUTY_MUSIC_SEARCH;
            reason = "searching";
        }
    }

    if (desired == g_music.state) {
        g_music.pending = desired;
        g_music.pending_ms = ctx->now_ms;
        if (g_music.stars != stars && g_music.state != DUTY_MUSIC_OFF) {
            g_music.stars = stars;
            publish_telemetry();
        }
        /* SoundBank 曲目自然播完时按需续播，保持追捕氛围连贯。 */
        if (g_music.state != DUTY_MUSIC_OFF && PS5_OPT_MUSIC_BANK_HASH &&
            sb_cue_for(g_music.state) && ctx->now_ms - g_music.sb_poll_ms >= DUTY_MUSIC_SB_POLL_MS) {
            g_music.sb_poll_ms = ctx->now_ms;
            if (g_music.sb_sound < 0 || !peo_audio_sb_sound_is_playing(g_music.sb_sound))
                sb_play_state(g_music.state, ctx->now_ms);
        }
        return;
    }

    /* 升级或立刻停播（结案/超期）零延迟生效；降级或失视转搜寻经 2 秒防抖避免音乐抽搐。 */
    int immediate = desired == DUTY_MUSIC_OFF ||
                    g_music.state == DUTY_MUSIC_OFF ||
                    (g_music.state == DUTY_MUSIC_SEARCH &&
                     (desired == DUTY_MUSIC_LOW || desired == DUTY_MUSIC_HIGH)) ||
                    (g_music.state == DUTY_MUSIC_LOW && desired == DUTY_MUSIC_HIGH);
    if (immediate) {
        apply_state(desired, stars, c.incident, ctx->now_ms, reason);
        return;
    }
    if (g_music.pending != desired) {
        g_music.pending = desired;
        g_music.pending_ms = ctx->now_ms;
        return;
    }
    if (ctx->now_ms - g_music.pending_ms >= DUTY_MUSIC_DEESCALATE_MS) {
        apply_state(desired, stars, c.incident, ctx->now_ms, reason);
    }
}
