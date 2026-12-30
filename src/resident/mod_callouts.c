/* Autonomous world events. The only operations the duty board can request
 * are watching an existing event, leaving it, and acknowledging disposition. */
#include "mod_callouts.h"
#include "callout_scene.h"
#include "duty_evidence.h"
#include "duty_field.h"
#include "mod_duty.h"
#include "law_events.h"
#include "crime_generator.h"

static const PeoCalloutInfo none;
static LocalEvent *lookup(uint32_t serial) {
    if (serial) for (unsigned i=0; i<PEO_SCENE_CAP; ++i)
        if (local_events[i].info.serial == serial) return &local_events[i];
    return NULL;
}

const PeoCalloutInfo *mod_callouts_find(uint32_t serial) {
    LocalEvent *e = lookup(serial);
    return e ? &e->info : &none;
}

const PeoCalloutInfo *mod_callouts_actor(PeoEntityRef ref, uint32_t slot) {
    if (slot && peo_ref_valid(ref)) for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        const PeoCalloutInfo *c=&local_events[i].info;
        if (c->slot==slot && !c->resolved && peo_ref_equal(ref,c->target)) return c;
    }
    return &none;
}

int mod_callouts_member(PeoEntityRef ref) { return callout_scene_has_actor(ref); }

void mod_callouts_impact(const PeoFrameCtx *ctx, PeoEntityRef driver, PeoEntityRef vehicle) {
    callout_scene_impact(ctx,driver,vehicle);
}

uint32_t mod_callouts_group(PeoEntityRef ref) {
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        const PeoCalloutInfo *c=&local_events[i].info;
        if (!c->site || c->resolved || peo_callouts[c->id].family!=CO_SHOOTOUT) continue;
        callout_scene_select(i);
        if (callout_scene_member(ref)) return c->serial;
    }
    return 0;
}

int mod_callouts_observation(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    return callout_scene_observation(ctx,ref);
}

/* The caller has independently verified an officer's view of the driver
 * and car. A negative plate check is never a crime. */
uint32_t mod_callouts_plate_crime(const PeoFrameCtx *ctx, const PeoPedSnap *p, int *stars) {
    if (stars) *stars=0;
    if (!ctx || ctx->mission_suspended || !p || !p->in_vehicle || p->wanted_level) return 0;
    const PeoCalloutInfo *c=mod_callouts_actor(p->ref,p->slot);
    DutyFinding check;
    if (c->stage!=2 || c->id!=CO_STOLEN || !peo_ref_valid(c->vehicle) ||
        !duty_evidence_subject(p) || !peo_law_same_target(p->ref,p->ptr,p->slot) ||
        !peo_ref_equal(peo_ped_get_vehicle(p->ref),c->vehicle) ||
        !peo_ref_equal(peo_veh_ped_in_seat(c->vehicle,-1),p->ref) ||
        !duty_evidence_driver(p->ref,c->vehicle) ||
        !duty_evidence_check(p->ref,DE_PLATE,0,&check) || !(check.facts & DE_STOLEN)) return 0;
    if (stars) *stars=1;
    return PEO_CRIME_THEFT_VEHICLE;
}

int mod_callouts_opponent(PeoEntityRef ref) {
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        const PeoCalloutInfo *c=&local_events[i].info;
        if (!c->accepted || !c->site || c->resolved || peo_callouts[c->id].family!=CO_SHOOTOUT) continue;
        callout_scene_select(i);
        if (callout_scene_suspect(ref)) return 1;
    }
    return 0;
}

const PeoCalloutInfo *mod_callouts_candidate(const PeoFrameCtx *ctx, int tactical) {
    const PeoCalloutInfo *best=&none;
    float score=-1e9f;
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        const PeoCalloutInfo *c=&local_events[i].info;
        if (!c->site || !c->noticed || c->accepted || c->declined || c->resolved) continue;
        int risk=peo_callouts[c->id].risk;
        if (tactical && !risk) continue;
        float rank=risk*1000000.f-peo_dist_sq(c->point,ctx->player_pos);
        if (rank>score) { best=c; score=rank; }
    }
    return best;
}

int mod_callouts_reply(const PeoFrameCtx *ctx, uint32_t serial, int accept) {
    LocalEvent *e=lookup(serial);
    if (!e || !ctx || !ctx->player_on_duty || !peo_ref_equal(ctx->player_ref,generator.player) ||
        e->info.stage<2 || e->info.resolved) return 0;
    /* LAW can bind a case between scene observations. Validate the same
     * subject now before changing the player's current assignment. */
    if (!e->info.noticed && !e->info.site) {
        for (int i=0; i<ctx->ped_count; ++i) {
            const PeoPedSnap *p=ctx->peds+i;
            PeoDutyCase law;
            if (p->slot!=e->info.slot || !peo_ref_equal(p->ref,e->info.target) ||
                !peo_law_same_target(p->ref,p->ptr,p->slot) ||
                !peo_law_duty_case(p,&law) || !peo_law_has_incident(law.incident)) continue;
            e->info.noticed=1;
            e->info.stage=3;
            e->info.last_seen=law.last_seen;
            e->info.seen_ms=law.last_sight_ms;
            break;
        }
    }
    if (!e->info.noticed) return 0;
    e->info.accepted=!!accept;
    e->info.declined=!accept;
    e->info.attended=0;
    peo_logf("[World] participation no=%u active=%d",serial,!!accept);
    return 1;
}

void mod_callouts_detach(void) {
    /* No world mutations, cleanup or native calls on sign-off. */
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        PeoCalloutInfo *c=&local_events[i].info;
        c->accepted=c->declined=c->attended=0;
    }
}

static void retire(const PeoFrameCtx *ctx, unsigned i, const char *why) {
    LocalEvent *e=&local_events[i];
    if (ctx && e->info.id)
        peo_logf("[World] retired no=%u kind=%d stage=%d reason=%s age=%u",
                 e->info.serial,e->info.id,e->info.stage,why,ctx->now_ms-e->started);
    callout_scene_select(i);
    callout_scene_reset(ctx);
    *e=(LocalEvent){0};
}

void mod_callouts_complete(const PeoFrameCtx *ctx, uint32_t serial) {
    LocalEvent *e=lookup(serial);
    if (!e) return;
    /* A booking only resolves its own person. A crowd or an active LAW
     * pursuit is never destroyed when an officer leaves or changes focus. */
    if (!e->info.site || e->info.resolved) retire(ctx,(unsigned)(e-local_events),"disposed");
}

int mod_callouts_preset_pursuit(const PeoFrameCtx *ctx, PeoVec3 near_pos) {
    const PeoConfig *cfg = peo_ctrl() ? &peo_ctrl()->cfg : NULL;
    if (!ctx || !cfg || !ctx->player_valid || ctx->mission_suspended ||
        !cfg->ai_enabled || !cfg->crime_enabled || peo_mission_active()) return 0;
    if (!generator.timed) {
        generator.player = ctx->player_ref;
        generator.rng = ctx->now_ms ^ 0x749d58b1U;
        generator.timed = 1;
        generator.last = ctx->now_ms;
        generator.delay = 15000U;
    }
    /* 若已有活跃未结事件，立即设为已发现并标记预设，无需额外堆叠场景 */
    for (unsigned i = 0; i < PEO_SCENE_CAP; ++i) {
        PeoCalloutInfo *c = &local_events[i].info;
        if (c->serial && !c->resolved && !c->declined) {
            c->noticed = 1;
            if (!c->seen_ms) c->seen_ms = ctx->now_ms;
            return 1;
        }
    }
    int slot = free_slot();
    if (slot < 0) return 0;
    /* 若世界上已有正在进行的 LAW 通缉追捕，优先接入追车增援 */
    if (peo_law_has_open_cases()) {
        uint32_t key = callout_scene_join_key(ctx);
        if (key) {
            WorldEvent ev = new_event(CO_PURSUIT_JOIN, near_pos, ctx->now_ms);
            if (materialize(ctx, slot, &ev)) {
                local_events[slot].info.noticed = 1;
                local_events[slot].info.preset = 1;
                local_events[slot].info.seen_ms = ctx->now_ms;
                peo_logf("[World] preset_pursuit joined open case no=%u", ev.serial);
                return 1;
            }
        }
    }
    /* 轮换预设高张力追逐与实战犯罪警情，车辆稀少时自动回退枪战/持械/街头犯罪 */
    static const int pursuit_kinds[9] = {
        CO_PURSUIT, CO_ROBBERY, CO_RECKLESS, CO_FUGITIVE,
        CO_STREET_CLASH, CO_GAS_EXCHANGE, CO_WEAPON, CO_BAG_SNATCH, CO_DISTURBANCE
    };
    static uint32_t preset_seq;
    for (unsigned k = 0; k < 9U; ++k) {
        int id = pursuit_kinds[(preset_seq + k) % 9U];
        WorldEvent ev = new_event(id, near_pos, ctx->now_ms);
        if (materialize(ctx, slot, &ev)) {
            ++preset_seq;
            local_events[slot].info.noticed = 1;
            local_events[slot].info.preset = 1;
            local_events[slot].info.seen_ms = ctx->now_ms;
            peo_logf("[World] preset_pursuit started kind=%d no=%u slot=%d", id, ev.serial, slot);
            return 1;
        }
    }
    return 0;
}

void mod_callouts_reset(const PeoFrameCtx *ctx) {
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) retire(ctx,i,"world_reset");
    peo_memset(distant,0,sizeof(distant));
    uint32_t serial=ctx ? generator.serial : 0;
    peo_memset(&generator,0,sizeof(generator));
    generator.serial=serial;
}

void mod_callouts_publish(const PeoFrameCtx *ctx, PeoPhoneState *out) {
    int32_t *v=out->value;
    v[PH_CALLOUT_MASK]=peo_ctrl()->cfg.callout_mask;
    v[PH_CALLOUT_ID]=v[PH_CALLOUT_STAGE]=0;
    if (!ctx->player_on_duty) return;
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        const PeoCalloutInfo *c=&local_events[i].info;
        if (c->accepted) {
            v[PH_CALLOUT_ID]=c->id;
            v[PH_CALLOUT_STAGE]=c->stage;
            break;
        }
    }
}

/* Visibility may expose a lead to duty dispatch. It cannot create a crime,
 * set stars, or dispatch a single unit. Those writes belong to CrimeReports
 * and LAW, including when an officer observes an event with nobody on duty. */
static int sighted(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (ctx->player_on_duty && peo_dist_sq(p->pos,ctx->player_pos)<=100.f*100.f &&
        peo_ent_on_screen(p->ref) && peo_ent_has_los(ctx->player_ref,p->ref)) return 1;
    return peo_law_cop_nearby(ctx,p,35.f);
}

static void observe_group(const PeoFrameCtx *ctx, PeoCalloutInfo *c) {
    if (c->noticed) return;
    int fight=peo_callouts[c->id].family==CO_SHOOTOUT;
    for (int j=0; j<ctx->ped_count; ++j) {
        const PeoPedSnap *p=ctx->peds+j;
        if (p->is_dead || p->is_cop || p->is_player || p->is_partner ||
            !callout_scene_member(p->ref) || !peo_law_same_target(p->ref,p->ptr,p->slot)) continue;
        PeoDutyCase law;
        if (fight ? (!peo_law_duty_case(p,&law) || !peo_law_has_incident(law.incident)) : !sighted(ctx,p)) continue;
        c->noticed=1;
        c->seen_ms=ctx->now_ms;
        peo_logf("[World] observed no=%u kind=%d slot=0x%X",c->serial,c->id,p->slot);
        return;
    }
}

static void observe_actor(const PeoFrameCtx *ctx, unsigned i) {
    PeoCalloutInfo *c=&local_events[i].info;
    PeoEntityRef ref=callout_scene_target();
    if (!callout_scene_suspect(ref)) return;
    for (int j=0; j<ctx->ped_count; ++j) {
        const PeoPedSnap *p=ctx->peds+j;
        if (!peo_ref_equal(p->ref,ref) || p->is_dead || !peo_law_same_target(ref,p->ptr,p->slot)) continue;
        if (!c->slot) {
            c->slot=p->slot;
            c->target=ref;
            c->vehicle=callout_scene_vehicle(ref);
            /* Draw a single immutable profile on activation, never on acceptance. */
            duty_evidence_begin(ctx,p,c->id,c->seed);
            if (peo_ref_valid(c->vehicle)) duty_evidence_driver(ref,c->vehicle);
            peo_logf("[World] subject no=%u kind=%d slot=0x%X",c->serial,c->id,p->slot);
        } else if (c->slot!=p->slot || !peo_ref_equal(c->target,ref)) {
            retire(ctx,i,"actor_changed");
            return;
        }
        int finding=callout_scene_finding(ref);
        if (finding && finding==c->id) {
            c->finding=finding;
            duty_evidence_scene(p,finding);
        }
        PeoDutyCase law;
        if (peo_law_duty_case(p,&law)) {
            if (!peo_law_has_incident(law.incident)) return;
            if (c->stage!=3) peo_logf("[World] reported no=%u slot=0x%X incident=0x%X",
                                      c->serial,c->slot,law.incident);
            c->noticed=1;
            c->stage=3;
            c->last_seen=law.last_seen;
            c->seen_ms=law.last_sight_ms;
        } else if (c->stage==3) {
            if (!peo_law_report_pending(ref)) retire(ctx,i,"law_closed");
        } else if (sighted(ctx,p)) {
            if (!c->noticed) peo_logf("[World] observed no=%u kind=%d slot=0x%X",c->serial,c->id,p->slot);
            c->noticed=1;
            c->last_seen=p->pos;
            c->seen_ms=ctx->now_ms;
        }
        return;
    }
}

static void advance_event(const PeoFrameCtx *ctx, unsigned i, unsigned mask) {
    LocalEvent *e=&local_events[i];
    PeoCalloutInfo *c=&e->info;
    if (!c->serial) return;
    uint32_t now=ctx->now_ms;
    callout_scene_select(i);
    if (!category_on(mask,c->id)) { retire(ctx,i,"category_disabled"); return; }
    if (c->resolved) {
        if (now-e->finished>=5000U) retire(ctx,i,"cleared");
        return;
    }
    PeoEntityRef controlled=mod_duty_subject();
    int held=peo_ref_valid(controlled) && callout_scene_member(controlled) && duty_field_owns(controlled);
    callout_scene_attending(ctx->player_on_duty && c->accepted);
    int state=callout_scene_tick(ctx,held ? controlled : (PeoEntityRef){0});
    uint32_t age=now-e->started;
    if (state<0 || (!state && age>=95000U) || (!held && age>=240000U)) {
        retire(ctx,i,state<0 ? "actors_lost" : !state ? "setup_timeout" : "lifetime");
        return;
    }
    if (!state) return;
    if (state==2) {
        /* Keep a short receipt for the dispatcher; never wait for a human
         * inspection, proximity, or confirmation to clear the world. */
        callout_scene_reset(ctx);
        c->resolved=1;
        c->stage=4;
        e->finished=now;
        peo_logf("[World] resolved no=%u kind=%d age=%u",c->serial,c->id,age);
        return;
    }
    if (!callout_scene_live()) return;
    if (c->stage==1) {
        int family=peo_callouts[c->id].family;
        c->site=family==CO_CRASH || family==CO_SHOOTOUT;
        c->stage=2;
        peo_logf("[World] active no=%u kind=%d setup_ms=%u",c->serial,c->id,age);
    }
    if (c->accepted && peo_dist_sq(ctx->player_pos,c->point)<=45.f*45.f) c->attended=1;
    if (e->sampled_once && now-e->sampled<350U) return;
    e->sampled_once=1;
    e->sampled=now;
    if (c->site) observe_group(ctx,c);
    else observe_actor(ctx,i);
}

void mod_callouts_tick(const PeoFrameCtx *ctx) {
    const PeoConfig *cfg=&peo_ctrl()->cfg;
    if (ctx && ctx->player_valid && ctx->duty_handoff && generator.timed)
        generator.player = ctx->player_ref;
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        callout_scene_select(i);
        callout_scene_drain(ctx);
    }
    if (!ctx->player_valid || ctx->mission_suspended || !cfg->callout_mask ||
        !cfg->ai_enabled || !cfg->crime_enabled || peo_mission_active() ||
        (generator.timed && !peo_ref_equal(ctx->player_ref,generator.player))) {
        if (generator.timed) mod_callouts_reset(ctx);
        return;
    }
    if (!generator.timed) {
        generator.player=ctx->player_ref;
        generator.rng=ctx->now_ms ^ 0x749d58b1U;
    }
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) advance_event(ctx,i,cfg->callout_mask);
    generate(ctx,cfg);
}
