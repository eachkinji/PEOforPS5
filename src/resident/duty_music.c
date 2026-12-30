/* 执勤主案通缉音乐联动状态机：
 * 根据执勤主案（优先玩家选定的主案对象，次选已接派单嫌犯）的实时通缉星级、警方目击与交火状态，
 * 在 OFF / LOW(1-2星) / HIGH(3-5星或交火) / SEARCH(失视搜寻) 间平滑切换并带防抖滞回，
 * 直连 PS5 01.002.001 原版区域动态通缉配乐表（g_MusicManager + m_ScoreData）发声并输出实时遥测。 */
#include "duty_music.h"
#include "law_events.h"
#include "mod_duty.h"
#include "mod_callouts.h"

#define DUTY_MUSIC_DEESCALATE_MS 2000U
#define DUTY_MUSIC_SEARCH_MAX_MS 30000U
#define DUTY_MUSIC_RETRY_MS      1000U

static struct {
    uint8_t  state;
    uint8_t  stars;
    uint8_t  tier;
    uint8_t  pending_state;
    uint8_t  pending_tier;
    uint8_t  audio_active;
    uint32_t pending_ms;
    uint32_t search_ms;
    uint32_t retry_ms;
    uint32_t incident;
    PeoEntityRef owner;
} g_music;

static uint8_t tier_for_state(uint8_t state, uint8_t stars) {
    switch (state) {
        case DUTY_MUSIC_LOW:
            return stars >= 2U ? (uint8_t)PEO_WANTED_MUSIC_STAR2 : (uint8_t)PEO_WANTED_MUSIC_STAR1;
        case DUTY_MUSIC_HIGH:
            if (stars >= 5U) return (uint8_t)PEO_WANTED_MUSIC_STAR5;
            if (stars == 4U) return (uint8_t)PEO_WANTED_MUSIC_STAR4;
            return (uint8_t)PEO_WANTED_MUSIC_STAR3;
        case DUTY_MUSIC_SEARCH:
            return (uint8_t)PEO_WANTED_MUSIC_SEARCH;
        default:
            return (uint8_t)PEO_WANTED_MUSIC_STOP;
    }
}

static void publish_telemetry(void) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC) return;
    ctrl->tel.duty_music_state = g_music.state;
    ctrl->tel.duty_music_stars = g_music.stars;
}

static int drive_native_music(uint8_t next_tier, uint32_t now_ms) {
    /* 尚未由本模块起音时若游戏已有其他剧情/事件配乐在播，先避让等待。 */
    if (!g_music.audio_active && peo_audio_music_is_playing()) {
        g_music.retry_ms = now_ms;
        return 0;
    }
    int ok = peo_audio_wanted_music_play(next_tier, !g_music.audio_active);
    if (ok) {
        g_music.audio_active = 1U;
        g_music.retry_ms = now_ms;
        return 1;
    }
    g_music.retry_ms = now_ms;
    return 0;
}

static void apply_state(uint8_t next, uint8_t stars, uint8_t next_tier, uint32_t incident,
                        uint32_t now_ms, const char *reason) {
    uint8_t prev = g_music.state;
    uint8_t prev_tier = g_music.tier;
    g_music.state = next;
    g_music.stars = next == DUTY_MUSIC_OFF ? 0U : stars;
    g_music.tier = next == DUTY_MUSIC_OFF ? (uint8_t)PEO_WANTED_MUSIC_STOP : next_tier;
    g_music.pending_state = next;
    g_music.pending_tier = g_music.tier;
    g_music.pending_ms = now_ms;
    if (next == DUTY_MUSIC_SEARCH && prev != DUTY_MUSIC_SEARCH) g_music.search_ms = now_ms;
    else if (next != DUTY_MUSIC_SEARCH) g_music.search_ms = 0U;
    g_music.incident = next == DUTY_MUSIC_OFF ? 0U : incident;
    publish_telemetry();

    if (next == DUTY_MUSIC_OFF) {
        if (g_music.audio_active) {
            (void)peo_audio_wanted_music_stop();
            g_music.audio_active = 0U;
        }
        if (prev != DUTY_MUSIC_OFF) {
            peo_logf("[DutyMusic] state=%u->0 tier=%u->0 id=0x%X reason=%s t=%u",
                     (unsigned)prev, (unsigned)prev_tier, incident, reason ? reason : "-", now_ms);
        }
        return;
    }

    int triggered = 0;
    if (next != prev || next_tier != prev_tier || !g_music.audio_active) {
        triggered = drive_native_music(next_tier, now_ms);
    }
    if (next != prev || next_tier != prev_tier) {
        peo_logf("[DutyMusic] state=%u->%u tier=%u->%u stars=%u ok=%d id=0x%X reason=%s t=%u",
                 (unsigned)prev, (unsigned)next, (unsigned)prev_tier, (unsigned)next_tier,
                 (unsigned)g_music.stars, triggered, incident, reason ? reason : "-", now_ms);
    }
}

void duty_music_init(void) {
    peo_memset(&g_music, 0, sizeof(g_music));
    publish_telemetry();
}

void duty_music_invalidate(void) {
    /* 读档或世界失效后绝不操作旧音频句柄或旧区域元数据指针，仅重置本地状态。 */
    peo_audio_wanted_music_invalidate();
    duty_music_init();
}

void duty_music_shutdown(void) {
    if (g_music.audio_active) {
        (void)peo_audio_wanted_music_stop();
        g_music.audio_active = 0U;
    }
    peo_audio_wanted_music_invalidate();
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
        if (g_music.state != DUTY_MUSIC_OFF || g_music.audio_active) duty_music_invalidate();
        return;
    }
    if (peo_ref_valid(g_music.owner) && !peo_ref_equal(g_music.owner, ctx->player_ref)) {
        duty_music_shutdown();
    }
    g_music.owner = ctx->player_ref;
    if (!cfg->duty_wanted_music || !ctx->player_on_duty || ctx->mission_suspended ||
        ctx->player_wanted_level || peo_ent_is_dead(ctx->player_ref) ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        if (g_music.state != DUTY_MUSIC_OFF || g_music.audio_active)
            apply_state(DUTY_MUSIC_OFF, 0U, (uint8_t)PEO_WANTED_MUSIC_STOP, 0U, ctx->now_ms,
                        ctx->player_wanted_level ? "player_wanted" : "inactive");
        return;
    }

    PeoDutyCase c = {0};
    const PeoPedSnap *p = NULL;
    if (!select_primary_case(ctx, &c, &p)) {
        if (g_music.state != DUTY_MUSIC_OFF || g_music.audio_active)
            apply_state(DUTY_MUSIC_OFF, 0U, (uint8_t)PEO_WANTED_MUSIC_STOP, 0U, ctx->now_ms, "case_closed");
        return;
    }

    uint8_t stars = c.stars > 5U ? 5U : c.stars;
    int combat = peo_ref_valid(ctx->duty_threat) ||
                 (c.visible && (peo_ped_is_shooting(p->ref) ||
                                peo_ped_in_combat_with(p->ref, ctx->player_ref)));
    uint8_t desired = DUTY_MUSIC_OFF;
    const char *reason = "idle";
    if (c.visible) {
        if (stars >= 3U || combat) {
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

    uint8_t desired_tier = tier_for_state(desired, stars);

    if (desired == g_music.state && desired_tier == g_music.tier) {
        g_music.pending_state = desired;
        g_music.pending_tier = desired_tier;
        g_music.pending_ms = ctx->now_ms;
        if (g_music.stars != stars && g_music.state != DUTY_MUSIC_OFF) {
            g_music.stars = stars;
            publish_telemetry();
        }
        /* 若此前因区域配乐表未就绪或外部配乐避让未能起音，每秒重试一次。 */
        if (g_music.state != DUTY_MUSIC_OFF && !g_music.audio_active &&
            ctx->now_ms - g_music.retry_ms >= DUTY_MUSIC_RETRY_MS) {
            if (drive_native_music(desired_tier, ctx->now_ms)) {
                peo_logf("[DutyMusic] retry ok state=%u tier=%u stars=%u id=0x%X t=%u",
                         (unsigned)g_music.state, (unsigned)desired_tier,
                         (unsigned)g_music.stars, c.incident, ctx->now_ms);
            }
        }
        return;
    }

    /* 升级、首次起音或立刻停播（结案/超期）零延迟生效；降级或失视转搜寻经 2 秒防抖避免音乐抽搐。 */
    int immediate = desired == DUTY_MUSIC_OFF ||
                    g_music.state == DUTY_MUSIC_OFF ||
                    (g_music.state == DUTY_MUSIC_SEARCH &&
                     (desired == DUTY_MUSIC_LOW || desired == DUTY_MUSIC_HIGH)) ||
                    (g_music.state == DUTY_MUSIC_LOW && desired == DUTY_MUSIC_HIGH) ||
                    (desired == g_music.state && desired_tier > g_music.tier);
    if (immediate) {
        apply_state(desired, stars, desired_tier, c.incident, ctx->now_ms, reason);
        return;
    }
    if (g_music.pending_state != desired || g_music.pending_tier != desired_tier) {
        g_music.pending_state = desired;
        g_music.pending_tier = desired_tier;
        g_music.pending_ms = ctx->now_ms;
        return;
    }
    if (ctx->now_ms - g_music.pending_ms >= DUTY_MUSIC_DEESCALATE_MS) {
        apply_state(desired, stars, desired_tier, c.incident, ctx->now_ms, reason);
    }
}
