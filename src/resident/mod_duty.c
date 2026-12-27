/* 玩家执勤只读案件账本。唯一可写的警务操作是向核实后的原案申请支援。 */
#include "mod_duty.h"
#include "peo_duty_text.h"
#include "law_events.h"
#include "mod_police_ai.h"
#include "mod_gang_hit.h"
#include "mod_interact_call.h"

typedef struct DutyRow {
    PeoEntityRef ref;
    uint32_t slot, reported_ms, incident;
    int32_t token;
    PeoEntityRef cop;
    PeoVec3 from, goal;
    uint32_t sample_ms, progress_ms, dispatch_ms;
    uint8_t support, state;
} DutyRow;

static struct {
    PeoEntityRef player, key_owner;
    int32_t selected, key;
    uint32_t notice_ms;
    uint8_t ready, notified;
    int count;
    DutyRow rows[PEO_DUTY_MAX];
} shift;
/* 不随下班、换人或任务恢复归零。旧应用实例另由会话号隔离。 */
static int32_t last_token, last_shift;

void mod_duty_reset(void) {
    peo_memset(&shift, 0, sizeof(shift));
}

static int eligible(const PeoFrameCtx *ctx) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->shutdown_req || !ctrl->cfg.fruitbasket_enabled ||
        !ctrl->cfg.vcpd_phone_app_enabled || !ctrl->cfg.vcpd_enabled ||
        !ctx->player_valid || !ctx->player_ptr || ctx->mission_suspended ||
        !peo_ref_valid(ctx->player_ref)) return DUTY_UNAVAILABLE;
    if (ctx->player_wanted_level) return DUTY_WANTED;
    if (mod_gang_hit_is_active() || mod_interact_gang_order_id()) return DUTY_GANG;
    if (!peo_ref_valid(shift.player) && mod_interact_is_calling()) return DUTY_CALL;
    if (peo_ent_is_dead(ctx->player_ref)) return DUTY_UNAVAILABLE;
    /* 玩家有自己的 LAW 编号，不能用全局警情数量或 NPC 的 C4A 编号代替。 */
    if (peo_law_get_wanted_incident(ctx->player_ref) >= 0) return DUTY_PLAYER_CASE;
    return DUTY_OK;
}

void mod_duty_update(PeoFrameCtx *ctx) {
    ctx->player_on_duty = 0;
    if (!ctx->player_valid || ctx->mission_suspended || ctx->player_wanted_level ||
        !peo_ref_equal(shift.key_owner, ctx->player_ref)) shift.key = 0;
    if (!peo_ref_valid(shift.player)) return;
    int reason = peo_ref_equal(shift.player, ctx->player_ref) ? eligible(ctx) : DUTY_UNAVAILABLE;
    if (reason != DUTY_OK) {
        peo_logf("[Duty] end reason=%d focus=%d", reason, shift.selected);
        mod_duty_reset();
        return;
    }
    ctx->player_on_duty = 1;
}

static int crime_kind(uint32_t crime) {
    switch (crime) {
        case PEO_CRIME_ASSAULT_MELEE: return 1;
        case PEO_CRIME_ASSAULT_ARMED: return 2;
        case PEO_CRIME_DISCHARGE_GUN: return 3;
        case PEO_CRIME_CARJACK: return 4;
        case PEO_CRIME_HIT_AND_RUN: case PEO_CRIME_HIT_AND_RUN_COP: return 5;
        case PEO_CRIME_COP_ASSAULT: case PEO_CRIME_COP_DEADLY: return 6;
        default: return 0;
    }
}

static int bearing(PeoVec3 here, PeoVec3 there) {
    float x = there.x - here.x, y = there.y - here.y;
    float ax = x < 0.f ? -x : x, ay = y < 0.f ? -y : y;
    if (ax <= ay * 0.41421356f) return y >= 0.f ? 0 : 4;
    if (ay <= ax * 0.41421356f) return x >= 0.f ? 2 : 6;
    return x >= 0.f ? (y >= 0.f ? 1 : 3) : (y >= 0.f ? 7 : 5);
}

static int phase(const PeoDutyCase *c) {
    if (c->custody) return DUTY_CUSTODY;
    if (!peo_law_has_incident(c->incident)) return DUTY_PENDING;
    return c->visible ? DUTY_VISIBLE : DUTY_SEARCH;
}

static int matches(const DutyRow *r, const PeoPedSnap *p, const PeoDutyCase *c) {
    return peo_ref_equal(r->ref, p->ref) && r->slot == p->slot && r->reported_ms == c->reported_ms &&
           (r->incident == c->incident || !peo_law_has_incident(r->incident));
}

/* 只把同案警员、明确响应此人或正在接手此人的警员算作支援。 */
static int responding(const PeoPedSnap *p, const DutyRow *r) {
    if (peo_law_has_incident(p->incident_id) && p->incident_id != r->incident) return 0;
    if (mod_police_ai_busy_elsewhere(p->ref, r->ref)) return 0;
    for (int i = 0; i < PEO_MAX_ARREST_SLOTS; ++i) {
        const PeoSharedArrestSlot *s = &g_peo_shared_arrests[i];
        if (s->active && s->cop_slot == p->slot && peo_ref_equal(s->cop_ref, p->ref))
            return s->suspect_slot == r->slot && peo_ref_equal(s->suspect_ref, r->ref);
    }
    return (peo_law_has_incident(r->incident) && p->incident_id == r->incident) ||
           mod_police_ai_engaged_with(p->ref, r->ref);
}

static int support(const PeoFrameCtx *ctx, DutyRow *r, const PeoDutyCase *c) {
    const PeoPedSnap *nearest = NULL;
    float best = 1.e10f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop || p->is_player || p->is_partner || p->is_dead || p->is_cuffed ||
            p->is_being_arrested || p->wanted_level || !peo_ref_valid(p->ref) ||
            peo_ref_equal(ctx->player_ref, p->ref) || peo_ref_equal(ctx->partner_ref, p->ref)) continue;
        float d = peo_dist_sq(p->pos, c->last_seen);
        if (!(d < best) || !responding(p, r) || !peo_law_same_target(p->ref, p->ptr, p->slot)) continue;
        nearest = p;
        best = d;
    }
    int recent_request = c->dispatched && c->dispatch_ms != r->dispatch_ms;
    r->dispatch_ms = c->dispatch_ms;
    int fallback = c->initial_only ? DUTY_INITIAL : c->dispatched ? DUTY_REQUESTED : DUTY_NONE;
    if (r->support == DUTY_LOST && !recent_request) fallback = DUTY_LOST;
    int observed = r->support == DUTY_ARRIVED || r->support == DUTY_APPROACHING;
    uint32_t now = ctx->now_ms;
    if (!nearest) {
        r->cop = (PeoEntityRef){0};
        if (observed && !recent_request)
            return now - r->progress_ms <= 2500U ? r->support : DUTY_LOST;
        return fallback;
    }
    /* 比较同一名警员向上次固定目击点的移动，防止嫌犯靠近静止警员造成误判。 */
    int same = peo_ref_equal(nearest->ref, r->cop);
    int close = best <= 35.f * 35.f;
    int progress = 0;
    if (!same || now - r->sample_ms >= 750U || close) {
        progress = same && !close &&
            peo_dist(nearest->pos, r->goal) + 1.f < peo_dist(r->from, r->goal);
        r->cop = nearest->ref;
        r->from = nearest->pos;
        r->goal = c->last_seen;
        r->sample_ms = now;
    }
    if (close || progress) {
        r->progress_ms = now;
        return close ? DUTY_ARRIVED : DUTY_APPROACHING;
    }
    if (observed && !recent_request) {
        if (now - r->progress_ms > 2500U) return DUTY_LOST;
        return r->support;
    }
    return fallback;
}

/* 每个变化只尝试提示一次。让已有字幕优先，不在主案失效后重放旧消息。 */
static void notify(const PeoFrameCtx *ctx, const DutyRow *r, const int32_t *row) {
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    int state = row[DUTY_STATE], help = row[DUTY_SUPPORT];
    int primary = shift.selected == r->token;
    if (primary && (state != r->state || help != r->support))
        peo_logf("[Duty] status case=%d phase=%d support=%d", r->token, state, help);
    if (!cfg->crime_notify || !shift.ready ||
        (shift.notified && ctx->now_ms - shift.notice_ms < cfg->crime_notify_cd_ms)) return;
    int en = !peo_language_chinese();
    const char *label;
    if (primary && r->state != state && (state == DUTY_SEARCH || state == DUTY_CUSTODY)) {
        label = duty_state_text[state][en];
    } else if (primary && r->support != help &&
               (help == DUTY_APPROACHING || help == DUTY_ARRIVED || help == DUTY_LOST)) {
        label = duty_support_text[help][en];
    } else if (r->state == DUTY_PENDING && (state == DUTY_VISIBLE || state == DUTY_SEARCH) &&
               ctx->now_ms - r->reported_ms <= 4000U) {
        label = cfg->crime_notify_detail ? duty_kind_text[row[DUTY_KIND]][en] : en ? "New case" : "新警情";
    } else return;
    static char line[144];
    peo_snprintf(line, sizeof(line), en ? "VCPD  %s  %d-star  %s %d m" : "VCPD  %s  %d星  %s %d米",
                 label, row[DUTY_STARS], duty_bearing_text[row[DUTY_BEARING]][en], row[DUTY_METERS]);
    if (peo_hud_try_notice(line)) {
        shift.notified = 1;
        shift.notice_ms = ctx->now_ms;
    }
}

static void append_case(const PeoFrameCtx *ctx, const PeoPedSnap *p, int recovered,
                        DutyRow *next, int32_t *v) {
    int n = v[PH_DUTY_COUNT];
    if (n >= PEO_DUTY_MAX) return;
    PeoDutyCase c;
    if (!peo_law_duty_case(p, &c)) return;
    if (recovered) c.visible = 0; /* 仅保留最后目击，原人重新入表前不能呼援。 */
    float distance = peo_dist(ctx->player_pos, c.last_seen);
    if (!(distance >= 0.f && distance < 100000.f)) return;
    for (int j = 0; j < n; ++j)
        if (peo_ref_equal(next[j].ref, p->ref)) return;
    DutyRow *r = &next[n];
    *r = (DutyRow){.ref = p->ref, .slot = p->slot, .reported_ms = c.reported_ms};
    for (int j = 0; j < shift.count; ++j) {
        if (matches(&shift.rows[j], p, &c)) {
            *r = shift.rows[j];
            break;
        }
    }
    if (!r->token) {
        if (recovered || last_token == INT32_MAX) return;
        r->token = ++last_token;
        peo_logf("[Duty] case=%d kind=%d stars=%u", r->token, crime_kind(c.crime), (unsigned)c.stars);
    }
    r->incident = c.incident;
    int32_t *row = v + PH_DUTY_AT(n, 0);
    row[DUTY_TOKEN] = r->token;
    row[DUTY_STARS] = c.stars;
    row[DUTY_KIND] = crime_kind(c.crime);
    row[DUTY_METERS] = (int32_t)distance;
    row[DUTY_BEARING] = bearing(ctx->player_pos, c.last_seen);
    row[DUTY_STATE] = phase(&c);
    row[DUTY_SUPPORT] = support(ctx, r, &c);
    notify(ctx, r, row);
    r->support = (uint8_t)row[DUTY_SUPPORT];
    r->state = (uint8_t)row[DUTY_STATE];
    if (r->token == shift.selected) v[PH_DUTY_SELECTED] = r->token;
    ++v[PH_DUTY_COUNT];
}

/* 只在更新手机遥测时重建，主案优先占一格。手机只能取得临时编号和相对方位。 */
void mod_duty_publish(const PeoFrameCtx *ctx, PeoPhoneState *out) {
    int32_t *v = out->value;
    peo_memset(v + PH_DUTY_SET, 0, (PH_DUTY_KEY + 1 - PH_DUTY_SET) * sizeof(*v));
    v[PH_DUTY_REASON] = eligible(ctx);
    if (v[PH_DUTY_REASON] != DUTY_OK) {
        shift.key = 0;
        return;
    }
    /* 上下班也绑定到玩家代际。命令滞留期间换人、下班再上岗都必须重新点击。 */
    if (!shift.key || !peo_ref_equal(shift.key_owner, ctx->player_ref)) {
        if (last_shift == INT32_MAX / 2) return;
        shift.key_owner = ctx->player_ref;
        shift.key = 2 * ++last_shift + !ctx->player_on_duty;
    }
    v[PH_DUTY_KEY] = shift.key;
    if (!ctx->player_on_duty || !peo_ref_equal(ctx->player_ref, shift.player)) return;
    v[PH_DUTY_ACTIVE] = 1;
    DutyRow next[PEO_DUTY_MAX];
    PeoEntityRef primary = {0};
    for (int j = 0; j < shift.count; ++j)
        if (shift.rows[j].token == shift.selected) primary = shift.rows[j].ref;
    if (peo_ref_valid(primary)) {
        PeoPedSnap recovered;
        if (peo_law_duty_snapshot(ctx, primary, &recovered))
            append_case(ctx, &recovered, 1, next, v);
        else for (int i = 0; i < ctx->ped_count; ++i) {
            if (!peo_ref_equal(primary, ctx->peds[i].ref)) continue;
            append_case(ctx, &ctx->peds[i], 0, next, v);
            break;
        }
    }
    for (int i = 0; i < ctx->ped_count && v[PH_DUTY_COUNT] < PEO_DUTY_MAX; ++i) {
        if (!peo_ref_equal(primary, ctx->peds[i].ref))
            append_case(ctx, &ctx->peds[i], 0, next, v);
    }
    shift.ready = 1;
    shift.count = v[PH_DUTY_COUNT];
    shift.selected = v[PH_DUTY_SELECTED];
    peo_memcpy(shift.rows, next, shift.count * sizeof(next[0]));
}

int mod_duty_command(PeoFrameCtx *ctx, int field, int value) {
    if (field < PH_DUTY_SET || field > PH_DUTY_BACKUP || !peo_phone_valid(field, value)) return 0;
    mod_duty_update(ctx);
    if (field == PH_DUTY_SET) {
        if (value != shift.key || !peo_ref_equal(shift.key_owner, ctx->player_ref)) return 0;
        value &= 1;
        if (value == ctx->player_on_duty) return 0;
        if (value && eligible(ctx) != DUTY_OK) return 0;
        mod_duty_reset();
        if (value) shift.player = ctx->player_ref;
        ctx->player_on_duty = (uint8_t)value;
        peo_logf("[Duty] active=%d", value);
        return 1;
    }
    if (!ctx->player_on_duty) return 0;
    if (field == PH_DUTY_LEAVE) {
        if (shift.selected != value) return 0;
        shift.selected = 0;
        peo_logf("[Duty] leave case=%d", value);
        return 1;
    }
    const DutyRow *r = NULL;
    for (int j = 0; j < shift.count; ++j)
        if (shift.rows[j].token == value) r = &shift.rows[j];
    if (!r || !peo_law_has_incident(r->incident)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        PeoDutyCase c;
        if (!peo_ref_equal(p->ref, r->ref)) continue;
        if (!peo_law_duty_case(p, &c) || !matches(r, p, &c) || c.custody) return 0;
        if (field == PH_DUTY_FOCUS) {
            shift.selected = value;
            peo_logf("[Duty] focus case=%d id=0x%X", value, c.incident);
            return 1;
        }
        if (shift.selected != value || !c.visible || !peo_law_police_sight(ctx, r->ref, c.incident)) return 0;
        int sent = peo_law_reinforce(ctx, r->ref, c.last_seen);
        peo_logf("[Duty] backup case=%d id=0x%X requested=%d", value, c.incident, sent);
        return sent;
    }
    return 0;
}
