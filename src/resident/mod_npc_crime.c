/* 模块 3：目击取证、报案及近距识别。搜索绘制与碰撞采样各自管理状态。 */
#include "mod_npc_crime.h"
#include "crime_search.h"
#include "crime_traffic.h"
#include "law_events.h"
#include "crime_reports.h"
#include "crime_evidence.h"
#include "mod_callouts.h"

#define CRIME_TRACK_MAX 24
#define CRIME_WITNESS_LIMIT_MS 20000U
#define CRIME_PLAYER_CALL_MS 1000U
#define CRIME_RECHECK_MS 500U
#define CRIME_SCAN_GRACE_MS 750U
#define CRIME_COOLDOWNS 32
#define CRIME_DEPART_MS 6000U
#define CRIME_DEPART_DISTANCE 15.f

enum TrafficWitness { TRAFFIC_CIVILIAN, TRAFFIC_OFFICER, TRAFFIC_DUTY_PLAYER };

typedef struct CrimeWitness {
    PeoEntityRef ref;
    const void *actor;
    uint32_t slot, safe_since, missing_since;
    uint8_t safe, damaged, idle_on_arrival, missing;
} CrimeWitness;

typedef struct WitnessReport {
    PeoEntityRef ref, victim, vehicle;
    const void *actor;
    CrimeWitness witness[4];
    PeoVec3 scene;
    uint32_t slot, melee_since, wait_since, crime, cop_since, recheck_ms, missing_since;
    uint8_t stars, waiting, seen, already_filed, departed, armed_combat, cop_deferred;
    uint8_t cop_witness; /* enum TrafficWitness，零表示仍需路人证词 */
    uint8_t player_assault, missing;
} WitnessReport;

typedef struct CrimeCooldown {
    PeoEntityRef ref;
    uint32_t reported_ms, slot;
    uint8_t awaiting_case;
} CrimeCooldown;

/* 首枪不等轮询。无人能作证时，同一人的连续枪声不应每帧重扫人群。
 * 游标只影响下一次真实枪击时的起点，不能拿后来者补认之前的一枪。 */
enum { GUN_CHECK_LIMIT = 8, GUN_RETRY_MS = 100 };
typedef struct GunScan {
    PeoEntityRef ref;
    uint32_t slot, missed_ms;
    unsigned next;
} GunScan;
static GunScan missed_shots[CRIME_TRACK_MAX];

static void witness_stage(unsigned stage, uint32_t actor, uint32_t other) {
    PeoTelemetry *tel = &peo_ctrl()->tel;
    tel->sample_actor = actor;
    tel->sample_other = other;
    tel->script_stage = (uint8_t)stage;
}

static WitnessReport g_reports[CRIME_TRACK_MAX];
static CrimeCooldown g_report_cooldowns[CRIME_COOLDOWNS];
static PeoEntityRef g_crime_player;
static uint32_t g_crime_tick_ms, g_reports_total, g_missed_ms;
static uint8_t g_crime_scanned, g_missed_logged;
static uint32_t g_capacity_ms;
static uint8_t g_capacity_logged;
static uint32_t g_notice_ms;
static uint8_t g_notice_sent;

/* 暂停或临时关闭只丢弃未完成的证词和样本，保留当前世界的重复报警冷却。 */
static void pause_reports(const PeoFrameCtx *ctx) {
    crime_traffic_reset();
    crime_search_reset(ctx && ctx->player_valid);
    crime_evidence_consume();
    peo_memset(missed_shots, 0, sizeof(missed_shots));
    peo_memset(g_reports, 0, sizeof(g_reports));
    for (int i = 0; i < CRIME_COOLDOWNS; ++i) g_report_cooldowns[i].awaiting_case = 0;
    g_crime_scanned = 0;
}

/* entry 在读档后可能仍拿到同一个玩家引用。显式关闭即结束旧世界。 */
void mod_npc_crime_shutdown(const PeoFrameCtx *ctx) {
    pause_reports(ctx);
    peo_memset(g_report_cooldowns, 0, sizeof(g_report_cooldowns));
    g_crime_player = (PeoEntityRef){0};
    g_notice_sent = g_missed_logged = g_capacity_logged = 0;
}

void mod_npc_crime_init(void) {
    mod_npc_crime_shutdown(NULL);
    g_reports_total = 0;
}

uint32_t mod_npc_crime_report_total(void) { return g_reports_total; }

int mod_npc_crime_pending(void) {
    if (crime_evidence_pending()) return 1;
    for (int i = 0; i < CRIME_TRACK_MAX; ++i)
        if (g_reports[i].waiting && !g_reports[i].already_filed) return 1;
    return 0;
}

/* Police observations run before civilian calls. A lower-quality inference
 * about this same suspect must not erase a surviving first-hand account. */
void mod_npc_crime_prioritize_testimony(const PeoFrameCtx *ctx) {
    if (!peo_ref_equal(ctx->player_ref, g_crime_player)) return;
    for (int i = 0; i < CRIME_TRACK_MAX; ++i) {
        const WitnessReport *r = &g_reports[i];
        if (r->waiting && !r->already_filed && ctx->now_ms - r->wait_since <= CRIME_WITNESS_LIMIT_MS)
            crime_reports_prioritize_testimony(r->ref, r->slot);
    }
}

int mod_npc_crime_participant(PeoEntityRef ref) {
    if (!peo_ref_valid(ref)) return 0;
    if (crime_evidence_participant(ref)) return 1;
    for (int i = 0; i < CRIME_TRACK_MAX; ++i) {
        const WitnessReport *r = &g_reports[i];
        if (!r->waiting && !r->seen && !r->already_filed) continue;
        if (peo_ref_equal(r->ref, ref) || peo_ref_equal(r->victim, ref)) return 1;
        if (!r->waiting || r->already_filed) continue;
        for (size_t j = 0; j < sizeof(r->witness) / sizeof(r->witness[0]); ++j)
            if (peo_ref_equal(r->witness[j].ref, ref)) return 1;
    }
    return 0;
}

int mod_npc_crime_external(const PeoFrameCtx *ctx, int index, uint8_t *stars, uint8_t *visible) {
    if (!ctx || !stars || !visible || index < 0 || index >= ctx->ped_count ||
        index >= PEO_MAX_SCANNED_PEDS || !ctx->player_valid || ctx->mission_suspended) return 0;
    const PeoPedSnap *p = &ctx->peds[index];
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !p->ptr || !p->slot || !p->wanted_level || p->wanted_level > 5 ||
        !peo_law_has_incident(p->incident_id) || !peo_law_eligible(p) ||
        peo_law_case_owned(p->ref, p->incident_id) || peo_law_case_closed(p->ref, p->incident_id) ||
        peo_ped_incapacitated(ctx, p->ref)) return 0;
    *stars = p->wanted_level;
    *visible = (uint8_t)peo_law_position_witnessed(ctx, p, peo_law_sight_source(ctx, p));
    return 1;
}

/* 近距识别属于警务逻辑。关闭地图不影响原案增援，也无需重复查询目击来源。 */
static void update_sightings(const PeoFrameCtx *ctx, PeoControlPage *ctrl, int scan) {
    const PeoConfig *cfg = &ctrl->cfg;
    /* 大小由快照上限决定，避免占用脚本线程栈。每个下标仅在当前帧有效。 */
    static CrimeContact contacts[PEO_MAX_SCANNED_PEDS];
    int show = cfg->crime_wanted_blip_enabled;
    for (int i = 0; i < ctx->ped_count; ++i) {
        CrimeContact *contact = &contacts[i];
        contact->state = CRIME_CONTACT_SKIP;
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->slot || !peo_ref_valid(p->ref)) continue;
        int bound = p->wanted_level && peo_law_has_incident(p->incident_id);
        PeoLawResponse response;
        int owned = show && peo_law_response(p, &response);
        if (!bound && !owned && (!show || !crime_search_tracks(p->slot))) continue;
        /* 帧内曾换主的自有案只走漏样宽限，不退化为可跟踪的外部案件。 */
        if (show && bound && !owned && peo_law_case_owned(p->ref, p->incident_id) &&
            !peo_law_case_closed(p->ref, p->incident_id) && peo_law_eligible(p)) continue;
        contact->state = CRIME_CONTACT_HIDE;
        if (!bound && !owned) continue;
        if (p->is_player || p->is_partner || p->is_cop || p->is_dead || p->is_cuffed ||
            peo_is_virtual_anchor_slot(p->slot) ||
            (peo_is_gang_member_slot(p->slot) && !cfg->crime_report_gang_members) ||
            peo_law_case_closed(p->ref, p->incident_id) || peo_ped_incapacitated(ctx, p->ref)) continue;
        int spot = scan && cfg->pursuit_response_mode == PEO_RESPONSE_LEGACY;
        PeoPoliceSight sight = bound && (spot || (show && !owned)) ?
                               peo_law_sight_source(ctx, p) : PEO_SIGHT_NONE;
        if (spot && sight == PEO_SIGHT_NEAR && !peo_law_searching(p->ref, p->incident_id))
            peo_law_spot_once(ctx, p);
        if (!show) continue;
        if (owned) {
            *contact = (CrimeContact){.state=bound ? CRIME_CONTACT_OWNED : CRIME_CONTACT_PENDING,
                                      .pos=response.pos, .reported_ms=response.reported_ms,
                                      .stars=bound ? p->wanted_level : response.stars, .seen=response.visible};
        } else {
            int seen = peo_law_position_witnessed(ctx, p, sight);
            *contact = (CrimeContact){.state=CRIME_CONTACT_EXTERNAL, .pos=seen ? p->pos : (PeoVec3){0},
                                      .stars=p->wanted_level, .seen=(uint8_t)seen};
        }
    }
    ctrl->tel.script_stage = PEO_STAGE_MAP;
    crime_search_update(ctx, cfg, contacts);
    ctrl->tel.script_stage = PEO_STAGE_CRIME;
}

static int civilian_calls_enabled(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    if (!cfg->crime_fallback_report || !peo_law_auto_allowed(ctx, cfg->crime_one_circle)) return 0;
    return cfg->crime_when_wanted || (!ctx->player_wanted_level && peo_ref_valid(ctx->player_ref) &&
                                      peo_law_get_wanted_incident(ctx->player_ref) < 0);
}

/* 近处警员已在对付同一嫌犯时，给原案最多一秒回执时间。失视或警员
 * 失能立即采用已确认的证词，不因路过警车或其他案件永久吞掉首报。 */
static int defer_to_cop(const PeoFrameCtx *ctx, const PeoPedSnap *p, WitnessReport *r, float radius) {
    if (!(radius > 0.f) || (r->cop_deferred && ctx->now_ms - r->cop_since >= 1000U)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (!cop->is_cop || !(peo_dist_sq(cop->pos, p->pos) <= radius * radius) ||
            !crime_evidence_officer(ctx, cop) || !peo_ped_in_combat_with(cop->ref, p->ref) ||
            peo_ped_is_fleeing(cop->ref) || !peo_law_cop_facing(cop, p->pos) ||
            !crime_evidence_cop_los(ctx, cop, p)) continue;
        if (!r->cop_deferred) {
            r->cop_deferred = 1;
            r->cop_since = ctx->now_ms;
            peo_logf("[NpcCrimeReport] stage=cop_engaged slot=0x%X cop=0x%X", p->slot, cop->slot);
        }
        return 1;
    }
    return 0;
}

static int crime_actor_current(const PeoPedSnap *p) {
    return peo_ped_snapshot_current(p) && !peo_ent_is_dead(p->ref) &&
           !peo_ped_is_fatally_injured(p->ref) && !peo_ped_is_cuffed(p->ref) &&
           !peo_ped_is_being_arrested(p->ref);
}

static int witness_candidate(const PeoFrameCtx *ctx, const PeoPedSnap *w) {
    /* 受害人转为枪手时，不再用他为其他人作证，也不按每份证词重复查开枪状态。 */
    const CrimeEvidence *attack = crime_evidence_peek(ctx, w);
    if (attack && attack->shooting) return 0;
    return peo_law_eligible(w) && !peo_is_gang_member_slot(w->slot) && !w->wanted_level &&
           !peo_law_has_incident(w->incident_id) && !peo_law_report_pending(w->ref);
}

static int witness_available(const PeoFrameCtx *ctx, const PeoPedSnap *w) {
    return crime_actor_current(w) && !crime_evidence_shooting(ctx, w) &&
           peo_ped_is_human(w->ref) && !crime_evidence_jacking(ctx, w);
}

static GunScan *gun_scan_for(const PeoPedSnap *p, uint32_t now) {
    GunScan *entry = missed_shots;
    for (int i = 0; i < CRIME_TRACK_MAX; ++i) {
        GunScan *s = &missed_shots[i];
        if (s->slot == p->slot && peo_ref_equal(s->ref, p->ref)) return s;
        if (!peo_ref_valid(s->ref) || (peo_ref_valid(entry->ref) &&
            now - s->missed_ms > now - entry->missed_ms)) entry = s;
    }
    return entry;
}

/* 路人目击按各自所在区域与朝向判定，
 * 不发起证人、嫌犯、受害者之间的双实体视线查询。警员和执勤玩家另行判定。
 * 当前区域不同或未加载时拒绝。近处、受害者本人和枪声无需转向案发点。 */
static int civilian_at_scene(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                             const PeoPedSnap *w, const WitnessReport *r) {
    witness_stage(PEO_STAGE_WITNESS_SPACE, p->slot, w->slot);
    int seen = crime_evidence_same_space(ctx, p, w);
    if (seen && r->crime != PEO_CRIME_DISCHARGE_GUN && !peo_ref_equal(w->ref, r->victim) &&
        peo_dist_sq(w->pos, r->scene) > 10.f * 10.f) {
        witness_stage(PEO_STAGE_WITNESS_FACING, p->slot, w->slot);
        seen = crime_evidence_facing(w, r->scene);
    }
    witness_stage(PEO_STAGE_WITNESS_PICK, p->slot, w->slot);
    return seen;
}

static int witness_index(const WitnessReport *r, const PeoPedSnap *w) {
    for (size_t i = 0; i < sizeof(r->witness) / sizeof(r->witness[0]); ++i)
        if (r->witness[i].slot == w->slot && peo_ref_equal(r->witness[i].ref, w->ref)) return (int)i;
    return -1;
}

static int collect_witnesses(const PeoFrameCtx *ctx, const PeoPedSnap *p, WitnessReport *r, float radius,
                             const WitnessReport *previous) {
    /* 只有案发当时在场的人可作证。每人独立核对身份、计时。 */
    GunScan *shot = NULL;
    unsigned start = 0;
    if (r->crime == PEO_CRIME_DISCHARGE_GUN) {
        shot = gun_scan_for(p, ctx->now_ms);
        if (shot->slot == p->slot && peo_ref_equal(shot->ref, p->ref)) {
            if (ctx->now_ms - shot->missed_ms < GUN_RETRY_MS) return 0;
            if (ctx->now_ms - shot->missed_ms < 1000U) start = shot->next;
        }
    }
    witness_stage(PEO_STAGE_WITNESS_PICK, p->slot, 0);
    if (!crime_actor_current(p)) return 0;
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    enum { CAP = sizeof(r->witness) / sizeof(r->witness[0]) };
    CrimeWitness reserve[CAP];
    int count = 0, held = 0, nearby = 0, blocked = 0;
    unsigned checked = 0, next = 0;
    for (int n = 0; n < ctx->ped_count; ++n) {
        int i = (int)((start + (unsigned)n) % (unsigned)ctx->ped_count);
        const PeoPedSnap *w = &ctx->peds[i];
        if (peo_ref_equal(w->ref, r->ref) || peo_ref_equal(w->ref, ctx->player_ref) ||
            !(peo_dist_sq(w->pos, r->scene) <= radius * radius) ||
            (previous && witness_index(previous, w) >= 0)) continue;
        ++nearby;
        float dz = w->pos.z - r->scene.z;
        if (cfg->crime_require_los && !(dz >= -5.f && dz <= 5.f)) { ++blocked; continue; }
        if (!witness_candidate(ctx, w)) continue;
        /* 两名正在竞速的驾驶员不能互充无关路人。 */
        if (r->crime == PEO_CRIME_DANGEROUS_DRIVING && w->in_vehicle &&
            mod_callouts_observation(ctx, w->ref) == CO_RACING) continue;
        if (shot && checked >= GUN_CHECK_LIMIT) { next = (unsigned)i; break; }
        ++checked;
        witness_stage(PEO_STAGE_WITNESS_PICK, p->slot, w->slot);
        if (!witness_available(ctx, w) || peo_ped_was_knocked_out(w->ref) || peo_ped_is_stunned(w->ref)) continue;
        if (!peo_ped_snapshot_current(p)) return 0;
        /* 队员已由 witness_candidate 排除。共享人口关系组的平民可以互相作证。 */
        if (cfg->crime_require_los && !civilian_at_scene(ctx, p, w, r)) {
            ++blocked;
            continue;
        }
        if (!peo_ped_snapshot_current(p)) return 0;
        if (!peo_ped_snapshot_current(w)) continue;
        /* 先取可立即计时的旁观者。受害者或忙碌证人安全后可再报案。 */
        CrimeWitness candidate = {.ref = w->ref, .slot = w->slot, .actor = w->ptr};
        if (peo_ref_equal(w->ref, r->victim) || peo_ped_is_in_combat(w->ref) ||
            crime_evidence_melee_active(ctx, w) || (!r->player_assault && peo_ped_is_fleeing(w->ref)) ||
            peo_ped_is_ragdoll(w->ref)) {
            if (!previous && held < CAP) reserve[held++] = candidate;
            continue;
        }
        candidate.idle_on_arrival = 1;
        r->witness[count++] = candidate;
        if (count == CAP) break;
    }
    for (int i = 0; i < held && count < CAP; ++i) r->witness[count++] = reserve[i];
    if (shot && !count) *shot = (GunScan){p->ref, p->slot, ctx->now_ms, next};
    else if (shot && peo_ref_equal(shot->ref, p->ref)) *shot = (GunScan){0};
    if (count) {
        peo_logf("[NpcCrimeReport] source=witness stage=observed slot=0x%X crime=0x%X count=%d player=%u",
                 p->slot, r->crime, count, (unsigned)r->player_assault);
    } else if (!previous && cfg->debug_log && (!g_missed_logged || ctx->now_ms - g_missed_ms >= 2000U)) {
        g_missed_logged = 1;
        g_missed_ms = ctx->now_ms;
        peo_logf("[NpcCrimeReport] source=witness stage=no_witness slot=0x%X crime=0x%X player=%u nearby=%d blocked=%d ineligible=%d",
                 p->slot, r->crime, (unsigned)r->player_assault, nearby, blocked,
                 nearby - blocked);
    }
    return count != 0;
}

static int witness_interrupted(const PeoFrameCtx *ctx, const PeoPedSnap *w, const WitnessReport *r,
                               int just_observed, int idle_on_arrival) {
    /* 首次收证时已排除失能者并给旁观者排序。同一次处理不再重复查询动作。 */
    if (!just_observed && (peo_ped_is_stunned(w->ref) || peo_ped_was_knocked_out(w->ref))) return 1;
    if (!(just_observed && idle_on_arrival) &&
        (crime_evidence_melee_active(ctx, w) || peo_ped_is_in_combat(w->ref) || peo_ped_is_ragdoll(w->ref) ||
         (!r->player_assault && peo_ped_is_fleeing(w->ref) && peo_ent_speed(w->ref) > 0.25f))) return 1;
    if (peo_ped_is_getting_up(w->ref) || peo_ref_valid(peo_ped_grappler(w->ref)) ||
        peo_ped_in_combat_with(r->ref, w->ref)) return 1;
    /* 单方面挨打时受害者可能没有战斗任务。也要查附近其他人是否正在打这名证人。 */
    float range = peo_ctrl()->cfg.crime_melee_range;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *a = &ctx->peds[i];
        if (a == w || a->is_dead || a->in_vehicle || !peo_ref_valid(a->ref) ||
            peo_dist_sq(a->pos, w->pos) > range * range) continue;
        const CrimeEvidence *attack = crime_evidence_peek(ctx, a);
        if (attack) {
            if (!attack->shooting && peo_ref_equal(attack->victim, w->ref)) return 1;
            continue;
        }
        witness_stage(PEO_STAGE_WITNESS_NEARBY, a->slot, w->slot);
        if (peo_ped_snapshot_current(a) &&
            peo_ref_equal(crime_evidence_melee_target_raw(ctx, a), w->ref))
            return 1;
    }
    return 0;
}

enum WitnessProgress { INVALID_ACTOR, NO_WITNESS, WITNESS_BUSY, WITNESS_WAITING, WITNESS_READY };

static enum WitnessProgress update_witnesses(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                                             WitnessReport *r, float radius, const PeoPedSnap **ready) {
    enum WitnessProgress progress = NO_WITNESS;
    uint32_t delay = peo_ctrl()->cfg.crime_fallback_ms;
    /* 玩家遭袭时旁观者可边离开边报警。只宽限这段短时间内跑出目击半径的人。 */
    if (r->player_assault && delay > CRIME_PLAYER_CALL_MS) delay = CRIME_PLAYER_CALL_MS;
    if (r->player_assault) radius += 6.f;
    int just_observed = ctx->now_ms == r->wait_since && !peo_ref_valid(r->vehicle);
    for (size_t j = 0; j < sizeof(r->witness) / sizeof(r->witness[0]); ++j) {
        CrimeWitness *caller = &r->witness[j];
        if (!peo_ref_valid(caller->ref)) continue;
        const PeoPedSnap *w = NULL;
        int replaced = 0;
        for (int i = 0; i < ctx->ped_count; ++i) {
            if (peo_ref_equal(ctx->peds[i].ref, caller->ref)) { w = &ctx->peds[i]; break; }
            if (ctx->peds[i].slot == caller->slot) replaced = 1;
        }
        witness_stage(PEO_STAGE_WITNESS_SAFE, r->slot, caller->slot);
        /* 人群扫描会短暂漏人。只保留案发时的枪击证词，空窗期间绝不累计安全时间。 */
        if (!w && !replaced && r->crime == PEO_CRIME_DISCHARGE_GUN) {
            if (!caller->missing) caller->missing_since = ctx->now_ms;
            caller->missing = 1;
            caller->safe = 0;
            if (ctx->now_ms - caller->missing_since <= CRIME_SCAN_GRACE_MS) {
                if (progress == NO_WITNESS) progress = WITNESS_BUSY;
                continue;
            }
        }
        if (!w || w->slot != caller->slot || w->ptr != caller->actor ||
            (caller->missing && ctx->now_ms - caller->missing_since > CRIME_SCAN_GRACE_MS) ||
            !(peo_dist_sq(w->pos, r->scene) <= radius * radius) ||
            !witness_candidate(ctx, w) || !(just_observed ? crime_actor_current(w) : witness_available(ctx, w))) {
            *caller = (CrimeWitness){0};
            continue;
        }
        caller->missing = 0;
        /* 伤害标记可能长期为真。只认新变化，不能清除游戏的记录或一直压住报警。 */
        witness_stage(PEO_STAGE_WITNESS_DAMAGE, r->slot, caller->slot);
        if (!crime_actor_current(p)) return INVALID_ACTOR;
        if (!peo_ped_snapshot_current(w)) {
            *caller = (CrimeWitness){0};
            continue;
        }
        if (progress == NO_WITNESS) progress = WITNESS_BUSY;
        int has_damage = peo_ent_damaged_by(w->ref, r->ref);
        witness_stage(PEO_STAGE_WITNESS_SAFE, r->slot, caller->slot);
        int hit = has_damage && !caller->damaged;
        caller->damaged = (uint8_t)has_damage;
        if (hit || witness_interrupted(ctx, w, r, just_observed, caller->idle_on_arrival)) {
            if (caller->safe)
                peo_logf("[NpcCrimeReport] source=witness stage=interrupted witness=0x%X crime=0x%X",
                         w->slot, r->crime);
            caller->safe = 0;
            continue;
        }
        if (!caller->safe) {
            caller->safe = 1;
            caller->safe_since = ctx->now_ms;
        }
        if (progress == WITNESS_BUSY) progress = WITNESS_WAITING;
        if (ctx->now_ms - caller->safe_since >= delay) {
            if (!*ready || peo_ref_equal((*ready)->ref, r->victim)) *ready = w;
            progress = WITNESS_READY;
        }
    }
    return progress;
}

static int recently_reported(const PeoPedSnap *p, uint32_t now) {
    for (int i = 0; i < CRIME_COOLDOWNS; ++i)
        if (g_report_cooldowns[i].slot == p->slot && peo_ref_equal(g_report_cooldowns[i].ref, p->ref) &&
            now - g_report_cooldowns[i].reported_ms < peo_ctrl()->cfg.crime_retry_ms) return 1;
    return 0;
}

static void remember_report(const PeoPedSnap *p, uint32_t now) {
    PeoEntityRef ref = p->ref;
    CrimeCooldown *oldest = &g_report_cooldowns[0];
    for (int i = 0; i < CRIME_COOLDOWNS; ++i) {
        CrimeCooldown *c = &g_report_cooldowns[i];
        if (!peo_ref_valid(c->ref) || peo_ref_equal(c->ref, ref)) { oldest = c; break; }
        if (now - c->reported_ms > now - oldest->reported_ms) oldest = c;
    }
    *oldest = (CrimeCooldown){.ref = ref, .slot = p->slot, .reported_ms = now, .awaiting_case = 1};
}

/* 提交返回值无法判定原生系统是否最终受理。只解除同一笔失败报案的冷却，
 * 不回放旧证词，也不影响已发出派警请求或曾有案号的记录。 */
void mod_npc_crime_unconfirmed(PeoEntityRef ref, uint32_t slot, uint32_t reported_ms) {
    for (int i = 0; i < CRIME_COOLDOWNS; ++i) {
        CrimeCooldown *c = &g_report_cooldowns[i];
        if (c->awaiting_case && c->slot == slot && peo_ref_equal(c->ref, ref) && c->reported_ms == reported_ms) {
            peo_logf("[NpcCrimeReport] stage=unconfirmed_release slot=0x%X reported=%u", slot, reported_ms);
            *c = (CrimeCooldown){0};
            break;
        }
    }
}

/* 提交、观察到案号和警员到场是不同阶段。这里仅记录回执，不重报。 */
static void observe_report_results(const PeoFrameCtx *ctx) {
    for (int i = 0; i < CRIME_COOLDOWNS; ++i) {
        CrimeCooldown *c = &g_report_cooldowns[i];
        if (!c->awaiting_case) continue;
        uint32_t age = ctx->now_ms - c->reported_ms;
        /* 归属和超时统一由 LAW 判定。其他案件的迟到案号不能确认这次证词。 */
        if (!peo_law_report_pending(c->ref) || age >= 30000U) {
            c->awaiting_case = 0;
            continue;
        }
        for (int k = 0; k < ctx->ped_count; ++k) {
            const PeoPedSnap *p = &ctx->peds[k];
            if (p->slot != c->slot || !peo_ref_equal(p->ref, c->ref)) continue;
            if (peo_law_case_owned(p->ref, p->incident_id)) {
                c->awaiting_case = 0;
                peo_logf("[NpcCrimeReport] stage=case_observed slot=0x%X id=0x%X stars=%u age=%u",
                         p->slot, p->incident_id, (unsigned)p->wanted_level, age);
            }
            break;
        }
    }
}

static int report_capacity(void) {
    int limit = peo_ctrl()->cfg.crime_max_tracked;
    return limit < 1 ? 1 : limit > CRIME_TRACK_MAX ? CRIME_TRACK_MAX : limit;
}

static WitnessReport *report_slot(const PeoPedSnap *p) {
    WitnessReport *available = NULL;
    int limit = report_capacity();
    for (int j = 0; j < limit; ++j) {
        if (peo_ref_equal(g_reports[j].ref, p->ref) && g_reports[j].slot == p->slot) return &g_reports[j];
        if (!available && !peo_ref_valid(g_reports[j].ref)) available = &g_reports[j];
    }
    return available;
}

/* 只作为事发时的直接证人。已有案件仍由 LAW 按原玩家目击规则持续更新。 */
int mod_npc_crime_duty_witness(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                                const PeoPedSnap *p, float radius) {
    if (!ctx || !ctx->player_on_duty || !ctx->player_valid || ctx->player_wanted_level ||
        ctx->mission_suspended || !cfg || !cfg->ai_enabled || !cfg->ai_fix_cop_direct_witness ||
        !p || !(radius > 0.f && peo_dist_sq(ctx->player_pos, p->pos) <= radius * radius) ||
        !ctx->player_ptr || !peo_ref_valid(ctx->player_ref) || p->ptr == ctx->player_ptr ||
        peo_ref_equal(p->ref, ctx->player_ref) || peo_ref_equal(p->ref, ctx->partner_ref)) return 0;
    return peo_resolve_entity_ref(&ctx->player_ref) == ctx->player_ptr &&
           !peo_ent_is_dead(ctx->player_ref) && peo_law_same_target(p->ref, p->ptr, p->slot) &&
           !peo_ent_is_dead(p->ref) && peo_ent_on_screen(p->ref) &&
           peo_ent_has_los(ctx->player_ref, p->ref);
}

static uint8_t traffic_witness(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                               const PeoPedSnap *p, const PeoPedSnap *victim) {
    if (cfg->ai_enabled && cfg->ai_fix_cop_direct_witness &&
        peo_law_cop_nearby(ctx, p, cfg->ai_melee_witness_radius)) return TRAFFIC_OFFICER;
    if (!mod_npc_crime_duty_witness(ctx, cfg, p, cfg->ai_melee_witness_radius))
        return TRAFFIC_CIVILIAN;
    /* 肇逃还需要看见撞击对象，不能只看见一辆驶离的车。 */
    if (victim && (!peo_law_same_target(victim->ref, victim->ptr, victim->slot) ||
        !peo_ent_on_screen(victim->ref) || !peo_ent_has_los(ctx->player_ref, victim->ref)))
        return TRAFFIC_CIVILIAN;
    return TRAFFIC_DUTY_PLAYER;
}

/* 警员亲身遇撞时不强求还在面向司机或站立。空警车不能自行报案，
 * 须有同一位警员在现场看到车和司机，或由在勤玩家亲见。 */
static enum TrafficWitness police_impact_seen(const PeoFrameCtx *ctx, const PeoConfig *cfg, const CrimeImpact *hit) {
    if (!cfg->ai_enabled || !cfg->ai_fix_cop_direct_witness) return TRAFFIC_CIVILIAN;
    int patrol = peo_ref_valid(hit->patrol);
    const PeoPedSnap *v = hit->victim;
    /* 执勤玩家本人步行被撞，或玩家正在驾驶的警车被撞，直接认定执勤警员亲见 */
    if (ctx->player_on_duty && !ctx->mission_suspended && !ctx->player_wanted_level) {
        if (v && (v->is_player || peo_ref_equal(v->ref, ctx->player_ref)))
            return TRAFFIC_DUTY_PLAYER;
        if (patrol && peo_ped_is_in_any_vehicle(ctx->player_ref) &&
            peo_ref_equal(peo_ped_get_vehicle(ctx->player_ref), hit->patrol))
            return TRAFFIC_DUTY_PLAYER;
    }
    if (v && v->is_cop && !v->is_dead && !v->is_player && !v->is_partner &&
        peo_law_same_target(v->ref, v->ptr, v->slot) && !peo_ent_is_dead(v->ref) &&
        !peo_ped_is_fatally_injured(v->ref) && (!patrol ||
        (peo_ped_is_in_any_vehicle(v->ref) && peo_ref_equal(peo_ped_get_vehicle(v->ref), hit->patrol))))
        return TRAFFIC_OFFICER;
    if (!patrol) return traffic_witness(ctx, cfg, hit->driver, v);
    float radius = cfg->ai_melee_witness_radius;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *cop = &ctx->peds[i];
        if (!cop->is_cop || !(peo_dist_sq(cop->pos, hit->driver->pos) <= radius * radius) ||
            !crime_evidence_officer(ctx, cop) || !peo_law_cop_facing(cop, hit->driver->pos)) continue;
        if (crime_evidence_cop_los(ctx, cop, hit->driver) && peo_ent_has_los(cop->ref, hit->patrol)) return TRAFFIC_OFFICER;
    }
    return mod_npc_crime_duty_witness(ctx, cfg, hit->driver, radius) &&
           peo_ent_on_screen(hit->patrol) && peo_ent_has_los(ctx->player_ref, hit->patrol) ? TRAFFIC_DUTY_PLAYER : TRAFFIC_CIVILIAN;
}

/* 撞警员或撞警车有直接证据时当场受理。普通交通事故仍需原司机驾原车驶离。 */
static void traffic_impact(const PeoFrameCtx *ctx, const CrimeImpact *hit) {
    const PeoConfig *cfg = &peo_ctrl()->cfg;
    const PeoPedSnap *driver = hit->driver, *victim = hit->victim;
    mod_callouts_impact(ctx,driver->ref,hit->vehicle);
    int patrol = peo_ref_valid(hit->patrol);
    int police = patrol || (victim && (victim->is_cop || (ctx->player_on_duty && victim->is_player)));
    if (police) {
        int direct = police_impact_seen(ctx, cfg, hit);
        PeoEntityRef current;
        if (!crime_traffic_driver(driver, &current) || !peo_ref_equal(current, hit->vehicle)) return;
        peo_logf("[NpcCrimeReport] stage=police_impact target=%s slot=0x%X direct=%d id=0x%X",
                 patrol ? "cruiser" : "officer", driver->slot, direct, driver->incident_id);
        if (direct) {
            peo_law_note_sighting(driver);
            peo_law_note_offence(driver);
            /* 警员直报有独立队列。民间证词已满时也能保留撞击点，原案只升星。 */
            if (driver->wanted_level || peo_law_has_incident(driver->incident_id) ||
                peo_law_report_pending(driver->ref))
                peo_law_escalate_impact(ctx, driver);
            else
                crime_reports_offer(ctx, cfg, driver, (CrimeReport){
                    .source = direct == TRAFFIC_DUTY_PLAYER ? CR_DUTY : CR_OFFICER,
                    .crime = PEO_CRIME_HIT_AND_RUN_COP, .scene = driver->pos, .stars = 3,
                    .victim = victim ? victim->ref : hit->patrol,
                    .seen_ms = ctx->now_ms
                }, NULL);
            return;
        }
        if (patrol) return;
    }
    if (!victim) return;
    if (recently_reported(driver, ctx->now_ms) || peo_law_report_pending(driver->ref) ||
        driver->wanted_level || peo_law_has_incident(driver->incident_id)) return;
    WitnessReport *r = report_slot(driver);
    if (!r || r->waiting) return;
    WitnessReport incident = {
        .ref = driver->ref, .slot = driver->slot, .vehicle = hit->vehicle, .victim = victim->ref, .scene = driver->pos,
        .wait_since = ctx->now_ms, .cop_witness = traffic_witness(ctx, cfg, driver, victim),
        .crime = police ? PEO_CRIME_HIT_AND_RUN_COP : PEO_CRIME_HIT_AND_RUN,
        .stars = police ? 3 : 2
    };
    if (!incident.cop_witness && (!civilian_calls_enabled(ctx, cfg) ||
        !collect_witnesses(ctx, driver, &incident, cfg->crime_witness_radius, NULL))) return;
    incident.waiting = 1;
    *r = incident;
}

static int report_enabled(const PeoConfig *cfg, const WitnessReport *r) {
    if (r->crime == PEO_CRIME_DANGEROUS_DRIVING) return cfg->callout_mask & (1U << CO_VEHICLE);
    if (peo_ref_valid(r->vehicle)) return cfg->crime_report_hit_and_run;
    if (r->crime == PEO_CRIME_CARJACK) return cfg->crime_report_carjack;
    if (r->crime == PEO_CRIME_DISCHARGE_GUN) return cfg->crime_report_shooting;
    if (r->armed_combat) return cfg->crime_report_armed;
    return cfg->crime_report_melee;
}

static int begin_testimony(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                           WitnessReport *event, float radius, int civilians) {
    witness_stage(PEO_STAGE_WITNESS_PICK, p->slot, 0);
    event->scene = p->pos;
    event->slot = p->slot;
    event->actor = p->ptr;
    if (!event->cop_witness && (!civilians || !collect_witnesses(ctx, p, event, radius, NULL)))
        return 0;
    event->waiting = 1;
    event->wait_since = event->recheck_ms = ctx->now_ms;
    return 1;
}

/* 首次换证人不延后，避免刚开火就失去唯一证人时漏掉下一枪。连续复查仍限频。 */
static int shot_recheck_due(const WitnessReport *r, uint32_t now) {
    return now != r->wait_since &&
           (r->recheck_ms == r->wait_since || now - r->recheck_ms >= CRIME_RECHECK_MS);
}

/* 后到的路人只能目击新枪击或仍在发生的袭击，不能继承旧计时或玩家的旧伤。 */
static int recheck_attack(const PeoFrameCtx *ctx, const PeoPedSnap *p, WitnessReport *r,
                          const CrimeEvidence *attack, float radius) {
    if (r->crime == PEO_CRIME_DISCHARGE_GUN) {
        if (!shot_recheck_due(r, ctx->now_ms) ||
            (!(attack && attack->shooting) && !crime_evidence_shooting(ctx, p))) return 0;
    } else {
        if (!r->player_assault || ctx->now_ms - r->recheck_ms < CRIME_RECHECK_MS) return 0;
        PeoEntityRef victim;
        if (attack && !attack->shooting) victim = attack->victim;
        else if (!crime_evidence_melee(ctx, p, &victim)) return 0;
        if (!peo_ref_equal(victim, ctx->player_ref) || !peo_ref_equal(victim, r->victim)) return 0;
        float range = peo_ctrl()->cfg.crime_melee_range;
        if (!(peo_dist_sq(p->pos, ctx->player_pos) <= range * range) || crime_evidence_defense(ctx, p)) return 0;
    }
    r->recheck_ms = ctx->now_ms;
    WitnessReport fresh = {.ref = p->ref, .slot = p->slot, .actor = p->ptr, .scene = p->pos, .crime = r->crime,
                           .stars = r->stars, .victim = r->victim, .player_assault = r->player_assault,
                           .waiting = 1, .wait_since = ctx->now_ms, .recheck_ms = ctx->now_ms};
    if (!collect_witnesses(ctx, p, &fresh, radius, r)) return 0;
    *r = fresh;
    return 1;
}

void mod_npc_crime_note_attack(const PeoFrameCtx *ctx, const PeoPedSnap *p,
                               int shooting, PeoEntityRef victim) {
    const PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !p || !ctrl || !ctrl->cfg.crime_enabled || !civilian_calls_enabled(ctx, &ctrl->cfg) ||
        !(shooting ? ctrl->cfg.crime_report_shooting : ctrl->cfg.crime_report_melee) ||
        !peo_law_eligible(p) || p->wanted_level ||
        peo_law_has_incident(p->incident_id) || peo_law_report_pending(p->ref) ||
        !crime_evidence_note(ctx, p, shooting, victim)) return;
    /* 两次扫描之间也会发生单发开枪。立即撤下这名证人的未交证词，
     * 保留同一案件其他证人的独立计时，不触碰已提交的案件。 */
    if (shooting) {
        for (int i = 0; i < CRIME_TRACK_MAX; ++i) {
            WitnessReport *r = &g_reports[i];
            if (!r->waiting || r->already_filed || r->cop_witness) continue;
            int index = witness_index(r, p);
            if (index >= 0) r->witness[index] = (CrimeWitness){0};
        }
    }
}

static void notify_report(const PeoFrameCtx *ctx, const PeoConfig *cfg, const WitnessReport *r) {
    if (!cfg->crime_notify || (g_notice_sent && ctx->now_ms - g_notice_ms < cfg->crime_notify_cd_ms)) return;
    int zh = peo_language_chinese();
    const char *message = zh ? "他人犯罪行为已上报" : "NPC Crime Reported";
    if (cfg->crime_notify_detail) {
        if (peo_ref_valid(r->vehicle)) message = zh ? "已报案 · 肇事逃逸" : "NPC hit-and-run reported";
        else if (r->crime == PEO_CRIME_DANGEROUS_DRIVING) message = zh ? "已报案 · 危险驾驶" : "Dangerous driving reported";
        else if (r->crime == PEO_CRIME_CARJACK) message = zh ? "已报案 · 抢劫车辆" : "NPC carjacking reported";
        else if (r->crime == PEO_CRIME_DISCHARGE_GUN) message = zh ? "已报案 · 开枪" : "NPC gunfire reported";
        else if (r->armed_combat) message = zh ? "已报案 · 持枪交战" : "NPC shootout reported";
        else if (r->crime == PEO_CRIME_ASSAULT_ARMED) message = zh ? "已报案 · 持械袭击" : "NPC armed assault reported";
        else message = zh ? "已报案 · 斗殴" : "NPC fight reported";
    }
    /* 订单等已有字幕优先。过期的警情不排队补播。 */
    if (peo_hud_try_notice(message)) {
        g_notice_sent = 1;
        g_notice_ms = ctx->now_ms;
    }
}

static int armed_fight(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    return peo_ped_is_in_combat(p->ref) && peo_ped_is_armed(p->ref, 4) &&
           !crime_evidence_shooting(ctx, p) && !peo_ped_is_fleeing(p->ref);
}

#include "crime_driving.h"

static int shot_upgrade(const WitnessReport *r, const PeoConfig *cfg) {
    return !r->waiting || r->stars < cfg->crime_stars_shooting ||
           (r->crime == PEO_CRIME_ASSAULT_ARMED && r->stars == cfg->crime_stars_shooting);
}

/* 扫描间单发射击也须当帧取证。已有人安全等候时，连发不重复处理整组证人。 */
static int check_between_scans(const WitnessReport *r, const PeoConfig *cfg,
                               const CrimeEvidence *attack, const PeoFrameCtx *ctx) {
    if (!r || r->already_filed) return 0;
    if (!r->waiting) return 1;
    if (!attack->shooting) return 0;
    if (shot_upgrade(r, cfg)) return 1;
    if (r->crime != PEO_CRIME_DISCHARGE_GUN) return 0;
    if (ctx->now_ms - r->wait_since > CRIME_WITNESS_LIMIT_MS) return 1;
    if (!shot_recheck_due(r, ctx->now_ms)) return 0;
    /* 新一枪可能与原证人死亡、离场或换人同帧。仅用本帧的名单核实
     * 上次安全的证人是否还在，避免等下次常规扫描时已经错过这枪。 */
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *w = &ctx->peds[i];
        int at = witness_index(r, w);
        if (at >= 0 && r->witness[at].safe && r->witness[at].actor == w->ptr &&
            witness_candidate(ctx, w) &&
            peo_dist_sq(w->pos, r->scene) <= cfg->crime_gun_witness_radius * cfg->crime_gun_witness_radius)
            return 0;
    }
    return 1;
}

static void observe_crime(const PeoFrameCtx *ctx, const PeoConfig *cfg, const PeoPedSnap *p,
                          const CrimeEvidence *attack, int civilians) {
    WitnessReport *r = report_slot(p);
    if (!r) return;
    if ((r->missing && ctx->now_ms - r->missing_since > CRIME_SCAN_GRACE_MS) ||
        (r->actor && p->ptr != r->actor))
        *r = (WitnessReport){0};
    r->missing = 0;
    /* 帧快照之后警方可能已执行现场任务。普通路人也必须在查询开枪、
     * 抢车和近战状态前核对身份，不能仅保护已登记的当事人。 */
    witness_stage(PEO_STAGE_WITNESS_CHECK, p->slot, 0);
    int participating = attack || r->waiting || r->already_filed || peo_is_gang_member_slot(p->slot);
    if (!(participating ? crime_actor_current(p) : peo_ped_snapshot_current(p))) {
        if (r->slot == p->slot && peo_ref_equal(r->ref, p->ref)) *r = (WitnessReport){0};
        return;
    }
    peo_ctrl()->tel.script_stage = PEO_STAGE_WITNESS_SCAN;
    if (r->already_filed) {
        /* 已立案的同一次持续攻击不再重复报案。 */
        PeoEntityRef target;
        r->seen = (uint8_t)((r->crime == PEO_CRIME_DISCHARGE_GUN && crime_evidence_shooting(ctx, p)) ||
                  (r->crime == PEO_CRIME_CARJACK && crime_evidence_jacking(ctx, p)) ||
                  (r->armed_combat && armed_fight(ctx, p)) ||
                  (!peo_ref_valid(r->vehicle) && peo_ref_valid(r->victim) &&
                   crime_evidence_melee(ctx, p, &target) && peo_ref_equal(target, r->victim)));
        if (r->seen) return;
        *r = (WitnessReport){0};
    }
    /* 先淘汰过期证词，不能因此丢掉恰好在该帧发生的新枪击。 */
    if (r->waiting && r->crime == PEO_CRIME_DISCHARGE_GUN &&
        ctx->now_ms - r->wait_since > CRIME_WITNESS_LIMIT_MS) {
        peo_logf("[NpcCrimeReport] source=witness stage=expired slot=0x%X", p->slot);
        *r = (WitnessReport){0};
    }
    if (civilians && cfg->crime_report_shooting &&
        shot_upgrade(r, cfg) &&
        ((attack && attack->shooting) || crime_evidence_shooting(ctx, p))) {
        /* 等待轻案或同星持械案时又开枪，另取枪击证词。无人看见则保留原证词和计时。 */
        WitnessReport shot = {.ref = p->ref, .crime = PEO_CRIME_DISCHARGE_GUN,
                              .stars = cfg->crime_stars_shooting};
        if (!recently_reported(p, ctx->now_ms) && peo_ped_is_human(p->ref) &&
            begin_testimony(ctx, p, &shot, cfg->crime_gun_witness_radius, civilians)) *r = shot;
        if (!r->waiting) return;
    } else if (!r->waiting) {
        int jack = cfg->crime_report_carjack && !p->in_vehicle && crime_evidence_jacking(ctx, p);
        int armed_combat = !jack && civilians && cfg->crime_report_armed && armed_fight(ctx, p);
        PeoEntityRef victim = {0};
        if (!jack && !armed_combat) {
            if (!civilians || !cfg->crime_report_melee) return;
            if (attack && !attack->shooting) {
                victim = attack->victim;
                if (!peo_ent_exists(victim)) return;
                PeoVec3 at = peo_ref_equal(victim, ctx->player_ref) ? ctx->player_pos : peo_ent_coords(victim);
                if (peo_dist_sq(p->pos, at) > cfg->crime_melee_range * cfg->crime_melee_range) return;
            }
            else if (!crime_evidence_melee(ctx, p, &victim)) return;
        }
        if (recently_reported(p, ctx->now_ms) || !peo_ped_is_human(p->ref) ||
            (!jack && crime_evidence_defense(ctx, p))) return;
        if (!peo_ref_valid(r->ref) || !peo_ref_equal(r->victim, victim))
            *r = (WitnessReport){.ref = p->ref, .slot = p->slot, .victim = victim, .melee_since = ctx->now_ms};
        if (!jack && !armed_combat && ctx->now_ms - r->melee_since < cfg->crime_melee_confirm_ms &&
            !peo_ent_damaged_by(victim, p->ref)) {
            r->seen = 1;
            return;
        }
        int gun = armed_combat || (!jack && peo_ped_is_armed(p->ref, 4));
        int armed = !jack && !gun && peo_ped_is_armed(p->ref, 1);
        r->armed_combat = (uint8_t)armed_combat;
        r->player_assault = (uint8_t)(!jack && !armed_combat && peo_ref_equal(victim, ctx->player_ref));
        r->crime = jack ? PEO_CRIME_CARJACK :
                   (armed || gun) ? PEO_CRIME_ASSAULT_ARMED : PEO_CRIME_ASSAULT_MELEE;
        r->stars = gun ? cfg->crime_stars_shooting : jack ? cfg->crime_stars_carjack :
                   armed ? 2 : cfg->crime_stars_melee;
        r->cop_witness = jack ? traffic_witness(ctx, cfg, p, NULL) : TRAFFIC_CIVILIAN;
        if (ctx->player_on_duty && r->player_assault && !ctx->player_wanted_level &&
            cfg->ai_enabled && cfg->ai_fix_cop_direct_witness) {
            r->cop_witness = TRAFFIC_DUTY_PLAYER;
            r->crime = (armed || gun) ? PEO_CRIME_COP_DEADLY : PEO_CRIME_COP_ASSAULT;
            r->stars = gun ? 3 : 2;
        }
        float radius = armed_combat ? cfg->crime_gun_witness_radius : cfg->crime_witness_radius;
        if (!begin_testimony(ctx, p, r, radius, civilians)) return;
    }
    if (!report_enabled(cfg, r)) return;
    if (r->cop_witness == TRAFFIC_DUTY_PLAYER &&
        (!cfg->ai_enabled || !cfg->ai_fix_cop_direct_witness)) return;
    uint32_t age = ctx->now_ms - r->wait_since;
    enum WitnessProgress progress = WITNESS_READY;
    const PeoPedSnap *ready = NULL;
    if (!r->cop_witness) {
        if (!civilians) return;
        if (age > CRIME_WITNESS_LIMIT_MS) {
            peo_logf("[NpcCrimeReport] source=witness stage=expired slot=0x%X", p->slot);
            return;
        }
        witness_stage(PEO_STAGE_WITNESS_CASE, p->slot, 0);
        if (!peo_ped_snapshot_current(p)) return;
        int32_t incident = peo_law_get_wanted_incident(p->ref);
        if (incident >= 0) {
            r->already_filed = r->seen = 1;
            peo_logf("[NpcCrimeReport] stage=existing_case slot=0x%X id=0x%X", p->slot, (unsigned)incident);
            return;
        }
        float radius = r->crime == PEO_CRIME_DISCHARGE_GUN || r->armed_combat ?
                       cfg->crime_gun_witness_radius : cfg->crime_witness_radius;
        progress = update_witnesses(ctx, p, r, radius, &ready);
        witness_stage(PEO_STAGE_WITNESS_SAFE, p->slot, 0);
        if ((progress == WITNESS_BUSY || progress == NO_WITNESS) &&
            recheck_attack(ctx, p, r, attack, radius)) {
            age = 0;
            progress = update_witnesses(ctx, p, r, radius, &ready);
        }
        if (progress == INVALID_ACTOR) { *r = (WitnessReport){0}; return; }
        if (progress == NO_WITNESS) {
            peo_logf("[NpcCrimeReport] source=witness stage=lost slot=0x%X", p->slot);
            return;
        }
    }
    /* 6 秒只限制逃离现场的判定。确认后，受惊的原证人可以在安全时继续报案。 */
    if (peo_ref_valid(r->vehicle) && !r->departed) {
        PeoEntityRef current;
        if (age > CRIME_DEPART_MS || !crime_traffic_driver(p, &current) ||
            !peo_ref_equal(current, r->vehicle)) return;
        if (!(peo_dist_sq(r->scene, p->pos) >= CRIME_DEPART_DISTANCE * CRIME_DEPART_DISTANCE)) {
            r->seen = 1;
            return;
        }
        r->departed = 1;
    }
    if (progress != WITNESS_READY) { r->seen = 1; return; }
    witness_stage(PEO_STAGE_WITNESS_CASE, p->slot, ready ? ready->slot : 0);
    if (!r->cop_witness && age < CRIME_WITNESS_LIMIT_MS - 1000U &&
        defer_to_cop(ctx, p, r, cfg->crime_skip_cop_radius)) {
        r->seen = 1;
        return;
    }
    witness_stage(PEO_STAGE_REPORT, p->slot, ready ? ready->slot : 0);
    /* 报案只用事发时的证词坐标。等待中的路人仍由原证词负责安全复核。 */
    CrimeDecision decision = crime_reports_offer(ctx, cfg, p, (CrimeReport){
        .source = r->cop_witness == TRAFFIC_DUTY_PLAYER ? CR_DUTY :
                  r->cop_witness ? CR_OFFICER : CR_CIVILIAN,
        .scene = r->scene, .crime = r->crime, .stars = r->stars,
        .seen_ms = r->wait_since, .testimony = 1, .victim = r->victim,
        .observed_driving = r->crime == PEO_CRIME_DANGEROUS_DRIVING
    }, ready);
    if (decision.deferred) { r->seen = 1; return; }
    PeoLawResult result = decision.result;
    if (result == PEO_LAW_REJECTED) {
        peo_logf("[NpcCrimeReport] stage=rejected slot=0x%X crime=0x%X", p->slot, r->crime);
        return;
    }
    remember_report(p, ctx->now_ms);
    ++g_reports_total;
    peo_logf("[NpcCrimeReport] source=%s stage=submitted slot=0x%X witness=0x%X crime=0x%X stars=%u dispatch=%s",
             r->cop_witness == TRAFFIC_DUTY_PLAYER ? "duty_player" : r->cop_witness ? "police" : "witness",
             p->slot, ready ? ready->slot : 0U, r->crime,
             (unsigned)r->stars, result == PEO_LAW_DISPATCH_REQUESTED ? "requested" :
             result == PEO_LAW_DISPATCH_QUEUED ? "queued" :
             result == PEO_LAW_NATIVE_HANDOFF ? "native" : "unconfirmed");
    peo_set_status("NpcCrimeReport: NPC 报案已提交 (%u星)", (unsigned)r->stars);
    notify_report(ctx, cfg, r);
}

/* 保留已目击且仍在等待的枪击事件。仍在扫描内但失去资格或槽位复用时立即撤销。 */
static int keep_absent_shooter(const PeoFrameCtx *ctx, WitnessReport *r) {
    if (!r->waiting || r->already_filed || r->crime != PEO_CRIME_DISCHARGE_GUN ||
        ctx->now_ms - r->wait_since > CRIME_WITNESS_LIMIT_MS || peo_law_report_pending(r->ref)) return 0;
    for (int i = 0; i < ctx->ped_count; ++i)
        if (ctx->peds[i].slot == r->slot || peo_ref_equal(ctx->peds[i].ref, r->ref)) return 0;
    if (!r->missing) r->missing_since = ctx->now_ms;
    r->missing = 1;
    for (size_t i = 0; i < sizeof(r->witness) / sizeof(r->witness[0]); ++i) r->witness[i].safe = 0;
    return ctx->now_ms - r->missing_since <= CRIME_SCAN_GRACE_MS;
}

void mod_npc_crime_tick(const PeoFrameCtx *ctx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctx || !ctx->player_valid || ctx->ped_count < 0 || ctx->ped_count > PEO_MAX_SCANNED_PEDS) {
        mod_npc_crime_shutdown(ctx);
        return;
    }
    if (ctx->duty_handoff && peo_ref_valid(g_crime_player)) g_crime_player = ctx->player_ref;
    if (!peo_ref_equal(ctx->player_ref, g_crime_player)) {
        if (peo_ref_valid(g_crime_player)) mod_npc_crime_shutdown(ctx);
        g_crime_player = ctx->player_ref;
    }
    if (!ctrl || !ctrl->cfg.crime_enabled || ctx->mission_suspended) {
        pause_reports(ctx);
        return;
    }
    const PeoConfig *cfg = &ctrl->cfg;
    uint32_t interval = cfg->crime_tick_ms ? cfg->crime_tick_ms : 100U;
    int scan = !g_crime_scanned || ctx->now_ms - g_crime_tick_ms >= interval;
    ctrl->tel.script_stage = PEO_STAGE_CONTACTS;
    update_sightings(ctx, ctrl, scan);
    if (!scan && !crime_evidence_pending()) return;
    if (scan) {
        g_crime_tick_ms = ctx->now_ms;
        g_crime_scanned = 1;
        observe_report_results(ctx);
        for (int j = 0; j < CRIME_TRACK_MAX; ++j) g_reports[j].seen = 0;
        if (cfg->crime_report_hit_and_run && peo_law_auto_allowed(ctx, 0)) {
            ctrl->tel.script_stage = PEO_STAGE_TRAFFIC;
            CrimeImpact impacts[CRIME_TRAFFIC_MAX_IMPACTS];
            unsigned count = crime_traffic_scan(ctx, cfg->ai_enabled && cfg->ai_fix_cop_direct_witness, impacts);
            for (unsigned i = 0; i < count; ++i) {
                traffic_impact(ctx, &impacts[i]);
                ctrl->tel.script_stage = PEO_STAGE_TRAFFIC;
            }
        } else crime_traffic_reset();
    }
    /* 玩家案号只取一次，单案模式仍须识别这一帧前一个嫌犯刚提交的警情。 */
    witness_stage(PEO_STAGE_WITNESS, 0, 0);
    int civilians = civilian_calls_enabled(ctx, cfg);
    for (int i = 0; i < ctx->ped_count && peo_law_auto_allowed(ctx, 0); ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        const CrimeEvidence *attack = crime_evidence_peek(ctx, p);
        if (!scan && !attack) continue;
        if (p->wanted_level || peo_law_has_incident(p->incident_id) || !peo_law_eligible(p) ||
            peo_law_report_pending(p->ref)) continue;
        if (attack) {
            const WitnessReport *prior=report_slot(p);
            if (!prior) {
                if (civilians && cfg->debug_log && !crime_reports_offence_pending(p) &&
                    (!g_capacity_logged || ctx->now_ms-g_capacity_ms>=1000U)) {
                    g_capacity_logged=1;
                    g_capacity_ms=ctx->now_ms;
                    peo_logf("[NpcCrimeReport] stage=capacity slot=0x%X limit=%d shot=%u t=%u",
                             p->slot, report_capacity(), (unsigned)attack->shooting, ctx->now_ms);
                }
                continue;
            }
            if (!scan && !check_between_scans(prior, cfg, attack, ctx)) continue;
        }
        if (crime_reports_offence_pending(p)) {
            /* 警员直报仍在准备时，保留原证词的复核。受理前由 offer 保证不会重复提交。 */
            WitnessReport *cur = report_slot(p);
            if (!cur || !cur->waiting || cur->already_filed) continue;
        }
        int can_call = civilians && (!cfg->crime_one_circle || peo_law_auto_allowed(ctx, 1));
        if (scan && p->in_vehicle && !attack && (cfg->callout_mask & (1U << CO_VEHICLE)) &&
            observe_driving(ctx, cfg, p, can_call)) continue;
        observe_crime(ctx, cfg, p, attack, can_call);
        witness_stage(PEO_STAGE_WITNESS, 0, 0);
    }
    crime_evidence_consume();
    ctrl->tel.script_stage = PEO_STAGE_CRIME;
    if (!scan) return;
    int allowed = peo_law_auto_allowed(ctx, 0);
    int hold = allowed && civilians && cfg->crime_report_shooting &&
               (!cfg->crime_one_circle || peo_law_auto_allowed(ctx, 1));
    for (int j = 0; j < CRIME_TRACK_MAX; ++j) {
        if (!allowed || (!g_reports[j].seen && !(hold && keep_absent_shooter(ctx, &g_reports[j]))))
            peo_memset(&g_reports[j], 0, sizeof(g_reports[j]));
    }
}
