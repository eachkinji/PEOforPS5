/* 无案号盘查只持有现场控制，不占用 LAW 的拘捕槽。确认原案后才升级为拘捕。
 * 原案的受理时间、案号、完整引用、实体槽须同时匹配。绝不代报或加星。 */
#include "duty_field.h"
#include "arrest_scene.h"
#include "duty_evidence.h"
#include "law_events.h"
#include "mod_arrest.h"
#include "mod_gang_hit.h"

typedef struct FieldControl {
    PeoEntityRef player, ref, halt, cruiser;
    uint32_t slot, incident, reported, entered, sampled, move_ms, cuff_ms, seated_ms;
    uint8_t stage, guard, hands_sent, cuff_sent, cuff_anim, leaving, rear, deferred, attempts;
    uint8_t inquiry, warned;
    uint32_t pending_since, missing_since;
} FieldControl;
static FieldControl control;
static int field_result;
static struct {
    PeoEntityRef ref, player;
    PeoVec3 origin, officer;
    uint32_t slot;
} escaping;

int duty_field_stage(void) { return control.stage; }

int duty_field_owns(PeoEntityRef ref) {
    return peo_ref_valid(ref) && peo_ref_equal(ref, control.ref) &&
           (control.inquiry || mod_arrest_field_owns(ref, control.slot));
}

int duty_field_take_result(void) {
    int result = field_result;
    field_result = 0;
    return result;
}

static void field_notice(const char *cn, const char *en) {
    peo_hud_show_text(peo_language_chinese() ? cn : en);
}

static int field_ready(const PeoFrameCtx *ctx) {
    return ctx && ctx->player_valid && ctx->player_ptr && ctx->player_on_duty &&
           !ctx->mission_suspended && !ctx->player_wanted_level &&
           ctx->ped_count >= 0 && ctx->ped_count <= PEO_MAX_SCANNED_PEDS &&
           peo_ref_valid(ctx->player_ref) && peo_ent_exists(ctx->player_ref) &&
           peo_resolve_entity_ref(&ctx->player_ref) == ctx->player_ptr &&
           !peo_ent_is_dead(ctx->player_ref);
}

static int field_actor(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t slot, void *ptr) {
    return ptr && ptr != ctx->player_ptr && !peo_ref_equal(ref, ctx->player_ref) &&
           !peo_ref_equal(ref, ctx->partner_ref) && !peo_ref_equal(ref, ctx->duty_buddy) &&
           peo_law_same_target(ref, ptr, slot) &&
           !peo_is_virtual_anchor_slot(slot) && !peo_is_gang_member_slot(slot) &&
           !mod_gang_hit_is_kidnap_target(ref) && !peo_ent_is_dead(ref) &&
           !peo_ped_is_fatally_injured(ref) && peo_ped_is_human(ref) &&
           !peo_ped_is_cop_fast(ptr, ref);
}

static int field_foreign(PeoEntityRef ref, uint32_t slot) {
    return mod_arrest_has_officer(slot) || peo_ped_is_being_arrested(ref) ||
           peo_ref_valid(peo_ped_grappler(ref));
}

static int field_case(const PeoFrameCtx *ctx, const PeoPedSnap *p, uint32_t id, PeoDutyCase *c) {
    if (!p || p->is_cop ||
        p->is_player || p->is_partner || p->is_dead || p->is_being_arrested ||
        !field_actor(ctx, p->ref, p->slot, p->ptr) ||
        field_foreign(p->ref, p->slot) || peo_ped_incapacitated(ctx, p->ref)) return 0;
    if (id == PEO_INCIDENT_NONE) {
        if (!duty_evidence_subject(p) || p->wanted_level || peo_law_has_incident(p->incident_id) ||
            p->is_cuffed || peo_ped_is_cuffed(p->ref) || peo_is_suspect_in_arrest_session(p->slot))
            return 0;
        void *law = peo_get_c4a(p->slot);
        if (law && (!peo_c4a_owned_by(law, p->ptr) || peo_c4a_get_wanted_level(law) ||
                    peo_law_has_incident(peo_c4a_get_incident_id(law)))) return 0;
        *c = (PeoDutyCase){.visible=1, .incident=PEO_INCIDENT_NONE};
        return !peo_ref_valid(control.ref) || (control.inquiry && duty_field_owns(p->ref) &&
               control.slot == p->slot && peo_ref_equal(control.player, ctx->player_ref));
    }
    if (!peo_law_has_incident(id) || p->incident_id != id || !peo_law_duty_case(p, c) ||
        c->incident != id || !peo_law_case_owned(p->ref, id) || peo_law_case_closed(p->ref, id)) return 0;
    if (control.inquiry) {
        if (!duty_evidence_subject(p) || !duty_field_owns(p->ref) || control.slot != p->slot ||
            !peo_ref_equal(control.player, ctx->player_ref) || c->custody || p->is_cuffed ||
            peo_ped_is_cuffed(p->ref) || !mod_arrest_field_claim(p)) return 0;
        control.incident = id;
        control.reported = c->reported_ms;
        control.inquiry = 0;
    }
    duty_evidence_confirm(p->ref, id);
    if (!duty_field_owns(p->ref))
        return !peo_ref_valid(control.ref) && !c->custody && !p->is_cuffed &&
               !peo_ped_is_cuffed(p->ref) && !peo_is_suspect_in_arrest_session(p->slot);
    return control.slot == p->slot && control.incident == id && control.reported == c->reported_ms &&
           peo_ref_equal(control.player, ctx->player_ref) &&
           (control.cuff_sent || (!p->is_cuffed && !peo_ped_is_cuffed(p->ref)));
}

static int field_vehicle(PeoEntityRef car) {
    return peo_ref_valid(car) && peo_ent_exists(car) && !peo_ent_is_dead(car);
}

static int field_seated(PeoEntityRef who, PeoEntityRef car, int seat) {
    return peo_ped_is_in_any_vehicle(who) && peo_ref_equal(peo_ped_get_vehicle(who), car) &&
           peo_ref_equal(peo_veh_ped_in_seat(car, seat), who);
}

/* 只认玩家自己驾驶的警车，核实驾驶位和后排座号，任务发出不算上车。 */
static int field_cruiser(PeoEntityRef car) {
    if (!field_vehicle(car)) return 0;
    void *ptr = peo_resolve_entity_ref(&car);
    int seats = peo_veh_seat_count(car);
    return ptr && peo_veh_is_police_ptr(ptr, car) && seats >= 4 && seats <= 16 &&
           field_seated(control.player, car, -1);
}

static int field_aboard(void) {
    return control.rear && field_cruiser(control.cruiser) &&
           field_seated(control.ref, control.cruiser, control.rear);
}

static void field_release_brake(void) {
    if (field_vehicle(control.halt)) peo_veh_stop_halt(control.halt);
    control.halt = (PeoEntityRef){0};
}

static void field_finish(const PeoFrameCtx *ctx) {
    PeoEntityRef ref = control.ref;
    if (duty_field_owns(ref)) {
        arrest_scene_cancel(ref);
        if (ctx && !ctx->player_valid) {
            /* 黑屏时不可访问实体。保留排他槽，到下一有效帧只回收，不恢复执法。 */
            control.deferred = 1;
            control.stage = DUTY_F_IDLE;
            return;
        }
        if (ctx && (!control.deferred || peo_ref_equal(control.player, ctx->player_ref))) {
            field_release_brake();
            if (peo_ent_exists(ref) && field_actor(ctx, ref, control.slot, peo_resolve_entity_ref(&ref))) {
                /* 外部抓捕优先。只撤销本次设置的标记，不清空 NPC 的其他任务。 */
                if (control.cuff_sent && !field_foreign(ref, control.slot) && peo_ped_is_cuffed(ref))
                    peo_ped_set_handcuffs(ref, 0);
                if (control.guard) peo_ped_set_block_events(ref, 0);
            }
        }
        if (!control.inquiry) mod_arrest_field_release(ref, control.slot);
    }
    control = (FieldControl){0};
}

void duty_field_reset(const PeoFrameCtx *ctx) {
    field_finish(ctx);
    escaping.ref = (PeoEntityRef){0};
    field_result = 0;
}

static void field_stage(int stage, uint32_t now) {
    control.stage = (uint8_t)stage;
    control.entered = now;
    if (!control.inquiry)
        mod_arrest_field_status(control.ref, control.slot, stage >= DUTY_F_CUFFED, stage == DUTY_F_IN_CAR);
}

static int field_resist(const PeoFrameCtx *ctx) {
    field_finish(ctx);
    field_stage(DUTY_F_RESIST, ctx->now_ms);
    field_notice("嫌犯拒捕，继续追捕或请求支援", "Suspect resisting. Pursue or request backup.");
    return 1;
}

static int field_danger(PeoEntityRef ref) {
    return peo_ped_is_shooting(ref) || peo_ped_is_in_melee(ref) ||
           peo_ped_is_in_combat(ref) || peo_ped_is_armed(ref, 1 | 4);
}

static int field_down(PeoEntityRef ref) {
    return peo_ped_is_getting_up(ref) || peo_ped_is_ragdoll(ref) ||
           peo_ped_is_stunned(ref) || peo_ped_was_knocked_out(ref);
}

/* Only an uncharged interview can initiate an escape task. The native chase
 * keeps its own AI. Never file an offence for a blocked or unobserved task. */
static int field_flight(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef car,
                        int stopped, int force) {
    if (!control.inquiry || field_down(p->ref) || !peo_task_can_issue(p->ref) ||
        peo_law_report_pending(p->ref) || !peo_ent_on_screen(p->ref) ||
        !peo_ent_has_los(ctx->player_ref, p->ref)) return 0;
    int fleeing = peo_ref_valid(car) && peo_ped_is_fleeing(p->ref) && peo_ent_speed(car) >= 3.f;
    if (!fleeing && !duty_evidence_resists(p->ref, stopped, force)) return 0;
    escaping.ref = p->ref;
    escaping.player = ctx->player_ref;
    escaping.slot = p->slot;
    escaping.origin = peo_ent_coords(p->ref);
    escaping.officer = ctx->player_pos;
    field_resist(ctx);
    if (fleeing) return 1; /* Keep a live driving task, observe the ignored stop. */
    if (peo_ref_valid(car)) {
        if (field_vehicle(car) && field_seated(p->ref, car, -1))
            peo_task_veh_flee_coord(p->ref, car, ctx->player_pos, 30.f);
    } else {
        PeoVec3 to = escaping.origin;
        float dx = to.x - ctx->player_pos.x, dy = to.y - ctx->player_pos.y;
        float d = peo_sqrtf(dx * dx + dy * dy);
        if (d < .1f) { dx = 1.f; dy = 0.f; d = 1.f; }
        to.x += 55.f * dx / d;
        to.y += 55.f * dy / d;
        peo_task_gang_run_to(p->ref, to);
    }
    return 1;
}

static void field_observe_flight(const PeoFrameCtx *ctx) {
    if (!peo_ref_valid(escaping.ref) || !peo_ref_equal(ctx->player_ref, escaping.player)) return;
    for (int i=0; i<ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!peo_ref_equal(p->ref, escaping.ref) || p->slot != escaping.slot) continue;
        if (!duty_evidence_subject(p) || !field_actor(ctx, p->ref, p->slot, p->ptr) ||
            p->is_cuffed || p->is_being_arrested || field_foreign(p->ref, p->slot) ||
            peo_dist_sq(ctx->player_pos, p->pos) > 55.f * 55.f || !peo_ent_on_screen(p->ref) ||
            !peo_ent_has_los(ctx->player_ref, p->ref) || peo_ent_speed(p->ref) < 1.8f ||
            peo_dist_sq(p->pos, escaping.origin) < 16.f ||
            peo_dist_sq(p->pos, escaping.officer) <= peo_dist_sq(escaping.origin, escaping.officer)) return;
        duty_evidence_fled(p->ref);
        escaping.ref = (PeoEntityRef){0};
        return;
    }
}

/* 核对实装武器编号。单独展示模拟搜查所得，绝不把未检出的枪报成实枪。 */
static int field_search(const PeoPedSnap *p, const PeoDutyCase *c) {
    static const uint32_t weapons[] = {
        0x29E48687U, 0xED6E6008U, 0xD39BACD9U, 0x5875B5DCU, 0xB46F4EFEU, 0x63900E61U,
        0x78F78BADU, 0x3B209582U, 0x62315124U, 0x5DD5E66DU, 0x298D4E30U, 0xB371B958U,
        0xD1882243U, 0xF2FB85F4U, 0x2F824957U, 0xF6F083A9U, 0x9A605B86U, 0x7115D13AU, 0x1FEF3CBDU
    };
    int cn = peo_language_chinese();
    const char *found = cn ? "未检出常见武器" : "No common weapon detected";
    int weapon_found = 1;
    if (peo_ped_is_armed(p->ref, 4)) found = cn ? "手持枪械" : "Gun drawn";
    else if (peo_ped_is_armed(p->ref, 1)) found = cn ? "手持近战武器" : "Melee weapon drawn";
    else {
        weapon_found = 0;
        for (unsigned i = 0; i < sizeof(weapons) / sizeof(weapons[0]); ++i) {
            if (!peo_ped_has_weapon(p->ref, weapons[i])) continue;
            found = i < 3 ? (cn ? "携带近战武器" : "Melee weapon found") :
                    i < 16 ? (cn ? "携带枪械" : "Firearm found") : (cn ? "携带爆炸武器" : "Explosive weapon found");
            weapon_found = 1;
            break;
        }
    }
    if (!peo_law_same_target(p->ref, p->ptr, p->slot)) return 0;
    DutyFinding result = {0};
    if (duty_evidence_subject(p)) duty_evidence_check(p->ref, DE_SEARCH, weapon_found, &result);
    char line[112];
    peo_snprintf(line, sizeof(line), cn ? "搜查  %u星  %s  %s" : "Search  %u-star  %s  %s",
                 (unsigned)c->stars, found, result.facts & DE_CONTRABAND ?
                 (cn ? "查获违禁品" : "Contraband seized") : peo_ped_is_cuffed(p->ref) ?
                 (cn ? "已上铐" : "Cuffed") : (cn ? "未上铐" : "Uncuffed"));
    peo_hud_show_text(line);
    return 1;
}

static int field_stop(const PeoFrameCtx *ctx, const PeoPedSnap *p, const PeoDutyCase *c, int surrender) {
    PeoEntityRef ref = p->ref, car = {0};
    if (control.stage == DUTY_F_RESIST && peo_ref_valid(escaping.ref)) return 0;
    if (control.stage != DUTY_F_IDLE && control.stage != DUTY_F_RESIST &&
        !(surrender && control.stage == DUTY_F_STOPPED)) return 0;
    if (peo_ped_is_in_any_vehicle(ref)) {
        if (surrender) return 0;
        car = peo_ped_get_vehicle(ref);
        if (!field_vehicle(car) || peo_ref_equal(car, ctx->duty_car) || !field_seated(ref, car, -1) ||
            (peo_ped_is_in_any_vehicle(ctx->player_ref) && peo_ref_equal(peo_ped_get_vehicle(ctx->player_ref), car)) ||
            (peo_ref_valid(ctx->partner_ref) && peo_ent_exists(ctx->partner_ref) &&
             peo_ped_is_in_any_vehicle(ctx->partner_ref) && peo_ref_equal(peo_ped_get_vehicle(ctx->partner_ref), car)))
            return 0;
    }
    if (field_danger(ref)) return field_resist(ctx);
    if (!duty_field_owns(ref)) {
        int inquiry = c->incident == PEO_INCIDENT_NONE;
        if (!inquiry && !mod_arrest_field_claim(p)) return 0;
        control = (FieldControl){.player=ctx->player_ref, .ref=ref, .slot=p->slot,
            .incident=c->incident, .reported=c->reported_ms, .sampled=ctx->now_ms, .inquiry=inquiry};
    }
    if (peo_ref_valid(car)) duty_evidence_driver(ref, car);
    if (field_flight(ctx, p, car, 0, surrender)) return 1;
    if (!control.guard) {
        peo_ped_set_block_events(ref, 1);
        control.guard = 1;
    }
    field_stage(DUTY_F_STOPPING, ctx->now_ms);
    if (surrender) {
        peo_task_hands_up(ref, 20000, ctx->player_ref);
        control.hands_sent = 1;
    } else {
        if (peo_ref_valid(car)) {
            control.halt = car;
            float distance = 2.f + peo_ent_speed(car) * 1.2f;
            peo_veh_halt(car, distance < 30.f ? distance : 30.f, 7);
        } else peo_task_stand_still(ref, 15000);
    }
    return 1;
}

/* 警局按原案消星。账本的 closed 只表示已提交，仍要另外核对原生回执。 */
static void field_receipt(const PeoFrameCtx *ctx) {
    PeoEntityRef ref = control.ref;
    void *ptr = peo_resolve_entity_ref(&ref);
    if (ctx->now_ms - control.entered > 4000U || !field_actor(ctx, ref, control.slot, ptr) ||
        field_foreign(ref, control.slot)) {
        field_finish(ctx);
        return;
    }
    void *law = peo_get_c4a(control.slot);
    if (!peo_c4a_owned_by(law, ptr)) return;
    uint32_t current = peo_c4a_get_incident_id(law);
    if (peo_law_has_incident(current) && current != control.incident) {
        field_finish(ctx);
        return;
    }
    if (peo_c4a_get_wanted_level(law) != 0) return;
    if (field_aboard() && peo_ent_speed(control.cruiser) <= .5f && peo_task_can_issue(ref))
        peo_task_leave_any_vehicle(ref, 0, 0);
    duty_evidence_close(ref, 1);
    field_finish(ctx);
    field_result = 1;
    field_notice("警局已接收嫌犯", "Booking confirmed.");
}

static int field_check(const PeoFrameCtx *ctx, int field, const PeoPedSnap *p, const PeoDutyCase *c) {
    PeoEntityRef ref = p->ref;
    if (!duty_evidence_subject(p) || field_down(ref) || field_danger(ref)) return 0;
    if (field == PH_DUTY_PLATE && peo_ped_is_in_any_vehicle(ref)) {
        PeoEntityRef car = peo_ped_get_vehicle(ref);
        if (!field_vehicle(car) || !field_seated(ref, car, -1) || peo_ref_equal(car, ctx->duty_car) ||
            !duty_evidence_driver(ref, car)) return 0;
    } else {
        if (!duty_field_owns(ref) || (control.stage != DUTY_F_STOPPED &&
            control.stage != DUTY_F_HANDS_UP && control.stage != DUTY_F_CUFFED) ||
            peo_ped_is_in_any_vehicle(ctx->player_ref) || peo_ped_is_in_any_vehicle(ref) ||
            !(peo_ent_speed(ref) <= 1.f)) return 0;
    }
    if (field == PH_DUTY_SEARCH) return field_search(p, c);
    int cn = peo_language_chinese();
    char text[112];
    DutyFinding f;
    if (field == PH_DUTY_TICKET || field == PH_DUTY_WARN || field == PH_DUTY_RELEASE) {
        if (!control.inquiry || peo_law_report_pending(ref)) return 0;
        if (field == PH_DUTY_TICKET) {
            if (!duty_evidence_ticket(ref, &f)) return 0;
            peo_snprintf(text, sizeof(text), cn ? "已开罚单 $%u  可继续核查或放行" :
                         "Citation $%u. Continue checking or release.", f.fee);
            peo_hud_show_text(text);
            return 1;
        }
        int result = duty_evidence_close(ref, field == PH_DUTY_WARN ? 4 : 6);
        if (!result) return 0;
        if (peo_task_can_issue(ref)) peo_task_stand_still(ref, 250);
        field_finish(ctx);
        field_result = result;
        if (duty_evidence_verdict(ref) == 3)
            field_notice("已放行，关键指控未核实，处置被驳回", "Released. Disposition rejected for missing checks.");
        else if (result == 4) field_notice("已警告并放行", "Warning issued. Released.");
        else if (result == 5) field_notice("已开罚并放行", "Cited and released.");
        else field_notice("已放行", "Released.");
        return 1;
    }
    if (field < PH_DUTY_ID || field > PH_DUTY_DRUG ||
        !duty_evidence_check(ref, 1U << (field - PH_DUTY_ID), 0, &f)) return 0;
    switch (field) {
    case PH_DUTY_ID:
        peo_snprintf(text, sizeof(text), cn ? "身份 LD-%u  %s" : "ID LD-%u  %s", f.number,
            f.facts & DE_WARRANT ? (cn ? "在逃人员" : "Active warrant") :
            f.facts ? (cn ? "与投诉记录相符" : "Complaint matched") : (cn ? "无在逃记录" : "No warrant"));
        break;
    case PH_DUTY_LICENSE:
        peo_snprintf(text, sizeof(text), cn ? "驾照 DL-%u  %s" : "License DL-%u  %s", f.number,
            f.facts ? (cn ? "已吊销" : "Suspended") : (cn ? "有效" : "Valid"));
        break;
    case PH_DUTY_PLATE:
        peo_snprintf(text, sizeof(text), cn ? "车牌 LE-%u  %s" : "Plate LE-%u  %s", f.number,
            f.facts & DE_STOLEN ? (cn ? "登记失窃" : "Stolen") :
            f.facts ? (cn ? "登记过期" : "Expired registration") : (cn ? "正常" : "Clear"));
        break;
    case PH_DUTY_BREATH:
        peo_snprintf(text, sizeof(text), cn ? "酒测 %u mg/100mL  %s" : "BAC %u mg/100mL  %s", f.bac,
            f.bac >= 80 ? (cn ? "超标" : "Over limit") : (cn ? "未超标" : "Below limit"));
        break;
    default:
        if (f.positive) field_notice("毒测阳性", "Drug screen positive.");
        else field_notice("毒测阴性", "Drug screen negative.");
        return 1;
    }
    peo_hud_show_text(text);
    return 1;
}

static int field_action(const PeoFrameCtx *ctx, int field, const PeoPedSnap *p, uint32_t incident, int at_station) {
    PeoDutyCase c;
    if (!field_ready(ctx) || control.stage == DUTY_F_TRANSFER || !field_case(ctx, p, incident, &c)) return 0;
    PeoEntityRef ref = p->ref;
    int mine = duty_field_owns(ref);
    int aboard = mine && field_aboard();
    float radius = (field == PH_DUTY_STOP || field == PH_DUTY_PLATE) ? 35.f : field == PH_DUTY_SURRENDER ? 15.f :
                   field == PH_DUTY_CUFF ? 3.0f : 3.5f;
    if (!aboard && (!(peo_dist_sq(ctx->player_pos, peo_ent_coords(ref)) <= radius * radius) ||
        (!mine && (!c.visible || !peo_ent_on_screen(ref))) || !peo_ent_has_los(ctx->player_ref, ref))) return 0;
    if (field >= PH_DUTY_ID && field <= PH_DUTY_RELEASE) return field_check(ctx, field, p, &c);
    if (field == PH_DUTY_CHECK)
        return mine && !peo_ped_is_in_any_vehicle(ref) && !peo_ped_is_in_any_vehicle(ctx->player_ref) &&
               peo_ent_speed(ref) <= 1.f && field_search(p, &c);
    int is_down = field_down(ref);
    if (!peo_task_can_issue(ref) || (is_down && field != PH_DUTY_CUFF)) return 0;
    if (field == PH_DUTY_STOP || field == PH_DUTY_SURRENDER)
        return field_stop(ctx, p, &c, field == PH_DUTY_SURRENDER);
    if (field == PH_DUTY_CUFF) {
        if (!peo_law_has_incident(incident) || control.inquiry || field_danger(ref) ||
            control.cuff_sent || peo_ped_is_in_any_vehicle(ctx->player_ref) ||
            peo_ped_is_in_any_vehicle(ref) || peo_ped_is_cuffed(ref)) return 0;
        if (is_down) {
            if (!(peo_ent_speed(ref) <= .6f)) return 0;
            if (!mine) {
                if (control.stage != DUTY_F_IDLE && control.stage != DUTY_F_RESIST) return 0;
                if (!mod_arrest_field_claim(p)) return 0;
                control = (FieldControl){.player=ctx->player_ref, .ref=ref, .slot=p->slot,
                    .incident=c.incident, .reported=c.reported_ms, .sampled=ctx->now_ms};
            }
            if (!control.guard) {
                peo_ped_set_block_events(ref, 1);
                control.guard = 1;
            }
            field_stage(DUTY_F_HANDS_UP, ctx->now_ms);
        } else {
            if (!mine || !(peo_ent_speed(ref) <= .45f)) return 0;
            if (control.stage == DUTY_F_HANDS_UP) {
                if (ctx->now_ms - control.entered < 600U || ctx->now_ms - control.entered >= 20000U) return 0;
            } else if (control.stage == DUTY_F_STOPPED) {
                if (ctx->now_ms - control.entered < 600U) return 0;
                field_stage(DUTY_F_HANDS_UP, ctx->now_ms);
            } else {
                return 0;
            }
        }
        if (arrest_scene_start(ctx->player_ref, ref, 1, is_down, ctx->now_ms)) {
            control.cuff_anim = 1;
            control.cuff_sent = 1;
            control.cuff_ms = ctx->now_ms;
            field_notice("正在为嫌犯上铐", "Cuffing suspect.");
            return 1;
        }
        if (!peo_ped_set_handcuffs(ref, 1)) return 0;
        control.cuff_sent = 1;
        control.cuff_ms = ctx->now_ms;
        return 1;
    }
    if (!mine || control.inquiry || !peo_law_has_incident(incident) || field_danger(ref)) return 0;
    if (control.stage < DUTY_F_CUFFED || !control.cuff_sent || !peo_ped_is_cuffed(ref)) return 0;
    if (field == PH_DUTY_ESCORT && control.stage == DUTY_F_CUFFED && !peo_ped_is_in_any_vehicle(ref)) {
        field_stage(DUTY_F_FOLLOW, ctx->now_ms);
        control.attempts = 0;
        control.move_ms = ctx->now_ms - 4500U;
        field_notice("嫌犯跟随中。请驾驶警车并停稳等候", "Escort active. Take the wheel of a parked police car.");
        return 1;
    }
    if (field != PH_DUTY_HANDOVER || (aboard ? !(peo_ent_speed(control.cruiser) <= .5f) :
        (control.rear || peo_ped_is_in_any_vehicle(ctx->player_ref) || peo_ped_is_in_any_vehicle(ref)))) return 0;
    if (at_station) {
        peo_law_clear(ctx, ref);
        if (!peo_law_case_closed(ref, incident)) return 0;
        field_stage(DUTY_F_TRANSFER, ctx->now_ms);
        field_receipt(ctx);
        return 1;
    }
    if (aboard || !mod_arrest_field_transfer(ctx, p)) {
        field_notice("请送往警局，或在空闲警员附近徒步移交一至二星嫌犯",
                     "Drive to the station or hand off a 1–2 star suspect on foot near a free officer.");
        return 0;
    }
    duty_evidence_close(ref, 2);
    control = (FieldControl){0}; /* 手铐和事件屏蔽已由 AI 会话接手。 */
    field_result = 2;
    field_notice("现场警员已接手押送", "Officer took custody.");
    return 1;
}

static void field_follow(const PeoFrameCtx *ctx, float distance) {
    uint32_t elapsed = ctx->now_ms - control.move_ms;
    PeoEntityRef ref = control.ref;
    if (control.rear) {
        if (field_aboard()) {
            control.seated_ms = ctx->now_ms;
            control.attempts = 0;
            if (control.stage != DUTY_F_IN_CAR) field_stage(DUTY_F_IN_CAR, ctx->now_ms);
            return;
        }
        /* 同一辆车的驾驶座与乘客回执可能不同帧。短暂缺样期间不允许移交。 */
        if (control.stage == DUTY_F_IN_CAR && ctx->now_ms - control.seated_ms < 1200U) return;
        if (control.stage == DUTY_F_FOLLOW && elapsed < 10000U &&
            field_cruiser(control.cruiser) && peo_ent_speed(control.cruiser) <= 1.f) return;
        if (peo_ped_is_in_any_vehicle(ref)) {
            /* 驾驶员下车后不能替新驾驶员押送，也不能从行驶中的车上强拉下车。 */
            if (field_vehicle(control.cruiser) && field_seated(ref, control.cruiser, control.rear) &&
                !peo_ped_is_in_any_vehicle(control.player) && peo_ent_speed(control.cruiser) <= .5f &&
                !peo_ref_valid(peo_veh_ped_in_seat(control.cruiser, -1)) && peo_task_can_issue(ref)) {
                peo_task_leave_any_vehicle(ref, 0, 0);
            } else { field_finish(ctx); return; }
        }
        control.rear = 0;
        control.cruiser = (PeoEntityRef){0};
        if (control.attempts >= 2 && !peo_ped_is_in_any_vehicle(ref)) {
            field_stage(DUTY_F_CUFFED, ctx->now_ms);
            field_notice("后座登车失败。请靠近车门或换车，再次选择押送",
                         "Boarding failed. Move closer or change cars, then select Escort again.");
            return;
        }
        field_stage(DUTY_F_FOLLOW, ctx->now_ms);
        control.move_ms = ctx->now_ms;
        return;
    }
    if (peo_ped_is_in_any_vehicle(ref)) {
        if (elapsed >= 4500U) field_finish(ctx);
        return;
    }
    if (elapsed < 4000U || field_down(ref) || !peo_task_can_issue(ref)) return;
    if (!peo_ped_is_in_any_vehicle(control.player)) {
        if (distance > 1.85f) {
            peo_task_go_to_entity(ref, control.player, 4500, 1.25f, 1.6f);
            control.move_ms = ctx->now_ms;
        }
        return;
    }
    PeoEntityRef car = peo_ped_get_vehicle(control.player);
    if (!(distance <= 12.f) || !field_cruiser(car) || !(peo_ent_speed(car) <= .5f)) return;
    for (int seat = 1; seat <= 2; ++seat) {
        if (!peo_veh_seat_free(car, seat) || peo_ref_valid(peo_veh_ped_in_seat(car, seat))) continue;
        control.rear = (uint8_t)seat;
        control.cruiser = car;
        ++control.attempts;
        control.move_ms = ctx->now_ms;
        peo_task_enter_vehicle(ref, car, 9500, seat, 1.5f, 1);
        return;
    }
}

static void field_step(const PeoFrameCtx *ctx) {
    PeoEntityRef ref = control.ref;
    uint32_t elapsed = ctx->now_ms - control.entered;
    if (control.stage == DUTY_F_RESIST) {
        if (elapsed >= 5000U) {
            control = (FieldControl){0};
            escaping.ref = (PeoEntityRef){0};
        } else field_observe_flight(ctx);
        return;
    }
    if (!peo_ref_equal(control.player, ctx->player_ref) || !duty_field_owns(ref)) {
        field_finish(ctx);
        return;
    }
    if (control.stage == DUTY_F_TRANSFER) { field_receipt(ctx); return; }
    const PeoPedSnap *p = NULL;
    for (int i = 0; i < ctx->ped_count; ++i) {
        if (peo_ref_equal(ctx->peds[i].ref, ref)) { p = &ctx->peds[i]; break; }
    }
    PeoPedSnap recovered;
    PeoDutyCase c;
    if (!p && peo_law_duty_snapshot(ctx, ref, &recovered)) p = &recovered;
    /* A crowded scan can omit an otherwise live interview. Keep the lease
     * briefly, never issue commands or synthesize a sighting from a stale row. */
    if (!p && control.inquiry && peo_ent_exists(ref) && duty_evidence_matches(ref) &&
        field_actor(ctx, ref, control.slot, peo_resolve_entity_ref(&ref)) &&
        !field_foreign(ref, control.slot) && !peo_is_suspect_in_arrest_session(control.slot) &&
        !peo_ped_is_cuffed(ref)) {
        if (!control.missing_since) control.missing_since = ctx->now_ms;
        if (ctx->now_ms - control.missing_since <= 1500U) return;
    }
    control.missing_since = 0;
    /* LAW can publish the star before the incident ID. Wait without issuing
     * any new task, but don't lose the original contact or expose cuffs. */
    if (control.inquiry && p && !peo_law_has_incident(p->incident_id) &&
        peo_law_report_pending(ref) && duty_evidence_subject(p) &&
        field_actor(ctx, ref, control.slot, p->ptr) && !field_foreign(ref, control.slot) &&
        !p->is_cuffed && !peo_is_suspect_in_arrest_session(control.slot)) {
        if (!control.pending_since) control.pending_since = ctx->now_ms;
        if (ctx->now_ms - control.pending_since <= 4000U) return;
        field_finish(ctx);
        return;
    }
    control.pending_since = 0;
    uint32_t id = control.inquiry && p && peo_law_has_incident(p->incident_id) ?
        p->incident_id : control.incident;
    if (!field_case(ctx, p, id, &c)) { field_finish(ctx); return; }
    float distance = peo_dist(ctx->player_pos, p->pos);
    if (!(distance <= (control.stage == DUTY_F_STOPPING ? 55.f : 35.f))) { field_finish(ctx); return; }
    if (field_danger(ref)) { field_resist(ctx); return; }
    if (control.stage == DUTY_F_STOPPING) {
        /* 举手接口没有动作回执。先观察停止抵抗、在地面站稳，再开放上铐。 */
        if (control.hands_sent) {
            if (elapsed > 3000U || peo_ped_is_in_any_vehicle(ref)) field_resist(ctx);
            else if (elapsed >= 600U && !field_down(ref) && peo_ent_speed(ref) <= .45f)
                field_stage(DUTY_F_HANDS_UP, control.entered);
            return;
        }
        if (elapsed > 9500U) { field_resist(ctx); return; }
        if (peo_ped_is_in_any_vehicle(ref)) {
            PeoEntityRef car = control.halt;
            if (!field_vehicle(car)) { field_finish(ctx); return; }
            if (control.leaving) return;
            if (!field_seated(ref, car, -1)) { field_finish(ctx); return; }
            if (peo_ent_speed(car) <= .5f && peo_ent_has_los(control.player, ref) &&
                peo_task_can_issue(ref)) {
                peo_task_leave_any_vehicle(ref, 0, 0);
                control.leaving = 1;
            }
            return;
        }
        if (peo_ref_valid(control.halt)) {
            field_release_brake();
            if (peo_task_can_issue(ref)) peo_task_stand_still(ref, 15000);
        }
        if (peo_ent_speed(ref) <= .45f && !field_down(ref)) {
            control.move_ms = ctx->now_ms;
            field_stage(DUTY_F_STOPPED, ctx->now_ms);
        }
        return;
    }
    if (control.stage == DUTY_F_STOPPED || (control.stage == DUTY_F_HANDS_UP && !control.cuff_sent)) {
        if (elapsed > (control.stage == DUTY_F_STOPPED ? 60000U : 20000U)) field_finish(ctx);
        else if (elapsed > 1700U && (peo_ent_speed(ref) > 1.8f || peo_ped_is_in_any_vehicle(ref)))
            field_resist(ctx);
        else if (control.stage == DUTY_F_STOPPED && !field_down(ref) && !peo_ped_is_in_any_vehicle(ref)) {
            if (field_flight(ctx, p, (PeoEntityRef){0}, 1, 0)) return;
            int stress = duty_evidence_stress(ref);
            int warning = stress >= 80 ? 2 : stress >= 55;
            if (control.inquiry && warning > control.warned && distance < 8.f &&
                peo_ent_on_screen(ref) && peo_ent_has_los(ctx->player_ref, ref)) {
                control.warned = (uint8_t)warning;
                if (warning == 2) field_notice("对方非常紧张，留意逃跑", "High stress. Watch for flight.");
                else field_notice("对方有些紧张，请先核查身份", "Subject looks nervous. Check ID first.");
            }
            /* Short holds limit disruption if the suspect streams out. Renew only near expiry. */
            if (ctx->now_ms - control.move_ms >= 13000U && distance < 8.f && peo_task_can_issue(ref)) {
                peo_task_stand_still(ref, 15000);
                control.move_ms = ctx->now_ms;
            }
        }
        return;
    }
    if (control.stage == DUTY_F_HANDS_UP) {
        if (control.cuff_anim) {
            ArrestSceneState sc = arrest_scene_state(ref);
            if (sc == ARREST_SCENE_ACTIVE) {
                if (ctx->now_ms - control.cuff_ms >= 16000U) {
                    field_finish(ctx);
                    field_notice("上铐动作超时，请重新控制嫌犯", "Cuffing timed out. Regain control.");
                }
                return;
            }
            arrest_scene_consume(ref);
            control.cuff_anim = 0;
            control.cuff_ms = ctx->now_ms;
            if (!peo_ped_is_cuffed(ref)) peo_ped_set_handcuffs(ref, 1);
        }
        if (peo_ped_is_cuffed(ref)) {
            if (peo_ped_is_in_any_vehicle(ref)) { field_finish(ctx); return; }
            field_stage(DUTY_F_CUFFED, ctx->now_ms);
            if (peo_task_can_issue(ref)) peo_task_stand_still(ref, 8000);
            field_notice("已上铐。可押送至警车或移交现场警员", "Suspect cuffed. Escort to cruiser or hand over.");
        } else if (ctx->now_ms - control.cuff_ms >= 2000U) {
            field_finish(ctx);
            field_notice("未确认上铐，请重新控制嫌犯", "Cuffs not confirmed. Regain control.");
        }
        return;
    }
    if (!peo_ped_is_cuffed(ref) || (control.stage == DUTY_F_CUFFED &&
        (elapsed > 90000U || peo_ped_is_in_any_vehicle(ref)))) { field_finish(ctx); return; }
    if (control.stage == DUTY_F_FOLLOW || control.stage == DUTY_F_IN_CAR)
        field_follow(ctx, distance);
}

/* 手机和轮询均走同一拘捕调度规则。任务仲裁按阶段检查共享拘捕槽，
 * 每次执行后恢复调用方阶段，其他模块仍不能抢占本会话。 */
int duty_field_command(const PeoFrameCtx *ctx, int field, const PeoPedSnap *p, uint32_t incident, int at_station) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->shutdown_req || control.deferred ||
        !((field >= PH_DUTY_STOP && field <= PH_DUTY_HANDOVER) ||
          (field >= PH_DUTY_ID && field <= PH_DUTY_RELEASE))) return 0;
    uint8_t original = ctrl->tel.script_stage;
    ctrl->tel.script_stage = PEO_STAGE_ARREST;
    int ok = field_action(ctx, field, p, incident, at_station);
    ctrl->tel.script_stage = original;
    return ok;
}

void duty_field_update(const PeoFrameCtx *ctx, int at_station) {
    (void)at_station; /* 到站需要玩家明确移交，不能仅因经过警局而结案。 */
    if (control.deferred) { field_finish(ctx); return; }
    if (control.stage == DUTY_F_IDLE) return;
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->shutdown_req || !field_ready(ctx)) { duty_field_reset(ctx); return; }
    if (ctx->now_ms - control.sampled < 150U) return;
    control.sampled = ctx->now_ms;
    uint8_t original = ctrl->tel.script_stage;
    ctrl->tel.script_stage = PEO_STAGE_ARREST;
    field_step(ctx);
    ctrl->tel.script_stage = original;
}
