/*
 * 模块 1 实现：callVCPD（911 原地蓝圈报警 / 直通缉 / 撤回 / 电台联动）
 */
#include "mod_callvcpd.h"
#include "dispatch_radio.h"
#include "law_events.h"
#include "ps5_offsets.h"
#include "vcpd_text.h"

typedef struct VcpdAnchorSlot {
    uint8_t      active;
    uint8_t      stars;
    uint8_t      _pad[2];
    uint32_t     slot;
    uint32_t     created_ms;
    PeoEntityRef ref;
    PeoVec3      pos;
} VcpdAnchorSlot;

static VcpdAnchorSlot   g_anchors[PEO_MAX_ANCHORS];
static PeoAsyncPedSpawn g_pending_anchor;
static PeoVec3          g_pending_call_pos;
static uint8_t          g_selected_stars   = 2;
static uint32_t         g_last_dispatch_ms = 0;

/* 玩家直通缉只认同步结果。NPC 可等 LAW 回执，按原人、上报时刻和案号复核。 */
typedef struct CallCase {
    PeoEntityRef ref;
    uint32_t slot, incident, reported_ms;
    int32_t score, stars;
    uint8_t player, confirmed;
} CallCase;

/* 普通地点、玩家案件和同一张合照里的四名嫌犯可以并存。 */
#define VCPD_CASE_CAP (PEO_MAX_ANCHORS + 1 + PEO_PHOTO_MAX)
static CallCase g_cases[VCPD_CASE_CAP];
static int g_unconfirmed;
static int g_dispatched;
static uint16_t g_pending_crime;

/* 纯地点报警使用报警点的地表坐标，不能用地下占位行人的 Z 坐标。 */
PeoEntityRef mod_callvcpd_anchor_at(unsigned index, PeoVec3 *center) {
    if (index >= PEO_MAX_ANCHORS || !g_anchors[index].active) return (PeoEntityRef){0};
    *center = g_anchors[index].pos;
    return g_anchors[index].ref;
}

enum CallReceipt { CALL_LOST, CALL_PENDING, CALL_CONFIRMED };

static enum CallReceipt refresh_case(CallCase *a, const PeoFrameCtx *ctx) {
    if (!a->slot || !ctx || !ctx->player_valid || !peo_ent_exists(a->ref) ||
        a->player != peo_ref_equal(ctx->player_ref, a->ref)) return CALL_LOST;
    void *p = peo_resolve_entity_ref(&a->ref);
    if (!p || peo_entity_slot(p) != a->slot) return CALL_LOST;
    uint32_t receipt = PEO_INCIDENT_NONE;
    if (!a->player && !peo_law_manual_receipt(a->ref, a->slot, a->reported_ms, &receipt))
        return CALL_LOST;
    void *c = peo_get_c4a(a->slot);
    if (!c) return CALL_LOST;
    uint32_t id = peo_c4a_get_incident_id(c);
    int32_t stars = peo_c4a_get_wanted_level(c), score = peo_c4a_get_wanted_score(c);
    if ((stars && stars != a->stars) || (a->score && score != a->score) ||
        (peo_law_has_incident(a->incident) && id != a->incident) ||
        (!a->player && peo_law_has_incident(receipt) && peo_law_has_incident(id) && receipt != id))
        return CALL_LOST;
    if (a->confirmed && (!stars || score != a->score)) return CALL_LOST;
    /* 记下先到的案号和分数。即使 LAW 还没确认，变更后也不能重新认领。 */
    if (peo_law_has_incident(id)) a->incident = id;
    if (stars && score) a->score = score;
    if (!stars || !peo_law_has_incident(id) || (!a->player && id != receipt) ||
        !peo_incident_resolve(id))
        return a->player || a->confirmed ? CALL_LOST : CALL_PENDING;
    if (a->player && peo_player_get_wanted(a->ref) != a->stars) return CALL_LOST;
    a->confirmed = 1;
    return CALL_CONFIRMED;
}

static void remember_case(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t slot, int player, int stars) {
    CallCase a = {.ref=ref, .slot=slot, .incident=PEO_INCIDENT_NONE,
                  .reported_ms=ctx->now_ms, .stars=stars, .player=(uint8_t)player};
    if (refresh_case(&a, ctx) != CALL_LOST) {
        for (int i = 0; i < VCPD_CASE_CAP; ++i) {
            if (g_cases[i].slot) continue;
            g_cases[i] = a;
            return;
        }
    }
    g_unconfirmed = 1;
}

static void destroy_anchor_slot(int idx) {
    VcpdAnchorSlot *a = &g_anchors[idx];
    if (!a->active) return;

    if (peo_ref_valid(a->ref) && peo_ent_exists(a->ref)) {
        void *ped = peo_resolve_entity_ref(&a->ref);
        if (ped && peo_entity_slot(ped) == a->slot) {
            peo_clear_wanted(ped, a->ref);
            peo_ent_delete(a->ref);
        }
    }
    if (a->slot) peo_unregister_virtual_anchor_slot(a->slot);
    peo_memset(a, 0, sizeof(*a));
}

void mod_callvcpd_init(void) {
    dispatch_radio_init();
    peo_memset(g_cases, 0, sizeof(g_cases));
    g_dispatched = g_unconfirmed = 0;
    peo_memset(g_anchors, 0, sizeof(g_anchors));
    peo_memset(&g_pending_anchor, 0, sizeof(g_pending_anchor));
    PeoControlPage *ctrl = peo_ctrl();
    if (ctrl && ctrl->magic == PEO_CTRL_MAGIC) {
        g_selected_stars = ctrl->cfg.vcpd_initial_level;
        if (g_selected_stars < 1 || g_selected_stars > 5) g_selected_stars = 2;
        ctrl->tel.selected_vcpd_stars = g_selected_stars;
    }
}

uint32_t mod_callvcpd_active_anchor_count(void) {
    uint32_t n = 0;
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        if (g_anchors[i].active) n++;
    }
    return n;
}

uint8_t mod_callvcpd_get_scanner_override(void) {
    return dispatch_radio_mode();
}

uint8_t mod_callvcpd_get_selected_stars(void) {
    return g_selected_stars;
}

void mod_callvcpd_set_selected_stars(uint8_t stars) {
    if (stars < 1) stars = 1;
    if (stars > 5) stars = 5;
    g_selected_stars = stars;
    PeoControlPage *ctrl = peo_ctrl();
    if (ctrl && ctrl->magic == PEO_CTRL_MAGIC) {
        ctrl->cfg.vcpd_initial_level  = stars;
        ctrl->tel.selected_vcpd_stars = stars;
    }
}

uint16_t mod_callvcpd_get_crime_index(void) {
    PeoControlPage *ctrl = peo_ctrl();
    if (ctrl && ctrl->magic == PEO_CTRL_MAGIC) {
        if (ctrl->cfg.vcpd_crime_index >= PEO_CRIME_CATALOG_COUNT) {
            ctrl->cfg.vcpd_crime_index = 0U;
        }
        return ctrl->cfg.vcpd_crime_index;
    }
    return 1U;
}

void mod_callvcpd_set_crime_index(uint16_t idx) {
    if (idx >= PEO_CRIME_CATALOG_COUNT) idx = 0U;
    PeoControlPage *ctrl = peo_ctrl();
    if (ctrl && ctrl->magic == PEO_CTRL_MAGIC) {
        ctrl->cfg.vcpd_crime_index = idx;
    }
}

void mod_callvcpd_set_scanner_override(uint8_t mode) {
    dispatch_radio_set_mode(mode);
    const char *label = (mode == 1) ? "强制开启" : (mode == 2) ? "强制关闭" : "自动联动";
    peo_logf("[callVCPD] 调度电台模式切换 -> %s", label);
}

void mod_callvcpd_cancel_all(const PeoFrameCtx *ctx) {
    peo_async_ped_cancel(&g_pending_anchor);
    int cleared = 0;
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        if (g_anchors[i].active) {
            destroy_anchor_slot(i);
            cleared++;
        }
    }
    for (int i = 0; i < VCPD_CASE_CAP; ++i) {
        CallCase *a = &g_cases[i];
        if (!a->slot) continue;
        if (refresh_case(a, ctx) != CALL_CONFIRMED) g_unconfirmed = 1;
        else if (a->player) peo_player_clear_wanted(a->ref);
        else peo_law_clear(ctx, a->ref);
        a->slot = 0;
    }
    const char *msg = peo_language_chinese()
        ? (g_unconfirmed ? "VCPD 已清理锚点，保留变更或无法确认的案件" : "VCPD 已撤回可确认的报警")
        : (g_unconfirmed ? "VCPD kept changed or unconfirmed cases" : "VCPD withdrew verified reports");
    peo_logf("[callVCPD] %s (锚点=%d)", msg, cleared);
    peo_set_status("%s", msg);
    peo_hud_show_text(msg);
    g_unconfirmed = 0;
    dispatch_radio_cancel_vcpd(ctx);
}

static int find_free_or_evict_anchor(void) {
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        if (!g_anchors[i].active) return i;
    }
    int oldest = 0;
    uint32_t oldest_ms = g_anchors[0].created_ms;
    for (int i = 1; i < PEO_MAX_ANCHORS; ++i) {
        if ((int32_t)(g_anchors[i].created_ms - oldest_ms) < 0) {
            oldest_ms = g_anchors[i].created_ms;
            oldest = i;
        }
    }
    peo_logf("[callVCPD] 虚拟锚点槽满，驱逐最旧槽位 %d", oldest);
    destroy_anchor_slot(oldest);
    return oldest;
}

static void finalize_virtual_anchor(const PeoFrameCtx *ctx, PeoEntityRef anchor_ref, void *anchor_ptr,
                                    int stars, PeoVec3 call_pos) {
    peo_ent_set_mission(anchor_ref, 1);
    peo_ent_set_visible(anchor_ref, 0);
    peo_ent_set_alpha(anchor_ref, 0);
    peo_ent_set_invincible(anchor_ref, 1);
    peo_ent_set_collision(anchor_ref, 0);
    peo_ent_set_coords(anchor_ref, g_pending_anchor.pos);
    peo_ent_freeze(anchor_ref, 1);
    peo_ped_set_block_events(anchor_ref, 1);
    peo_ped_set_can_law_arrest(anchor_ref, 0);

    uint32_t slot = peo_entity_slot(anchor_ptr);
    if (!peo_ensure_npc_law_components(anchor_ptr)) {
        peo_logf("[callVCPD] 虚拟锚点挂载 C4A/C40 失败，销毁实体");
        if (peo_law_same_target(anchor_ref, anchor_ptr, slot)) peo_ent_delete(anchor_ref);
        peo_hud_show_text((peo_language_chinese() ? "VCPD 911: 法律组件挂载失败" : "VCPD could not start a case"));
        return;
    }

    void *c4a = peo_law_report_component(anchor_ref, anchor_ptr, slot);
    if (!c4a) {
        peo_logf("[callVCPD] 虚拟锚点 C4A 指针为空 (slot=0x%X)，销毁实体", slot);
        if (peo_law_same_target(anchor_ref, anchor_ptr, slot)) peo_ent_delete(anchor_ref);
        peo_hud_show_text((peo_language_chinese() ? "VCPD 911: 法律组件读取失败" : "VCPD could not verify the case"));
        return;
    }
    peo_c4a_set_can_arrest(c4a, 0);
    dispatch_radio_report(ctx, 1);
    uint16_t crime_idx = g_pending_crime;
    const PeoCrimeEntry *ce = peo_crime_entry(crime_idx);
    peo_submit_report_crime(anchor_ref, call_pos, ce->hash);
    c4a = peo_law_report_component(anchor_ref, anchor_ptr, slot);
    if (c4a) {
        peo_raise_wanted(anchor_ptr, stars);
        c4a = peo_law_report_component(anchor_ref, anchor_ptr, slot);
    }
    if (!c4a) {
        g_unconfirmed = 1;
        if (peo_law_same_target(anchor_ref, anchor_ptr, slot)) peo_ent_delete(anchor_ref);
        const char *msg = (peo_language_chinese() ? "VCPD 911: 已上报，蓝圈失效，未请求派警" : "VCPD received the report but lost the scene before dispatch");
        peo_set_status("%s", msg);
        peo_hud_show_text(msg);
        return;
    }
    peo_create_dispatch_response(anchor_ref, call_pos, peo_c4a_get_jurisdiction(c4a));

    int idx = find_free_or_evict_anchor();
    g_anchors[idx].active     = 1;
    g_anchors[idx].stars      = (uint8_t)stars;
    g_anchors[idx].slot       = slot;
    g_anchors[idx].created_ms = ctx->now_ms;
    g_anchors[idx].ref        = anchor_ref;
    g_anchors[idx].pos        = call_pos;
    peo_register_virtual_anchor_slot(slot);

    peo_logf("[callVCPD] 蓝圈已请求派警: slot=0x%X stars=%d crime=%s(0x%08X) pos=(%.1f,%.1f,%.1f)",
             slot, stars, ce->cn_name, ce->hash, call_pos.x, call_pos.y, call_pos.z);
    peo_set_status("VCPD: 已呼叫 %d 星蓝圈 (%s)", stars, ce->cn_name);
    char msg[96];
    peo_snprintf(msg, sizeof(msg), peo_language_chinese() ? "VCPD 911: 已请求 %d 星警力 (%s)" : "VCPD requested level %d (%s)",
                 stars, vcpd_crime_name(crime_idx, !peo_language_chinese()));
    peo_hud_show_text(msg);
}

int mod_callvcpd_report_npc(const PeoFrameCtx *ctx, PeoEntityRef target_ref, int stars, uint16_t crime_idx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !ctrl || !ctrl->cfg.vcpd_enabled || !ctrl->cfg.vcpd_fake_call_enabled) return 0;

    if (!peo_ref_valid(target_ref) || !peo_ent_exists(target_ref) || peo_ent_is_dead(target_ref)) {
        peo_hud_show_text((peo_language_chinese() ? "叫假警: 目标已离开或死亡，报警未生效" : "Target unavailable. Report canceled."));
        return 0;
    }
    void *ptr = peo_resolve_entity_ref(&target_ref);
    if (!ptr) {
        peo_hud_show_text((peo_language_chinese() ? "叫假警: 目标实体解析失败" : "Could not verify the target"));
        return 0;
    }

    if (stars < 1) stars = 1;
    if (stars > 5) stars = 5;
    if (crime_idx >= PEO_CRIME_CATALOG_COUNT) crime_idx = 0U;
    const PeoCrimeEntry *ce = peo_crime_entry(crime_idx);

    uint32_t slot = peo_entity_slot(ptr);
    void *prior = peo_get_c4a(slot);
    if (prior && (peo_c4a_get_wanted_score(prior) > 0 || peo_c4a_get_wanted_level(prior) > 0 ||
                  peo_law_has_incident(peo_c4a_get_incident_id(prior)))) {
        peo_hud_show_text((peo_language_chinese() ? "目标已有警情，未重复报警" : "Target already has an active case"));
        return 0;
    }
    PeoVec3 tpos = peo_ent_coords(target_ref);
    PeoLawResult result = peo_law_submit_manual(ctx, target_ref, tpos, ce->hash, stars,
                                                stars == 1 && !peo_ped_is_armed(target_ref, 4));
    if (result == PEO_LAW_REJECTED) {
        peo_hud_show_text((peo_language_chinese() ? "叫假警未受理，请检查目标和已有案件" : "Report declined. Check the target and active cases."));
        return 0;
    }
    if (result == PEO_LAW_SUBMITTED) {
        g_unconfirmed = 1;
        const char *msg = (peo_language_chinese() ? "VCPD 911: 已上报，目标状态变化，未请求派警" : "VCPD received the report but the target changed before dispatch");
        peo_set_status("%s", msg);
        peo_hud_show_text(msg);
        return 0;
    }
    if (peo_law_same_target(target_ref, ptr, slot)) remember_case(ctx, target_ref, slot, 0, stars);
    else g_unconfirmed = 1;

    if (result == PEO_LAW_NATIVE_HANDOFF) {
        const char *msg = peo_language_chinese() ? "VCPD 911: 已上报，交由原生调度" : "VCPD 911: Report passed to game dispatch";
        peo_set_status("%s", msg);
        peo_hud_show_text(msg);
        return 1;
    }
    if (result == PEO_LAW_DISPATCH_QUEUED) {
        peo_logf("[callVCPD] 已举报，等待原案派警 target=0x%X stars=%d", slot, stars);
        const char *msg = peo_language_chinese() ? "VCPD 911: 举报已受理" : "VCPD 911: Report accepted";
        peo_set_status("%s", msg);
        peo_hud_show_text(msg);
        return 1;
    }

    peo_logf("[callVCPD] 叫假警已请求派警: target=0x%X stars=%d crime=%s(0x%08X) pos=(%.1f,%.1f,%.1f)",
             slot, stars, ce->cn_name, ce->hash, tpos.x, tpos.y, tpos.z);
    peo_set_status("叫假警: 已举报目标 (%s %d星)", ce->cn_name, stars);
    char msg[96];
    peo_snprintf(msg, sizeof(msg), peo_language_chinese() ? "VCPD 911: 已请求派警 (%s / %d星)" : "VCPD requested %s, level %d",
                 vcpd_crime_name(crime_idx, !peo_language_chinese()), stars);
    peo_hud_show_text(msg);
    return 1;
}

int mod_callvcpd_dispatch(const PeoFrameCtx *ctx, int stars, int dispatch_mode) {
    return mod_callvcpd_dispatch_crime(ctx, stars, dispatch_mode, mod_callvcpd_get_crime_index());
}

int mod_callvcpd_dispatch_crime(const PeoFrameCtx *ctx, int stars, int dispatch_mode, uint16_t crime_idx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctx->player_valid || ctx->mission_suspended || !ctrl ||
        !ctrl->cfg.vcpd_enabled || (dispatch_mode != 0 && dispatch_mode != 1)) return 0;
    if (g_pending_anchor.active || (g_dispatched && ctx->now_ms - g_last_dispatch_ms < 1200U)) {
        peo_hud_show_text((peo_language_chinese() ? "VCPD 正在处理上次请求" : "VCPD is handling your last request"));
        return 0;
    }
    if (stars < 1) stars = 1;
    if (stars > 5) stars = 5;
    g_selected_stars = (uint8_t)stars;
    ctrl->tel.selected_vcpd_stars = g_selected_stars;

    if (dispatch_mode == 0) {
        if (ctx->player_on_duty) {
            peo_hud_show_text(peo_language_chinese() ? "执勤期间不能通缉自己" : "Sign off before reporting yourself");
            return 0;
        }
        uint32_t player_slot = peo_entity_slot(ctx->player_ptr);
        void *c = peo_get_c4a(player_slot);
        if (ctx->player_wanted_level || peo_player_get_wanted(ctx->player_ref) ||
            (c && (peo_c4a_get_wanted_level(c) > 0 || peo_law_has_incident(peo_c4a_get_incident_id(c)) ||
                   peo_c4a_get_wanted_score(c) > 0))) {
            peo_hud_show_text((peo_language_chinese() ? "VCPD 已有通缉或案件，保留原状" : "VCPD kept the existing wanted level or active case"));
            return 0;
        }
        dispatch_radio_player(ctx);
        peo_law_note_player_offense(ctx->now_ms);
        peo_law_release_player_shield(ctx);
        peo_player_set_wanted(ctx->player_ref, stars);
        remember_case(ctx, ctx->player_ref, player_slot, 1, stars);
        g_last_dispatch_ms = ctx->now_ms;
        g_dispatched = 1;
        peo_logf("[callVCPD] 直通缉模式已触发: stars=%d", stars);
        peo_set_status("VCPD: 已直接触发 %d 星通缉", stars);
        char msg[64];
        peo_snprintf(msg, sizeof(msg), (peo_language_chinese() ? "VCPD 911: 已触发 %d 星通缉" : "VCPD wanted level set to %d"), stars);
        peo_hud_show_text(msg);
        return 1;
    }

    /* 原地蓝圈模式（玩家保持 0 星）：提取已加载平民 64 位模型 key 并异步创建地下虚拟锚点 */
    uint64_t model_key = peo_pick_loaded_civilian_model(ctx);
    if (!model_key) {
        peo_logf("[callVCPD] 附近未找到已加载平民模型 (peds=%d)，降级为原地坐标派警", ctx->ped_count);
        g_last_dispatch_ms = ctx->now_ms;
        g_dispatched = g_unconfirmed = 1;
        dispatch_radio_report(ctx, 1);
        peo_create_dispatch_response(ctx->player_ref, ctx->player_pos, 0);
        peo_hud_show_text((peo_language_chinese() ? "VCPD 911: 附近无路人模型，已降级坐标呼叫" : "VCPD requested a location response without a search area"));
        return 1;
    }

    PeoVec3 anchor_pos = ctx->player_pos;
    anchor_pos.z += ctrl->cfg.vcpd_anchor_z_offset;
    if (peo_async_ped_start(&g_pending_anchor, ctx, model_key, anchor_pos, 0.0f, 1U, (uint8_t)stars) != 1) {
        peo_hud_show_text((peo_language_chinese() ? "VCPD 生成繁忙，未接单，请稍后重试" : "VCPD is busy. Please try again."));
        return 0;
    }
    g_pending_call_pos = ctx->player_pos;
    g_pending_crime = crime_idx < PEO_CRIME_CATALOG_COUNT ? crime_idx : 0U;
    g_last_dispatch_ms = ctx->now_ms;
    g_dispatched = 1;
    peo_logf("[callVCPD] 开始异步创建虚拟锚点: model=0x%llx stars=%d",
             (unsigned long long)model_key, stars);
    peo_set_status("VCPD: 正在呼叫 %d 星增援...", stars);
    return 1;
}


void mod_callvcpd_tick(const PeoFrameCtx *ctx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid) {
        dispatch_radio_tick(ctx, 0);
        return;
    }
    for (int i = 0; i < VCPD_CASE_CAP; ++i) {
        if (!g_cases[i].slot || refresh_case(&g_cases[i], ctx) != CALL_LOST) continue;
        const CallCase *a = &g_cases[i];
        int ended = !peo_ent_exists(a->ref);
        if (!ended) {
            void *p = peo_resolve_entity_ref(&a->ref);
            void *c = (p && peo_entity_slot(p) == a->slot) ? peo_get_c4a(a->slot) : NULL;
            if (c && peo_c4a_get_wanted_level(c) <= 0 &&
                !peo_incident_resolve(peo_c4a_get_incident_id(c)) &&
                (!a->player || peo_player_get_wanted(a->ref) <= 0)) {
                ended = 1;
            }
        }
        g_cases[i].slot = 0;
        /* 仅当目标仍在通缉但案件状态被外部改写时才标未确认；自然结案不再污染后续撤回提示 */
        if (!ended) g_unconfirmed = 1;
    }

    if (ctx->mission_suspended || !ctrl->cfg.vcpd_enabled) {
        peo_async_ped_cancel(&g_pending_anchor);
        for (int i = 0; i < PEO_MAX_ANCHORS; ++i) destroy_anchor_slot(i);
        dispatch_radio_tick(ctx, 0);
        return;
    }

    /* 0. 轮询待认领的异步虚拟锚点 */
    if (g_pending_anchor.active) {
        PeoEntityRef a_ref = {0, 0};
        void *a_ptr = NULL;
        int rc = peo_async_ped_poll(&g_pending_anchor, ctx, &a_ref, &a_ptr);
        if (rc == 1 && a_ptr && peo_ent_exists(a_ref)) {
            finalize_virtual_anchor(ctx, a_ref, a_ptr, (int)g_pending_anchor.extra_u8, g_pending_call_pos);
        } else if (rc != 0) {
            peo_logf("[callVCPD] 虚拟锚点无法确认 (model=0x%llx request=%u peds=%d)",
                     (unsigned long long)g_pending_anchor.model_key,
                     g_pending_anchor.raw_handle, ctx->ped_count);
            /* 无法确认返回实体时，只沿用无模型分支的坐标呼叫，不接管附近路人。 */
            g_unconfirmed = 1;
            dispatch_radio_report(ctx, 1);
            peo_create_dispatch_response(ctx->player_ref, g_pending_call_pos, 0);
            peo_set_status((peo_language_chinese() ? "VCPD 无法确认锚点，已改为坐标呼叫" : "VCPD could not confirm the search area. Sent the location instead."));
            peo_hud_show_text((peo_language_chinese() ? "VCPD 无法确认锚点，已改为坐标呼叫" : "VCPD could not confirm the search area. Sent the location instead."));
        }
    }

    /* 1. 维护虚拟锚点生命周期：警情消退或距离过远(>260m)或超时(>6分钟)自动销毁 */
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        VcpdAnchorSlot *a = &g_anchors[i];
        if (!a->active) continue;

        if (!peo_ent_exists(a->ref) || peo_ent_is_dead(a->ref)) {
            destroy_anchor_slot(i);
            continue;
        }
        void *ped = peo_resolve_entity_ref(&a->ref);
        if (!ped || peo_entity_slot(ped) != a->slot) {
            destroy_anchor_slot(i);
            continue;
        }
        void *c4a = peo_get_c4a(a->slot);
        uint32_t inc = peo_c4a_get_incident_id(c4a);
        int32_t  wl  = peo_c4a_get_wanted_level(c4a);
        uint32_t age = ctx->now_ms - a->created_ms;

        if (age > 15000U && (inc == PEO_INCIDENT_NONE || wl <= 0)) {
            peo_logf("[callVCPD] 蓝圈已自然消退，自动清理锚点 slot=0x%X", a->slot);
            destroy_anchor_slot(i);
            continue;
        }
        if (age > 360000U || (ctx->player_valid && peo_dist(ctx->player_pos, a->pos) > 260.0f)) {
            peo_logf("[callVCPD] 锚点超时或玩家远离，清理 slot=0x%X", a->slot);
            destroy_anchor_slot(i);
            continue;
        }
    }

    /* 2. 保持期结束后，自动模式继续跟随真实警情和虚拟锚点。 */
    dispatch_radio_tick(ctx, mod_callvcpd_active_anchor_count() > 0);
}

void mod_callvcpd_shutdown(const PeoFrameCtx *ctx) {
    peo_async_ped_cancel(&g_pending_anchor);
    peo_memset(g_cases, 0, sizeof(g_cases));
    g_dispatched = g_unconfirmed = 0;
    for (int i = 0; i < PEO_MAX_ANCHORS; ++i) {
        destroy_anchor_slot(i);
    }
    dispatch_radio_shutdown();
    (void)ctx;
}
