/*
 * 驻留模块统一入口（运行在 GTA VI 主脚本线程，经 0x20000 跳板由 ENTITY::DOES_ENTITY_EXIST 触发）
 */
#include <stdint.h>
#include "ps5_offsets.h"
#include "peo_ipc.h"
#include "crt_mini.h"
#include "engine_patches.h"
#include "game_api.h"
#include "law_events.h"
#include "mod_callvcpd.h"
#include "mod_duty.h"
#include "duty_music.h"
#include "mod_police_ai.h"
#include "mod_npc_crime.h"
#include "mod_callouts.h"
#include "mod_pursuit.h"
#include "pursuit_intercept.h"
#include "pursuit_roadblock.h"
#include "mod_arrest.h"
#include "arrest_scene.h"
#include "mod_gang_hit.h"
#include "mod_interact_call.h"
#include "mod_phone_ui.h"
#include "mod_fpv.h"
#include "mod_hud_gfx.h"
#include "mod_phone_audio.h"
#include "radio_display.h"
#include "radio_case.h"

static volatile uint32_t g_reentry_lock   = 0;
static uint8_t           g_initialized    = 0;
static uint8_t           g_shut_down      = 0;
static uint8_t           g_world_logged   = 0;
static uint32_t          g_last_frame_ms  = 0;
static uint32_t          g_last_tel_ms    = 0;
static PeoFrameCtx       g_frame;
static PeoEntityRef      g_last_player;
static int               g_world_lost;
static uint8_t           g_shutdown_wait_armed    = 0;
static uint32_t          g_shutdown_wait_start_ms = 0;
static uint32_t          g_shutdown_wait_ticks    = 0;

/* 只读现成快照。每个进程最多 16 次定时记录，首次出现其他行人、警员时各跟踪一帧。 */
enum { FIRST_PED = 1, FIRST_COP = 2 };
static struct {
    uint32_t start_ms;
    unsigned next, seen;
    int started;
} startup_trace;

static void startup_log(const PeoFrameCtx *ctx, const char *phase, unsigned first) {
    peo_logf("[Startup] %s ms=%u peds=%d cops=%d inc=%u mission=%u firstPed=%u firstCop=%u",
             phase, ctx->now_ms - startup_trace.start_ms, ctx->ped_count, ctx->cop_count,
             ctx->active_incidents, (unsigned)ctx->mission_suspended,
             (unsigned)!!(first & FIRST_PED), (unsigned)!!(first & FIRST_COP));
}

static unsigned startup_begin(const PeoFrameCtx *ctx) {
    if (!ctx->player_valid) return 0;
    if (!startup_trace.started) {
        startup_trace.started = 1;
        startup_trace.start_ms = ctx->now_ms;
    }
    unsigned present = ctx->cop_count > 0 ? FIRST_COP : 0;
    if (ctx->ped_count > 1 || (ctx->ped_count == 1 && !ctx->peds[0].is_player &&
        peo_ref_valid(ctx->peds[0].ref))) present |= FIRST_PED;
    unsigned first = present & ~startup_trace.seen;
    startup_trace.seen |= present;
    if (first) startup_log(ctx, "before-law", first);
    return first;
}

static void startup_done(const PeoFrameCtx *ctx, unsigned first) {
    static const uint8_t seconds[] = {0, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 22, 24, 30, 45, 60};
    if (!ctx->player_valid || !startup_trace.started) return;
    uint32_t elapsed = ctx->now_ms - startup_trace.start_ms;
    unsigned previous = startup_trace.next;
    /* 长帧、载入和时钟回绕不能一次输出一串过期的路标。 */
    while (startup_trace.next < sizeof(seconds) && elapsed >= seconds[startup_trace.next] * 1000U)
        ++startup_trace.next;
    if (first || startup_trace.next != previous) startup_log(ctx, "done", first);
}

/* 首次取得角色引用时可能仍在读档。仅当同一名玩家连续就绪两秒后提示一次。 */
static void tick_welcome(const PeoFrameCtx *ctx) {
    static PeoEntityRef player;
    static uint32_t since_ms, last_ms;
    static int sent;
    if (sent) return;
    PeoVec3 p = ctx->player_pos;
    if (!ctx->player_valid || !peo_ref_valid(ctx->player_ref) || ctx->mission_suspended ||
        !(p.x > 1.f || p.x < -1.f || p.y > 1.f || p.y < -1.f) ||
        !peo_hud_is_ready() || peo_ent_is_dead(ctx->player_ref)) {
        player = (PeoEntityRef){0};
        return;
    }
    if (!peo_ref_equal(player, ctx->player_ref) || ctx->now_ms - last_ms > 500U) {
        player = ctx->player_ref;
        since_ms = ctx->now_ms;
    }
    last_ms = ctx->now_ms;
    if (ctx->now_ms - since_ms >= 2000U && peo_hud_show_welcome()) {
        sent = 1;
        peo_logf("[PEO %s] 已提交左上角加载提示", PEO_VERSION_STR);
    }
}

/* 复刻 LeonidaLoader 安全检查：验证当前线程存在有效 RAGE scrThread 上下文 (fs:[0] - 0x180 != 0) */
static inline int in_valid_script_thread(void) {
    uint64_t tls_base = 0;
    __asm__ volatile("mov %%fs:0, %0" : "=r"(tls_base));
    if (!tls_base) return 0;
    uint64_t scr_thread = *(const uint64_t *)(uintptr_t)(tls_base - 0x180ULL);
    return (scr_thread != 0ULL) ? 1 : 0;
}

static inline uint32_t atomic_xchg_u32(volatile uint32_t *ptr, uint32_t val) {
    uint32_t ret = val;
    __asm__ volatile("xchgl %0, %1" : "+r"(ret), "+m"(*ptr) : : "memory");
    return ret;
}

static int set_module(PeoControlPage *ctrl, int32_t which, int32_t value) {
    PeoConfig *cfg = &ctrl->cfg;
    if (value != 0 && value != 1) return 0;
    switch (which) {
        case PEO_MOD_VCPD:    cfg->vcpd_enabled = (uint8_t)value; break;
        case PEO_MOD_AI:      cfg->ai_enabled = (uint8_t)value; break;
        case PEO_MOD_CRIME:   cfg->crime_enabled = (uint8_t)value; break;
        case PEO_MOD_PURSUIT: cfg->pursuit_enabled = (uint8_t)value; break;
        case PEO_MOD_ARREST:
            if (value && cfg->arrest_nonlethal_force && !ctrl->threat_hooks_ready) return 0;
            if (!value) mod_arrest_invalidate_snapshot();
            cfg->arrest_enabled = (uint8_t)value;
            break;
        default: return 0;
    }
    return 1;
}

/* 手机应用操作与派发。选人下单与举报改由原生 AI爽窥 直接触发。 */
static int phone_action(PeoControlPage *ctrl, PeoFrameCtx *ctx, int field, int value) {
    PeoConfig *cfg = &ctrl->cfg;
    if (ctx->mission_suspended || peo_ent_is_dead(ctx->player_ref)) return 0;
    if (!cfg->vcpd_enabled && (field <= PH_FAKE || field == PH_CALL)) return 0;
    if (peo_duty_field(field))
        return mod_duty_command(ctx, field, value);
    switch (field) {
        case PH_FPV_START:
        case PH_BODYCAM_START:  return mod_fpv_phone_request(ctx, field == PH_BODYCAM_START, value);
        case PH_STARS:          mod_callvcpd_set_selected_stars((uint8_t)value); break;
        case PH_CRIME:          mod_callvcpd_set_crime_index((uint16_t)value); break;
        case PH_REINFORCE:      cfg->vcpd_max_reinforce = (uint8_t)value; break;
        case PH_DISPATCH:       cfg->vcpd_dispatch_mode = (uint8_t)value; break;
        case PH_SCANNER:        mod_callvcpd_set_scanner_override((uint8_t)value); break;
        case PH_FAKE:           cfg->vcpd_fake_call_enabled = (uint8_t)value; break;
        case PH_REPORT:         return set_module(ctrl, PEO_MOD_CRIME, value);
        case PH_AI:             return set_module(ctrl, PEO_MOD_AI, value);
        case PH_HIDEOUT:        cfg->ai_hideout_cop_conflict = (uint8_t)value; break;
        case PH_PURSUIT:        return set_module(ctrl, PEO_MOD_PURSUIT, value);
        case PH_ARREST:         return set_module(ctrl, PEO_MOD_ARREST, value);
        case PH_GUARD:          cfg->mission_guard_enabled = (uint8_t)value; break;
        case PH_CALLOUT_MASK:
            if (cfg->callout_mask != value) {
                cfg->callout_mask = (uint8_t)value;
                if (!value) mod_callouts_reset(ctx);
            }
            break;
        case PH_CALL:
            if (mod_interact_is_calling() ||
                !mod_interact_begin_vcpd_call(ctx, mod_callvcpd_get_selected_stars(),
                                              cfg->vcpd_crime_index, cfg->vcpd_dispatch_mode)) return 0;
            mod_interact_app_handset(ctx);
            return 1;
        case PH_GANG_ENABLED:   cfg->gang_enabled = (uint8_t)value; break;
        case PH_GANG_SIZE:      cfg->gang_wave_size = (uint8_t)value; break;
        case PH_GANG_REINFORCE: cfg->gang_max_reinforce = (uint8_t)value; break;
        case PH_GANG_WEAPON:    cfg->gang_weapon_tier = (uint8_t)value; break;
        case PH_GANG_AIR:       cfg->gang_air_support = (uint8_t)value; break;
        case PH_GANG_FACTION:     cfg->gang_faction = (uint8_t)value; break;
        case PH_GANG_VEHICLE:     cfg->gang_vehicle_style = (uint8_t)value; break;
        case PH_GANG_HOLD_RADIUS: cfg->gang_hold_radius = (uint8_t)value; break;
        default: return 0;
    }
    return 1;
}

static int32_t gang_order_id(void) {
    int32_t order = mod_gang_hit_order_id();
    return order ? order : mod_interact_gang_order_id();
}

/* 在确认命令前同步开关和计数。切换角色期间不访问上一场景的实体。 */
static void refresh_phone_state(PeoControlPage *ctrl, const PeoFrameCtx *ctx);
#include "duty_panel.h"

static void refresh_phone_state(PeoControlPage *ctrl, const PeoFrameCtx *ctx) {
    PeoTelemetry *tel = &ctrl->tel;
    const PeoConfig *cfg = &ctrl->cfg;
    int valid = ctx->player_valid && !ctrl->shutdown_req;
    tel->vcpd_active_anchors = valid ? mod_callvcpd_active_anchor_count() : 0;
    tel->gang_active_members = valid ? mod_gang_hit_active_members() : 0;
    tel->gang_wave_current   = valid ? mod_gang_hit_current_wave() : 0;
    /* 先在脚本线程完整生成列表，避免宿主读到正在枚举的半张警情表。 */
    PeoPhoneState next = tel->phone;
    int32_t *v = next.value;
    v[PH_STARS]          = mod_callvcpd_get_selected_stars();
    v[PH_CRIME]          = cfg->vcpd_crime_index;
    v[PH_REINFORCE]      = cfg->vcpd_max_reinforce;
    v[PH_DISPATCH]       = cfg->vcpd_dispatch_mode;
    v[PH_SCANNER]        = mod_callvcpd_get_scanner_override();
    v[PH_FAKE]           = cfg->vcpd_fake_call_enabled;
    v[PH_REPORT]         = cfg->crime_enabled;
    v[PH_AI]             = cfg->ai_enabled;
    v[PH_HIDEOUT]        = cfg->ai_hideout_cop_conflict;
    v[PH_PURSUIT]        = cfg->pursuit_enabled;
    v[PH_ARREST]         = cfg->arrest_enabled;
    v[PH_GUARD]          = cfg->mission_guard_enabled;
    v[PH_GANG_ENABLED]   = cfg->gang_enabled;
    v[PH_GANG_SIZE]      = cfg->gang_wave_size;
    v[PH_GANG_REINFORCE] = cfg->gang_max_reinforce;
    v[PH_GANG_WEAPON]    = cfg->gang_weapon_tier;
    v[PH_GANG_FACTION]   = cfg->gang_faction;
    v[PH_GANG_AIR]         = cfg->gang_air_support;
    v[PH_GANG_VEHICLE]     = cfg->gang_vehicle_style;
    v[PH_GANG_HOLD_RADIUS] = cfg->gang_hold_radius;
    v[PH_VCPD_ENABLED]   = cfg->vcpd_enabled;
    v[PH_SUSPENDED]      = !valid || !cfg->vcpd_phone_app_enabled || ctx->mission_suspended ||
                           peo_ent_is_dead(ctx->player_ref);
    v[PH_CALLING]        = valid && mod_interact_is_calling();
    v[PH_PHOTO_STAGE]    = 0;
    v[PH_PHOTO_COUNT]    = 0;
    v[PH_WANTED]         = valid ? ctx->player_wanted_level : 0;
    v[PH_ANCHORS]        = (int32_t)tel->vcpd_active_anchors;
    v[PH_MEMBERS]        = valid && mod_gang_hit_order_id() ? (int32_t)tel->gang_active_members : 0;
    v[PH_WAVE]           = valid && mod_gang_hit_order_id() ? (int32_t)tel->gang_wave_current : 0;
    v[PH_GANG_ACTIVE]    = valid && mod_gang_hit_order_id() != 0;
    v[PH_GANG_ORDER_ID]  = valid ? gang_order_id() : 0;
    v[PH_GANG_CURRENT]   = valid && mod_gang_hit_order_id() ? mod_gang_hit_faction() : 0;
    v[PH_GANG_PHASE]     = valid ? mod_gang_hit_order_phase() : PEO_GANG_PHASE_IDLE;
    v[PH_SCANNER_ACTIVE] = valid && tel->scanner_active;
    if (valid) v[PH_ENGLISH] = !peo_language_chinese();
    mod_callouts_publish(ctx, &next);
    mod_duty_publish(ctx, &next);
    mod_hud_gfx_set_duty_takeover(mod_duty_switching(), mod_duty_officer_seq());
    mod_hud_gfx_set_duty(&next);
    /* Reserved for 1.42.0 clients. Only the game scanner may play duty audio. */
    v[PH_DUTY_RADIO] = 0;
    if (cfg->fruitbasket_enabled) mod_fpv_phone_publish(ctx, &next);
    tel->phone = next;
    dp_publish(ctx, v);
}

static int remote_action(PeoControlPage *ctrl, PeoFrameCtx *ctx,
                         uint32_t cmd, int32_t a, int32_t b) {
    if (cmd == PEO_CMD_SHUTDOWN) {
        __atomic_store_n(&ctrl->shutdown_req, 1U, __ATOMIC_RELEASE);
        return 1;
    }
    if (!ctx->player_valid || ctrl->shutdown_req) return 0;
    if (cmd == PEO_CMD_PHONE) {
        if (!ctrl->cfg.fruitbasket_enabled || !ctrl->cfg.vcpd_phone_app_enabled ||
            !peo_phone_valid(a, b)) return 0;
        /* 撤销也可在任务暂停时清理，行为与网页一致。 */
        if (a == PH_CANCEL) cmd = PEO_CMD_CANCEL_VCPD;
        else if (a == PH_GANG_CANCEL) {
            /* The published snapshot may still describe the previous order. */
            if (b != gang_order_id()) return 0;
            cmd = PEO_CMD_GANG_CANCEL;
        } else return phone_action(ctrl, ctx, a, b);
    }
    if (cmd == PEO_CMD_CANCEL_VCPD) {
        mod_interact_cancel_pending(ctx, 0);
        mod_callvcpd_cancel_all(ctx);
        return 1;
    }
    if (cmd == PEO_CMD_GANG_CANCEL) {
        if (mod_interact_gang_order_id()) mod_interact_cancel_pending(ctx, 1);
        else mod_gang_hit_cancel_all(ctx);
        return 1;
    }
    if (ctx->mission_suspended) return 0;
    PeoConfig *cfg = &ctrl->cfg;
    switch (cmd) {
        case PEO_CMD_CALL_VCPD:
            return a >= 1 && a <= 5 && mod_callvcpd_dispatch(ctx, a, b);
        case PEO_CMD_SET_SCANNER:
            if (a < 0 || a > 2 || !cfg->vcpd_enabled) return 0;
            mod_callvcpd_set_scanner_override((uint8_t)a);
            return 1;
        case PEO_CMD_SET_MODULE:
            return set_module(ctrl, a, b);
        default: return 0;
    }
}

static void handle_remote_commands(PeoControlPage *ctrl, PeoFrameCtx *ctx) {
    uint32_t seq = __atomic_load_n(&ctrl->cmd_seq, __ATOMIC_ACQUIRE);
    if (seq == ctrl->cmd_ack) return;
    int expired = ctrl->cmd_type == PEO_CMD_PHONE &&
                  __atomic_load_n(&ctrl->expired_phone_seq, __ATOMIC_ACQUIRE) == seq;
    int accepted = !expired && remote_action(ctrl, ctx, ctrl->cmd_type, ctrl->cmd_arg0, ctrl->cmd_arg1);
    if (ctrl->cmd_type == PEO_CMD_PHONE && ctrl->cmd_arg0 == PH_DUTY_GARAGE)
        peo_logf("[Garage] phone accepted=%d expired=%d suspended=%d active=%d",
                 accepted, expired, ctx->mission_suspended, ctx->player_on_duty);
    refresh_phone_state(ctrl, ctx);
    ctrl->cmd_rejected = accepted ? 0 : seq;
    __atomic_store_n(&ctrl->cmd_ack, seq, __ATOMIC_RELEASE);
}

/* A missing HUD can interrupt a call for one sample. Keep the IDs dormant
 * until the same player comes back. Never stop a recycled ID in a new world. */
static void release_phone_audio(void) {
    if (!g_frame.player_valid || (g_world_lost && !peo_ref_equal(g_last_player, g_frame.player_ref)))
        mod_phone_audio_invalidate();
    else
        mod_phone_audio_shutdown();
}

static void shutdown_all_modules(PeoControlPage *ctrl) {
    if (g_shut_down) return;
    mod_arrest_invalidate_snapshot();
    dp_reset();
    mod_duty_reset(&g_frame);
    mod_callouts_reset(&g_frame);
    g_frame.player_on_duty = 0;
    mod_fpv_reset();
    mod_phone_ui_shutdown();
    if (g_initialized && peo_ref_valid(g_last_player) && !g_frame.player_valid) {
        /* 读档/黑屏期间按真实游戏时间等待最多 1.5s 恢复实体清理；若读档期间时钟冻结则用 200 次调用兜底 */
        uint32_t now_ms = peo_game_time_ms();
        if (!g_shutdown_wait_armed) {
            g_shutdown_wait_armed = 1;
            g_shutdown_wait_start_ms = now_ms;
            g_shutdown_wait_ticks = 1;
            return;
        }
        ++g_shutdown_wait_ticks;
        if (now_ms - g_shutdown_wait_start_ms < 1500U && g_shutdown_wait_ticks < 200U) return;
        peo_logf("[PEO_PS5] 读档期等待玩家恢复超时 (dt=%ums ticks=%u)，跳过实体原生清理并立即完成卸载",
                 now_ms - g_shutdown_wait_start_ms, g_shutdown_wait_ticks);
    } else {
        g_shutdown_wait_armed = 0;
        g_shutdown_wait_ticks = 0;
    }
    g_shut_down = 1;
    if (g_initialized && g_frame.player_valid) {
        peo_law_release_player_shield(&g_frame);
        mod_interact_call_shutdown(&g_frame);
        release_phone_audio();
        duty_music_shutdown();
        mod_hud_gfx_shutdown();
        mod_gang_hit_shutdown(&g_frame);
        mod_arrest_shutdown(&g_frame);
        arrest_scene_shutdown();
        pursuit_roadblock_reset(&g_frame);
        pursuit_intercept_reset();
        mod_pursuit_shutdown(&g_frame);
        mod_npc_crime_shutdown(&g_frame);
        mod_police_ai_shutdown(&g_frame);
        mod_callvcpd_shutdown(&g_frame);
    } else {
        mod_phone_audio_invalidate();
        duty_music_invalidate();
        mod_hud_gfx_invalidate();
    }
    ctrl->tel.resident_alive = 0;
    refresh_phone_state(ctrl, &g_frame);
    peo_logf("[PEO_PS5] 驻留模块已完成全部实体与 Blip 清理");
    peo_set_status("脚本清理完成");
    __atomic_store_n(&ctrl->script_cleanup_done, 1U, __ATOMIC_RELEASE);
}

/* 停机只刷新清理所需的快照。正常 LAW 帧会重试派警、升星并登记现场。 */
static void shutdown_from_script(PeoControlPage *ctrl) {
    if (g_initialized && peo_ref_valid(g_last_player)) {
        peo_frame_refresh(&g_frame);
        if (!g_frame.player_valid || !peo_ref_equal(g_frame.player_ref, g_last_player))
            peo_law_frame_begin(NULL);
    }
    shutdown_all_modules(ctrl);
}

/* 先切换镜头再提交本帧 HUD，避免编号滞后一帧。主循环间隔内仅步进已启动的镜头。 */
static void tick_camera_and_hud(PeoControlPage *ctrl, uint32_t now_ms, int fresh_snapshot) {
    if (fresh_snapshot || mod_fpv_active()) {
        ctrl->tel.script_stage = mod_fpv_is_bodycam() ? PEO_STAGE_BODYCAM : PEO_STAGE_FPV;
        mod_fpv_tick(&g_frame, now_ms);
    }
    ctrl->tel.script_stage = PEO_STAGE_HUD;
    /* The latest completed caption can be drawn between world snapshots.
     * Keep all scene and person queries on the regular business tick. */
    peo_radio_display(ctrl, now_ms, g_frame.player_valid && !g_frame.mission_suspended);
    if (fresh_snapshot) {
        static uint32_t sampled;
        int want_card = radio_card_live || g_frame.player_on_duty;
        if (want_card && (!sampled || now_ms-sampled>=250U)) {
            static PeoRadioCase snapshot;
            uint32_t previous=sampled && !snapshot.player_wanted ? snapshot.key : 0;
            radio_case_snapshot(&g_frame,&snapshot,previous);
            mod_hud_radio_case(&snapshot,now_ms);
            sampled=now_ms;
        }
        if (!want_card) sampled=0;
    }
    if (g_frame.player_valid && !g_frame.mission_suspended)
        mod_hud_gfx_draw_frame(now_ms);
}

__attribute__((section(".text.entry"), visibility("default")))
void peo_on_script_tick(void) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC || ctrl->version != PEO_CTRL_VERSION) return;
    if (!in_valid_script_thread()) return;

    /* 原子重入保护：防止我们内部调用 ENTITY::DOES_ENTITY_EXIST 递归重入 */
    if (atomic_xchg_u32(&g_reentry_lock, 1U) != 0U) return;

    if (g_shut_down || (!__atomic_load_n(&ctrl->startup_complete, __ATOMIC_ACQUIRE) &&
                        !ctrl->shutdown_req)) {
        atomic_xchg_u32(&g_reentry_lock, 0U);
        return;
    }
    if (ctrl->shutdown_req) {
        ctrl->tel.script_stage = PEO_STAGE_SHUTDOWN;
        shutdown_from_script(ctrl);
        atomic_xchg_u32(&g_reentry_lock, 0U);
        return;
    }

    ctrl->tel.script_stage = PEO_STAGE_HUD;
    uint32_t now_ms = peo_game_time_ms();
    /* 最小节流 50ms (~20Hz)，既保持响应又不增加每帧主循环负担 */
    if (g_initialized && (now_ms - g_last_frame_ms < 50U)) {
        mod_phone_ui_panel_frame(&g_frame, now_ms);
        tick_camera_and_hud(ctrl, now_ms, 0);
        ctrl->tel.script_stage = PEO_STAGE_IDLE;
        atomic_xchg_u32(&g_reentry_lock, 0U);
        return;
    }
    g_last_frame_ms = now_ms;

    if (!g_initialized) {
        ctrl->tel.script_stage = PEO_STAGE_WORLD;
        g_initialized = 1;
        peo_rand_seed(now_ms ^ (uint32_t)(ctrl->resident_base >> 12));
        mod_callvcpd_init();
        mod_duty_reset(NULL);
        duty_music_init();
        mod_callouts_reset(NULL);
        mod_police_ai_init();
        mod_npc_crime_init();
        mod_pursuit_init();
        pursuit_intercept_reset();
        pursuit_roadblock_init();
        mod_arrest_init();
        arrest_scene_init();
        mod_gang_hit_init();
        mod_hud_gfx_init();
        mod_phone_audio_init();
        mod_interact_call_init();
        mod_phone_ui_init();
        refresh_phone_state(ctrl, &g_frame);
        uint8_t pcnt = peo_patches_verify_in_memory();
        ctrl->tel.resident_alive = 1;
        peo_logf("[PEO %s] 驻留模块已上线 base=0x%llx patches=%u/3",
                 PEO_VERSION_STR, (unsigned long long)ctrl->resident_base, (unsigned)pcnt);
        peo_set_status("PEO " PEO_VERSION_STR " 已运行 (等待进入游戏画面)");
        /* 首帧仅完成轻量初始化并立即返回，确保上线日志先刷盘再进入后续帧循环 */
        ctrl->tel.script_stage = PEO_STAGE_IDLE;
        atomic_xchg_u32(&g_reentry_lock, 0U);
        return;
    }

    ctrl->tel.script_stage = PEO_STAGE_SNAPSHOT;
    peo_frame_refresh(&g_frame);
    mod_duty_update(&g_frame);
    /* 任务前记录本帧游戏时间，避免最后一次阶段采样落后一个遥测周期。 */
    ctrl->tel.game_time_ms = g_frame.now_ms;
    if (ctrl->cfg.vcpd_phone_app_enabled && ctrl->cfg.fruitbasket_enabled) {
        /* This snapshot only tells Radio when the world is available.
         * Dispatch audio has no dependence on nearby characters. */
        if (!ctrl->tel.radio.seq || g_frame.now_ms - ctrl->tel.radio.now_ms >= 100U) {
            PeoRadioBatch sample = { .seq = ctrl->tel.radio.seq + 1, .now_ms = g_frame.now_ms,
                .suspended = !g_frame.player_valid || g_frame.mission_suspended };
            if (!sample.seq) sample.seq = 1;
            if ((radio_channels & 1u) && !sample.suspended)
                sample.tuning = peo_car_radio(g_frame.player_ref);
            ctrl->tel.radio = sample;
        }
    }
    unsigned first = startup_begin(&g_frame);
    ctrl->tel.script_stage = PEO_STAGE_LAW;
    peo_law_restore_targets(&g_frame);
    peo_law_frame_begin(&g_frame);
    peo_law_update_player_shield(&g_frame);
    ctrl->tel.script_stage = PEO_STAGE_WORLD;
    tick_welcome(&g_frame);
    if (!g_frame.player_valid) {
        peo_radio_display(ctrl, g_frame.now_ms, 0);
        dp_reset();
        peo_law_release_player_shield(&g_frame);
        duty_music_invalidate();
        if (peo_ref_valid(g_last_player)) g_world_lost = 1;
        mod_callouts_reset(&g_frame);
        mod_arrest_invalidate_snapshot();
        arrest_scene_shutdown();
        mod_fpv_reset();
        mod_interact_invalidate();
        mod_hud_gfx_invalidate();
        mod_phone_ui_suspend();
        mod_police_ai_tick(&g_frame);
        /* 保留 Blip、加载请求和车辆的所有权，等脚本上下文恢复再回收。 */
        handle_remote_commands(ctrl, &g_frame);
        refresh_phone_state(ctrl, &g_frame);
        ctrl->tel.mission_suspended = 1;
        ctrl->tel.tick_count++;
        ctrl->tel.script_stage = PEO_STAGE_IDLE;
        atomic_xchg_u32(&g_reentry_lock, 0U);
        return;
    }

    if (g_world_lost || (peo_ref_valid(g_last_player) &&
                         !peo_ref_equal(g_last_player, g_frame.player_ref))) {
        if (g_frame.duty_handoff && !g_world_lost) {
            /* 执勤真实警员接管或阵亡换警：保留全场案件、追逐、路障与无线电面板 */
            mod_fpv_reset();
            mod_interact_call_shutdown(&g_frame);
            peo_logf("[PEO] 执勤无缝换人续接完成 new_ref=%llX/%llX",
                     (unsigned long long)g_frame.player_ref.lo,
                     (unsigned long long)g_frame.player_ref.hi);
        } else {
            dp_reset();
            peo_law_release_player_shield(&g_frame);
            mod_arrest_invalidate_snapshot();
            arrest_scene_shutdown();
            mod_fpv_reset();
            mod_phone_ui_suspend();
            mod_interact_call_shutdown(&g_frame);
            release_phone_audio();
            duty_music_invalidate();
            mod_hud_gfx_invalidate();
            mod_phone_audio_init();
            /* Shutdown cleared interaction state. A canceled handset CREATE may
             * still finish within its original window for this same player. */
            pursuit_roadblock_reset(&g_frame);
            pursuit_intercept_reset();
            mod_pursuit_shutdown(&g_frame);
            mod_callouts_reset(&g_frame);
            mod_npc_crime_shutdown(&g_frame);
            mod_police_ai_shutdown(&g_frame);
            mod_gang_hit_shutdown(&g_frame);
            mod_arrest_shutdown(&g_frame);
            arrest_scene_shutdown();
            mod_callvcpd_shutdown(&g_frame);
        }
        g_world_lost = 0;
    }
    g_last_player = g_frame.player_ref;
    if (g_frame.mission_suspended) {
        mod_arrest_invalidate_snapshot();
        arrest_scene_shutdown();
    }

    if (!g_world_logged) {
        g_world_logged = 1;
        peo_logf("[PEO %s] 首帧世界就绪: peds=%d cops=%d inc=%u pos=(%.1f,%.1f,%.1f)",
                 PEO_VERSION_STR, g_frame.ped_count, g_frame.cop_count,
                 g_frame.active_incidents,
                 (double)g_frame.player_pos.x,
                 (double)g_frame.player_pos.y,
                 (double)g_frame.player_pos.z);
        const char *mode = !ctrl->cfg.vcpd_phone_app_enabled ? "手机已关闭" :
                           ctrl->cfg.fruitbasket_enabled ? "FruitBasket 模式" : "独立手机模式";
        peo_set_status("PEO " PEO_VERSION_STR " 已运行 (%s)", mode);
    }

    handle_remote_commands(ctrl, &g_frame);

    if (ctrl->shutdown_req) {
        ctrl->tel.script_stage = PEO_STAGE_SHUTDOWN;
        shutdown_all_modules(ctrl);
        atomic_xchg_u32(&g_reentry_lock, 0U);
        return;
    }

    /* 按依赖顺序步进模块、拍照与通话与手机应用 */
    ctrl->tel.script_stage = PEO_STAGE_PHONE;
    if (first) peo_logf("[Startup] before-phone");
    mod_phone_ui_script_tick(&g_frame);
    dp_input(ctrl, &g_frame, mod_phone_ui_take_panel());
    if (first) peo_logf("[Startup] before-interact");
    mod_phone_audio_tick(g_frame.now_ms);
    mod_interact_call_tick(&g_frame);
    if (first) peo_logf("[Startup] before-vcpd");
    mod_callvcpd_tick(&g_frame);
    tick_camera_and_hud(ctrl, g_frame.now_ms, 1);
    ctrl->tel.script_stage = PEO_STAGE_GANG;
    if (first) peo_logf("[Startup] before-gang");
    mod_gang_hit_tick(&g_frame);
    /* 先认领配对，避免同帧警察 AI 和追捕给同一人改派任务。 */
    ctrl->tel.script_stage = PEO_STAGE_ARREST;
    arrest_scene_tick(g_frame.now_ms);
    if (first) peo_logf("[Startup] before-arrest");
    mod_arrest_tick(&g_frame);
    ctrl->tel.script_stage = PEO_STAGE_POLICE;
    if (first) peo_logf("[Startup] before-police");
    mod_police_ai_tick(&g_frame);
    ctrl->tel.script_stage = PEO_STAGE_CALLOUTS;
    mod_callouts_tick(&g_frame);
    ctrl->tel.script_stage = PEO_STAGE_CRIME;
    if (first) peo_logf("[Startup] before-crime");
    mod_npc_crime_tick(&g_frame);
    ctrl->tel.script_stage = PEO_STAGE_PURSUIT;
    if (first) peo_logf("[Startup] before-pursuit");
    mod_pursuit_tick(&g_frame);
    ctrl->tel.script_stage = PEO_STAGE_INTERCEPT;
    pursuit_intercept_tick(&g_frame, &ctrl->cfg);
    pursuit_roadblock_tick(&g_frame, &ctrl->cfg);
    ctrl->tel.script_stage = PEO_STAGE_DUTY;
    duty_music_tick(&g_frame, &ctrl->cfg);
    ctrl->tel.script_stage = PEO_STAGE_STATUS;
    startup_done(&g_frame, first);

    /* 每 250ms 刷新共享控制页遥测数据 */
    ctrl->tel.tick_count++;
    if (now_ms - g_last_tel_ms >= 250U) {
        g_last_tel_ms = now_ms;
        ctrl->tel.resident_alive        = 1;
        ctrl->tel.mission_suspended     = g_frame.mission_suspended;
        ctrl->tel.player_wanted_level   = g_frame.player_wanted_level;
        ctrl->tel.active_blue_circles   = g_frame.active_incidents;
        refresh_phone_state(ctrl, &g_frame);
        ctrl->tel.crime_reports_total   = mod_npc_crime_report_total();
        ctrl->tel.ai_engaged_cops       = mod_police_ai_engaged_count();
        ctrl->tel.pursuit_active_count  = mod_pursuit_active_count();
        ctrl->tel.arrest_active_sessions= mod_arrest_active_count();
        ctrl->tel.last_ped_pool_count   = (uint32_t)g_frame.ped_count;
        ctrl->tel.last_cop_count        = (uint32_t)g_frame.cop_count;
    }

    ctrl->tel.script_stage = PEO_STAGE_IDLE;
    atomic_xchg_u32(&g_reentry_lock, 0U);
}
