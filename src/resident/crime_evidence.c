/* 一名角色的原生动作每帧按需取样一次。警员、路人、执勤玩家共享结果，
 * 是否有目击资格、能否报案、是否提交仍由各自的调用方和 LAW 判断。 */
#include "crime_evidence.h"

typedef struct Defense {
    PeoEntityRef ref;
    uint32_t changed_ms;
    uint8_t damaged, provoked;
} Defense;
#define DEFENSE_WINDOW_MS 25000U
static Defense defense[32];

/* 只跟踪正在发生的斗殴。两人完整引用必须匹配，最多保留先动手者最后一次攻击后的 5 秒。 */
#define BRAWL_GRACE_MS 5000U
typedef struct Brawl {
    PeoEntityRef aggressor, victim;
    uint32_t attack_ms;
} Brawl;
static Brawl brawls[16];

enum EvidenceCheck {
    EVIDENCE_SHOT = 1, EVIDENCE_JACK = 2, EVIDENCE_MELEE = 4,
    EVIDENCE_TARGET = 8, EVIDENCE_CONTACT = 16, EVIDENCE_DEFENSE = 32,
    EVIDENCE_SPACE = 64, EVIDENCE_OPEN_GUN = 128
};

typedef struct EvidenceSample {
    CrimeEvidence action, notice;
    PeoEntityRef target, los_cop;
    uint8_t los_clear;
    int32_t interior;
    uint16_t next;
    uint8_t checked, jacking, melee, contact, defense, noted, open_gun;
} EvidenceSample;

/* 桶内用下标加一串联，零表示表尾。每帧只需清空桶头。 */
static struct {
    PeoEntityRef player;
    uint32_t now;
    uint16_t count, pending, first[256];
    EvidenceSample items[PEO_MAX_SCANNED_PEDS];
} g_evidence;

static int evidence_frame_valid(const PeoFrameCtx *ctx) {
    return ctx && ctx->player_valid && !ctx->mission_suspended &&
           peo_ref_valid(ctx->player_ref) &&
           ctx->ped_count >= 0 && ctx->ped_count <= PEO_MAX_SCANNED_PEDS;
}

void crime_evidence_begin(const PeoFrameCtx *ctx) {
    PeoEntityRef player = evidence_frame_valid(ctx) ? ctx->player_ref : (PeoEntityRef){0};
    if (!peo_ref_valid(player) || !peo_ref_equal(player, g_evidence.player)) {
        peo_memset(defense, 0, sizeof(defense));
        peo_memset(brawls, 0, sizeof(brawls));
    }
    g_evidence.count = g_evidence.pending = 0;
    peo_memset(g_evidence.first, 0, sizeof(g_evidence.first));
    g_evidence.player = player;
    g_evidence.now = ctx ? ctx->now_ms : 0;
}

static EvidenceSample *evidence_for(const PeoFrameCtx *ctx, const PeoPedSnap *p, int create) {
    if (!evidence_frame_valid(ctx)) {
        crime_evidence_begin(NULL);
        return NULL;
    }
    if (ctx->now_ms != g_evidence.now || !peo_ref_equal(ctx->player_ref, g_evidence.player))
        crime_evidence_begin(ctx);
    if (!p || !p->ptr || !p->slot || !peo_ref_valid(p->ref) || p->is_dead) return NULL;

    uint16_t *head = &g_evidence.first[p->slot & 255U];
    for (uint16_t i = *head; i; i = g_evidence.items[i - 1].next) {
        EvidenceSample *s = &g_evidence.items[i - 1];
        if (s->action.slot != p->slot) continue;
        if (peo_ref_equal(s->action.actor, p->ref)) return s;
        /* 同一槽位换人，旧证词和所有阴性结果同时失效。 */
        if (!create) return NULL;
        if (s->noted) --g_evidence.pending;
        *s = (EvidenceSample){.next = s->next,
            .action = {.actor = p->ref, .slot = p->slot, .time = ctx->now_ms}};
        return s;
    }
    if (!create || g_evidence.count >= PEO_MAX_SCANNED_PEDS) return NULL;
    EvidenceSample *s = &g_evidence.items[g_evidence.count++];
    *s = (EvidenceSample){.next = *head,
        .action = {.actor = p->ref, .slot = p->slot, .time = ctx->now_ms}};
    *head = g_evidence.count;
    return s;
}

static int evidence_shot(EvidenceSample *s) {
    if (!(s->checked & EVIDENCE_SHOT)) {
        s->action.shooting = !!peo_ped_is_shooting(s->action.actor);
        s->checked |= EVIDENCE_SHOT;
    }
    return s->action.shooting;
}

static int evidence_jack(EvidenceSample *s) {
    if (!(s->checked & EVIDENCE_JACK)) {
        s->jacking = !!peo_ped_is_jacking(s->action.actor);
        s->checked |= EVIDENCE_JACK;
    }
    return s->jacking;
}

static int evidence_melee_active(EvidenceSample *s) {
    if (!(s->checked & EVIDENCE_MELEE)) {
        s->melee = !!peo_ped_is_in_melee(s->action.actor);
        s->checked |= EVIDENCE_MELEE;
    }
    return s->melee;
}

static PeoEntityRef evidence_target(EvidenceSample *s) {
    if (!(s->checked & EVIDENCE_TARGET)) {
        s->target = peo_ped_get_melee_target(s->action.actor);
        s->checked |= EVIDENCE_TARGET;
    }
    return s->target;
}

static float melee_range_sq(void) {
    const PeoControlPage *ctrl = peo_ctrl();
    float r = ctrl && ctrl->cfg.crime_melee_range > 0.f ? ctrl->cfg.crime_melee_range : 6.f;
    return r * r;
}

static int evidence_valid_melee_victim(const PeoPedSnap *p, PeoEntityRef victim) {
    return peo_ref_valid(victim) && !peo_ref_equal(victim, p->ref) && peo_ent_exists(victim) &&
           peo_ped_is_human(victim) && peo_dist_sq(p->pos, peo_ent_coords(victim)) <= melee_range_sq();
}

static int evidence_contact(EvidenceSample *s, const PeoPedSnap *p) {
    if (!(s->checked & EVIDENCE_CONTACT)) {
        s->contact = !p->in_vehicle && evidence_melee_active(s) && !evidence_jack(s) &&
                     evidence_valid_melee_victim(p, evidence_target(s));
        s->checked |= EVIDENCE_CONTACT;
    }
    return s->contact;
}

int crime_evidence_shooting(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    return s && evidence_shot(s);
}

int crime_evidence_jacking(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    return s && evidence_jack(s);
}

int crime_evidence_melee_active(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    return s && evidence_melee_active(s);
}

PeoEntityRef crime_evidence_melee_target_raw(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    return s && evidence_melee_active(s) ? evidence_target(s) : (PeoEntityRef){0};
}

int crime_evidence_melee(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoEntityRef *out) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    int valid = s && evidence_contact(s, p);
    if (out) *out = valid ? s->target : (PeoEntityRef){0};
    return valid;
}

const CrimeEvidence *crime_evidence_attack(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    if (!s) return NULL;
    if (evidence_shot(s)) return &s->action;
    if (!evidence_contact(s, p)) return NULL;
    s->action.victim = s->target;
    return &s->action;
}

static const PeoPedSnap *evidence_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    for (int i = 0; i < ctx->ped_count; ++i)
        if (peo_ref_equal(ctx->peds[i].ref, ref)) return &ctx->peds[i];
    return NULL;
}

/* 先记录玩家主动挥拳的对象。NPC 主动攻击后，玩家还击不改变已记录的先后顺序。 */
static Defense *defense_for(PeoEntityRef ref, uint32_t now, int create, int provoked) {
    Defense *oldest = &defense[0];
    for (size_t i = 0; i < sizeof(defense) / sizeof(defense[0]); ++i) {
        Defense *e = &defense[i];
        if (peo_ref_equal(e->ref, ref)) return e;
        if (!peo_ref_valid(e->ref) || (peo_ref_valid(oldest->ref) &&
            now - e->changed_ms > now - oldest->changed_ms)) oldest = e;
    }
    if (!create) return NULL;
    *oldest = (Defense){.ref = ref, .changed_ms = now, .provoked = (uint8_t)provoked};
    return oldest;
}

/* 玩家、同伴和交手对象可能在警务名单外。仅在缺少快照时单独查询。 */
static PeoEntityRef evidence_melee_by_ref(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    const PeoPedSnap *p = evidence_snapshot(ctx, ref);
    if (p) return crime_evidence_melee_target_raw(ctx, p);
    return peo_ped_is_in_melee(ref) ? peo_ped_get_melee_target(ref) : (PeoEntityRef){0};
}

static void observe_player_melee(const PeoFrameCtx *ctx, PeoEntityRef actor) {
    if (!peo_ref_valid(actor)) return;
    PeoEntityRef target = evidence_melee_by_ref(ctx, actor);
    if (!peo_ref_valid(target) || !peo_ent_exists(target) ||
        peo_ref_equal(evidence_melee_by_ref(ctx, target), actor)) return;
    Defense *d = defense_for(target, ctx->now_ms, 1, 1);
    if (ctx->now_ms - d->changed_ms >= DEFENSE_WINDOW_MS) {
        d->changed_ms = ctx->now_ms;
        d->provoked = 1;
    }
}

void crime_evidence_frame(const PeoFrameCtx *ctx) {
    crime_evidence_begin(ctx);
    if (!peo_ref_valid(g_evidence.player)) return;
    for (size_t i = 0; i < sizeof(brawls) / sizeof(brawls[0]); ++i) {
        Brawl *b = &brawls[i];
        if (peo_ref_valid(b->aggressor) && (ctx->now_ms - b->attack_ms >= BRAWL_GRACE_MS ||
            !evidence_snapshot(ctx, b->aggressor) || !evidence_snapshot(ctx, b->victim)))
            *b = (Brawl){0};
    }
    const PeoControlPage *ctrl = peo_ctrl();
    if (ctrl && (ctrl->cfg.ai_enabled || ctrl->cfg.crime_enabled)) {
        observe_player_melee(ctx, ctx->player_ref);
        observe_player_melee(ctx, ctx->partner_ref);
    }
}

static int brawl_defense(const PeoFrameCtx *ctx, const PeoPedSnap *actor, PeoEntityRef other) {
    const PeoPedSnap *p = evidence_snapshot(ctx, other);
    if (!p || p->is_player || p->is_partner || p->is_cop || p->is_dead || p->is_cuffed ||
        p->is_being_arrested || peo_is_virtual_anchor_slot(p->slot) || actor->in_vehicle ||
        peo_ref_equal(other, actor->ref) || peo_dist_sq(actor->pos, p->pos) > melee_range_sq()) return 0;
    Brawl *free_pair = NULL;
    for (size_t i = 0; i < sizeof(brawls) / sizeof(brawls[0]); ++i) {
        Brawl *b = &brawls[i];
        if (!peo_ref_valid(b->aggressor)) { if (!free_pair) free_pair = b; continue; }
        if (peo_ref_equal(b->aggressor, actor->ref) && peo_ref_equal(b->victim, other)) {
            b->attack_ms = ctx->now_ms;
            return 0;
        }
        if (peo_ref_equal(b->victim, actor->ref) && peo_ref_equal(b->aggressor, other)) {
            return !peo_ped_is_armed(actor->ref, 4) && !peo_ped_is_armed(actor->ref, 1) &&
                   !peo_ped_is_fleeing(other) && !peo_ped_is_ragdoll(other) &&
                   !peo_ped_was_knocked_out(other) && !peo_ped_is_fatally_injured(other);
        }
    }
    /* 初次就看见双方互殴时不能按遍历顺序认定先手，更不能用旧伤害记录推测先后。 */
    if (!free_pair || peo_ref_equal(crime_evidence_melee_target_raw(ctx, p), actor->ref)) return 0;
    *free_pair = (Brawl){actor->ref, other, ctx->now_ms};
    return 0;
}

/* 保留先动手一方。伤害标志可能持续多帧，不能清除其他系统也需要的记录。 */
static int defense_for_attack(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                              int melee, PeoEntityRef victim) {
    int partner = peo_ref_valid(ctx->partner_ref);
    if (melee) {
        if (!peo_ref_equal(victim, ctx->player_ref) &&
             !(partner && peo_ref_equal(victim, ctx->partner_ref)))
            return brawl_defense(ctx, p, victim);
    }
    int hit = peo_ent_damaged_by(p->ref, ctx->player_ref) ||
              (partner && peo_ent_damaged_by(p->ref, ctx->partner_ref));
    int attacked = peo_ent_damaged_by(ctx->player_ref, p->ref) ||
                   (partner && peo_ent_damaged_by(ctx->partner_ref, p->ref));
    Defense *d = defense_for(p->ref, ctx->now_ms, hit || attacked || melee, hit);
    if (!d) return 0;
    if (hit && !d->damaged && ctx->now_ms - d->changed_ms >= DEFENSE_WINDOW_MS) {
        d->changed_ms = ctx->now_ms;
        d->provoked = 1;
    }
    d->damaged = (uint8_t)hit;
    return d->provoked && ctx->now_ms - d->changed_ms < DEFENSE_WINDOW_MS;
}

int crime_evidence_defense(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    if (!s || evidence_shot(s)) return 0;
    if (!(s->checked & EVIDENCE_DEFENSE)) {
        /* 自卫按原始近战对象和伤害关系判断，不能把路人的补证倒推成先动手。 */
        int melee = evidence_melee_active(s);
        PeoEntityRef victim = melee ? evidence_target(s) : (PeoEntityRef){0};
        s->defense = !!defense_for_attack(ctx, p, melee, victim);
        s->checked |= EVIDENCE_DEFENSE;
    }
    return s->defense;
}

int crime_evidence_note(const PeoFrameCtx *ctx, const PeoPedSnap *p, int shooting,
                        PeoEntityRef victim) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    if (!s || p->is_player || p->is_partner || p->is_cop || p->is_cuffed || p->is_being_arrested ||
        (!shooting && (!peo_ref_valid(victim) || peo_ref_equal(victim, p->ref)))) return 0;
    if (s->noted && (s->notice.shooting || !shooting)) return 0;
    if (!s->noted) ++g_evidence.pending;
    s->noted = 1;
    s->notice = (CrimeEvidence){p->ref, victim, ctx->now_ms, p->slot, !!shooting};
    return 1;
}

const CrimeEvidence *crime_evidence_peek(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 0);
    return s && s->noted ? &s->notice : NULL;
}

int crime_evidence_pending(void) {
    return g_evidence.pending;
}

int crime_evidence_participant(PeoEntityRef ref) {
    if (!g_evidence.pending || !peo_ref_valid(ref)) return 0;
    for (int i = 0; i < g_evidence.count; ++i) {
        const EvidenceSample *s = &g_evidence.items[i];
        if (s->noted && (peo_ref_equal(s->notice.actor, ref) ||
                         peo_ref_equal(s->notice.victim, ref))) return 1;
    }
    return 0;
}

void crime_evidence_consume(void) {
    if (!g_evidence.pending) return;
    for (int i = 0; i < g_evidence.count; ++i) g_evidence.items[i].noted = 0;
    g_evidence.pending = 0;
}

/* 警员观察、警力计数和证词复核共用资格。被撞警员本人的直接感知另行处理。 */
int crime_evidence_officer(const PeoFrameCtx *ctx, const PeoPedSnap *cop) {
    return ctx && cop && cop->is_cop && !cop->is_dead && !cop->is_player && !cop->is_partner &&
           !cop->is_cuffed && !cop->is_being_arrested && cop->ptr != ctx->player_ptr &&
           !peo_ref_equal(cop->ref, ctx->player_ref) && !peo_ref_equal(cop->ref, ctx->partner_ref) &&
           !peo_is_cop_in_arrest_session(cop->slot) && peo_ped_snapshot_current(cop) &&
           !peo_ent_is_dead(cop->ref) && !peo_ped_is_arresting_any(cop->ref) && !peo_ped_is_fatally_injured(cop->ref) &&
           !peo_ped_was_knocked_out(cop->ref) && !peo_ped_is_stunned(cop->ref) &&
           !peo_ped_is_ragdoll(cop->ref) && !peo_ped_is_getting_up(cop->ref) &&
           !peo_ref_valid(peo_ped_grappler(cop->ref));
}

/* 计算朝向视锥。调用者可先按不同证人类型和距离跳过朝向检查。 */
int crime_evidence_facing(const PeoPedSnap *observer, PeoVec3 target) {
    if (peo_dist_sq(observer->pos, target) <= 25.0f) return 1;
    float s, c, heading = peo_ent_heading(observer->ref);
    if (!(heading >= -6.283186f && heading <= 6.283186f)) return 0;
    peo_sincosf_deg(heading * 57.2957795f, &s, &c);
    float dx = target.x - observer->pos.x, dy = target.y - observer->pos.y;
    float dot = -s * dx + c * dy;
    return dot > 0.f && dot * dot >= 0.0669873f * (dx * dx + dy * dy);
}

/* 分别取区域，不把未完整加载的路人和枪手一起送进视线检测。 */
static int32_t evidence_interior(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    EvidenceSample *s = evidence_for(ctx, p, 1);
    if (!s || !peo_ped_snapshot_current(p)) return -1;
    if (!(s->checked & EVIDENCE_SPACE)) {
        s->interior = peo_ent_interior(p->ref);
        s->checked |= EVIDENCE_SPACE;
    }
    return s->interior;
}

int crime_evidence_same_space(const PeoFrameCtx *ctx, const PeoPedSnap *a, const PeoPedSnap *b) {
    int32_t interior = evidence_interior(ctx, a);
    return interior >= 0 && interior == evidence_interior(ctx, b) &&
           peo_ped_snapshot_current(a) && peo_ped_snapshot_current(b);
}

int crime_evidence_cop_los(const PeoFrameCtx *ctx, const PeoPedSnap *cop, const PeoPedSnap *p) {
    if (!cop || !p || !cop->is_cop || cop->is_dead || cop->is_player || cop->is_partner ||
        cop->is_cuffed || cop->is_being_arrested || p->is_cop || p->is_player || p->is_partner ||
        p->is_dead || p->is_cuffed || p->is_being_arrested ||
        !crime_evidence_same_space(ctx, p, cop)) return 0;
    /* 近距辅助、亮枪和枪击在同一帧可能核验相同的一对人。仅复用这对人的本帧结果。 */
    EvidenceSample *sample = evidence_for(ctx, p, 0);
    if (!sample) return 0;
    if (peo_ref_equal(sample->los_cop, cop->ref)) return sample->los_clear;
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl) return 0;
    PeoTelemetry *tel = &ctrl->tel;
    uint32_t actor = tel->sample_actor, other = tel->sample_other;
    uint8_t stage = tel->script_stage;
    tel->sample_actor = p->slot;
    tel->sample_other = cop->slot;
    tel->script_stage = PEO_STAGE_COP_LOS;
    int clear = peo_ent_has_los(cop->ref, p->ref);
    tel->script_stage = stage;
    tel->sample_actor = actor;
    tel->sample_other = other;
    if (!peo_ped_snapshot_current(p) || !peo_ped_snapshot_current(cop)) return 0;
    sample->los_cop = cop->ref;
    sample->los_clear = (uint8_t)!!clear;
    return clear;
}

/* 由调用方先筛选在岗且具有观察能力的警员。武器与行动能力每人每帧最多查一次。 */
int crime_evidence_gun_in_hand(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (!p || p->in_vehicle || p->is_player || p->is_partner || p->is_cop || p->is_dead ||
        p->is_cuffed || p->is_being_arrested) return 0;
    EvidenceSample *s = evidence_for(ctx, p, 1);
    if (!s) return 0;
    if (!(s->checked & EVIDENCE_OPEN_GUN)) {
        s->checked |= EVIDENCE_OPEN_GUN;
        s->open_gun = peo_ped_snapshot_current(p) && peo_ped_is_armed(p->ref, 4) &&
            !peo_ped_is_in_any_vehicle(p->ref) && peo_ped_is_human(p->ref) &&
            !peo_ped_is_cop_fast(p->ptr, p->ref) && !peo_ped_is_fatally_injured(p->ref) &&
            !peo_ped_is_stunned(p->ref) && !peo_ped_is_ragdoll(p->ref) &&
            !peo_ped_incapacitated(ctx, p->ref);
    }
    return s->open_gun;
}
