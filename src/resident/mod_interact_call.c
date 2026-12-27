/* AI爽窥 拟真扫描选人与拟真接打电话派发。
 * 1. AI爽窥（UIApp 0x85F484DE）路人扫描路径（对齐车辆扫描体验）：
 *    瞄准 85m 内有视线有效路人 -> 播提示音并亮起专属人物扫描准星 ->
 *    按住 R1 不放完成分析（900ms 进度条）-> 正式选中 ->
 *    按 × 举报或 □ 进入打人、绑架、占点子菜单。
 * 2. 滴滴打人按 × 拟真接打电话演出（无自拟中文台词字幕，全用游戏原版语音）：
 *    自动收枪 -> 举手机贴耳 + 原厂铃声 + 右下角原厂风格通话标识 ->
 *    接通 -> 杰森第1句原版语音 -> 对方帮派第1句原版语音 ->
 *    杰森第2句原版语音 -> 对方帮派第2句原版语音 ->
 *    原厂挂断音 + 放下手机 + 熄灭右下角标识 -> 正式派车算作接单成功。 */
#include "mod_interact_call.h"
#include "ps5_offsets.h"
#include "crime_catalog.h"
#include "mod_callvcpd.h"
#include "mod_gang_hit.h"
#include "mod_hud_gfx.h"
#include "mod_phone_audio.h"

#define CALL_VCPD_DURATION_MS     3200U
#define PHONE_RAISE_MS            1500U
#define WAINK_ENTER_GUARD_MS      220U
#define WAINK_HUD_REPEAT_MS       1200U
#define WAINK_DETECT_SFX_CD_MS    280U
#define WAINK_ANALYZE_MS          900U
#define WAINK_MAX_DIST            PEO_CAMERA_RANGE
#define WAINK_LOCK_RADIUS         0.115f /* 新侦测准星半径（16:9 归一化屏幕坐标） */
#define WAINK_HOLD_RADIUS         0.165f /* 滞回半径，防轻微晃动中断分析 */
#define WAINK_HOLD_WEIGHT         0.50f
#define WAINK_CENTER_RADIUS       0.040f
#define WAINK_PROJECT_GRACE_MS    150U

#define GANG_RING_MIN_MS          1400U
#define GANG_RING_MAX_MS          2200U
#define GANG_JASON_MIN_MS         750U
#define GANG_JASON_MAX_MS         3600U
#define GANG_REMOTE_SPEAK_MS      1950U
#define GANG_PAUSE_BETWEEN_MS     320U
#define GANG_HANGUP_MS            520U
#define HIT_TARGET_GRACE_MS       1500U

enum HandsetState { PHONE_IDLE, PHONE_RAISING, PHONE_OWNED, PHONE_APP, PHONE_RELEASED };
enum PeoCallKind  { CALL_KIND_NONE, CALL_KIND_FAKE_POLICE, CALL_KIND_VCPD_APP, CALL_KIND_GANG_HIT, CALL_KIND_GANG_KIDNAP, CALL_KIND_GANG_HOLD };

static inline int is_gang_call_kind(uint8_t kind) {
    return (kind == CALL_KIND_GANG_HIT || kind == CALL_KIND_GANG_KIDNAP || kind == CALL_KIND_GANG_HOLD) ? 1 : 0;
}

enum WainkScanStage {
    WAINK_STAGE_IDLE = 0,
    WAINK_STAGE_DETECTED,
    WAINK_STAGE_ANALYZING,
    WAINK_STAGE_SELECTED,
    WAINK_STAGE_GANG_SUBMENU
};

enum GangCallStage {
    GANG_STAGE_DIALING = 0,
    GANG_STAGE_JASON_1,
    GANG_STAGE_GANG_1,
    GANG_STAGE_JASON_2,
    GANG_STAGE_GANG_2,
    GANG_STAGE_HANGUP
};

typedef struct {
    PeoEntityRef ref;
    uint32_t     slot;
} CallTarget;

typedef struct PeoPhoneCallState {
    int32_t      gang_order_id;
    uint8_t      active, kind, stars, dispatch_mode;
    uint16_t     crime_idx;
    uint8_t      handset, app_state, ear_requests, at_ear;
    uint8_t      gang_stage, line_spoken, line_done_wait, holster_sent;
    uint32_t     gang_voice;
    uint32_t     requested_ms, retry_ms, set_ms;
    uint32_t     start_ms, stage_ms, done_ms;
    uint32_t     prev_hw_btns;
    PeoEntityRef owner_ref;
    CallTarget   target;
    PeoVec3      hold_pos;
    uint32_t     missing_ms;
    uint8_t      has_target, target_missing;
} PeoPhoneCallState;

typedef struct PeoWainkState {
    uint8_t      active;
    uint8_t      stage;
    uint8_t      hl_on;
    uint8_t      hl_mode;
    uint32_t     enter_ms;
    uint32_t     analyze_start_ms;
    uint32_t     last_seen_ms;
    uint32_t     hud_ms;
    uint32_t     last_sfx_ms;
    uint32_t     prev_btns;
    PeoEntityRef owner_ref;
    PeoEntityRef hl_ref;
    uint32_t     hl_slot;
    PeoVec3      sub_pos;
} PeoWainkState;

static PeoPhoneCallState g_call;
static PeoWainkState     g_waink;
static uint32_t          g_calling;

/* CREATE 可延迟数帧才产生任务。已取消的请求仅在同一角色的
 * 1500ms 创建窗口内清理；不重复创建，也不接管其他手机模式。 */
static struct {
    PeoEntityRef owner;
    void        *owner_ptr;
    uint32_t     requested_ms;
} g_late;

/* A missing HUD can invalidate a single sample. Keep only the information
 * needed to undo our visual changes, never an actionable call or order. */
typedef struct {
    PeoEntityRef owner;
    uint32_t     requested_ms;
    uint8_t      handset, app_state, ear_requests, at_ear;
} HandsetCleanup;

static struct {
    void           *player_ptr;
    uint32_t        last_valid_ms;
    PeoEntityRef    scan_owner;
    CallTarget      highlight;
    HandsetCleanup  phone;
} g_interrupted;

enum CallTargetState { CALL_TARGET_INVALID, CALL_TARGET_MISSING, CALL_TARGET_READY };

static int protected_call_slot(uint32_t slot) {
    /* 放开无限制扫描选人：仅排除玩家本人与 callVCPD 隐身锚点 */
    return peo_is_local_player_slot(slot) || peo_is_virtual_anchor_slot(slot);
}

/* 只把实体暂时不可见或尚未解析到地址作为缺样。地址无效、代际变化、
 * 非 Ped 类型和玩家自身都是明确拒绝，不允许改用同槽或附近的其他人。 */
static enum CallTargetState inspect_call_target(const PeoFrameCtx *ctx, CallTarget *target) {
    PeoEntityRef ref = target->ref;
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !peo_ref_valid(ref) ||
        peo_ref_equal(ref, ctx->player_ref))
        return CALL_TARGET_INVALID;
    if (target->slot && protected_call_slot(target->slot)) return CALL_TARGET_INVALID;
    if (!peo_ent_exists(ref)) return CALL_TARGET_MISSING;
    if (peo_ent_is_dead(ref)) return CALL_TARGET_INVALID;

    void *ptr = peo_resolve_entity_ref(&ref);
    if (!ptr) return CALL_TARGET_MISSING;
    if ((uintptr_t)ptr < 0x10000ULL || (uintptr_t)ptr >= 0x0000800000000000ULL ||
        ptr == ctx->player_ptr || *(const uint8_t *)((const uint8_t *)ptr + OFF_ENTITY_TYPE_BYTE) != 3U)
        return CALL_TARGET_INVALID;

    uint32_t slot = peo_entity_slot(ptr);
    if (!slot || (target->slot ? target->slot != slot : protected_call_slot(slot)))
        return CALL_TARGET_INVALID;
    target->slot = slot;
    return CALL_TARGET_READY;
}

int mod_interact_valid_target(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    CallTarget target = {ref, 0};
    return inspect_call_target(ctx, &target) == CALL_TARGET_READY;
}

static int start_call_common(const PeoFrameCtx *ctx, uint8_t kind, CallTarget target,
                             uint8_t stars, uint16_t crime_idx, uint8_t dispatch_mode);

static void release_highlight(const PeoFrameCtx *ctx, PeoEntityRef owner, CallTarget target) {
    if (!ctx || !ctx->player_valid || !peo_ref_equal(ctx->player_ref, owner) ||
        !target.slot || !peo_ref_valid(target.ref) || !peo_ent_exists(target.ref)) return;
    void *ped = peo_resolve_entity_ref(&target.ref);
    if (ped && peo_entity_slot(ped) == target.slot)
        peo_ent_set_highlight(target.ref, 0, 0.0f, 0.0f, 0.0f, 0.0f);
}

static void waink_clear_target(const PeoFrameCtx *ctx) {
    if (g_waink.hl_on)
        release_highlight(ctx, g_waink.owner_ref, (CallTarget){g_waink.hl_ref, g_waink.hl_slot});
    g_waink.stage            = WAINK_STAGE_IDLE;
    g_waink.hl_on            = 0U;
    g_waink.hl_mode          = 0U;
    g_waink.hl_ref           = (PeoEntityRef){0};
    g_waink.hl_slot          = 0U;
    g_waink.analyze_start_ms = 0U;
    g_waink.last_seen_ms     = 0U;
    g_waink.hud_ms           = 0U;
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_NONE, 0.0f, 0U);
}

static void waink_stop(const PeoFrameCtx *ctx) {
    waink_clear_target(ctx);
    if (g_waink.active) {
        peo_logf("[WAiNK] 退出 AI爽窥 人物扫描");
    }
    peo_memset(&g_waink, 0, sizeof(g_waink));
}

static void waink_apply_stage_highlight(PeoEntityRef ref, uint8_t stage, uint8_t color_mode) {
    if (stage == WAINK_STAGE_DETECTED) {
        peo_ent_set_highlight(ref, 1, 0.45f, 0.90f, 1.0f, 0.92f);  /* 侦测待分析：柔和青白 */
    } else if (stage == WAINK_STAGE_ANALYZING) {
        peo_ent_set_highlight(ref, 1, 1.0f, 0.68f, 0.16f, 1.0f);   /* 按住 R1 分析中：亮金橙 */
    } else if (stage == WAINK_STAGE_SELECTED) {
        if (color_mode == 0U) {
            peo_ent_set_highlight(ref, 1, 0.25f, 0.96f, 0.52f, 1.0f); /* 双可用已选中：高亮翠绿 */
        } else if (color_mode == 1U) {
            peo_ent_set_highlight(ref, 1, 1.0f, 0.24f, 0.18f, 1.0f);  /* 仅滴滴可用：亮红 */
        } else if (color_mode == 2U) {
            peo_ent_set_highlight(ref, 1, 0.22f, 0.62f, 1.0f, 1.0f);  /* 仅 VCPD 举报：警蓝 */
        } else {
            peo_ent_set_highlight(ref, 1, 0.65f, 0.65f, 0.65f, 0.85f);
        }
    }
}

static void waink_show_hud(const PeoFrameCtx *ctx, uint8_t stage, float dist,
                           int can_gang, int can_vcpd, int gang_busy, int target_wanted) {
    char msg[128];
    int meters = (int)(dist + 0.5f);
    if (meters < 1) meters = 1;
    g_waink.hud_ms = ctx->now_ms;

    if (stage == WAINK_STAGE_DETECTED) {
        peo_snprintf(msg, sizeof(msg), "侦测人物 (%dm)  按住 R1 约0.9秒分析", meters);
        peo_hud_show_text(msg);
        return;
    }
    if (stage == WAINK_STAGE_ANALYZING) {
        peo_snprintf(msg, sizeof(msg), "分析中 (%dm)  继续按住 R1，松开重置", meters);
        peo_hud_show_text(msg);
        return;
    }

    if (ctx->player_on_duty) {
        int zh = peo_language_chinese();
        const char *action = can_vcpd ? (zh ? "叉键 VCPD 举报" : "X Report to VCPD") :
                             target_wanted ? (zh ? "目标已被通缉" : "Already wanted") :
                             (zh ? "无法举报此目标" : "Cannot report this person");
        peo_snprintf(msg, sizeof(msg), zh ? "执勤中 (%dm)  %s" : "On duty (%dm)  %s", meters, action);
        peo_hud_show_text(msg);
        return;
    }

    if (stage == WAINK_STAGE_GANG_SUBMENU) {
        peo_snprintf(msg, sizeof(msg), "滴滴子菜单 (%dm)  叉键打人  三角键绑架  方块键占点  圆圈键返回", meters);
        peo_hud_show_text(msg);
        return;
    }

    if (can_gang && can_vcpd) {
        peo_snprintf(msg, sizeof(msg), "已选中 (%dm)  叉键VCPD举报  方块键滴滴打人", meters);
    } else if (can_gang) {
        peo_snprintf(msg, sizeof(msg), "已选中 (%dm)  方块键滴滴打人", meters);
    } else if (can_vcpd) {
        if (gang_busy) {
            peo_snprintf(msg, sizeof(msg), "已选中 (%dm)  叉键VCPD举报  (滴滴进行中)", meters);
        } else {
            peo_snprintf(msg, sizeof(msg), "已选中 (%dm)  叉键VCPD举报", meters);
        }
    } else if (gang_busy && target_wanted) {
        peo_snprintf(msg, sizeof(msg), "已选中目标 (%dm)　滴滴进行中 / 目标已通缉", meters);
    } else if (gang_busy) {
        peo_snprintf(msg, sizeof(msg), "已选中目标 (%dm)　滴滴打人订单进行中", meters);
    } else if (target_wanted) {
        peo_snprintf(msg, sizeof(msg), "已选中目标 (%dm)　该目标已被通缉", meters);
    } else {
        peo_snprintf(msg, sizeof(msg), "已选中目标 (%dm)　请先在手机开启对应功能", meters);
    }
    peo_hud_show_text(msg);
}

static void waink_play_cue(uint32_t now_ms) {
    if (g_waink.last_sfx_ms && now_ms - g_waink.last_sfx_ms < WAINK_DETECT_SFX_CD_MS) return;
    g_waink.last_sfx_ms = now_ms;
    mod_phone_audio_play_sfx(PEO_SFX_NOTIFICATION, now_ms);
}

/* 相机补充名单不改变警务、攻击、拘捕模块所见的本帧角色。 */
static int camera_count(const PeoFrameCtx *ctx) {
    if (!ctx || ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) return 0;
    int extra = ctx->camera_extra && ctx->camera_extra_count > 0 &&
                ctx->camera_extra_count <= PEO_MAX_SCANNED_PEDS ? ctx->camera_extra_count : 0;
    return ctx->ped_count + extra;
}

static const PeoPedSnap *camera_ped(const PeoFrameCtx *ctx, int i) {
    return i < ctx->ped_count ? &ctx->peds[i] : &ctx->camera_extra[i - ctx->ped_count];
}

/* 先按准星、距离和视线选人，只有选中后才考虑各项操作的资格。 */
static int can_report_target(const PeoConfig *cfg, const PeoPedSnap *p) {
    return cfg->vcpd_enabled && cfg->vcpd_fake_call_enabled && !p->is_cop && !p->wanted_level;
}

static uint8_t action_color(int gang, int report) {
    return gang ? (report ? 0U : 1U) : (report ? 2U : 3U);
}

/* -1 仅保留上一帧显示，不接收按键。0 失去目标，1 当前帧已验证。 */
static int waink_pick_target(const PeoFrameCtx *ctx, const PeoPedSnap **out, float *out_dist) {
    int count = camera_count(ctx);
    if (!count) return 0;

    int found = 0;
    float best_eff = 1e30f;
    float best_d2 = 0.0f;
    const PeoPedSnap *best = NULL;

    const float lock_r2 = WAINK_LOCK_RADIUS * WAINK_LOCK_RADIUS;
    const float hold_r2 = WAINK_HOLD_RADIUS * WAINK_HOLD_RADIUS;
    const float max_d2  = WAINK_MAX_DIST * WAINK_MAX_DIST;

    for (int i = 0; i < count; ++i) {
        const PeoPedSnap *p = camera_ped(ctx, i);
        if (!p->ptr || !p->slot || p->is_dead || p->is_player || !peo_ref_valid(p->ref)) continue;

        float d2 = peo_dist_sq(p->pos, ctx->player_pos);
        if (!(d2 >= 0.0f && d2 <= max_d2)) continue;

        static const float z_offsets[3] = { 0.25f, 0.55f, 0.80f };
        int is_cur = g_waink.hl_on && g_waink.hl_slot == p->slot && peo_ref_equal(g_waink.hl_ref, p->ref);
        int proj_ok = 0;
        float raw_sc = 1e30f;
        for (unsigned k = 0; k < 3U; ++k) {
            float x = 0.0f, y = 0.0f;
            PeoVec3 center = p->pos;
            center.z += z_offsets[k];
            if (!peo_photo_project(p->ref, center, &x, &y)) continue;
            float dx = (x - 0.5f) * (16.0f / 9.0f);
            float dy = y - 0.5f;
            float sc = dx * dx + dy * dy;
            if (!proj_ok || sc < raw_sc) {
                proj_ok = 1;
                raw_sc = sc;
            }
        }
        if (!proj_ok) {
            /* 相机短暂漏投影时，不能让同一准星后的另一个人接手分析和按键。 */
            if (is_cur && ctx->now_ms - g_waink.last_seen_ms <= WAINK_PROJECT_GRACE_MS &&
                peo_resolve_entity_ref(&p->ref) == p->ptr && peo_entity_slot(p->ptr) == p->slot &&
                mod_interact_valid_target(ctx, p->ref) && peo_ent_has_los(ctx->player_ref, p->ref)) return -1;
            continue;
        }

        float limit = is_cur ? hold_r2 : lock_r2;
        if (!(raw_sc >= 0.0f && raw_sc <= limit)) continue;

        /* 分析期间防止跳人。已选中后移到保持区边缘时允许重新瞄准另一个人。 */
        int pinned = is_cur && (g_waink.stage == WAINK_STAGE_ANALYZING ||
                                (g_waink.stage == WAINK_STAGE_SELECTED && raw_sc <= lock_r2) ||
                                raw_sc <= WAINK_CENTER_RADIUS * WAINK_CENTER_RADIUS);
        float eff_sc = pinned ? -1.0f : is_cur ? raw_sc * WAINK_HOLD_WEIGHT : raw_sc;
        if (found && (eff_sc > best_eff || (eff_sc == best_eff && d2 >= best_d2))) continue;

        if (!peo_ent_exists(p->ref) || peo_resolve_entity_ref(&p->ref) != p->ptr ||
            peo_entity_slot(p->ptr) != p->slot) continue;
        if (!mod_interact_valid_target(ctx, p->ref)) continue;
        if (!peo_ent_has_los(ctx->player_ref, p->ref)) continue;

        found       = 1;
        best_eff    = eff_sc;
        best_d2     = d2;
        best        = p;
        if (pinned) break;
    }

    if (!found) return 0;
    *out        = best;
    *out_dist   = peo_sqrtf(best_d2);
    return 1;
}

static int waink_can_scan(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!cfg || !ctx || !ctx->player_valid || ctx->mission_suspended || g_call.active) return 0;
    if (!cfg->gang_enabled && !(cfg->vcpd_enabled && cfg->vcpd_fake_call_enabled)) return 0;
    if (peo_ent_is_dead(ctx->player_ref)) return 0;
    if (!peo_uiapp_is_running(PS5_UIAPP_HASH_CELL_CAMERA)) return 0;
    int mstate = peo_mobile_get_state(ctx->player_ref);
    if (mstate == PEO_PHONE_PHOTO || mstate == PEO_PHONE_SELFIE) return 0;
    return 1;
}

static void step_waink_scanner(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!waink_can_scan(ctx, cfg)) {
        if (g_waink.active || g_waink.hl_on) waink_stop(ctx);
        return;
    }

    if (g_waink.active && !peo_ref_equal(g_waink.owner_ref, ctx->player_ref)) {
        waink_stop(ctx);
    }

    uint32_t btns = peo_hw_pad_buttons();
    if (!g_waink.active) {
        g_waink.active    = 1U;
        g_waink.stage     = WAINK_STAGE_IDLE;
        g_waink.enter_ms  = ctx->now_ms;
        g_waink.hud_ms    = 0U;
        g_waink.prev_btns = btns;
        g_waink.owner_ref = ctx->player_ref;
        peo_logf("[WAiNK] 进入 AI爽窥 人物扫描");
    }

    uint32_t edge = btns & ~g_waink.prev_btns;
    g_waink.prev_btns = btns;

    /* 上岗时退出已打开的帮派子菜单，不能把原本确认订单的按键当作举报。 */
    if (ctx->player_on_duty && g_waink.stage == WAINK_STAGE_GANG_SUBMENU) {
        g_waink.stage = WAINK_STAGE_SELECTED;
        edge = 0;
    }

    /* WAINK_STAGE_GANG_SUBMENU：锁定当前选中目标，按 × 打人、△ 绑架、□ 占点、○ 返回一级 */
    if (g_waink.stage == WAINK_STAGE_GANG_SUBMENU) {
        peo_pad_disable_action(PS5_INPUT_FRONTEND_CANCEL);
        CallTarget cur = {g_waink.hl_ref, g_waink.hl_slot};
        if (inspect_call_target(ctx, &cur) != CALL_TARGET_READY) {
            waink_clear_target(ctx);
            peo_hud_show_text("目标已失效");
            return;
        }
        PeoVec3 cur_pos = peo_ent_coords(cur.ref);
        float cur_dist = peo_dist(ctx->player_pos, cur_pos);
        if (cur_dist > WAINK_MAX_DIST) {
            waink_clear_target(ctx);
            peo_hud_show_text("目标超出扫描距离");
            return;
        }
        g_waink.sub_pos = cur_pos;
        g_waink.last_seen_ms = ctx->now_ms;
        mod_hud_gfx_set_scan(PEO_HUD_SCAN_SELECTED, 1.0f, 1U);
        if (ctx->now_ms - g_waink.hud_ms >= WAINK_HUD_REPEAT_MS) {
            waink_show_hud(ctx, WAINK_STAGE_GANG_SUBMENU, cur_dist, cfg->gang_enabled, 0,
                           cfg->gang_enabled && mod_gang_hit_order_id() != 0, 0);
        }
        if (edge & PS5_IO_PAD_BTN_CIRCLE) {
            const PeoPedSnap *live = NULL;
            for (int i = 0, n = camera_count(ctx); i < n; ++i) {
                const PeoPedSnap *p = camera_ped(ctx, i);
                if (p->slot == cur.slot && peo_ref_equal(p->ref, cur.ref)) { live = p; break; }
            }
            if (!live) { waink_clear_target(ctx); return; }
            int can_vcpd = can_report_target(cfg, live);
            int gang_busy = cfg->gang_enabled && mod_gang_hit_order_id() != 0;
            g_waink.stage = WAINK_STAGE_SELECTED;
            g_waink.hl_mode = action_color(cfg->gang_enabled && !gang_busy, can_vcpd);
            waink_apply_stage_highlight(cur.ref, WAINK_STAGE_SELECTED, g_waink.hl_mode);
            mod_hud_gfx_set_scan(PEO_HUD_SCAN_SELECTED, 1.0f, g_waink.hl_mode);
            waink_show_hud(ctx, WAINK_STAGE_SELECTED, cur_dist,
                           cfg->gang_enabled && !gang_busy,
                           can_vcpd, gang_busy, live->wanted_level);
            return;
        }
        if (edge & PS5_IO_PAD_BTN_CROSS) {
            if (!cfg->gang_enabled) { peo_hud_show_text("滴滴打人未开启"); return; }
            if (mod_gang_hit_order_id() != 0) { peo_hud_show_text("滴滴打人: 当前订单尚未结束"); return; }
            if (peo_is_gang_member_slot(cur.slot)) { peo_hud_show_text("无法对己方帮派队员下单"); return; }
            waink_stop(ctx);
            peo_ui_close_all();
            if (start_call_common(ctx, CALL_KIND_GANG_HIT, cur, 0U, 0U, 0U)) {
                peo_hud_show_text("滴滴打人拨号中  接通后按圆圈键挂断");
                peo_logf("[WAiNK] 子菜单下单滴滴打人 slot=0x%X order=%d", cur.slot, g_call.gang_order_id);
            }
            return;
        }
        if (edge & PS5_IO_PAD_BTN_TRIANGLE) {
            if (!cfg->gang_enabled) { peo_hud_show_text("滴滴打人未开启"); return; }
            if (mod_gang_hit_order_id() != 0) { peo_hud_show_text("滴滴打人: 当前订单尚未结束"); return; }
            if (peo_is_gang_member_slot(cur.slot)) { peo_hud_show_text("无法绑架己方帮派队员"); return; }
            waink_stop(ctx);
            peo_ui_close_all();
            if (mod_interact_begin_gang_kidnap(ctx, cur.ref)) {
                peo_hud_show_text("滴滴绑架拨号中  接通后按圆圈键挂断");
                peo_logf("[WAiNK] 子菜单下单滴滴绑架 slot=0x%X order=%d", cur.slot, g_call.gang_order_id);
            }
            return;
        }
        if (edge & PS5_IO_PAD_BTN_SQUARE) {
            if (!cfg->gang_enabled) { peo_hud_show_text("滴滴打人未开启"); return; }
            if (mod_gang_hit_order_id() != 0) { peo_hud_show_text("滴滴打人: 当前订单尚未结束"); return; }
            PeoVec3 hold_center = g_waink.sub_pos;
            waink_stop(ctx);
            peo_ui_close_all();
            if (mod_interact_begin_gang_hold(ctx, cur.ref, hold_center)) {
                peo_hud_show_text("滴滴占点拨号中  接通后按圆圈键挂断");
                peo_logf("[WAiNK] 子菜单下单滴滴占点 slot=0x%X order=%d", cur.slot, g_call.gang_order_id);
            }
            return;
        }
        return;
    }

    const PeoPedSnap *pick = NULL;
    float pick_dist = 0.0f;
    int found = waink_pick_target(ctx, &pick, &pick_dist);

    if (found < 0) {
        if (g_waink.stage == WAINK_STAGE_ANALYZING && !(btns & PS5_IO_PAD_BTN_R1))
            waink_clear_target(ctx);
        return;
    }
    if (!found) {
        if (g_waink.stage == WAINK_STAGE_SELECTED) peo_hud_show_text("目标已离开准星，请重新选人");
        if (g_waink.hl_on || g_waink.stage != WAINK_STAGE_IDLE) waink_clear_target(ctx);
        return;
    }

    PeoEntityRef pick_ref = pick->ref;
    uint32_t pick_slot = pick->slot;
    uint8_t pick_wanted = pick->wanted_level;
    int gang_busy = cfg->gang_enabled && mod_gang_hit_order_id() != 0;
    int can_gang  = !ctx->player_on_duty && cfg->gang_enabled && !gang_busy;
    int can_vcpd  = can_report_target(cfg, pick);
    uint8_t color_mode = action_color(can_gang, can_vcpd);

    int same_target = g_waink.hl_on && g_waink.hl_slot == pick_slot &&
                      peo_ref_equal(g_waink.hl_ref, pick_ref);
    if (!same_target) {
        waink_clear_target(ctx);
        g_waink.last_seen_ms = ctx->now_ms;
        g_waink.hl_on   = 1U;
        g_waink.hl_ref  = pick_ref;
        g_waink.hl_slot = pick_slot;
        g_waink.hl_mode = color_mode;
        g_waink.stage   = WAINK_STAGE_DETECTED;
        waink_apply_stage_highlight(pick_ref, WAINK_STAGE_DETECTED, color_mode);
        mod_hud_gfx_set_scan(PEO_HUD_SCAN_DETECTED, 0.0f, color_mode);
        waink_play_cue(ctx->now_ms);
        waink_show_hud(ctx, WAINK_STAGE_DETECTED, pick_dist, can_gang, can_vcpd, gang_busy, pick_wanted);
        peo_logf("[WAiNK] 侦测人物目标 slot=0x%X dist=%.1fm wanted=%u",
                 pick_slot, (double)pick_dist, (unsigned)pick_wanted);
        return;
    }

    g_waink.last_seen_ms = ctx->now_ms;
    int in_guard = (ctx->now_ms - g_waink.enter_ms < WAINK_ENTER_GUARD_MS);
    int r1_held  = !in_guard && ((btns & PS5_IO_PAD_BTN_R1) != 0U);

    if (g_waink.stage == WAINK_STAGE_DETECTED) {
        if (r1_held) {
            g_waink.stage            = WAINK_STAGE_ANALYZING;
            g_waink.analyze_start_ms = ctx->now_ms;
            waink_apply_stage_highlight(pick_ref, WAINK_STAGE_ANALYZING, color_mode);
            mod_hud_gfx_set_scan(PEO_HUD_SCAN_ANALYZING, 0.0f, color_mode);
            waink_play_cue(ctx->now_ms);
            waink_show_hud(ctx, WAINK_STAGE_ANALYZING, pick_dist, can_gang, can_vcpd, gang_busy, pick_wanted);
        } else {
            mod_hud_gfx_set_scan(PEO_HUD_SCAN_DETECTED, 0.0f, color_mode);
            if (ctx->now_ms - g_waink.hud_ms >= WAINK_HUD_REPEAT_MS) {
                waink_show_hud(ctx, WAINK_STAGE_DETECTED, pick_dist, can_gang, can_vcpd, gang_busy, pick_wanted);
            }
        }
        return;
    }

    if (g_waink.stage == WAINK_STAGE_ANALYZING) {
        if (!r1_held) {
            /* 中途松开 R1 立即中止分析，退回侦测态 */
            g_waink.stage            = WAINK_STAGE_DETECTED;
            g_waink.analyze_start_ms = 0U;
            waink_apply_stage_highlight(pick_ref, WAINK_STAGE_DETECTED, color_mode);
            mod_hud_gfx_set_scan(PEO_HUD_SCAN_DETECTED, 0.0f, color_mode);
            waink_show_hud(ctx, WAINK_STAGE_DETECTED, pick_dist, can_gang, can_vcpd, gang_busy, pick_wanted);
            return;
        }
        uint32_t held_ms = ctx->now_ms - g_waink.analyze_start_ms;
        if (held_ms < WAINK_ANALYZE_MS) {
            float prog = (float)held_ms / (float)WAINK_ANALYZE_MS;
            mod_hud_gfx_set_scan(PEO_HUD_SCAN_ANALYZING, prog, color_mode);
            return;
        }
        /* 按住 R1 走满分析进度：正式选中目标 */
        g_waink.stage   = WAINK_STAGE_SELECTED;
        g_waink.hl_mode = color_mode;
        waink_apply_stage_highlight(pick_ref, WAINK_STAGE_SELECTED, color_mode);
        mod_hud_gfx_set_scan(PEO_HUD_SCAN_SELECTED, 1.0f, color_mode);
        waink_play_cue(ctx->now_ms);
        waink_show_hud(ctx, WAINK_STAGE_SELECTED, pick_dist, can_gang, can_vcpd, gang_busy, pick_wanted);
        peo_logf("[WAiNK] 分析完成并选中目标 slot=0x%X dist=%.1fm", pick_slot, (double)pick_dist);
        return;
    }

    /* WAINK_STAGE_SELECTED：一级菜单按 × 举报 VCPD，按 □ 进入滴滴打人子菜单。 */
    if (g_waink.hl_mode != color_mode) {
        g_waink.hl_mode = color_mode;
        waink_apply_stage_highlight(pick_ref, WAINK_STAGE_SELECTED, color_mode);
        waink_show_hud(ctx, WAINK_STAGE_SELECTED, pick_dist, can_gang, can_vcpd, gang_busy, pick_wanted);
    } else if (ctx->now_ms - g_waink.hud_ms >= WAINK_HUD_REPEAT_MS) {
        waink_show_hud(ctx, WAINK_STAGE_SELECTED, pick_dist, can_gang, can_vcpd, gang_busy, pick_wanted);
    }
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_SELECTED, 1.0f, color_mode);

    if (in_guard) return;

    if (edge & PS5_IO_PAD_BTN_CROSS) {
        if (!cfg->vcpd_enabled || !cfg->vcpd_fake_call_enabled) {
            peo_hud_show_text("AI爽窥举报未开启");
            return;
        }
        void *tptr = peo_resolve_entity_ref(&pick_ref);
        if (pick->is_cop || (tptr && peo_ped_is_cop_fast(tptr, pick_ref))) {
            if (can_gang) peo_hud_show_text("VCPD: 无法对警员立案，可按方块键呼叫帮派");
            else peo_hud_show_text(peo_language_chinese() ? "VCPD 无法对警员立案" : "VCPD cannot accept reports against officers");
            return;
        }
        if (pick_wanted) {
            peo_hud_show_text("VCPD: 该目标已被通缉");
            return;
        }
        if (!mod_interact_valid_target(ctx, pick_ref)) {
            waink_clear_target(ctx);
            peo_hud_show_text("目标已失效");
            return;
        }
        uint8_t stars = mod_callvcpd_get_selected_stars();
        uint16_t crime_idx = mod_callvcpd_get_crime_index();
        waink_stop(ctx);
        peo_ui_close_all();
        if (mod_interact_begin_fake_police(ctx, pick_ref, stars, crime_idx)) {
            peo_logf("[WAiNK] 确认VCPD举报 slot=0x%X stars=%u crime=%u",
                     pick_slot, (unsigned)stars, (unsigned)crime_idx);
        }
        return;
    }

    if (edge & PS5_IO_PAD_BTN_SQUARE) {
        if (ctx->player_on_duty) {
            peo_hud_show_text(peo_language_chinese() ? "执勤期间无法下帮派订单，请先下班" :
                              "Go off duty before placing a gang order");
            return;
        }
        if (!cfg->gang_enabled) {
            peo_hud_show_text("滴滴打人未开启");
            return;
        }
        if (gang_busy) {
            peo_hud_show_text("滴滴打人: 当前订单尚未结束");
            return;
        }
        g_waink.stage = WAINK_STAGE_GANG_SUBMENU;
        g_waink.sub_pos = peo_ent_coords(pick_ref);
        waink_apply_stage_highlight(pick_ref, WAINK_STAGE_SELECTED, 1U);
        mod_hud_gfx_set_scan(PEO_HUD_SCAN_SELECTED, 1.0f, 1U);
        waink_play_cue(ctx->now_ms);
        waink_show_hud(ctx, WAINK_STAGE_GANG_SUBMENU, pick_dist, can_gang, 0, gang_busy, pick_wanted);
        peo_logf("[WAiNK] 进入滴滴子菜单 slot=0x%X dist=%.1fm", pick_slot, (double)pick_dist);
    }
}

static enum CallTargetState retain_target(const PeoFrameCtx *ctx) {
    if (!g_call.has_target || !g_call.target.slot) return CALL_TARGET_INVALID;
    if (g_call.target_missing && ctx->now_ms - g_call.missing_ms >= HIT_TARGET_GRACE_MS) {
        peo_logf("[PhoneCall] 目标失联超时 order=%d slot=0x%X", g_call.gang_order_id, g_call.target.slot);
        return CALL_TARGET_INVALID;
    }
    enum CallTargetState state = inspect_call_target(ctx, &g_call.target);
    if (state == CALL_TARGET_MISSING) {
        if (g_call.kind != CALL_KIND_GANG_HIT) return CALL_TARGET_INVALID;
        if (!g_call.target_missing) {
            g_call.target_missing = 1;
            g_call.missing_ms = ctx->now_ms;
            peo_logf("[PhoneCall] 等待原目标 order=%d slot=0x%X", g_call.gang_order_id, g_call.target.slot);
        }
    } else if (state == CALL_TARGET_READY && g_call.target_missing) {
        peo_logf("[PhoneCall] 原目标恢复 order=%d slot=0x%X ms=%u", g_call.gang_order_id,
                 g_call.target.slot, ctx->now_ms - g_call.missing_ms);
        g_call.target_missing = 0;
    }
    return state;
}

static void clear_call(void) {
    peo_memset(&g_call, 0, sizeof(g_call));
    __atomic_store_n(&g_calling, 0U, __ATOMIC_RELEASE);
    mod_hud_gfx_set_call(PEO_HUD_CALL_NONE, 0U);
}

static void put_away(PeoEntityRef ped) {
    peo_mobile_set_state(ped, 8);
    peo_mobile_destroy(ped);
}

static HandsetCleanup current_handset(void) {
    return (HandsetCleanup){g_call.owner_ref, g_call.requested_ms, g_call.handset,
                            g_call.app_state, g_call.ear_requests, g_call.at_ear};
}

static void release_owned_phone(const PeoFrameCtx *ctx, HandsetCleanup phone) {
    if (phone.handset != PHONE_RAISING && phone.handset != PHONE_OWNED &&
        phone.handset != PHONE_APP) return;
    PeoEntityRef ped = phone.owner;
    if (!ctx || !ctx->player_valid || !peo_ref_equal(ctx->player_ref, ped) || !peo_ent_exists(ped)) return;
    int state = peo_mobile_get_state(ped);
    if (phone.handset == PHONE_APP) {
        if (state == 7) peo_mobile_set_state(ped, phone.app_state);
    } else if (state == -1 && phone.handset == PHONE_RAISING &&
               ctx->now_ms - phone.requested_ms < PHONE_RAISE_MS) {
        g_late.owner = ped;
        g_late.owner_ptr = ctx->player_ptr;
        g_late.requested_ms = phone.requested_ms;
    } else if ((state == 7 && phone.ear_requests) || (!phone.at_ear && (state == 4 || state == 5))) {
        put_away(ped);
    }
}

static void release_handset(const PeoFrameCtx *ctx) {
    release_owned_phone(ctx, current_handset());
    g_call.handset = PHONE_RELEASED;
}

static void finish_late_phone(const PeoFrameCtx *ctx) {
    if (!peo_ref_valid(g_late.owner)) return;
    if (ctx && ctx->player_valid && g_late.owner_ptr == ctx->player_ptr &&
        peo_ref_equal(g_late.owner, ctx->player_ref) &&
        ctx->now_ms - g_late.requested_ms < PHONE_RAISE_MS && peo_ent_exists(g_late.owner)) {
        int state = peo_mobile_get_state(g_late.owner);
        if (state == -1) return;
        if (state == 4 || state == 5) put_away(g_late.owner);
    }
    g_late.owner = (PeoEntityRef){0};
}

/* Compare the previous player pointer only as an identity token. Consume
 * the snapshot once before accepting any new input, even on mismatch. */
static void resume_interaction_cleanup(const PeoFrameCtx *ctx) {
    if (g_interrupted.highlight.slot || g_interrupted.phone.handset) {
        CallTarget target = g_interrupted.highlight;
        HandsetCleanup phone = g_interrupted.phone;
        g_interrupted.highlight = (CallTarget){0};
        g_interrupted.phone = (HandsetCleanup){0};
        if (ctx->player_ptr == g_interrupted.player_ptr &&
            ctx->now_ms - g_interrupted.last_valid_ms < PHONE_RAISE_MS) {
            release_highlight(ctx, g_interrupted.scan_owner, target);
            /* A CREATE already waiting before the interruption retains
             * its original deadline, even if state 4/5 just appeared. */
            if (phone.handset != PHONE_RAISING || ctx->now_ms - phone.requested_ms < PHONE_RAISE_MS)
                release_owned_phone(ctx, phone);
        }
    }
    g_interrupted.player_ptr = ctx->player_ptr;
    g_interrupted.last_valid_ms = ctx->now_ms;
}

static void request_handset(const PeoFrameCtx *ctx) {
    PeoEntityRef ped = ctx->player_ref;
    if (peo_ref_valid(g_late.owner) || peo_ped_is_in_any_vehicle(ped)) return;
    if (peo_ped_is_armed(ped, 7)) {
        /* 滴滴打人/绑架自动收枪，确保举手机贴耳动作正常触发 */
        if (!is_gang_call_kind(g_call.kind) || g_call.holster_sent) return;
        g_call.holster_sent = 1U;
        peo_ped_holster(ped);
        if (peo_ped_is_armed(ped, 7)) return;
    }
    if (!peo_mobile_begin_call(ped)) return;
    g_call.handset = PHONE_RAISING;
    g_call.requested_ms = ctx->now_ms;
}

/* 仅由正在显示的本应用明确提交时调用。保留原界面持有的
 * 手机，回读确认贴耳后才允许还原。网页和其他原生通话没有此权限。 */
void mod_interact_app_handset(const PeoFrameCtx *ctx) {
    if (!g_call.active || g_call.handset || !ctx || !ctx->player_valid ||
        !peo_ref_equal(ctx->player_ref, g_call.owner_ref)) return;
    int state = peo_mobile_get_state(ctx->player_ref);
    if (state == PEO_PHONE_APP || ((state == 3 || state == 4) && peo_ped_is_phone_active(ctx->player_ref)))
        g_call.app_state = (uint8_t)state;
    peo_logf("[PhoneCall] 应用持机 state=%d eligible=%u", state, (unsigned)!!g_call.app_state);
}

static void step_handset(const PeoFrameCtx *ctx, uint32_t elapsed) {
    PeoEntityRef ped = g_call.owner_ref;
    if (g_call.handset == PHONE_RELEASED) return;
    uint32_t max_retry = is_gang_call_kind(g_call.kind) ? 2400U : 1200U;
    if (g_call.handset == PHONE_IDLE) {
        if (elapsed > max_retry || elapsed < 200U || elapsed < g_call.retry_ms) return;
        g_call.retry_ms = elapsed + 200U;
        if (g_call.app_state) {
            int state = peo_mobile_get_state(ped);
            if (state == g_call.app_state && (state == PEO_PHONE_APP || peo_ped_is_phone_active(ped))) {
                if (!peo_ped_is_armed(ped, 7) && !peo_ped_is_in_any_vehicle(ped)) {
                    peo_mobile_set_state(ped, 7);
                    g_call.handset = PHONE_APP;
                    g_call.ear_requests = 1;
                }
                return;
            }
            g_call.app_state = 0;
        }
        request_handset(ctx);
        if (g_call.handset == PHONE_IDLE) return;
    }
    int state = peo_mobile_get_state(ped);
    if (state == -1 && g_call.handset == PHONE_RAISING &&
        ctx->now_ms - g_call.requested_ms < PHONE_RAISE_MS) return;
    if (state == 7 && g_call.ear_requests) {
        if (!g_call.at_ear) peo_logf("[PhoneCall] 贴耳确认 state=7 app=%u elapsed=%u",
                                     (unsigned)!!g_call.app_state, elapsed);
        g_call.at_ear = 1;
        if (g_call.handset != PHONE_APP) g_call.handset = PHONE_OWNED;
        return;
    }
    if (!g_call.at_ear && g_call.handset == PHONE_APP && state == g_call.app_state) return;
    if (!g_call.at_ear && g_call.handset != PHONE_APP && (state == 4 || state == 5)) {
        g_call.handset = PHONE_OWNED;
        if (elapsed >= 250U && (g_call.ear_requests == 0 ||
            (g_call.ear_requests == 1 && elapsed - g_call.set_ms >= 550U))) {
            g_call.set_ms = elapsed;
            ++g_call.ear_requests;
            peo_mobile_set_state(ped, 7);
            peo_logf("[PhoneCall] 请求贴耳 state=%d attempt=%u", state, (unsigned)g_call.ear_requests);
        }
        return;
    }
    peo_logf("[PhoneCall] 持机任务退出 state=%d elapsed=%u", state, elapsed);
    g_call.handset = PHONE_RELEASED;
}

static int end_call(const PeoFrameCtx *ctx, int interrupted) {
    if (!g_call.active) return 0;
    int32_t order = g_call.gang_order_id;
    uint8_t kind = g_call.kind;
    if (is_gang_call_kind(g_call.kind)) {
        mod_phone_audio_stop_ring();
        if (interrupted && g_call.gang_stage != GANG_STAGE_HANGUP && ctx && ctx->player_valid &&
            peo_ref_equal(ctx->player_ref, g_call.owner_ref)) {
            peo_speech_stop_ped(ctx->player_ref);
            mod_phone_audio_play_sfx(PEO_SFX_HANG_UP, ctx->now_ms);
        }
    }
    if (!g_call.active || g_call.kind != kind || g_call.gang_order_id != order) return 0;
    release_handset(ctx);
    if (!g_call.active || g_call.kind != kind || g_call.gang_order_id != order) return 0;
    peo_logf("[PhoneCall] 结束 kind=%u handset=%u atEar=%u interrupted=%d",
             (unsigned)g_call.kind, (unsigned)g_call.handset,
             (unsigned)g_call.at_ear, interrupted);
    clear_call();
    return 1;
}

void mod_interact_cancel_pending(const PeoFrameCtx *ctx, int gang) {
    if (g_call.active && is_gang_call_kind(g_call.kind) == !!gang) end_call(ctx, 1);
}

static int call_allowed(const PeoFrameCtx *ctx, uint8_t kind) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid || ctx->mission_suspended ||
        __atomic_load_n(&ctrl->shutdown_req, __ATOMIC_ACQUIRE)) return 0;
    if (is_gang_call_kind(kind))
        return !ctx->player_on_duty && ctrl->cfg.gang_enabled && mod_gang_hit_order_id() == 0;
    if (!ctrl->cfg.vcpd_enabled) return 0;
    if (kind == CALL_KIND_FAKE_POLICE) return ctrl->cfg.vcpd_fake_call_enabled;
    return kind == CALL_KIND_VCPD_APP && ctrl->cfg.vcpd_phone_app_enabled;
}

static void start_dialing(const PeoFrameCtx *ctx) {
    uint8_t stars = g_call.stars, kind = g_call.kind;
    g_call.start_ms     = ctx->now_ms;
    g_call.stage_ms     = ctx->now_ms;
    g_call.prev_hw_btns = peo_hw_pad_buttons();

    if (is_gang_call_kind(kind)) {
        /* 滴滴打人/绑架：先收枪、挑对方帮派原版声线、启动原厂铃声与右下角标识，不显示自拟台词字幕 */
        g_call.gang_stage = GANG_STAGE_DIALING;
        g_call.gang_voice = peo_speech_pick_gang_voice_hash(ctx, g_call.target.ref);
        request_handset(ctx);
        mod_phone_audio_start_ring(ctx->now_ms);
        mod_hud_gfx_set_call(PEO_HUD_CALL_DIALING, 0U);
    } else {
        request_handset(ctx);
        char msg[128];
        const PeoCrimeEntry *ce = peo_crime_entry(g_call.crime_idx);
        const char *format = kind == CALL_KIND_FAKE_POLICE
                           ? "正在拨打 911 举报: %s (%u星)..."
                           : "正在拨打 911 呼叫 VCPD: %s (%u星)...";
        peo_snprintf(msg, sizeof(msg), format, ce->cn_name, (unsigned)stars);
        peo_hud_show_text(msg);
    }
    peo_logf("[PhoneCall] 开始通话 kind=%u stars=%u crime=%u handset=%u voice=0x%X state=%d",
             (unsigned)kind, (unsigned)stars, (unsigned)g_call.crime_idx, (unsigned)g_call.handset,
             g_call.gang_voice, peo_mobile_get_state(ctx->player_ref));
}

static int start_call_common(const PeoFrameCtx *ctx, uint8_t kind, CallTarget target,
                             uint8_t stars, uint16_t crime_idx, uint8_t dispatch_mode) {
    if (!call_allowed(ctx, kind)) return 0;
    if (g_call.active) {
        peo_hud_show_text("当前正在通话中，请稍候...");
        return 0;
    }
    if (peo_ent_is_dead(ctx->player_ref)) return 0;

    resume_interaction_cleanup(ctx);
    if (g_waink.active || g_waink.hl_on) waink_stop(ctx);

    /* 拍照界面关闭与拨号之间也可能刚好发生串流切换。只有确认按键那一帧
     * 已验证过的完整引用和槽号才允许短暂等待。 */
    enum CallTargetState state = CALL_TARGET_READY;
    if (kind != CALL_KIND_VCPD_APP) {
        state = inspect_call_target(ctx, &target);
        if (state != CALL_TARGET_READY &&
            !(state == CALL_TARGET_MISSING && kind == CALL_KIND_GANG_HIT && target.slot)) return 0;
    }
    peo_memset(&g_call, 0, sizeof(g_call));
    g_call.owner_ref      = ctx->player_ref;
    g_call.kind           = kind;
    if (is_gang_call_kind(kind)) g_call.gang_order_id = mod_gang_hit_reserve_id();
    g_call.stars          = stars;
    g_call.dispatch_mode  = dispatch_mode;
    g_call.crime_idx      = (crime_idx < PEO_CRIME_CATALOG_COUNT) ? crime_idx : 0U;
    if (kind != CALL_KIND_VCPD_APP) {
        g_call.target = target;
        g_call.has_target = 1U;
        if (state == CALL_TARGET_MISSING) {
            g_call.target_missing = 1;
            g_call.missing_ms = ctx->now_ms;
            peo_logf("[PhoneCall] 等待原目标 order=%d slot=0x%X", g_call.gang_order_id, target.slot);
        }
    }
    g_call.active = 1U;
    __atomic_store_n(&g_calling, 1U, __ATOMIC_RELEASE);
    start_dialing(ctx);
    return 1;
}

int32_t mod_interact_gang_order_id(void) {
    return g_call.gang_order_id;
}

int mod_interact_is_calling(void) {
    return (int)__atomic_load_n(&g_calling, __ATOMIC_ACQUIRE);
}

int mod_interact_begin_fake_police(const PeoFrameCtx *ctx, PeoEntityRef target_ref, uint8_t stars, uint16_t crime_idx) {
    if (!call_allowed(ctx, CALL_KIND_FAKE_POLICE)) return 0;
    if (!mod_interact_valid_target(ctx, target_ref)) {
        peo_hud_show_text("VCPD 举报: 目标无效或已死亡");
        return 0;
    }
    return start_call_common(ctx, CALL_KIND_FAKE_POLICE, (CallTarget){target_ref, 0}, stars, crime_idx, 1U);
}

int mod_interact_begin_vcpd_call(const PeoFrameCtx *ctx, uint8_t stars, uint16_t crime_idx, uint8_t dispatch_mode) {
    return start_call_common(ctx, CALL_KIND_VCPD_APP, (CallTarget){0}, stars, crime_idx, dispatch_mode);
}

int mod_interact_begin_gang_call(const PeoFrameCtx *ctx, PeoEntityRef target_ref) {
    if (!call_allowed(ctx, CALL_KIND_GANG_HIT)) return 0;
    CallTarget target = {target_ref, 0};
    if (inspect_call_target(ctx, &target) != CALL_TARGET_READY) {
        peo_hud_show_text("滴滴打人: 目标已失效");
        return 0;
    }
    return start_call_common(ctx, CALL_KIND_GANG_HIT, target, 0U, 0U, 0U);
}

int mod_interact_begin_gang_kidnap(const PeoFrameCtx *ctx, PeoEntityRef target_ref) {
    if (!call_allowed(ctx, CALL_KIND_GANG_KIDNAP)) return 0;
    if (!mod_interact_valid_target(ctx, target_ref)) {
        peo_hud_show_text("滴滴绑架: 目标已失效");
        return 0;
    }
    return start_call_common(ctx, CALL_KIND_GANG_KIDNAP, (CallTarget){target_ref, 0}, 0U, 0U, 0U);
}

int mod_interact_begin_gang_hold(const PeoFrameCtx *ctx, PeoEntityRef target_ref, PeoVec3 center) {
    if (!call_allowed(ctx, CALL_KIND_GANG_HOLD)) return 0;
    if (!start_call_common(ctx, CALL_KIND_GANG_HOLD, (CallTarget){target_ref, 0}, 0U, 0U, 0U)) return 0;
    g_call.hold_pos = center;
    return 1;
}

void mod_interact_invalidate(void) {
    /* Repeated invalid samples must not overwrite the first cleanup record. */
    if (g_waink.hl_on) {
        g_interrupted.scan_owner = g_waink.owner_ref;
        g_interrupted.highlight = (CallTarget){g_waink.hl_ref, g_waink.hl_slot};
    }
    if (g_call.active) g_interrupted.phone = current_handset();
    peo_memset(&g_waink, 0, sizeof(g_waink));
    mod_hud_gfx_set_scan(PEO_HUD_SCAN_NONE, 0.0f, 0U);
    clear_call();
}

void mod_interact_call_init(void) {
    mod_interact_invalidate();
    peo_memset(&g_interrupted, 0, sizeof(g_interrupted));
    peo_memset(&g_late, 0, sizeof(g_late));
}

void mod_interact_call_shutdown(const PeoFrameCtx *ctx) {
    if (!ctx || !ctx->player_valid) {
        mod_interact_invalidate();
        return;
    }
    finish_late_phone(ctx);
    resume_interaction_cleanup(ctx);
    waink_stop(ctx);
    end_call(ctx, 1);
}

static void gang_enter_stage(const PeoFrameCtx *ctx, uint8_t next_stage) {
    g_call.gang_stage     = next_stage;
    g_call.stage_ms       = ctx->now_ms;
    g_call.line_spoken    = 0U;
    g_call.line_done_wait = 0U;
    g_call.done_ms        = 0U;

    if (next_stage == GANG_STAGE_JASON_1) {
        mod_phone_audio_stop_ring();
        mod_phone_audio_play_sfx(PEO_SFX_NOTIFICATION, ctx->now_ms);
    }
    if (next_stage == GANG_STAGE_HANGUP) {
        mod_phone_audio_stop_ring();
        mod_phone_audio_play_sfx(PEO_SFX_HANG_UP, ctx->now_ms);
        release_handset(ctx);
        mod_hud_gfx_set_call(PEO_HUD_CALL_HANGUP, 0U);
        return;
    }
    int local = next_stage == GANG_STAGE_JASON_1 || next_stage == GANG_STAGE_JASON_2;
    int second = next_stage == GANG_STAGE_JASON_2 || next_stage == GANG_STAGE_GANG_2;
    g_call.line_spoken = local ? !!mod_phone_audio_play_jason_line(ctx, second)
                               : !!mod_phone_audio_play_gang_line(ctx, g_call.gang_voice, second);
    PeoHudCallState speaking = local ? PEO_HUD_CALL_JASON : PEO_HUD_CALL_GANG;
    mod_hud_gfx_set_call(g_call.line_spoken ? speaking : PEO_HUD_CALL_PAUSE, 0U);
}

/* 返回 1 表示整个 4 句通话与挂断已全部演完，可以正式派车 */
static int step_gang_call(const PeoFrameCtx *ctx, uint32_t total_elapsed) {
    uint32_t st_elapsed = ctx->now_ms - g_call.stage_ms;

    if (g_call.gang_stage != GANG_STAGE_HANGUP) {
        step_handset(ctx, total_elapsed);
    }

    /* A rejected line gets only the normal pause. Keep trying subsequent
     * lines and leave the cancellation and final dispatch gates intact. */
    if (g_call.gang_stage >= GANG_STAGE_JASON_1 && g_call.gang_stage <= GANG_STAGE_GANG_2 &&
        !g_call.line_spoken) {
        if (st_elapsed >= GANG_PAUSE_BETWEEN_MS)
            gang_enter_stage(ctx, g_call.gang_stage + 1U);
        return 0;
    }

    switch (g_call.gang_stage) {
        case GANG_STAGE_DIALING:
            mod_hud_gfx_set_call(PEO_HUD_CALL_DIALING, st_elapsed);
            if ((st_elapsed >= GANG_RING_MIN_MS && g_call.at_ear) ||
                st_elapsed >= GANG_RING_MAX_MS) {
                gang_enter_stage(ctx, GANG_STAGE_JASON_1);
            }
            return 0;

        case GANG_STAGE_JASON_1:
        case GANG_STAGE_JASON_2: {
            uint8_t next = (g_call.gang_stage == GANG_STAGE_JASON_1)
                         ? GANG_STAGE_GANG_1 : GANG_STAGE_GANG_2;
            if (!g_call.line_done_wait) {
                mod_hud_gfx_set_call(PEO_HUD_CALL_JASON, st_elapsed);
                if (st_elapsed >= GANG_JASON_MAX_MS ||
                    (st_elapsed >= GANG_JASON_MIN_MS && !peo_speech_is_ped_playing(ctx->player_ref))) {
                    g_call.line_done_wait = 1U;
                    g_call.done_ms        = ctx->now_ms;
                    mod_hud_gfx_set_call(PEO_HUD_CALL_PAUSE, 0U);
                }
            } else {
                uint32_t pause_ms = ctx->now_ms - g_call.done_ms;
                mod_hud_gfx_set_call(PEO_HUD_CALL_PAUSE, pause_ms);
                if (pause_ms >= GANG_PAUSE_BETWEEN_MS) {
                    gang_enter_stage(ctx, next);
                }
            }
            return 0;
        }

        case GANG_STAGE_GANG_1:
        case GANG_STAGE_GANG_2: {
            uint8_t next = (g_call.gang_stage == GANG_STAGE_GANG_1)
                         ? GANG_STAGE_JASON_2 : GANG_STAGE_HANGUP;
            if (st_elapsed < GANG_REMOTE_SPEAK_MS) {
                mod_hud_gfx_set_call(PEO_HUD_CALL_GANG, st_elapsed);
            } else if (st_elapsed < GANG_REMOTE_SPEAK_MS + GANG_PAUSE_BETWEEN_MS) {
                mod_hud_gfx_set_call(PEO_HUD_CALL_PAUSE, st_elapsed - GANG_REMOTE_SPEAK_MS);
            } else {
                gang_enter_stage(ctx, next);
            }
            return 0;
        }

        case GANG_STAGE_HANGUP:
            mod_hud_gfx_set_call(PEO_HUD_CALL_HANGUP, st_elapsed);
            if (st_elapsed >= GANG_HANGUP_MS) {
                return 1;
            }
            return 0;

        default:
            end_call(ctx, 1);
            return 0;
    }
}

static void step_active_call(const PeoFrameCtx *ctx) {
    uint32_t elapsed = ctx->now_ms - g_call.start_ms;
    uint32_t hw_btns = peo_hw_pad_buttons();
    uint32_t hw_edge = hw_btns & ~g_call.prev_hw_btns;
    g_call.prev_hw_btns = hw_btns;

    /* 中途玩家死亡、开枪、目标失效或按 O 挂断取消（前 450ms 吸收退出界面的残留按键） */
    enum CallTargetState target = (g_call.kind == CALL_KIND_VCPD_APP || g_call.kind == CALL_KIND_GANG_HOLD)
                                ? CALL_TARGET_READY : retain_target(ctx);
    int lost_target = target == CALL_TARGET_INVALID;
    const char *cancel = lost_target ? "target_invalid" : NULL;
    if (peo_ent_is_dead(ctx->player_ref) || peo_ped_is_shooting(ctx->player_ref)) {
        cancel = "player_dead_or_firing";
    } else if (elapsed > 450U &&
               (peo_pad_just_pressed(PS5_INPUT_FRONTEND_CANCEL) ||
                (hw_edge & PS5_IO_PAD_BTN_CIRCLE))) {
        cancel = "hangup";
    }

    if (cancel) {
        int gang = is_gang_call_kind(g_call.kind);
        int32_t order = g_call.gang_order_id;
        end_call(ctx, 1);
        if (gang) peo_hud_show_text(lost_target ? "目标已失效" : "已挂断");
        else peo_hud_show_text("已挂断电话，取消本次呼叫");
        peo_logf("[PhoneCall] 通话中途取消 order=%d reason=%s elapsed=%ums", order, cancel, elapsed);
        return;
    }

    if (is_gang_call_kind(g_call.kind)) {
        int32_t order = g_call.gang_order_id;
        if (!step_gang_call(ctx, elapsed)) return;
        /* 等待只属于仍能取消的这一通电话。挂断动画结束并不等于目标有效，
         * 不创建脱离通话生命周期的异步派车任务。 */
        if (target != CALL_TARGET_READY || !g_call.active || order <= 0 ||
            g_call.gang_order_id != order || g_call.gang_stage != GANG_STAGE_HANGUP) return;
    } else {
        if (elapsed < CALL_VCPD_DURATION_MS) {
            step_handset(ctx, elapsed);
            return;
        }
    }

    /* 通话与挂断全部完成：正式派发对应业务 */
    PeoPhoneCallState finished = g_call;
    if (!end_call(ctx, 0) || g_call.active || !call_allowed(ctx, finished.kind) ||
        !peo_ref_equal(ctx->player_ref, finished.owner_ref)) return;

    if (finished.kind == CALL_KIND_FAKE_POLICE) {
        int accepted = !!mod_callvcpd_report_npc(ctx, finished.target.ref, (int)finished.stars, finished.crime_idx);
        peo_logf("[WAiNK] 派警 accepted=%d stars=%u", accepted, (unsigned)finished.stars);
    } else if (finished.kind == CALL_KIND_VCPD_APP) {
        mod_callvcpd_dispatch_crime(ctx, finished.stars, finished.dispatch_mode, finished.crime_idx);
    } else if (finished.kind == CALL_KIND_GANG_HIT) {
        if (!finished.has_target || !finished.target.slot || finished.target_missing ||
            inspect_call_target(ctx, &finished.target) != CALL_TARGET_READY) {
            peo_logf("[PhoneCall] 派车前原目标复核失败 order=%d", finished.gang_order_id);
            peo_hud_show_text("目标已失效");
            return;
        }
        int accepted = mod_gang_hit_start_group(ctx, &finished.target.ref, 1, finished.gang_order_id);
        peo_logf("[WAiNK] 通话结束正式接单派车 accepted=%d id=%d", accepted, finished.gang_order_id);
    } else if (finished.kind == CALL_KIND_GANG_KIDNAP) {
        int accepted = mod_gang_hit_start_kidnap(ctx, finished.target.ref, finished.gang_order_id);
        peo_logf("[WAiNK] 通话结束正式接单绑架 accepted=%d id=%d", accepted, finished.gang_order_id);
    } else if (finished.kind == CALL_KIND_GANG_HOLD) {
        int accepted = mod_gang_hit_start_hold(ctx, finished.hold_pos, finished.gang_order_id);
        peo_logf("[WAiNK] 通话结束正式接单占点 accepted=%d id=%d", accepted, finished.gang_order_id);
    }
}

void mod_interact_call_tick(const PeoFrameCtx *ctx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid) {
        mod_interact_invalidate();
        return;
    }
    finish_late_phone(ctx);
    resume_interaction_cleanup(ctx);
    if (g_call.active) {
        if (!peo_ref_equal(g_call.owner_ref, ctx->player_ref) || !call_allowed(ctx, g_call.kind)) {
            end_call(ctx, 1);
            return;
        }
        step_active_call(ctx);
        return;
    }
    step_waink_scanner(ctx, &ctrl->cfg);
}
