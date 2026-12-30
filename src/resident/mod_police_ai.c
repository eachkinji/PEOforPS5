/* 模块 2：警察直击、袭警、现场接敌。 */
#include "mod_police_ai.h"
#include "mod_duty.h"
#include "duty_evidence.h"
#include "police_assignment.h"
#include "law_events.h"
#include "mod_callvcpd.h"
#include "mod_gang_hit.h"
#include "mod_npc_crime.h"
#include "crime_reports.h"
#include "crime_group.h"
#include "crime_evidence.h"

#define AI_MAX_THREATS 16
#define AI_HIT_SAMPLE_MS 350U
#define AI_BLIND_MS 650U
#define AI_DRAW_MS 500U
#define AI_EXCHANGE_MS 750U
#define PATROL_MOVE_MS 2000U
#define PATROL_ROUTE_MS 6500U
#define PATROL_SAMPLE_MS 600U

enum ThreatPriority { AI_CORDON, AI_MEMORY, AI_ALERT, AI_WITNESS, AI_GUNFIRE };
enum AttackWeapon { AI_UNARMED, AI_FIREARM, AI_MELEE_WEAPON };

typedef struct AiThreat {
    PeoEntityRef ref;
    PeoVec3 pos;
    uint32_t seen_ms, incident;
    uint8_t hideout, priority, crew, player_melee;
    PeoEntityRef witness;
    uint32_t slot;
    uint8_t zone, open_gun;
    uint16_t frame_index;
} AiThreat;

typedef struct CopHistory {
    PeoEntityRef cop, refused, cordon_target;
    uint32_t refused_ms, cordon_ms, first_shot_ms, last_shot_ms;
    uint8_t under_fire;
} CopHistory;

/* 原生任务没有目的地回读。只对有同一案号的步警观察实际位移。 */
typedef struct NativeApproach {
    PeoEntityRef cop, target;
    uint32_t incident, sampled_ms;
    PeoVec3 origin;
} NativeApproach;

typedef struct CopObservation {
    const PeoPedSnap *cop;
    uint8_t shooting, melee, specific_only, mounted;
    uint8_t unavailable, retry_target, retry_backoff, covering, observer_only, stale_from;
    uint32_t checked, visible;
    AiEngagedCop *order;
    CopHistory *history;
    const PeoPedSnap *unarmed;
} CopObservation;

/* 仅用于补足两帧之间已结束的攻击。旧伤害标志不能作为本次目击的证据。 */
typedef struct PlayerHitSample {
    PeoEntityRef actor;
    uint32_t sampled_ms;
    uint8_t damaged;
} PlayerHitSample;

/* 一条只记同一对人当中的一方实弹开火，收到另一方的射击才构成交火。
 * 只比较身份，跨帧不解引用角色地址。 */
typedef struct FireSample {
    PeoEntityRef actor, cop;
    const void *actor_ptr, *cop_ptr;
    PeoVec3 scene;
    uint32_t actor_slot, cop_slot, ms;
    uint8_t from_cop;
} FireSample;
static FireSample g_fire[CRIME_REPORT_CAPACITY];

static AiThreat g_threats[AI_MAX_THREATS];
static AiEngagedCop *const g_engaged = g_police_roster.engaged;
static PatrolResponse *const g_responses = g_police_roster.responses;
static NativeApproach g_native_approach[AI_MAX_ENGAGED];
static CopHistory g_history[AI_MAX_ENGAGED * 2];
static CopObservation g_cops[PEO_MAX_SCANNED_PEDS];
static PlayerHitSample g_player_hits[64];
static struct {
    PeoEntityRef ref;
    uint32_t logged_ms;
    uint8_t state;
} g_sight_log[AI_MAX_THREATS];
static struct {
    PeoEntityRef ref;
    uint32_t logged_ms;
    const char *result;
} g_carry_log[64];
static uint32_t g_carry_bucket;
static unsigned g_carry_count;
static PeoEntityRef g_ai_player;
#define CORDON_COUNT PEO_MAX_ANCHORS
#define CORDON_INTERVAL_MS 500U
#define CORDON_SIGHT 10.f
_Static_assert(CORDON_COUNT <= 8, "cordon masks must fit in a byte");
typedef struct Cordon {
    PeoEntityRef owner;
    PeoVec3 center;
    float radius;
} Cordon;
typedef struct CordonContact {
    PeoEntityRef ref;
    uint32_t slot, sent;
    uint8_t inside, breached, warned;
} CordonContact;
static Cordon g_zones[CORDON_COUNT];
static CordonContact g_contacts[2][PEO_MAX_SCANNED_PEDS];
static int g_contact_count, g_contact_bank;
static uint32_t g_cordon_ms;
static uint8_t g_cordon_checked, g_ai_native;

void mod_police_ai_init(void) {
    crime_reports_reset();
    crime_group_reset();
    g_ai_native = 0;
    peo_memset(g_threats, 0, sizeof(g_threats));
    police_assignment_reset_foot();
    peo_memset(g_native_approach, 0, sizeof(g_native_approach));
    peo_memset(g_history, 0, sizeof(g_history));
    peo_memset(g_player_hits, 0, sizeof(g_player_hits));
    peo_memset(g_fire, 0, sizeof(g_fire));
    peo_memset(g_sight_log, 0, sizeof(g_sight_log));
    peo_memset(g_carry_log, 0, sizeof(g_carry_log));
    g_carry_count = 0;
    peo_memset(g_zones, 0, sizeof(g_zones));
    g_contact_count = 0;
    g_cordon_checked = 0;
    g_ai_player = (PeoEntityRef){0};
}

void mod_police_ai_shutdown(const PeoFrameCtx *ctx) {
    /* 没有改写阵营、警员档案或持续战斗风格，不清除可能已被原生 AI 接手的任务。 */
    (void)ctx;
    mod_police_ai_init();
}

uint32_t mod_police_ai_engaged_count(void) {
    uint32_t count = 0;
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) count += peo_ref_valid(g_engaged[i].cop);
    return count;
}

int mod_police_ai_cop_engaged(PeoEntityRef cop) {
    if (!peo_ref_valid(cop)) return 0;
    for (int i = 0; i < AI_MAX_ENGAGED; ++i)
        if (peo_ref_equal(g_engaged[i].cop, cop)) return 1;
    return 0;
}

/* LAW、执勤与拘捕统一读取当前配对。发令历史本身不算到场。 */
int mod_police_ai_engaged_with(PeoEntityRef cop, PeoEntityRef suspect) {
    return peo_ref_valid(suspect) && peo_ref_equal(police_assignment_target(cop), suspect);
}

int mod_police_ai_responding(uint32_t cop_slot) {
    if (!cop_slot) return 0;
    for (int i = 0; i < AI_MAX_ENGAGED; ++i)
        if (g_responses[i].cop_slot == cop_slot) return 1;
    return 0;
}

int mod_police_ai_busy_elsewhere(PeoEntityRef cop, PeoEntityRef suspect) {
    PeoEntityRef target = police_assignment_target(cop);
    return peo_ref_valid(target) && !peo_ref_equal(target, suspect);
}

static AiThreat *threat_for(PeoEntityRef ref) {
    for (int i = 0; i < AI_MAX_THREATS; ++i)
        if (peo_ref_equal(g_threats[i].ref, ref)) return &g_threats[i];
    return NULL;
}

/* 角色切换或快照标志尚未同步时也不能对主角下达任务。 */
static int protected_actor(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return p->is_player || p->is_partner || p->ptr == ctx->player_ptr ||
           peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref);
}

static void record_threat(const PeoPedSnap *p, uint32_t now, int hideout, uint8_t priority) {
    if (g_ai_native && priority != AI_CORDON) return;
    AiThreat *t = threat_for(p->ref);
    /* 同一帧据点或蓝圈发现不能覆盖警员已经目击的攻击。 */
    if (t && (t->priority > priority || (t->priority == priority && peo_ref_valid(t->witness)))) return;
    if (!t) t = threat_for((PeoEntityRef){0});
    if (!t) {
        /* 威胁表已满时，目击到的攻击优先于旧记忆。 */
        for (int i = 0; i < AI_MAX_THREATS; ++i)
            if (g_threats[i].priority < priority &&
                (!t || g_threats[i].priority < t->priority)) t = &g_threats[i];
        if (!t) return;
    }
    *t = (AiThreat){p->ref, p->pos, now, p->incident_id, (uint8_t)hideout, priority,
                     (uint8_t)peo_is_gang_member_slot(p->slot), 0, {0}, p->slot, 0, 0, 0};
}

static int watch_player_melee(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    return cfg->ai_melee_player && !(cfg->ai_melee_ignore_wanted && ctx->player_wanted_level);
}

static float melee_sight_radius(const PeoConfig *cfg) {
    return cfg->ai_melee_witness_radius < cfg->ai_melee_react_radius ?
           cfg->ai_melee_witness_radius : cfg->ai_melee_react_radius;
}

static int in_cordon(const Cordon *zone, PeoVec3 pos) {
    return peo_ref_valid(zone->owner) && peo_dist_sq(zone->center, pos) <= zone->radius * zone->radius;
}

static int cordon_ped(const PeoPedSnap *p) {
    return !p->in_vehicle && !peo_is_gang_member_slot(p->slot) && !peo_law_report_pending(p->ref) &&
           !peo_ped_is_in_any_vehicle(p->ref) && !peo_ped_is_fleeing(p->ref) &&
           !peo_ped_is_ragdoll(p->ref) && !peo_ped_is_stunned(p->ref) &&
           !peo_ped_was_knocked_out(p->ref) && !peo_ped_is_getting_up(p->ref) &&
           !peo_ref_valid(peo_ped_grappler(p->ref));
}

static void prune_threats(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    for (int i = 0; i < AI_MAX_THREATS; ++i) {
        AiThreat *t = &g_threats[i];
        if (!peo_ref_valid(t->ref)) continue;
        int keep = 0;
        if ((!t->player_melee || watch_player_melee(ctx, cfg)) &&
            ctx->now_ms - t->seen_ms <= cfg->ai_threat_memory_ms &&
            (!t->hideout || cfg->ai_hideout_cop_conflict)) {
            for (int j = 0; j < ctx->ped_count; ++j) {
                const PeoPedSnap *p = &ctx->peds[j];
                if (!peo_ref_equal(p->ref, t->ref)) continue;
                if (t->slot != p->slot ||
                    (peo_law_has_incident(t->incident) && p->incident_id != t->incident)) break;
                /* 闯入只在同一警戒区内有效，不能变成跨区域追击或武装威胁记忆。 */
                if (t->priority == AI_CORDON) {
                    const Cordon *z = &g_zones[t->zone];
                    PeoVec3 center;
                    keep = ctx->now_ms - t->seen_ms < CORDON_INTERVAL_MS &&
                           in_cordon(z, p->pos) && peo_ref_equal(z->owner, mod_callvcpd_anchor_at(t->zone, &center)) &&
                           !protected_actor(ctx, p) && peo_law_eligible(p) && !p->wanted_level &&
                           !peo_law_has_incident(p->incident_id) && cordon_ped(p) &&
                           !crime_evidence_shooting(ctx, p) && !crime_evidence_melee_active(ctx, p) &&
                           !peo_ped_incapacitated(ctx, p->ref);
                    t->pos = p->pos;
                    break;
                }
                t->incident = p->incident_id;
                t->priority = AI_MEMORY;
                t->witness = (PeoEntityRef){0};
                t->crew = (uint8_t)peo_is_gang_member_slot(p->slot);
                keep = !protected_actor(ctx, p) && peo_law_eligible(p) && !(t->crew && t->hideout) &&
                       !peo_ped_incapacitated(ctx, t->ref) && !peo_law_case_closed(p->ref, p->incident_id) &&
                       (peo_ped_is_armed(t->ref, 4) || crime_evidence_shooting(ctx, p) ||
                        crime_evidence_melee_active(ctx, p));
                t->pos = peo_law_search_center(p);
                break;
            }
        }
        if (!keep) peo_memset(t, 0, sizeof(*t));
    }
}

static uint32_t retask_delay(const PeoConfig *cfg) {
    return cfg->ai_reissue_ms ? cfg->ai_reissue_ms : AI_RETASK_MS;
}

/* 只为有具体交战记录的警员保留短期状态，使用完整引用区分复用的槽位。 */
static CopHistory *cop_history(PeoEntityRef cop, uint32_t now, int create) {
    CopHistory *free = NULL;
    for (unsigned i = 0; i < sizeof(g_history) / sizeof(g_history[0]); ++i) {
        CopHistory *h = &g_history[i];
        if (peo_ref_valid(h->cop)) {
            if (now - h->refused_ms >= 10000U) h->refused = (PeoEntityRef){0};
            if (now - h->cordon_ms >= 2500U) h->cordon_target = (PeoEntityRef){0};
            if (now - h->last_shot_ms >= 2500U) h->under_fire = 0;
            if (!h->under_fire && !peo_ref_valid(h->cordon_target) && !peo_ref_valid(h->refused))
                *h = (CopHistory){0};
            if (peo_ref_equal(h->cop, cop)) return h;
        }
        if (!free && !peo_ref_valid(h->cop)) free = h;
    }
    if (!create || !free) return NULL;
    free->cop = cop;
    return free;
}

static int collect_cops(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    int count = 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *c = &ctx->peds[i];
        if (!crime_evidence_officer(ctx, c)) continue;
        CopObservation *o = &g_cops[count++];
        *o = (CopObservation){.cop = c, .history = cop_history(c->ref, ctx->now_ms, 0)};
        /* 任务已由其他模块接管的警员仍可目击、报案。 */
        o->observer_only = peo_ref_equal(c->ref, ctx->duty_buddy) || !peo_task_can_issue(c->ref);
        /* 撤掉警戒后原生交战可能仍在继续。配对只用于判别起因，不保留追击名额。 */
        CopHistory *h = o->history;
        if (h && h->under_fire && ctx->now_ms - h->first_shot_ms < AI_DRAW_MS)
            o->observer_only = 1;
        if (h && peo_ref_valid(h->cordon_target) && peo_ent_exists(h->cordon_target) &&
            peo_ped_in_combat_with(c->ref, h->cordon_target))
            h->cordon_ms = ctx->now_ms;
        o->specific_only = peo_dist_sq(c->pos, ctx->player_pos) <= cfg->ai_react_radius * cfg->ai_react_radius;
        o->shooting = (uint8_t)crime_evidence_shooting(ctx, c);
        o->melee = (uint8_t)crime_evidence_melee_active(ctx, c);
    }
    return count;
}

/* 演出中的角色完全排除。自由漫游中由别的脚本管理的警员可作证，
 * 但不进入接敌、警戒或逮捕的可调度名单。 */
static int add_observers(const PeoFrameCtx *ctx, int count) {
    if (!ctx->witness_cops || ctx->witness_cop_count <= 0 ||
        ctx->witness_cop_count > PEO_MAX_SCANNED_PEDS - ctx->ped_count) return count;
    for (int i = 0; i < ctx->witness_cop_count && count < PEO_MAX_SCANNED_PEDS; ++i) {
        const PeoPedSnap *cop = &ctx->witness_cops[i];
        if (!crime_evidence_officer(ctx, cop)) continue;
        g_cops[count++] = (CopObservation){.cop = cop, .observer_only = 1,
            .shooting = (uint8_t)crime_evidence_shooting(ctx, cop)};
    }
    return count;
}

/* 只给确实被射手锁定的警员留出原生拔枪时间。连续开火不延长让行窗口。
 * 当帧仍能作证、立案，其余警员可照常接敌。 */
static void allow_native_draw(CopObservation *o, uint32_t now) {
    CopHistory *h = o->history;
    if (!h) o->history = h = cop_history(o->cop->ref, now, 1);
    if (!h) return;
    if (!h->under_fire) h->first_shot_ms = now;
    h->under_fire = 1;
    h->last_shot_ms = now;
    if (now - h->first_shot_ms < AI_DRAW_MS) o->observer_only = 1;
}

/* 近身 5 米全向，远处 150 度视锥，始终检查遮挡。 */
static int cop_witnesses(const PeoFrameCtx *ctx, const PeoPedSnap *cop, const PeoPedSnap *p) {
    return peo_law_cop_facing(cop, p->pos) && crime_evidence_cop_los(ctx, cop, p);
}

static int attack_stars(const PeoConfig *cfg, enum AttackWeapon weapon) {
    if (weapon == AI_MELEE_WEAPON) return 2;
    return weapon == AI_FIREARM ? cfg->ai_cop_attack_gun_stars : cfg->ai_cop_attack_melee_stars;
}

static int fresh_player_hit(const PeoFrameCtx *ctx, const PeoPedSnap *p, const PeoConfig *cfg,
                            int observed_attack) {
    PlayerHitSample *prev = &g_player_hits[p->slot % (sizeof(g_player_hits) / sizeof(g_player_hits[0]))];
    if (observed_attack) {
        /* 已采到动作，不能下一帧又用同次伤害让后来才看见目标的警员补报。 */
        if (peo_ref_equal(prev->actor, p->ref)) *prev = (PlayerHitSample){0};
        return 0;
    }
    float d2 = peo_dist_sq(p->pos, ctx->player_pos);
    if (p->in_vehicle || (d2 > 36.f &&
        (d2 > cfg->ai_react_radius * cfg->ai_react_radius ||
         !peo_ped_in_combat_with(p->ref, ctx->player_ref)))) return 0;
    int damaged = peo_ent_damaged_by(ctx->player_ref, p->ref);
    int fresh = damaged && !prev->damaged && peo_ref_equal(prev->actor, p->ref) &&
                ctx->now_ms - prev->sampled_ms <= AI_HIT_SAMPLE_MS;
    *prev = (PlayerHitSample){p->ref, ctx->now_ms, (uint8_t)damaged};
    /* 贴身先采样，受伤后再核实明确的交战对象。远处只采样已向玩家交战的人。 */
    return fresh && !crime_evidence_jacking(ctx, p) &&
           (d2 > 36.f ? peo_ped_is_armed(p->ref, 4) : peo_ped_in_combat_with(p->ref, ctx->player_ref));
}

/* 日志只说明当帧能看到什么，实际立案另看 [Law]。同一状态限频。 */
static void log_sight(const PeoFrameCtx *ctx, const PeoPedSnap *p, int shooting, int cops,
                      int in_range, const PeoPedSnap *witness, int duty_witness) {
    unsigned index = p->slot % AI_MAX_THREATS;
    unsigned state = (shooting ? 4U : 0U) |
                     (duty_witness ? 8U : witness ? 3U : in_range ? 2U : cops ? 1U : 0U);
    if (peo_ref_equal(g_sight_log[index].ref, p->ref) && g_sight_log[index].state == state &&
        ctx->now_ms - g_sight_log[index].logged_ms < 3000U) return;
    g_sight_log[index].ref = p->ref;
    g_sight_log[index].state = (uint8_t)state;
    g_sight_log[index].logged_ms = ctx->now_ms;
    peo_logf("[PoliceAI] slot=0x%X shot=%d cops=%d sight=%s cop=0x%X inc=%u copInCar=%d t=%u id=0x%X stars=%u crew=%d",
             p->slot, shooting, cops, duty_witness ? "duty_player" : witness ? "visible" : in_range ? "blocked_or_behind" :
             cops ? "outside_radius" : "no_officer", witness ? witness->slot : 0U,
             ctx->active_incidents, witness ? (int)witness->in_vehicle : 0, ctx->now_ms,
             p->incident_id, (unsigned)p->wanted_level, peo_is_gang_member_slot(p->slot));
}

static void report_attack(const PeoFrameCtx *ctx, const PeoPedSnap *p, const PeoConfig *cfg,
                          enum AttackWeapon weapon, int shooting, CrimeReport report) {
    if (p->wanted_level || peo_law_has_incident(p->incident_id) || peo_law_report_pending(p->ref)) return;
    int assault_cop = report.source == CR_OFFICER_HIT;
    int gun = weapon == AI_FIREARM;
    uint32_t crime = assault_cop ? (gun ? PEO_CRIME_COP_DEADLY : PEO_CRIME_COP_ASSAULT)
                                 : (gun ? PEO_CRIME_DISCHARGE_GUN : PEO_CRIME_ASSAULT_MELEE);
    if (!assault_cop && (weapon == AI_MELEE_WEAPON || (gun && !shooting)))
        crime = PEO_CRIME_ASSAULT_ARMED;
    int stars = attack_stars(cfg, weapon);
    if (stars > report.stars) report.stars = stars;
    report.crime = crime;
    report.scene = p->pos;
    report.seen_ms = ctx->now_ms;
    report.nonlethal = weapon == AI_UNARMED;
    crime_reports_offer(ctx, cfg, p, report, NULL);
}

/* 原案已确认，警员在枪击目击半径内重新看见持枪嫌犯时，不必等下一发枪声、
 * 玩家转动镜头或近距辅助识别。复核警员朝向和视线，不靠地图上的标记接敌。 */
static int recognize_gunman(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                            const PeoPedSnap *p, int cops) {
    if (peo_law_police_sight(ctx, p->ref, p->incident_id)) return 1;
    if (!cfg->ai_fix_cop_direct_witness || !(cfg->ai_gun_witness_radius > 0.f) ||
        (!ctx->active_incidents && !peo_law_case_owned(p->ref, p->incident_id))) return 0;
    for (int j = 0; j < cops; ++j) {
        const PeoPedSnap *cop = g_cops[j].cop;
        if (peo_dist_sq(cop->pos, p->pos) <= cfg->ai_gun_witness_radius * cfg->ai_gun_witness_radius &&
            cop_witnesses(ctx, cop, p)) {
            peo_law_note_sighting(p);
            return 1;
        }
    }
    return 0;
}

static int hostile_hideout(const PeoFrameCtx *ctx, const PeoPedSnap *p, const PeoPedSnap *cop);

static void log_carry(const PeoFrameCtx *ctx, const PeoPedSnap *p, const PeoPedSnap *cop,
                      int cops, int crew, const char *reason) {
    if (ctx->now_ms - g_carry_bucket >= 1000U) {
        g_carry_bucket = ctx->now_ms;
        g_carry_count = 0;
    }
    unsigned k = p->slot % 64U;
    if (g_carry_count >= 10U || (peo_ref_equal(p->ref, g_carry_log[k].ref) &&
        g_carry_log[k].result == reason && ctx->now_ms - g_carry_log[k].logged_ms < 4000U)) return;
    ++g_carry_count;
    g_carry_log[k].ref = p->ref;
    g_carry_log[k].result = reason;
    g_carry_log[k].logged_ms = ctx->now_ms;
    peo_logf("[OpenGun] slot=0x%X crew=%d reason=%s cop=0x%X dist=%.1f raw=%d extra=%d observers=%d stars=%u t=%u",
             p->slot, crew, reason, cop ? cop->slot : 0U,
             cop ? peo_sqrtf(peo_dist_sq(p->pos, cop->pos)) : -1.f,
             ctx->cop_count, ctx->witness_cop_count, cops, (unsigned)p->wanted_level, ctx->now_ms);
}

/* 35 米亮枪独立取证。近身可见武器不再以躯干朝向否决，仍须同一空间和
 * 警员到本人间的实际视线。最近一名被遮挡时检查其他警员。 */
static const PeoPedSnap *carry_witness(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                      const PeoPedSnap *p, int cops, int crew) {
    const PeoPedSnap *nearest = NULL, *seen = NULL;
    float best = CRIME_OPEN_GUN_RANGE * CRIME_OPEN_GUN_RANGE;
    float near_d2 = 1.e12f;
    int checked = 0, drawn = 0;
    if (p->in_vehicle) return NULL;
    for (int j = 0; j < cops; ++j) {
        const PeoPedSnap *cop = g_cops[j].cop;
        float d = peo_dist_sq(cop->pos, p->pos);
        if (d < near_d2) { near_d2 = d; nearest = cop; }
        if (!(d <= best)) continue;
        if (!checked) {
            checked = 1;
            drawn = crime_evidence_gun_in_hand(ctx, p);
            if (!drawn) break;
        }
        if (crime_evidence_cop_los(ctx, cop, p)) {
            seen = cop;
            best = d;
        }
    }
    if (cfg->debug_log && (crew || drawn)) {
        const char *reason = !cops ? (ctx->cop_count + ctx->witness_cop_count ? "unavailable" : "no_officer") :
                             !checked ? "outside_radius" : !drawn ? "not_ready" : !seen ? "blocked" :
                             p->wanted_level || peo_law_report_pending(p->ref) ? "existing" : "seen";
        log_carry(ctx, p, seen ? seen : nearest, cops, crew, reason);
    }
    return seen;
}

/* 首枪须指向对方，回击时双方必须互为战斗对象。两枪可能隔帧，也可能都未命中。
 * 只认嫌犯实际开枪时的位置，不伪造警员目击或袭警伤害。 */
static void sample_exchange(const PeoFrameCtx *ctx, const PeoConfig *cfg, const PeoPedSnap *p,
                            const CopObservation *o, int fired, CrimeReport *out) {
    const PeoPedSnap *cop = o->cop;
    int cop_targets = peo_ped_in_combat_with(cop->ref, p->ref);
    int cop_fired = o->shooting && cop_targets;
    if (!fired && !cop_fired) return;
    if (p->wanted_level || peo_law_has_incident(p->incident_id) || peo_law_report_pending(p->ref) ||
        (o->history && peo_ref_equal(o->history->cordon_target, p->ref)) ||
        !crime_evidence_same_space(ctx, p, cop) || (!fired && crime_evidence_defense(ctx, p))) return;
    FireSample *sample = g_fire;
    int matched = 0;
    for (int i = 0; i < CRIME_REPORT_CAPACITY; ++i) {
        FireSample *s = &g_fire[i];
        if (s->actor_slot == p->slot && s->cop_slot == cop->slot) {
            sample = s;
            matched = s->actor_ptr == p->ptr && s->cop_ptr == cop->ptr &&
                      peo_ref_equal(s->actor, p->ref) && peo_ref_equal(s->cop, cop->ref) &&
                      ctx->now_ms - s->ms <= AI_EXCHANGE_MS;
            break;
        }
        if (!s->actor_slot || (sample->actor_slot && ctx->now_ms - s->ms > ctx->now_ms - sample->ms))
            sample = s;
    }
    int mutual = cop_targets && (fired || peo_ped_in_combat_with(p->ref, cop->ref));
    int reply = matched && (sample->from_cop ? fired : cop_fired);
    if (!mutual || (!(fired && cop_fired) && !reply)) {
        *sample = (FireSample){.actor=p->ref, .cop=cop->ref, .actor_ptr=p->ptr, .cop_ptr=cop->ptr,
                               .scene=p->pos, .actor_slot=p->slot, .cop_slot=cop->slot,
                               .ms=ctx->now_ms, .from_cop=(uint8_t)cop_fired};
        return;
    }
    *out = (CrimeReport){.source=CR_EXCHANGE, .victim=cop->ref, .observer_slot=cop->slot,
                         .crime=PEO_CRIME_DISCHARGE_GUN, .stars=attack_stars(cfg, AI_FIREARM),
                         .scene=fired ? p->pos : sample->scene, .seen_ms=fired ? ctx->now_ms : sample->ms};
    if (matched) *sample = (FireSample){0};
}

static void observe_attack(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                           const PeoPedSnap *p, int cops) {
    const CrimeEvidence *evidence = crime_evidence_attack(ctx, p);
    int shooting = evidence && evidence->shooting;
    PeoEntityRef victim = evidence ? evidence->victim : (PeoEntityRef){0};
    int melee = evidence && !shooting;
    int observed_attack = evidence != NULL;
    if (fresh_player_hit(ctx, p, cfg, observed_attack)) {
        victim = ctx->player_ref;
        shooting = peo_dist_sq(p->pos, ctx->player_pos) > 36.f;
        melee = !shooting;
    }
    int active = shooting || melee;
    /* 目击动作本身不启动倒地计时。只有实际威胁或案件才需要跟踪恢复状态。 */
    if (active && (!peo_ped_is_human(p->ref) || peo_ped_is_fatally_injured(p->ref))) return;
    if (active && crime_evidence_defense(ctx, p)) {
        /* 同一角色之前可能卷入其他冲突，不能沿用旧记录对本轮自卫继续派令。 */
        AiThreat *old = threat_for(p->ref);
        if (old) peo_memset(old, 0, sizeof(*old));
        return;
    }
    int player_melee = melee && peo_ref_equal(victim, ctx->player_ref);
    if (active)
        mod_npc_crime_note_attack(ctx, p, shooting, victim);
    /* 只控制警员对殴打玩家的主动介入。路人报案、枪击及其他受害人独立处理。 */
    if (player_melee && !watch_player_melee(ctx, cfg)) return;
    int crew = peo_is_gang_member_slot(p->slot);
    /* 不能因场内另有案件就把目击范围外的警员送进接敌和团伙判定。 */
    if (cfg->ai_fix_blue_shooters && shooting &&
        !peo_law_searching(p->ref, p->incident_id) &&
        (!cfg->ai_only_in_blue_circle ||
         (ctx->active_incidents && peo_law_has_incident(p->incident_id))))
        record_threat(p, ctx->now_ms, 0, AI_ALERT);
    /* 路人报案时警员可能尚未到场。到场后按各人的案号、武器和目击重新识别，
     * 无需等下一发枪声。不能把同车乘客、未持械的一星对象或失联者算作枪手。 */
    if (!g_ai_native && !active && cops && cfg->ai_fix_blue_shooters && p->wanted_level >= 2 &&
        (!cfg->pursuit_enabled || (cfg->pursuit_idle_recruit && !ctx->player_wanted_level)) &&
        peo_law_has_incident(p->incident_id) && peo_ped_is_armed(p->ref, 4) &&
        peo_ped_is_human(p->ref) &&
        !peo_ped_is_stunned(p->ref) && !peo_ped_is_ragdoll(p->ref) &&
        !peo_ped_incapacitated(ctx, p->ref) && !crime_evidence_defense(ctx, p) &&
        recognize_gunman(ctx, cfg, p, cops)) {
        AiThreat *old = threat_for(p->ref);
        int passive = old && old->open_gun;
        record_threat(p, ctx->now_ms, passive && old->hideout, AI_ALERT);
        if (passive) old->open_gun = 1;
    }
    CrimeReport exchange = {0};

    const PeoPedSnap *witness = NULL;
    CopObservation *on_foot = NULL;
    float radius = shooting ? cfg->ai_gun_witness_radius : melee_sight_radius(cfg);
    float best_d2 = radius * radius;
    int in_range = 0, attacked_by_cop = 0, cop_shooting = 0;
    const PeoPedSnap *assault_cop = NULL;
    for (int j = 0; j < cops; ++j) {
        CopObservation *o = &g_cops[j];
        const PeoPedSnap *cop = o->cop;
        if (!active && (!cfg->ai_cop_attack_create_bc || (!o->shooting && !o->melee))) continue;
        float d2 = peo_dist_sq(cop->pos, p->pos);
        int gun_range = d2 <= cfg->ai_gun_witness_radius * cfg->ai_gun_witness_radius;
        int aimed_at_cop = gun_range && evidence && evidence->shooting &&
                           peo_ped_in_combat_with(p->ref, cop->ref);
        if (aimed_at_cop) allow_native_draw(o, ctx->now_ms);
        int checked_los = 0, clear = 0;
        if (cfg->ai_cop_attack_create_bc && gun_range) {
            if (!exchange.crime && (aimed_at_cop || (!active && o->shooting)))
                sample_exchange(ctx, cfg, p, o, aimed_at_cop, &exchange);
            /* 明确区分 NPC 袭警与警察攻击 NPC。伤害记录不由本模块清空。 */
            if (active && (peo_ref_equal(victim, cop->ref) || aimed_at_cop) &&
                peo_ent_damaged_by(cop->ref, p->ref)) {
                checked_los = 1;
                clear = crime_evidence_cop_los(ctx, cop, p);
                if (clear) assault_cop = cop;
            }
            /* 警员射击时误伤的旁观者不能因旧伤害标记获罪。核对双方当前交战对象。 */
            if ((o->shooting || o->melee) && peo_ent_damaged_by(p->ref, cop->ref) &&
                peo_ped_in_combat_with(p->ref, cop->ref) &&
                (o->shooting ? peo_ped_in_combat_with(cop->ref, p->ref) :
                               peo_ref_equal(crime_evidence_melee_target_raw(ctx, cop), p->ref))) {
                /* 警员因闯入而接敌，不能倒推出该 NPC 先袭警。真实攻击仍走目击分支。 */
                if ((!active && o->history && peo_ref_equal(o->history->cordon_target, p->ref)) ||
                    !crime_evidence_same_space(ctx, p, cop) || (!active && crime_evidence_defense(ctx, p))) continue;
                attacked_by_cop = 1;
                cop_shooting |= o->shooting;
            }
        }
        if (!active || !cfg->ai_fix_cop_direct_witness || !(radius > 0.f && d2 <= radius * radius)) continue;
        int available = melee && !cop->in_vehicle && !peo_ped_is_in_any_vehicle(cop->ref);
        if (melee && cfg->ai_melee_foot_only && !available) continue;
        available = available && !o->shooting && !o->melee && !peo_ped_is_in_combat(cop->ref) &&
                    !peo_ped_is_fleeing(cop->ref) && (!on_foot || d2 < peo_dist_sq(on_foot->cop->pos, p->pos));
        if (d2 > best_d2 && !available) continue;
        in_range = 1;
        if ((shooting || peo_law_cop_facing(cop, p->pos)) &&
            (checked_los ? clear : crime_evidence_cop_los(ctx, cop, p))) {
            if (available) on_foot = o;
            if (d2 <= best_d2) {
                witness = cop;
                best_d2 = d2;
            }
        }
    }
    if (!active && !exchange.crime && cfg->ai_fix_cop_direct_witness) {
        const PeoPedSnap *observer = carry_witness(ctx, cfg, p, cops, crew);
        if (observer) {
            peo_law_note_sighting(p);
            if (p->wanted_level || peo_law_has_incident(p->incident_id) || peo_law_report_pending(p->ref)) {
                /* 已经按共犯/路人案立案时，补上本人目击与缺少的星级，不再首报。 */
                peo_law_note_offence(p);
                peo_law_confirm_carry(ctx, p, attack_stars(cfg, AI_FIREARM));
                return;
            }
            record_threat(p, ctx->now_ms, 0, AI_WITNESS);
            AiThreat *t = threat_for(p->ref);
            if (t) {
                t->witness = observer->ref;
                t->open_gun = 1;
                t->hideout = !crew && cfg->ai_hideout_cop_conflict && hostile_hideout(ctx, p, observer);
            }
            report_attack(ctx, p, cfg, AI_FIREARM, 0, (CrimeReport){
                .source = CR_OPEN_GUN, .observer_slot = observer->slot
            });
            return;
        }
    }
    if (!active && !attacked_by_cop && !exchange.crime) return;
    /* 在勤玩家只作证，不能用事后受伤记录补认攻击，也不能冒充现场警员接任务。
     * 同时被警员亲见时沿用原分支，同一人只提交一次。 */
    int duty_witness = observed_attack && !witness && mod_npc_crime_duty_witness(ctx, cfg, p, radius);
    if (active && cfg->debug_log && cfg->ai_fix_cop_direct_witness)
        log_sight(ctx, p, shooting, cops, in_range, witness, duty_witness);
    enum AttackWeapon weapon = AI_UNARMED;
    if (witness || duty_witness || assault_cop)
        weapon = (shooting || peo_ped_is_armed(p->ref, 4)) ? AI_FIREARM :
                 peo_ped_is_armed(p->ref, 1) ? AI_MELEE_WEAPON : AI_UNARMED;
    if (witness || assault_cop) peo_law_note_sighting(p);
    if ((witness || duty_witness || assault_cop) && evidence) peo_law_note_offence(p);
    if ((witness || assault_cop || duty_witness) && weapon != AI_UNARMED) {
        if (evidence && evidence->shooting)
            peo_law_escalate_gunfire(ctx, p, attack_stars(cfg, weapon), assault_cop != NULL);
        else peo_law_escalate_witnessed(ctx, p, attack_stars(cfg, weapon));
    }
    if (assault_cop) {
        /* 旧伤害标记不能代表当前目击，先让其他警员完成视线确认。 */
        int combat_opt_in = cfg->arrest_enabled && !cfg->arrest_nonlethal_force && p->wanted_level == 1;
        if ((weapon != AI_UNARMED || p->wanted_level > 1 || combat_opt_in) &&
            !peo_law_searching(p->ref, p->incident_id))
            record_threat(p, ctx->now_ms, 0, witness ? (shooting ? AI_GUNFIRE : AI_WITNESS) : AI_ALERT);
        report_attack(ctx, p, cfg, weapon, shooting, (CrimeReport){
            .source = CR_OFFICER_HIT, .victim = assault_cop->ref,
            .observer_slot = assault_cop->slot, .player_melee = !!player_melee
        });
    } else if (witness || duty_witness) {
        if (witness && weapon != AI_UNARMED)
            record_threat(p, ctx->now_ms, 0, shooting ? AI_GUNFIRE : AI_WITNESS);
        report_attack(ctx, p, cfg, weapon, shooting, (CrimeReport){
            .source = witness ? CR_OFFICER : CR_DUTY, .observer_slot = witness ? witness->slot : 0,
            .victim = victim, .player_melee = !!player_melee
        });
    } else if (exchange.crime) {
        crime_reports_offer(ctx, cfg, p, exchange, NULL);
    } else if (attacked_by_cop) {
        report_attack(ctx, p, cfg, cop_shooting ? AI_FIREARM : AI_UNARMED, cop_shooting,
                      (CrimeReport){.source = CR_CROSSFIRE});
    }
    if (witness) {
        if (weapon == AI_UNARMED && on_foot && p->wanted_level <= 1 &&
            (!on_foot->unarmed || peo_dist_sq(on_foot->cop->pos, p->pos) <
                                   peo_dist_sq(on_foot->cop->pos, on_foot->unarmed->pos)))
            on_foot->unarmed = p;
        AiThreat *t = threat_for(p->ref);
        if (t) {
            t->witness = witness->ref;
            t->player_melee = (uint8_t)player_melee;
        }
    }
}

/* 每半秒保留一次内外状态。新现场、换人或漏采后从场内开始的路人先疏散。
 * 仅对主动地点报警的有效锚点独立判断，击毙嫌犯不创建警戒区。 */
static void tick_cordon(const PeoFrameCtx *ctx, const PeoConfig *cfg, int cops) {
    if (!cops || !mod_callvcpd_active_anchor_count()) {
        g_cordon_checked = 0;
        g_contact_count = 0;
        return;
    }
    uint32_t elapsed = ctx->now_ms - g_cordon_ms;
    if (g_cordon_checked && elapsed < CORDON_INTERVAL_MS) return;
    if (elapsed > 2 * CORDON_INTERVAL_MS) g_contact_count = 0;
    g_cordon_checked = 1;
    g_cordon_ms = ctx->now_ms;
    float radius = cfg->crime_blip_radius;
    if (!(radius >= 3.f && radius <= 60.f)) radius = 22.5f;
    unsigned same = 0, active = 0;
    for (unsigned k = 0; k < CORDON_COUNT; ++k) {
        Cordon z = {.radius = radius};
        z.owner = mod_callvcpd_anchor_at(k, &z.center);
        if (peo_ref_valid(z.owner)) {
            active |= 1U << k;
            if (peo_ref_equal(z.owner, g_zones[k].owner) && z.radius == g_zones[k].radius)
                same |= 1U << k;
        }
        g_zones[k] = z;
    }
    CordonContact *prev = g_contacts[g_contact_bank];
    g_contact_bank ^= 1;
    CordonContact *next = g_contacts[g_contact_bank];
    int orders = 0, count = 0;
    for (int i = 0; active && i < ctx->ped_count && count < PEO_MAX_SCANNED_PEDS; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (protected_actor(ctx, p) || !peo_law_eligible(p) || p->wanted_level ||
            peo_law_has_incident(p->incident_id) || peo_law_report_pending(p->ref)) continue;
        CordonContact *c = &next[count++];
        *c = (CordonContact){.ref = p->ref, .slot = p->slot};
        for (unsigned k = 0; k < CORDON_COUNT; ++k)
            if (in_cordon(&g_zones[k], p->pos)) c->inside |= 1U << k;
        if (!c->inside) continue;
        for (int j = 0; j < g_contact_count; ++j) {
            const CordonContact *old = &prev[j];
            if (old->slot != p->slot || !peo_ref_equal(old->ref, p->ref)) continue;
            c->breached = c->inside & same & (~old->inside | old->breached);
            c->warned = c->inside & same & old->warned;
            c->sent = old->sent;
            break;
        }
        int shooting = crime_evidence_shooting(ctx, p);
        PeoEntityRef victim;
        int melee = !shooting && crime_evidence_melee(ctx, p, &victim);
        if (melee && peo_ref_equal(victim, ctx->player_ref) && !watch_player_melee(ctx, cfg)) continue;
        float sight = melee ? melee_sight_radius(cfg) : CORDON_SIGHT;
        if (sight > CORDON_SIGHT) sight = CORDON_SIGHT;
        if (!(sight > 0.f) || !peo_ped_is_human(p->ref) || peo_ped_is_fatally_injured(p->ref)) continue;
        const PeoPedSnap *officer = NULL;
        unsigned zone = 0;
        for (unsigned k = 0; k < CORDON_COUNT; ++k) {
            if (!((c->breached ? c->breached : c->inside) & (1U << k))) continue;
            if (k >= PEO_MAX_ANCHORS && !shooting && !melee) {
                /* 有救援人员到场时，仅对普通平民执行现场驱离。 */
                uint32_t group = peo_ped_get_rel_group(p->ref);
                if (group != PEO_REL_CIVMALE && group != PEO_REL_CIVFEMALE) continue;
            }
            for (int j = 0; j < cops; ++j) {
                const PeoPedSnap *cop = g_cops[j].cop;
                if (cop->in_vehicle || !in_cordon(&g_zones[k], cop->pos) ||
                    peo_dist_sq(cop->pos, p->pos) > sight * sight ||
                    (melee && !peo_law_cop_facing(cop, p->pos)) ||
                    peo_ped_is_in_any_vehicle(cop->ref) || !crime_evidence_cop_los(ctx, cop, p)) continue;
                officer = cop;
                zone = k;
                break;
            }
            if (officer) break;
        }
        if (!officer) continue;
        if (shooting || melee) {
            if (cfg->ai_fix_blue_shooters && (shooting || peo_ped_is_armed(p->ref, 4) ||
                peo_ped_is_armed(p->ref, 1)) && !crime_evidence_defense(ctx, p))
                record_threat(p, ctx->now_ms, 0, shooting ? AI_GUNFIRE : AI_WITNESS);
            continue;
        }
        if (!cordon_ped(p) || crime_evidence_melee_active(ctx, p) ||
            peo_ped_incapacitated(ctx, p->ref) || threat_for(p->ref)) continue;
        if (peo_ped_is_in_combat(p->ref)) {
            int responding = 0;
            for (int j = 0; c->breached && j < cops; ++j)
                if (g_cops[j].history && peo_ref_equal(g_cops[j].history->cordon_target, p->ref) &&
                    peo_ped_in_combat_with(p->ref, g_cops[j].cop->ref)) { responding = 1; break; }
            if (!responding) continue;
        }
        if (c->breached) {
            /* 只登记局部敌对，不伪造袭警案、改变阵营或覆盖真实攻击。 */
            record_threat(p, ctx->now_ms, 0, AI_CORDON);
            AiThreat *t = threat_for(p->ref);
            if (t) {
                t->witness = officer->ref;
                t->zone = (uint8_t)zone;
            }
            continue;
        }
        if (orders >= 3 || (c->warned && ctx->now_ms - c->sent < 8000U) ||
            !peo_task_can_issue(p->ref) || !peo_law_same_target(p->ref, p->ptr, p->slot)) continue;
        c->warned = c->inside;
        c->sent = ctx->now_ms;
        PeoVec3 center = g_zones[zone].center;
        float x = p->pos.x - center.x, y = p->pos.y - center.y;
        if (x*x + y*y < 0.25f) { x = p->pos.x - officer->pos.x; y = p->pos.y - officer->pos.y; }
        if (x*x + y*y < 0.25f) { x = 1.f; y = 0.f; }
        float scale = (g_zones[zone].radius + 2.f) / peo_sqrtf(x*x + y*y);
        PeoVec3 dest = {center.x + x*scale, center.y + y*scale, p->pos.z};
        peo_task_gang_run_to(p->ref, dest);
        ++orders;
    }
    g_contact_count = count;
}

/* 据点选项只影响已目击的敌对成员能否还击，不能单凭关系组生成案件。 */
static int hostile_hideout(const PeoFrameCtx *ctx, const PeoPedSnap *p, const PeoPedSnap *cop) {
    uint32_t group = peo_ped_get_rel_group(p->ref);
    if (!group || group == PEO_REL_PLAYER || group == PEO_REL_CIVMALE || group == PEO_REL_CIVFEMALE ||
        group == peo_joaat("PEO_GANG_CREW") || group == peo_joaat("PEO_GANG_TARGET") ||
        group == peo_ped_get_rel_group(ctx->player_ref) || group == peo_ped_get_rel_group(cop->ref)) return 0;
    int rel = peo_ped_get_rel_between_peds(p->ref, ctx->player_ref);
    return rel == 4 || rel == 5;
}

/* 目击、警戒圈和旧的威胁记忆都可能在配对前给警员发战斗任务。
 * 所有来源汇合后再筛一次。保留其他枪手的显式目标，避免范围攻击波及抓捕。 */
static int arrest_target(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (peo_is_suspect_in_arrest_session(p->slot)) return 1;
    if (p->wanted_level > 1 || p->in_vehicle || !peo_law_eligible(p) ||
        (!p->wanted_level && !peo_law_arrest_pending(ctx, p->ref))) return 0;
    if (!peo_law_same_target(p->ref, p->ptr, p->slot) ||
        peo_ped_is_shooting(p->ref) || peo_ped_is_armed(p->ref, 4) || peo_ped_is_armed(p->ref, 1)) return 0;
    void *law = peo_law_report_component(p->ref, p->ptr, p->slot);
    if (!law || !peo_c4a_can_arrest(law)) return 0;
    int stars = peo_c4a_get_wanted_level(law);
    return (stars == 1 || (!stars && !p->wanted_level)) &&
           (!peo_law_has_incident(p->incident_id) || peo_c4a_get_incident_id(law) == p->incident_id);
}

static void reserve_arrest_targets(const PeoFrameCtx *ctx, const PeoConfig *cfg, int cops) {
    int protect = cfg->arrest_enabled && cfg->arrest_nonlethal_force &&
                  !(cfg->arrest_ignore_when_wanted && ctx->player_wanted_level);
    float radius_sq = cfg->ai_react_radius * cfg->ai_react_radius;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!peo_ref_valid(p->ref)) continue;
        AiThreat *t = threat_for(p->ref);
        /* 持枪者已经放下武器并降回一星，不能因旧记忆、禁捕或无关案件恢复致命任务。 */
        int unarmed = t && t->priority != AI_CORDON && (cfg->arrest_nonlethal_force || !cfg->arrest_enabled) &&
                      p->wanted_level <= 1 && t->priority != AI_GUNFIRE &&
                      !peo_ped_is_shooting(p->ref) && !peo_ped_is_armed(p->ref, 4) &&
                      !peo_ped_is_armed(p->ref, 1);
        if (protected_actor(ctx, p) || p->is_cuffed || p->is_being_arrested ||
            peo_is_suspect_in_arrest_session(p->slot) || unarmed || (protect && arrest_target(ctx, p))) {
            if (t) peo_memset(t, 0, sizeof(*t));
        } else continue;
        /* 仅在受保护抓捕对象或主角/搭档附近限制单目标，避免多目标交火时压制切换。 */
        for (int j = 0; j < cops; ++j)
            if (peo_dist_sq(g_cops[j].cop->pos, p->pos) <= radius_sq) g_cops[j].specific_only = 1;
    }
}

/* 报案及派遣可能更换角色或组件。只有当前扫描里的原人可以成为任务对象。 */
static const PeoPedSnap *live_threat(const PeoFrameCtx *ctx, const AiThreat *t) {
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (p->slot != t->slot || !peo_ref_equal(p->ref, t->ref)) continue;
        if (!peo_law_eligible(p) || protected_actor(ctx, p) ||
            !peo_ped_snapshot_current(p) || peo_ent_is_dead(t->ref) ||
            peo_ped_is_fatally_injured(t->ref) || peo_ped_is_being_arrested(t->ref) ||
            peo_ped_is_cuffed(t->ref)) break;
        return p;
    }
    return NULL;
}

static void engage(const PeoConfig *cfg, AiEngagedCop *e, const AiThreat *t, const PeoPedSnap *p,
                   uint32_t now, int specific_only, int first) {
    /* 只允许首名警员触发徒步据点成员的反击。驾驶与订单成员由其所属模块控制。 */
    int control = first && !t->crew && !peo_is_gang_member_slot(t->slot) && !p->in_vehicle &&
                  !peo_ped_is_in_any_vehicle(t->ref) && peo_task_can_issue(t->ref);
    if (control && t->hideout && !peo_ped_is_in_combat(t->ref) &&
        !peo_ped_is_shooting(t->ref) && !peo_ped_is_in_melee(t->ref)) {
        peo_ped_register_target(t->ref, e->cop);
        peo_task_combat_ped(t->ref, e->cop);
    }
    /* 没有警员原始战斗档案 getter，只给已确认的持枪通缉目标设置案件战斗信息。 */
    if (control && cfg->ai_override_combat_info && peo_law_has_incident(t->incident) &&
        peo_ped_is_armed(t->ref, 4)) {
        void *law = peo_law_report_component(t->ref, p->ptr, t->slot);
        if (peo_c4a_owned_by(law, p->ptr) && peo_c4a_get_incident_id(law) == t->incident &&
            peo_c4a_get_wanted_level(law) > 0)
            peo_ped_set_wanted_ai_combat_info(t->ref, PEO_COMBAT_INFO_LETHAL);
    }
    peo_ped_register_target(e->cop, t->ref);
    e->cordon = t->priority == AI_CORDON;
    e->targeted = e->cordon || specific_only || t->crew || peo_law_has_incident(t->incident) ||
                  cfg->ai_combat_mode != 0 || peo_ped_get_rel_between_peds(e->cop, t->ref) != 5;
    if (e->targeted) peo_task_combat_ped(e->cop, t->ref);
    else peo_task_combat_hated(e->cop, cfg->ai_react_radius);
    e->task_ms = e->contact_ms = now;
}

/* 每帧每对最多查询一次视线。墙后的支援不能占掉可见枪手的最后一个名额。 */
static int can_see_threat(const PeoFrameCtx *ctx, CopObservation *o, int k) {
    uint32_t bit = 1U << k;
    if (!(o->checked & bit)) {
        o->checked |= bit;
        const AiThreat *t = &g_threats[k];
        const PeoPedSnap *p = &ctx->peds[t->frame_index];
        if (p->slot == t->slot && peo_ref_equal(t->ref, p->ref) &&
            crime_evidence_cop_los(ctx, o->cop, p)) o->visible |= bit;
    }
    return (o->visible & bit) != 0;
}

static int fighting_player(const PeoFrameCtx *ctx, PeoEntityRef cop) {
    return peo_ped_in_combat_with(cop, ctx->player_ref) ||
           (peo_ref_valid(ctx->partner_ref) && peo_ped_in_combat_with(cop, ctx->partner_ref));
}

/* 赴警和步战使用同一准入规则。逃跑可能是原生 AI 的战术移动，不能据此清任务。 */
static int can_command_cop(const CopObservation *o, uint32_t incident) {
    const PeoPedSnap *c = o->cop;
    return !o->observer_only && !o->mounted && !o->shooting && !o->melee &&
           (!peo_law_has_incident(c->incident_id) || c->incident_id == incident);
}

static int still_idle(const PeoPedSnap *cop) {
    return peo_ped_snapshot_current(cop) && !peo_ent_is_dead(cop->ref) &&
           !peo_is_cop_in_arrest_session(cop->slot) && !peo_ped_is_arresting_any(cop->ref) &&
           !peo_ped_is_in_any_vehicle(cop->ref) && !peo_ped_is_in_combat(cop->ref) &&
           !peo_ped_is_fleeing(cop->ref) && !peo_ped_is_shooting(cop->ref) &&
           !peo_ped_is_in_melee(cop->ref) && peo_task_can_issue(cop->ref);
}

/* 旧案进入搜索时已在主循环释放。其余只借出还没接敌的 PEO 步战任务，
 * 新案必须有本帧目击且明显更近，不能因另一人也在通缉就反复抢人。 */
static int nearer_attack(const CopObservation *o, const AiThreat *t, float distance_sq) {
    if (t->priority < AI_WITNESS || !peo_ref_valid(t->witness)) return 0;
    /* 普通闯入不能占住现场唯一警员。这里仍须通过调度时的距离和 LOS 校验。 */
    if (g_threats[o->stale_from - 1].priority == AI_CORDON)
        return t->priority == AI_GUNFIRE ||
               (peo_ped_is_in_melee(t->ref) &&
                (peo_ped_is_armed(t->ref, 4) || peo_ped_is_armed(t->ref, 1)));
    if (!(distance_sq <= 60.f * 60.f)) return 0;
    float old = peo_sqrtf(peo_dist_sq(o->cop->pos, g_threats[o->stale_from - 1].pos));
    float dist = peo_sqrtf(distance_sq);
    return (old >= 75.f && dist + 25.f < old) ||
           (dist <= 45.f && dist + 15.f < old &&
            (peo_ref_equal(o->cop->ref, t->witness) || peo_law_cop_facing(o->cop, t->pos)));
}

/* 每轮选一对。先覆盖未分配的目标，再均分支援。相同警力下优先本帧目击，
 * 同级先处理可选警员少的目标，避免唯一能赶到的警员被近处目标用掉。 */
static CopObservation *next_assignment(const PeoConfig *cfg, const PeoFrameCtx *ctx, int cops, const uint16_t *load,
                                       int relief, int *out) {
    int best = -1, fewest = 0;
    float nearest = 0.f;
    CopObservation *choice = NULL;
    for (int k = 0; k < AI_MAX_THREATS; ++k) {
        const AiThreat *t = &g_threats[k];
        if (!peo_ref_valid(t->ref) || (relief && load[k])) continue;
        /* 亮枪首报未绑定期间，先由原生警方响应。真实袭击不会受此限制。 */
        if (t->open_gun && !peo_law_has_incident(t->incident)) continue;
        /* 普通闯入最多占用一名空闲警员，不从其他案件借调。 */
        if (t->priority == AI_CORDON && (relief || load[k])) continue;
        if (best >= 0 && (load[k] > load[best] ||
            (load[k] == load[best] && t->priority < g_threats[best].priority))) continue;
        int options = 0;
        float dist = 0.f;
        CopObservation *officer = NULL;
        for (int j = 0; j < cops; ++j) {
            CopObservation *o = &g_cops[j];
            if (!can_command_cop(o, t->incident) || (relief ? !o->stale_from : o->unavailable)) continue;
            if (relief && o->history && peo_ref_equal(o->history->refused, t->ref)) continue;
            float radius = o->retry_target == k + 1 ? cfg->ai_disengage_radius : cfg->ai_react_radius;
            float d2 = peo_dist_sq(o->cop->pos, t->pos);
            if (t->priority == AI_CORDON &&
                (!in_cordon(&g_zones[t->zone], o->cop->pos) || d2 > CORDON_SIGHT * CORDON_SIGHT)) continue;
            if (o->stale_from && !nearer_attack(o, t, d2)) continue;
            if (!(d2 <= radius * radius) || !police_assignment_ready(o->cop, t->ref,
                t->priority == AI_CORDON ? POLICE_CORDON : POLICE_COMBAT, ctx->now_ms, retask_delay(cfg)) ||
                !can_see_threat(ctx, o, k)) continue;
            ++options;
            /* 现场优先由实际看清目标的人接手，不按距离把首发枪击交给墙后的警员。 */
            if (!officer || peo_ref_equal(o->cop->ref, t->witness) ||
                (!peo_ref_equal(officer->cop->ref, t->witness) && d2 < dist)) {
                officer = o;
                dist = d2;
            }
        }
        if (!officer) continue;
        if (best >= 0 && load[k] == load[best] && t->priority == g_threats[best].priority &&
            (options > fewest || (options == fewest && dist >= nearest))) continue;
        best = k;
        fewest = options;
        nearest = dist;
        choice = officer;
    }
    *out = best;
    return choice;
}

/* 只有已受理、没有交给拘捕或接敌警员的原案才能占用一名巡警。 */
static int response_candidate(const PeoFrameCtx *ctx, const PeoPedSnap *p, PeoLawResponse *call) {
    if (!p || protected_actor(ctx, p) || !peo_law_response(p, call) || peo_ped_incapacitated(ctx, p->ref) ||
        peo_ped_is_cuffed(p->ref) || peo_ped_is_being_arrested(p->ref)) return 0;
    for (int j = 0; j < AI_MAX_ENGAGED; ++j)
        if (peo_ref_equal(g_engaged[j].target, p->ref)) return 0;
    return 1;
}

/* 只在接敌调度结束后选择空闲步警。原生交战、驾驶和拘捕不被搜索任务打断。 */
static int response_available(const CopObservation *o, const PeoPedSnap *p) {
    const PeoPedSnap *cop = o->cop;
    if (!can_command_cop(o, p->incident_id) || o->unavailable ||
        o->retry_target || (o->unarmed && o->unarmed != p) ||
        (o->history && peo_ref_equal(o->history->refused, p->ref))) return 0;
    return still_idle(cop);
}

/* 只有本人正面目击并复核一星徒手嫌犯时才允许短时接近实体。
 * 其他情况下只去 LAW 提供的报案点或最后目击点，绝不把地图跟随当作目击。 */
static int can_approach_unarmed(const PeoFrameCtx *ctx, const PeoConfig *cfg, const CopObservation *o,
                                const PeoPedSnap *p, const PeoLawResponse *call) {
    const PeoPedSnap *cop = o->cop;
    if (call->stars != 1 || !call->nonlethal || !cfg->arrest_enabled || !cfg->arrest_nonlethal_force ||
        (!call->visible && o->unarmed != p) || p->in_vehicle ||
        !(peo_dist_sq(cop->pos, p->pos) <= cfg->arrest_nonlethal_radius * cfg->arrest_nonlethal_radius) ||
        !cop_witnesses(ctx, cop, p) || peo_ped_is_in_any_vehicle(p->ref) ||
        peo_ped_is_shooting(p->ref) || peo_ped_is_armed(p->ref, 4) || peo_ped_is_armed(p->ref, 1)) return 0;
    void *law = peo_law_report_component(p->ref, p->ptr, p->slot);
    return law && peo_c4a_get_wanted_level(law) <= 1 &&
           (!peo_law_has_incident(p->incident_id) || peo_c4a_get_incident_id(law) == p->incident_id);
}

/* 首次遇到同案警员向现场移动，留一个短窗口核实。两点都对比当前目击位置，
 * 避免把嫌犯自己跑向警员算成步警有进展。已发出的 PEO 路线仍由原计时器续期。 */
static int native_approaching(const PeoPedSnap *cop, const PeoPedSnap *p, PeoVec3 dest, uint32_t now) {
    if (!(peo_ent_speed(cop->ref) >= 0.9f) || !peo_law_cop_facing(cop, dest)) return 0;
    NativeApproach *free = NULL;
    for (unsigned i = 0; i < AI_MAX_ENGAGED; ++i) {
        NativeApproach *a = &g_native_approach[i];
        if (!peo_ref_equal(a->cop, cop->ref)) {
            if (!free && (!peo_ref_valid(a->cop) || now - a->sampled_ms >= PATROL_ROUTE_MS)) free = a;
            continue;
        }
        if (a->incident == p->incident_id && peo_ref_equal(a->target, p->ref)) {
            if (now - a->sampled_ms < PATROL_SAMPLE_MS) return 1;
            if (!(peo_sqrtf(peo_dist_sq(cop->pos, dest)) + 0.3f <=
                  peo_sqrtf(peo_dist_sq(a->origin, dest)))) return 0;
        }
        free = a;
        break;
    }
    if (!free) return 0;
    *free = (NativeApproach){cop->ref, p->ref, p->incident_id, now, cop->pos};
    return 1;
}

static int route_response(const PeoFrameCtx *ctx, const PeoConfig *cfg, int cops,
                          const PeoPedSnap *p, const PatrolResponse *old, PatrolResponse *out) {
    PeoLawResponse call;
    if (!response_candidate(ctx, p, &call) || (old && (old->reported_ms != call.reported_ms ||
        (peo_law_has_incident(old->incident) && p->incident_id != old->incident)))) return 0;
    float radius_sq = cfg->ai_react_radius * cfg->ai_react_radius;
    float best = radius_sq;
    CopObservation *chosen = NULL;
    for (int j = 0; j < cops; ++j) {
        CopObservation *o = &g_cops[j];
        const PeoPedSnap *cop = o->cop;
        if (o->covering && peo_ref_equal(g_threats[o->covering - 1].ref, p->ref)) return 0;
        if (old && (old->cop_slot != cop->slot || !peo_ref_equal(old->cop, cop->ref))) continue;
        float d2 = peo_dist_sq(cop->pos, call.pos);
        if (!(d2 <= radius_sq) || !police_assignment_ready(cop, p->ref, POLICE_RESPOND,
                                                          ctx->now_ms, retask_delay(cfg))) continue;
        int same_case = !old && !o->unarmed && peo_law_has_incident(p->incident_id) &&
                        cop->incident_id == p->incident_id;
        if (same_case) {
            if (!response_available(o, p)) continue;
            if (native_approaching(cop, p, call.pos, ctx->now_ms)) return 0;
        }
        /* 亲眼看见徒手袭击的最近步警优先，避免更近但隔墙的人替代。 */
        if (chosen && o->unarmed != p && (chosen->unarmed == p || d2 >= best)) continue;
        if (!same_case && !response_available(o, p)) continue;
        chosen = o;
        best = d2;
    }
    if (!chosen || (cfg->pursuit_enabled && !cfg->pursuit_idle_recruit && chosen->unarmed != p)) return 0;
    const PeoPedSnap *cop = chosen->cop;
    int approach = can_approach_unarmed(ctx, cfg, chosen, p, &call);
    if (!approach && best <= 3.f * 3.f) return 0;
    chosen->unavailable = 1;
    PatrolResponse *last = police_assignment_last(cop->ref, ctx->now_ms);
    if (!old && last->cop_slot == cop->slot && last->target_slot == p->slot &&
        peo_ref_equal(last->cop, cop->ref) && peo_ref_equal(last->target, p->ref) &&
        (last->order == POLICE_RESPOND || last->order == POLICE_APPROACH) &&
        (!peo_law_has_incident(last->incident) || last->incident == p->incident_id) &&
        last->reported_ms == call.reported_ms) old = last;
    uint32_t delay = retask_delay(cfg);
    if (old && (old->order == POLICE_APPROACH || !approach)) {
        /* 地点小幅漂移等原任务超时。移动目标也先给步警两秒起步。 */
        if (old->order == POLICE_RESPOND) {
            uint32_t floor_ms = peo_dist_sq(call.pos, old->pos) < 4.f * 4.f ?
                                PATROL_ROUTE_MS : PATROL_MOVE_MS;
            if (delay < floor_ms) delay = floor_ms;
        }
        if (ctx->now_ms - old->sent_ms < delay) {
            *out = *old;
            out->matched_ms = ctx->now_ms;
            out->incident = p->incident_id;
            *last = *out;
            return 1;
        }
    }
    *out = (PatrolResponse){cop->ref, p->ref, cop->slot, p->slot, call.reported_ms,
                            ctx->now_ms, ctx->now_ms, call.pos, p->incident_id,
                            approach ? POLICE_APPROACH : POLICE_RESPOND};
    *last = *out;
    if (approach) {
        peo_ped_holster(cop->ref);
        float spd = (peo_ped_is_fleeing(p->ref) || peo_ent_speed(p->ref) > 1.2f) ? 3.0f : 2.5f;
        peo_task_go_to_entity(cop->ref, p->ref, POLICE_APPROACH_MS, cfg->arrest_start_dist, spd);
    } else {
        peo_task_respond_to(cop->ref, call.pos);
    }
    if (cfg->debug_log)
        peo_logf("[PoliceAI] respond cop=0x%X target=0x%X stars=%u mode=%s t=%u",
                 cop->slot, p->slot, (unsigned)call.stars, approach ? "unarmed" : "location", ctx->now_ms);
    return 1;
}

static void schedule_responses(const PeoFrameCtx *ctx, const PeoConfig *cfg, int cops, unsigned capacity) {
    /* 只有已确认替换步行任务才作废路线。保留跨角色冷却，避免一上车马上改派拦截。 */
    for (int i = 0; i < cops; ++i) {
        const CopObservation *o = &g_cops[i];
        if (!o->mounted && !ctx->player_wanted_level) continue;
        PatrolResponse *last = police_assignment_last(o->cop->ref, ctx->now_ms);
        if (peo_ref_equal(last->cop, o->cop->ref) &&
            (last->order == POLICE_RESPOND || last->order == POLICE_APPROACH)) last->order = POLICE_RELEASED;
    }
    if (ctx->player_wanted_level || !capacity) {
        peo_memset(g_responses, 0, sizeof(g_police_roster.responses));
        return;
    }
    unsigned kept = 0;
    /* 先续派连续可见的配对，再恢复一同归还的乘员。缺样时只保存历史，不占名额、
     * 不对失效样本发任务。恢复时仍须通过原人、原案、警员状态及距离检查。 */
    for (int pass = 0; pass < 2 && kept < capacity; ++pass) {
        PatrolResponse *list = pass ? g_police_roster.recent : g_responses;
        unsigned size = pass ? AI_MAX_ENGAGED * 2 : AI_MAX_ENGAGED;
        for (unsigned j = 0; j < size && kept < capacity; ++j) {
            PatrolResponse *old = &list[j];
            if (!old->cop_slot || (old->order != POLICE_RESPOND && old->order != POLICE_APPROACH) ||
                (pass && ctx->now_ms - old->matched_ms > AI_BLIND_MS)) continue;
            if (pass) {
                unsigned n = 0;
                while (n < kept && !peo_ref_equal(g_responses[n].target, old->target)) ++n;
                if (n < kept) continue;
            }
            for (int i = 0; i < ctx->ped_count; ++i) {
                const PeoPedSnap *p = &ctx->peds[i];
                if (p->slot != old->target_slot || !peo_ref_equal(p->ref, old->target)) continue;
                if (route_response(ctx, cfg, cops, p, old, &g_responses[kept])) ++kept;
                break;
            }
        }
    }
    /* 本帧亲见的徒手袭击先于普通报案。每案至多一名，每名至多一案。 */
    int scans = (cfg->pursuit_enabled && !cfg->pursuit_idle_recruit) ? 0 : ctx->ped_count;
    for (int i = 0; i < cops + scans && kept < capacity; ++i) {
        const PeoPedSnap *p = i < cops ? g_cops[i].unarmed : &ctx->peds[i - cops];
        if (!p) continue;
        unsigned j = 0;
        while (j < kept && !peo_ref_equal(g_responses[j].target, p->ref)) ++j;
        if (j == kept && route_response(ctx, cfg, cops, p, NULL, &g_responses[kept])) ++kept;
    }
    while (kept < AI_MAX_ENGAGED) g_responses[kept++] = (PatrolResponse){0};
}

static void schedule_cops(const PeoFrameCtx *ctx, const PeoConfig *cfg, int cops) {
    police_assignment_begin(ctx);
    unsigned limit = cfg->ai_max_engaged_cops;
    uint32_t delay = retask_delay(cfg);
    /* 未收到首次接敌回执时至少给原生 AI 两秒，防止连续挤掉队列中的任务。 */
    uint32_t pending_delay = delay < 2000U ? 2000U : delay;
    if (limit > AI_MAX_ENGAGED) limit = AI_MAX_ENGAGED;
    int active = 0;
    for (int k = 0; k < AI_MAX_THREATS; ++k) active += peo_ref_valid(g_threats[k].ref);
    if (!limit) {
        peo_memset(g_engaged, 0, sizeof(g_police_roster.engaged));
        peo_memset(g_responses, 0, sizeof(g_police_roster.responses));
        return;
    }
    if (active) reserve_arrest_targets(ctx, cfg, cops);
    /* 警车里的目击者照常立案派警，追车与下车交还原生驾驶任务。
     * 立案后再查一次乘车状态，快照及实时结果都确认离车才能调度步战。 */
    int pending = active || mod_police_ai_engaged_count();
    for (int i = 0; i < cops; ++i) {
        CopObservation *o = &g_cops[i];
        o->mounted = o->cop->in_vehicle ||
                     ((pending || o->history) && peo_ped_is_in_any_vehicle(o->cop->ref));
    }
    unsigned count = 0;
    uint16_t load[AI_MAX_THREATS] = {0};
    for (int i = 0; i < AI_MAX_ENGAGED; ++i) {
        AiEngagedCop *e = &g_engaged[i];
        if (!peo_ref_valid(e->cop)) continue;
        CopObservation *o = NULL;
        for (int j = 0; j < cops; ++j)
            if (peo_ref_equal(e->cop, g_cops[j].cop->ref)) { o = &g_cops[j]; break; }
        if (!o) {
            /* 发令历史独立保存，失联不占名额。 */
            *e = (AiEngagedCop){0};
            continue;
        }
        AiThreat *t = threat_for(e->target);
        if (o->mounted || o->observer_only ||
            (t && peo_law_has_incident(o->cop->incident_id) && o->cop->incident_id != t->incident)) {
            /* 上车、换案、其他模块接管即释放步战名额，原生接敌在下方单独统计。 */
            *e = (AiEngagedCop){0};
            continue;
        }
        /* 0x1FFFF 只是尚无案号，同帧多人均可能如此。按完整角色引用和槽位
         * 分开跟踪，首次收到正式案号时沿用任务，原案被替换则丢弃旧回执。 */
        if (!t || count >= limit || e->target_slot != t->slot ||
            (t->priority == AI_CORDON && !in_cordon(&g_zones[t->zone], o->cop->pos)) ||
            (peo_law_has_incident(e->incident) && t->incident != e->incident) ||
            peo_dist_sq(o->cop->pos, t->pos) > cfg->ai_disengage_radius * cfg->ai_disengage_radius) {
            if (!t && ctx->now_ms - e->task_ms < delay && peo_ent_exists(e->target) &&
                (peo_ent_is_dead(e->target) || peo_ped_is_fatally_injured(e->target))) {
                PatrolResponse *last = police_assignment_last(e->cop, ctx->now_ms);
                if (peo_ref_equal(last->cop, e->cop)) *last = (PatrolResponse){0};
            }
            /* 仅交还本模块的名额。原生任务自行结束，不为尸体派令或清警员任务。 */
            *e = (AiEngagedCop){0};
            continue;
        }
        e->incident = t->incident;
        e->cordon = t->priority == AI_CORDON;
        int k = (int)(t - g_threats);
        int visible = can_see_threat(ctx, o, k);
        int busy = peo_ped_is_in_combat(e->cop);
        int same = busy && peo_ped_in_combat_with(e->cop, t->ref);
        int player = busy && fighting_player(ctx, e->cop);
        if (player || (!visible && ctx->now_ms - e->contact_ms >= AI_BLIND_MS)) {
            /* 隔墙的旧交战标记不能长期占用唯一额度。仅释放自己的记录，保留原生任务。 */
            o->unavailable = (uint8_t)player;
            *e = (AiEngagedCop){0};
            continue;
        }
        if (visible) e->contact_ms = ctx->now_ms;
        if (busy) {
            /* 原生任务已转向其他目标时，不抢回该警员，也不把他算作旧案支援。 */
            if (!same) {
                o->unavailable = 1;
                /* 原生交战对象可能晚几帧才更新，不能每隔一帧重发改派。 */
                if (e->redirected && ctx->now_ms - e->task_ms < pending_delay) {
                    ++count;
                    if (visible) ++load[k];
                } else {
                    if (e->redirected) {
                        CopHistory *h = cop_history(e->cop, ctx->now_ms, 1);
                        if (h) {
                            h->refused = t->ref;
                            h->refused_ms = ctx->now_ms;
                        }
                    }
                    *e = (AiEngagedCop){0};
                }
                continue;
            }
            e->redirected = e->backoff = 0;
            e->confirmed = 1;
            if (visible) o->covering = (uint8_t)(k + 1);
        } else if (ctx->now_ms - e->task_ms >= (e->confirmed ? delay :
                    t->priority >= AI_ALERT ? pending_delay : (pending_delay << e->backoff))) {
            /* 接敌后掉任务和可见枪手有较短重试窗口，仅旧威胁记忆继续退避。 */
            o->retry_target = (uint8_t)(k + 1);
            o->retry_backoff = e->backoff < 3 ? e->backoff + 1 : 3;
            peo_memset(e, 0, sizeof(*e));
            continue;
        }
        if (active > 1 && !busy && visible && !ctx->player_wanted_level && !o->shooting && !o->melee &&
            (e->cordon || (t->priority <= AI_ALERT && cfg->pursuit_enabled &&
                            cfg->pursuit_stale_reassign && ctx->now_ms - e->task_ms >= delay)) &&
            !fighting_player(ctx, e->cop)) {
            /* 先安排闲警和原生覆盖，现场仍有无人处理的近距袭击才改派。 */
            o->stale_from = (uint8_t)(k + 1);
            o->order = e;
        }
        o->unavailable = 1;
        if (visible) ++load[k];
        ++count;
    }
    /* 原生交火只统计覆盖，不能纳入二次借调。交战和逃跑标记可同时存在。 */
    for (int i = 0; i < cops; ++i) {
        CopObservation *o = &g_cops[i];
        if (o->unavailable || o->retry_target) continue;
        if (!active || !peo_ped_is_in_combat(o->cop->ref)) continue;
        o->unavailable = 1;
        if (fighting_player(ctx, o->cop->ref)) continue;
        for (int k = 0; k < AI_MAX_THREATS; ++k) {
            if (!peo_ref_valid(g_threats[k].ref) ||
                !peo_ped_in_combat_with(o->cop->ref, g_threats[k].ref) || !can_see_threat(ctx, o, k)) continue;
            ++load[k];
            o->covering = (uint8_t)(k + 1);
            break;
        }
    }
    float radius_sq = cfg->ai_react_radius * cfg->ai_react_radius;
    for (int pass = 0; active && pass < AI_MAX_ENGAGED; ++pass) {
        int k;
        CopObservation *o = count < limit ? next_assignment(cfg, ctx, cops, load, 0, &k) : NULL;
        if (!o) o = next_assignment(cfg, ctx, cops, load, 1, &k);
        if (!o) break;
        AiThreat *target = &g_threats[k];
        if (!still_idle(o->cop)) {
            o->observer_only = 1;
            continue;
        }
        const PeoPedSnap *p = live_threat(ctx, target);
        if (!p) {
            *target = (AiThreat){0};
            continue;
        }
        AiEngagedCop *e = o->order;
        if (!e) {
            for (int i = 0; i < AI_MAX_ENGAGED; ++i)
                if (!peo_ref_valid(g_engaged[i].cop)) { e = &g_engaged[i]; break; }
            if (!e) break;
            ++count;
        }
        if (o->stale_from) --load[o->stale_from - 1];
        *e = (AiEngagedCop){.cop = o->cop->ref, .cop_slot = o->cop->slot, .target = target->ref,
                            .target_slot = target->slot, .incident = target->incident};
        e->redirected = o->stale_from != 0;
        if (o->retry_target == k + 1) e->backoff = o->retry_backoff;
        for (int j = 0; j < AI_MAX_THREATS && !o->specific_only; ++j)
            if (j != k && peo_ref_valid(g_threats[j].ref) &&
                peo_dist_sq(o->cop->pos, g_threats[j].pos) <= radius_sq) o->specific_only = 1;
        police_assignment_engage(e, ctx->now_ms, target->priority == AI_CORDON);
        engage(cfg, e, target, p, ctx->now_ms, o->specific_only || e->redirected, !load[k]);
        if (e->cordon) {
            CopHistory *h = cop_history(e->cop, ctx->now_ms, 1);
            if (h) {
                h->cordon_target = e->target;
                h->cordon_ms = ctx->now_ms;
            }
        }
        if (cfg->debug_log && !e->backoff)
            peo_logf("[PoliceAI] assign cop=0x%X target=0x%X id=0x%X stale=%d cordon=%d t=%u",
                     o->cop->slot, target->slot, target->incident, !!o->stale_from,
                     target->priority == AI_CORDON, ctx->now_ms);
        o->unavailable = 1;
        o->covering = o->stale_from = 0;
        ++load[k];
    }
    if (!g_ai_native) schedule_responses(ctx, cfg, cops, limit - count);
}

/* 辅助模式下为正在徒步逃跑的可见通缉犯持续保持附近步警追捕，避免跑两步停下。
 * 仅作用于明确在逃的徒步嫌犯，不打扰静止待捕或已有拘捕会话的目标。 */
static void assist_foot_pursuit(const PeoFrameCtx *ctx, const PeoConfig *cfg, int cops) {
    if (cfg->pursuit_response_mode != PEO_RESPONSE_ASSISTED ||
        !cfg->pursuit_stale_reassign || ctx->player_wanted_level || !cops) return;
    police_assignment_begin(ctx);
    uint32_t now = ctx->now_ms;
    uint32_t reissue = cfg->ai_reissue_ms < 2500U ? 2500U : cfg->ai_reissue_ms;
    float flee_min = cfg->pursuit_flee_speed_min > 0.25f ? cfg->pursuit_flee_speed_min : 1.5f;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        PeoLawResponse call;
        if (!p->wanted_level || p->in_vehicle || protected_actor(ctx, p) ||
            !peo_law_has_incident(p->incident_id) || !peo_law_eligible(p) ||
            !peo_law_case_owned(p->ref, p->incident_id) || peo_law_case_closed(p->ref, p->incident_id) ||
            peo_is_suspect_in_arrest_session(p->slot) || p->is_cuffed || p->is_being_arrested ||
            peo_ped_incapacitated(ctx, p->ref) || peo_ped_down_recovery(ctx, p->ref) ||
            !peo_law_response(p, &call) || !call.visible ||
            !peo_law_police_sight(ctx, p->ref, p->incident_id)) continue;
        if (!peo_ped_is_fleeing(p->ref) && !(peo_ent_speed(p->ref) >= flee_min)) continue;
        int assigned = 0;
        int nonlethal = p->wanted_level <= 1 && !peo_ped_is_armed(p->ref, 4) &&
                        !peo_ped_is_armed(p->ref, 1) && (cfg->arrest_nonlethal_force || !cfg->arrest_enabled);
        for (int j = 0; j < cops && assigned < 3; ++j) {
            const PeoPedSnap *cop = g_cops[j].cop;
            if (!cop || cop->in_vehicle || cop->is_dead || cop->wanted_level ||
                peo_ref_equal(cop->ref, ctx->duty_buddy) || peo_is_cop_in_arrest_session(cop->slot) ||
                peo_ped_is_in_any_vehicle(cop->ref) || fighting_player(ctx, cop->ref)) continue;
            if (peo_law_has_incident(cop->incident_id)) {
                if (cop->incident_id != p->incident_id) continue;
            } else if (!cfg->pursuit_idle_recruit) continue;
            float d2 = peo_dist_sq(cop->pos, p->pos);
            if (!(d2 <= 80.f * 80.f)) continue;
            if (peo_ped_in_combat_with(cop->ref, p->ref) && d2 <= 45.f * 45.f) {
                ++assigned;
                continue;
            }
            PatrolResponse *last = police_assignment_last(cop->ref, now);
            int same = last->cop_slot == cop->slot && peo_ref_equal(last->cop, cop->ref) &&
                       peo_ref_equal(last->target, p->ref);
            if (same && now - last->sent_ms < reissue && peo_ent_speed(cop->ref) >= 1.5f) {
                ++assigned;
                continue;
            }
            if (!peo_task_can_issue(cop->ref)) continue;
            peo_ped_set_flee_attr(cop->ref, 0x7FF, 0);
            if (nonlethal) {
                peo_ped_holster(cop->ref);
                peo_task_go_to_entity(cop->ref, p->ref, 10000, cfg->arrest_start_dist, 3.0f);
            } else if (d2 <= 45.f * 45.f) {
                peo_ped_register_target(cop->ref, p->ref);
                peo_task_combat_ped(cop->ref, p->ref);
            } else {
                peo_task_go_to_entity(cop->ref, p->ref, 8000, 14.f, 3.0f);
            }
            *last = (PatrolResponse){
                .cop = cop->ref, .target = p->ref, .cop_slot = cop->slot, .target_slot = p->slot,
                .reported_ms = call.reported_ms, .sent_ms = now, .matched_ms = now,
                .pos = call.pos, .incident = p->incident_id,
                .order = nonlethal ? POLICE_APPROACH : POLICE_RESPOND
            };
            ++assigned;
        }
    }
}

/* Field findings compete in the same per-actor queue as shots, impacts
 * and civilian testimony. No direct dispatch, forced crime or blind tracking. */
static void collect_duty_finding(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!ctx->player_on_duty) return;
    PeoEntityRef ref = mod_duty_subject();
    if (!peo_ref_valid(ref)) return;
    int stars = 0;
    uint32_t crime = duty_evidence_crime(ref, &stars);
    if (!crime || peo_law_report_pending(ref)) return;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = ctx->peds + i;
        if (!peo_ref_equal(p->ref, ref)) continue;
        PeoDutyCase c;
        if (!duty_evidence_subject(p) || p->wanted_level || peo_law_has_incident(p->incident_id) ||
            !peo_law_eligible(p) || peo_law_duty_case(p, &c) || crime_reports_offence_pending(p) ||
            !peo_law_same_target(ref, p->ptr, p->slot) || peo_dist_sq(ctx->player_pos, p->pos) > 80.f*80.f ||
            !peo_ent_on_screen(ref) || !peo_ent_has_los(ctx->player_ref, ref)) return;
        CrimeReport r = {.source=CR_DUTY, .field_check=1, .crime=crime, .stars=stars, .nonlethal=stars <= 2,
                         .scene=p->pos, .seen_ms=ctx->now_ms, .observer_slot=peo_entity_slot(ctx->player_ptr)};
        crime_reports_offer(ctx, cfg, p, r, NULL);
        return;
    }
}

void mod_police_ai_tick(const PeoFrameCtx *ctx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctx || !ctx->player_valid || !ctrl->cfg.ai_enabled || ctx->mission_suspended ||
        ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        mod_police_ai_shutdown(ctx);
        return;
    }
    if (!peo_ref_equal(g_ai_player, ctx->player_ref)) {
        mod_police_ai_init();
        g_ai_player = ctx->player_ref;
    }
    const PeoConfig *cfg = &ctrl->cfg;
    int native = cfg->pursuit_response_mode != PEO_RESPONSE_LEGACY;
    if (native != g_ai_native) {
        /* 切换时只撤销本模块的记账，不清理游戏正在运行的任务或丢掉证词。 */
        g_ai_native = (uint8_t)native;
        peo_memset(g_threats, 0, sizeof(g_threats));
        peo_memset(g_native_approach, 0, sizeof(g_native_approach));
        peo_memset(g_history, 0, sizeof(g_history));
        peo_memset(g_fire, 0, sizeof(g_fire));
        police_assignment_reset_foot();
    }
    crime_reports_begin(ctx, cfg, watch_player_melee(ctx, cfg));
    if (!cfg->ai_cop_attack_create_bc) peo_memset(g_fire, 0, sizeof(g_fire));
    prune_threats(ctx, cfg);
    int cops = collect_cops(ctx, cfg);
    int observers = cfg->ai_fix_cop_direct_witness ? add_observers(ctx, cops) : cops;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (protected_actor(ctx, p) || !peo_law_eligible(p) || peo_law_case_closed(p->ref, p->incident_id))
            continue;
        /* 帮派在本帧扫描后可能下车、归还或清理队员。取第一份动作前复核。 */
        if (peo_is_gang_member_slot(p->slot) && !peo_ped_snapshot_current(p)) continue;
        observe_attack(ctx, cfg, p, observers);
    }
    collect_duty_finding(ctx, cfg);
    crime_group_tick(ctx, cfg);
    tick_cordon(ctx, cfg, cops);
    if (cfg->crime_enabled) mod_npc_crime_prioritize_testimony(ctx);
    crime_reports_flush(ctx, cfg);
    /* 立案、派警会进入原生逻辑。失去原人、原警员的快照不能再做视线查询或接敌。 */
    int kept = 0;
    for (int j = 0; j < cops; ++j) {
        const PeoPedSnap *cop = g_cops[j].cop;
        if (!peo_ped_snapshot_current(cop) || peo_ent_is_dead(cop->ref)) continue;
        if (kept != j) g_cops[kept] = g_cops[j];
        ++kept;
    }
    cops = kept;
    /* 仅保留玩家明确建立的警戒现场；辅助模式另对正在逃逸的徒步通缉犯维持步警追捕。 */
    if (native && !mod_callvcpd_active_anchor_count()) {
        if (mod_police_ai_engaged_count()) police_assignment_reset_foot();
        assist_foot_pursuit(ctx, cfg, cops);
        return;
    }
    for (int i = 0; i < AI_MAX_THREATS; ++i) {
        AiThreat *t = &g_threats[i];
        if (!peo_ref_valid(t->ref)) continue;
        const PeoPedSnap *p = live_threat(ctx, t);
        if (!p || peo_law_searching(t->ref, t->incident)) {
            *t = (AiThreat){0};
            continue;
        }
        t->frame_index = (uint16_t)(p - ctx->peds);
    }
    schedule_cops(ctx, cfg, cops);
}
