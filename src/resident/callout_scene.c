/* A single incident may involve several independent people. Only idle public
 * actors and verified new spawns can receive tasks. Nothing here files a case,
 * controls an officer, clears tasks or deletes ambient people or vehicles. */
#include "callout_scene.h"
#include "duty_dispatch.h"
#include "duty_evidence.h"
#include "peo_duty_text.h"
#include "duty_field.h"
#include "gang_models.h"
#include "law_events.h"
#include "mod_npc_crime.h"

enum {
    CAST_MAX = 9, SHORTLIST = 16, SCENE_SPAWN_TAG = 10,
    STEP_MS = 250, MISSING_MS = 4000, SETUP_MS = 52000, CRASH_WAIT_MS = 45000,
    DRIVE_NORMAL = 0x000C002C, DRIVE_FAST = 0x00100214, DRIVE_PASS = 0x00110214
};
/* The queue treats uniforms as hidden cops. A collision rejects every gunman
 * before the first actor can join the scene. */
_Static_assert(SCENE_SPAWN_TAG != PEO_DUTY_BUDDY_TAG && SCENE_SPAWN_TAG != PEO_UNIFORM_TAG,
               "scene actors must use a non-police, visible spawn tag");
enum { K17 = 0x5875B5DCU, PD90 = 0x78F78BADU, KVGA = 0x62315124U, DUKE = 0x298D4E30U };

typedef struct Actor {
    PeoEntityRef ref, car, opponent;
    PeoVec3 stopped;
    uint64_t model;
    uint32_t slot, car_slot, seen_ms, weapon, order_ms;
    uint8_t owned, suspect, officer, handed, halted, step, armed, gone;
} Actor;

typedef struct Inspection {
    PeoVec3 contact, last_position, other_position, pin_pos;
    uint32_t since, sample_ms, observed_ms, notice_ms, pin_ms, violation_ms;
    int32_t pin;
    float lane_x, lane_y, reverse_distance;
    uint8_t attending, finding, contact_seen, separated, prompted, checking, checked;
    uint8_t flow, consecutive, expired, guiding, pin_tried, violation, direct;
} Inspection;

typedef struct Scene {
    int id, count, lead, stage;
    uint32_t seed, start_ms, last_ms, phase_ms;
    uint32_t original_incident, original_report, impact_ms;
    PeoEntityRef owner;
    PeoVec3 point, site;
    float heading;
    Actor actors[CAST_MAX];
    PeoAsyncPedSpawn queue;
    Inspection inspect;
    uint64_t walkup_model;
    uint32_t walkup_group;
    struct { uint8_t sampled, free, ambient, role, idle, driver; } cast;
    uint8_t draining, checked, started, walkups, retries, quiet, impact;
    int8_t terminal;
} Scene;

/* All dispatch steps execute on one script thread. A queue, actor list and
 * cleanup receipt stay in their own slot until the last retained actor goes. */
static Scene scenes[PEO_SCENE_CAP];
static Scene *selected = scenes;
#define scene (*selected)

void callout_scene_select(unsigned index) {
    selected = index < PEO_SCENE_CAP ? &scenes[index] : NULL;
}

int callout_scene_available(void) {
    return selected && !scene.id && !scene.draining && !scene.queue.active;
}

int callout_scene_live(void) {
    return selected && scene.id && scene.started && !scene.draining && !scene.terminal;
}

static int reserved(PeoEntityRef ref, int car) {
    if (!peo_ref_valid(ref)) return 0;
    for (unsigned slot = 0; slot < PEO_SCENE_CAP; ++slot) {
        const Scene *s = scenes + slot;
        for (int i = 0; i < s->count; ++i) {
            const Actor *a = s->actors + i;
            if (peo_ref_equal(ref,car ? a->car : a->ref)) return 1;
        }
    }
    return 0;
}

int callout_scene_has_actor(PeoEntityRef ref) { return reserved(ref,0); }

uint8_t callout_scene_radio(const PeoPedSnap *p, uint8_t *faction, uint8_t *attending) {
    *attending = *faction = 0;
    if (!p || !p->slot || !peo_ref_valid(p->ref)) return 0;
    for (unsigned slot = 0; slot < PEO_SCENE_CAP; ++slot) {
        const Scene *s = &scenes[slot];
        if (!s->id || s->draining || s->terminal || !s->started || s->walkups ||
            peo_callouts[s->id].family != CO_SHOOTOUT) continue;
        for (int i = 0; i < s->count; ++i) {
            const Actor *a = &s->actors[i];
            if (!a->suspect || a->gone || a->officer || a->slot != p->slot ||
                !peo_ref_equal(a->ref, p->ref)) continue;
            /* The model was verified when this actor joined the scene. */
            *faction = (uint8_t)peo_gang_faction_id(gang_model_faction(a->model));
            *attending = s->inspect.attending;
            return (uint8_t)(slot+1);
        }
    }
    return 0;
}

/* A just-created ped can appear in another scan before the first poll
 * verifies it. Do not recruit anyone at that pending spawn location. */
static int spawn_pending(PeoVec3 pos) {
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        const PeoAsyncPedSpawn *q = &scenes[i].queue;
        if (q->active && peo_dist_sq(q->pos,pos) <= 4.f) return 1;
    }
    return 0;
}

static void clear_guide(void) {
    Inspection *s = &scene.inspect;
    if (s->pin && peo_blip_exists(s->pin)) peo_blip_remove(s->pin);
    s->pin = s->pin_tried = s->guiding = s->prompted = 0;
}

void callout_scene_attending(int accepted) {
    if (!selected || !scene.id || scene.draining) return;
    scene.inspect.attending = !!accepted;
    if (!accepted) {
        scene.inspect.checking = 0;
        clear_guide();
    }
}

static int family(void) { return peo_callouts[scene.id].family; }

static int member_index(PeoEntityRef r) {
    if (selected && scene.id && !scene.draining && peo_ref_valid(r))
        for (int i = 0; i < scene.count; ++i)
            if (peo_ref_equal(scene.actors[i].ref, r)) return i;
    return -1;
}
int callout_scene_member(PeoEntityRef r) { return member_index(r) >= 0; }
int callout_scene_suspect(PeoEntityRef r) {
    int i = member_index(r);
    return i >= 0 && scene.actors[i].suspect;
}
PeoEntityRef callout_scene_target(void) {
    return selected && scene.count && !scene.draining ? scene.actors[scene.lead].ref : (PeoEntityRef){0};
}
PeoVec3 callout_scene_point(void) { return selected ? scene.point : (PeoVec3){0}; }

static int playable(const PeoFrameCtx *ctx) {
    return ctx && ctx->player_valid && peo_ref_valid(ctx->player_ref);
}

static int protected_ref(const PeoFrameCtx *ctx, PeoEntityRef r) {
    return !peo_ref_valid(r) || peo_ref_equal(r, ctx->player_ref) ||
           peo_ref_equal(r, ctx->partner_ref) || peo_ref_equal(r, ctx->duty_buddy);
}

/* Resolve only for the duration of this call. Slot number and full ref must
 * agree, even after a load or an interrupted spawn. */
static void *resolve(PeoEntityRef r, uint32_t slot) {
    if (!peo_ref_valid(r) || !peo_ent_exists(r)) return NULL;
    void *ptr = peo_resolve_entity_ref(&r);
    return ptr && (!slot || peo_entity_slot(ptr) == slot) ? ptr : NULL;
}

int callout_scene_finding(PeoEntityRef ref) {
    if (member_index(ref) != 0 || !scene.inspect.finding ||
        !resolve(ref, scene.actors[0].slot)) return 0;
    return scene.id;
}

PeoEntityRef callout_scene_vehicle(PeoEntityRef ref) {
    int i = member_index(ref);
    if (i >= 0) {
        const Actor *a = &scene.actors[i];
        if (a->car_slot && resolve(a->ref, a->slot) && resolve(a->car, a->car_slot)) return a->car;
    }
    return (PeoEntityRef){0};
}

static int same_car(const PeoFrameCtx *ctx, const Actor *a) {
    if (!a->car_slot || peo_ref_equal(a->car, ctx->duty_car)) return 0;
    void *car = resolve(a->car, a->car_slot);
    if (!car || peo_ent_is_dead(a->car) || peo_veh_is_police_ptr(car, a->car)) return 0;
    int seats = peo_veh_seat_count(a->car);
    if (seats < 2 || seats > 8) return 0;
    for (int seat = 0; seat < seats - 1; ++seat) {
        PeoEntityRef rider = peo_veh_ped_in_seat(a->car, seat);
        if (peo_ref_valid(rider) && protected_ref(ctx, rider)) return 0;
    }
    return 1;
}

static int driving(const PeoFrameCtx *ctx, const Actor *a) {
    return same_car(ctx, a) && peo_ped_is_in_any_vehicle(a->ref) &&
           peo_ref_equal(peo_ped_get_vehicle(a->ref), a->car) &&
           peo_ref_equal(peo_veh_ped_in_seat(a->car, -1), a->ref);
}

/* Ordinary weapons and fights already have live game sensors. Only expose
 * verified driving manoeuvres that need a short history of relative motion.
 * The caller still has to find a real observer and submit through LAW. */
static int same_driver_now(const PeoFrameCtx *ctx, const Actor *a) {
    if (a->gone || !a->suspect || protected_ref(ctx,a->ref)) return 0;
    for (int i=0; i<ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!peo_ref_equal(p->ref,a->ref)) continue;
        return p->slot == a->slot && p->in_vehicle && peo_law_eligible(p) &&
               peo_ped_snapshot_current(p) && !duty_field_owns(p->ref) && driving(ctx,a);
    }
    return 0;
}

int callout_scene_observation(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    if (!playable(ctx) || ctx->mission_suspended || protected_ref(ctx,ref)) return 0;
    for (unsigned slot=0; slot<PEO_SCENE_CAP; ++slot) {
        const Scene *s = &scenes[slot];
        if (!s->started || s->draining || s->terminal || !s->inspect.violation ||
            !peo_ref_equal(s->owner,ctx->player_ref) ||
            ctx->now_ms - s->inspect.violation_ms > 750U) continue;
        for (int i=0; i<s->count; ++i) {
            const Actor *a = &s->actors[i];
            if (!peo_ref_equal(a->ref,ref)) continue;
            if (a->handed || !same_driver_now(ctx,a)) return 0;
            if (s->id == CO_RACING && !same_driver_now(ctx,&s->actors[1-i])) return 0;
            /* Speed is the only fact here, never a robbery, a refusal or a
             * payment record just because that was the context. */
            return s->id == CO_RACING || s->id == CO_WRONGWAY ? s->id : CO_RECKLESS;
        }
    }
    return 0;
}

void callout_scene_impact(const PeoFrameCtx *ctx, PeoEntityRef driver, PeoEntityRef vehicle) {
    if (!playable(ctx) || ctx->mission_suspended || protected_ref(ctx,driver)) return;
    for (unsigned i=0; i<PEO_SCENE_CAP; ++i) {
        Scene *s = &scenes[i];
        Actor *a = s->actors;
        if ((s->id != CO_HITRUN && s->id != CO_ROADRAGE) || !s->started || s->terminal ||
            s->draining || a->handed || a->step != 1 || !peo_ref_equal(s->owner,ctx->player_ref) ||
            !peo_ref_equal(driver,a->ref) || !peo_ref_equal(vehicle,a->car) ||
            !same_driver_now(ctx,a)) continue;
        s->impact = 1;
        s->impact_ms = ctx->now_ms;
        s->inspect.violation = 0;
        peo_logf("[Scene] impact kind=%d slot=0x%X t=%u",s->id,a->slot,ctx->now_ms);
        return;
    }
}

static void unbrake(const PeoFrameCtx *ctx, Actor *a) {
    if (!a->halted) return;
    a->halted = 0;
    if (!a->handed && !duty_field_owns(a->ref) && same_car(ctx, a)) {
        PeoEntityRef driver = peo_veh_ped_in_seat(a->car, -1);
        if (!peo_ref_valid(driver) || peo_ref_equal(driver, a->ref))
            peo_veh_stop_halt(a->car);
    }
}

/* A queued ped may materialize just after the player goes off duty. Collect
 * only our original request, never issue another spawn during cleanup. */
void callout_scene_drain(const PeoFrameCtx *ctx) {
    if (!selected || !playable(ctx)) return;
    if (ctx->duty_handoff && scene.id && peo_ref_valid(scene.owner))
        scene.owner = ctx->player_ref;
    if (!scene.draining) return;
    clear_guide();
    int same = peo_ref_equal(scene.owner, ctx->player_ref);
    int shutdown = peo_ctrl() && peo_ctrl()->shutdown_req;
    int wait = 0;
    if (scene.queue.active && scene.queue.spawn_sent && same && !ctx->mission_suspended && !shutdown) {
        PeoEntityRef r;
        void *ptr;
        int result = peo_async_ped_poll(&scene.queue, ctx, &r, &ptr);
        if (!result) wait = 1;
        if (result > 0 && ptr && !callout_scene_has_actor(r) && !protected_ref(ctx, r) && resolve(r, 0) == ptr &&
            peo_ent_model(r) == scene.queue.model_key) peo_ped_set_no_longer_needed(r);
    } else if (scene.queue.active) {
        peo_async_ped_cancel(&scene.queue);
    }
    for (int i = 0; same && i < scene.count; ++i) {
        Actor *a = &scene.actors[i];
        if (protected_ref(ctx, a->ref)) continue;
        if (a->halted && !ctx->mission_suspended) unbrake(ctx, a);
        if (!a->owned || !resolve(a->ref, a->slot) || peo_ent_model(a->ref) != a->model) continue;
        if (!shutdown && !ctx->mission_suspended &&
            (duty_field_owns(a->ref) || peo_is_suspect_in_arrest_session(a->slot))) {
            wait = 1;
            continue;
        }
        peo_ped_set_no_longer_needed(a->ref);
        a->owned = 0;
    }
    if (!wait) peo_memset(&scene, 0, sizeof(scene));
}

void callout_scene_reset(const PeoFrameCtx *ctx) {
    if (!selected || !scene.id) return;
    scene.draining = 1;
    callout_scene_drain(ctx);
}

static int has_case(const PeoPedSnap *p) {
    return p->wanted_level || p->wanted_score > 0 || peo_law_has_incident(p->incident_id) ||
           peo_law_report_pending(p->ref) || peo_law_get_wanted_incident(p->ref) >= 0;
}

static int civilian(uint32_t group) {
    return group == PEO_REL_CIVMALE || group == PEO_REL_CIVFEMALE;
}

/* A local population can have a more specific neutral group than the two
 * generic civilians. Only accept an unchanged group on a verified ambient
 * human, never a scripted actor, hostile faction or disguised player. */
static int civilian_role(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t source, int owned) {
    uint32_t base=peo_ped_get_default_rel_group(ref), current=peo_ped_get_rel_group(ref);
    if (civilian(base) && civilian(current)) return 1;
    if (!base || base!=current || base==PEO_REL_PLAYER ||
        (owned && base!=source) || base==peo_ped_get_rel_group(ctx->player_ref)) return 0;
    uint64_t model=peo_ent_model(ref);
    return model && !gang_model_faction(model) &&
           peo_ped_get_rel_between_peds(ref,ctx->player_ref)==3 &&
           peo_ped_get_rel_between_peds(ctx->player_ref,ref)==3;
}

static int idle(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    PeoEntityRef r = p->ref;
    if (has_case(p) || mod_npc_crime_participant(r) || duty_field_owns(r) ||
        duty_evidence_verdict(r) || duty_evidence_matches(r)) return 0;
    ++scene.cast.free;
    if (!peo_ped_is_ambient(r) || !peo_ped_is_human(r)) return 0;
    ++scene.cast.ambient;
    if (!civilian_role(ctx,r,0,0)) return 0;
    ++scene.cast.role;
    return !peo_ped_incapacitated(ctx, r) && !peo_ped_is_getting_up(r) &&
           !peo_ped_is_armed(r, 7) && !peo_ped_is_in_combat(r) && !peo_ped_is_fleeing(r) &&
           !peo_ped_is_shooting(r) && !peo_ped_is_jacking(r) && !peo_ped_is_in_melee(r) &&
           !peo_ped_is_phone_active(r) && peo_task_can_issue(r) &&
           (p->in_vehicle || peo_ent_speed(r) <= 2.25f);
}

/* An existing emergency is read-only. Check the same criteria at offer and
 * activation. No civilian recruitment constraints on an already wanted driver. */
static uint32_t join_pursuit(const PeoFrameCtx *ctx, int activate) {
    if (!selected || !playable(ctx) || ctx->mission_suspended) return 0;
    const PeoPedSnap *best = NULL;
    PeoDutyCase original = {0};
    Actor driver = {0};
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->in_vehicle || !p->wanted_level || protected_ref(ctx, p->ref) ||
            callout_scene_has_actor(p->ref) ||
            !peo_law_eligible(p) || duty_field_owns(p->ref) || !peo_ped_snapshot_current(p))
            continue;
        PeoDutyCase c;
        if (!peo_law_duty_case(p, &c) || !peo_law_has_incident(c.incident) ||
            !c.dispatched || !c.visible || c.custody ||
            (best && peo_dist_sq(ctx->player_pos, p->pos) >= peo_dist_sq(ctx->player_pos, best->pos)))
            continue;
        PeoEntityRef car = peo_ped_get_vehicle(p->ref);
        void *v = resolve(car, 0);
        if (!v || reserved(car,1) || peo_ent_is_dead(car) || !peo_entity_slot(v) ||
            !peo_ref_equal(peo_veh_ped_in_seat(car, -1), p->ref)) continue;
        best = p;
        original = c;
        driver = (Actor){.ref=p->ref, .slot=p->slot, .car=car, .car_slot=peo_entity_slot(v),
                         .suspect=1, .handed=1, .seen_ms=ctx->now_ms};
    }
    if (!best) return 0;
    if (activate) {
        scene.point = original.last_seen;
        scene.actors[scene.count++] = driver;
        scene.original_incident = original.incident;
        scene.original_report = original.reported_ms;
    }
    /* For duplicate invitation suppression only. Scene checks use the full
     * actor, slot, dispatch time and incident, never this compact key. */
    uint32_t key = (best->slot * 2654435761U) ^ (original.incident * 65537U) ^ original.reported_ms;
    return key ? key : 1U;
}

uint32_t callout_scene_join_key(const PeoFrameCtx *ctx) { return join_pursuit(ctx, 0); }

/* Rank by distance first so busy streets don't multiply native calls. */
static int recruit(const PeoFrameCtx *ctx, int vehicle, int suspect, float radius,
                   const uint32_t *skip, unsigned skipped) {
    const PeoPedSnap *pool[SHORTLIST];
    float rank[SHORTLIST];
    int n = 0;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        float d = peo_dist_sq(p->pos, scene.point);
        float range = peo_dist_sq(p->pos, ctx->player_pos);
        float dz = p->pos.z - scene.point.z;
        if (!(range >= 100.f && range <= 32400.f && d <= radius * radius &&
              dz * dz <= (scene.count ? 9.f : 225.f)) ||
            !!p->in_vehicle != vehicle || !peo_law_eligible(p) ||
            peo_is_gang_member_slot(p->slot) || protected_ref(ctx, p->ref) ||
            callout_scene_has_actor(p->ref) || spawn_pending(p->pos) ||
            p->wanted_level || p->wanted_score > 0) continue;
        unsigned k=0;
        while (k<skipped && skip[k]!=p->slot) ++k;
        if (k<skipped) continue;
        int j = n;
        while (j > 0 && rank[j-1] > d) {
            if (j < SHORTLIST) { pool[j] = pool[j-1]; rank[j] = rank[j-1]; }
            --j;
        }
        if (j < SHORTLIST) {
            pool[j] = p;
            rank[j] = d;
            if (n < SHORTLIST) ++n;
        }
    }
    Actor fallback = {0};
    for (int i = 0; i < n; ++i) {
        const PeoPedSnap *p = pool[i];
        PeoEntityRef r = p->ref;
        if (!peo_ped_snapshot_current(p) || peo_ent_is_dead(r) || peo_ent_interior(r) > 0 ||
            peo_ped_is_fatally_injured(r) || peo_ped_is_cuffed(r) || peo_ped_is_being_arrested(r) ||
            duty_field_owns(r)) continue;
        ++scene.cast.sampled;
        if (!idle(ctx, p)) continue;
        ++scene.cast.idle;
        Actor actor = {.ref = r, .slot = p->slot, .suspect = suspect,
                       .seen_ms = ctx->now_ms};
        if (vehicle) {
            actor.car = peo_ped_get_vehicle(r);
            void *car = resolve(actor.car, 0);
            if (!car || reserved(actor.car,1) || !(actor.car_slot = peo_entity_slot(car)) ||
                !driving(ctx, &actor)) continue;
            ++scene.cast.driver;
            if (family() == CO_VEHICLE) {
                if (scene.id == CO_DRIVEOFF && (peo_dist_sq(p->pos,scene.site) > 25.f*25.f ||
                    !(peo_ent_speed(actor.car) < 4.f))) continue;
            }
            if (family() == CO_CRASH && peo_ent_speed(actor.car) > 14.f) continue;
            if (family() == CO_CRASH && scene.count) {
                /* Prefer vehicles carrying a real pairwise damage trace. A
                 * staged obstruction never fabricates damage or fault. */
                int linked = 0, visible = 0;
                for (int k = 0; k < scene.count; ++k) {
                    PeoEntityRef other = scene.actors[k].car;
                    if (peo_ent_has_los(actor.car, other)) visible = 1;
                    if (peo_ent_damaged_by(actor.car, other) ||
                        peo_ent_damaged_by(other, actor.car)) linked = 1;
                }
                if (!linked) {
                    if (visible && !fallback.slot) fallback = actor;
                    continue;
                }
            }
        } else if (scene.count && !peo_ent_has_los(r, scene.actors[0].ref)) continue;
        if (!scene.count) scene.point = p->pos;
        scene.actors[scene.count++] = actor;
        return 1;
    }
    if (!fallback.slot) return 0;
    scene.actors[scene.count++] = fallback;
    return 1;
}

static PeoVec3 offset(PeoVec3 p, float angle, float forward, float right) {
    float s, c;
    peo_sincosf_rad(angle, &s, &c);
    p.x += right * c - forward * s;
    p.y += right * s + forward * c;
    return p;
}

static int choose_site(const PeoFrameCtx *ctx) {
    for (int i = 0; i < 5; ++i) {
        PeoVec3 q = scene.site;
        if (i) q = offset(q, (float)(scene.seed % 6) + i * 1.57f, 32.f, 0.f);
        PeoVec3 node;
        float h;
        if (!peo_path_closest_veh_node(q, &node, &h) || !(h >= -6.284f && h <= 6.284f)) continue;
        float d = peo_dist_sq(node, ctx->player_pos);
        if (!(d >= 900.f && d <= 10000.f && peo_dist_sq(node, scene.site) <= 3600.f)) continue;
        int overlap = 0;
        for (unsigned n=0; n<PEO_SCENE_CAP; ++n) {
            const Scene *other=&scenes[n];
            if (other != selected && other->id && peo_dist_sq(other->point,node) < 24.f*24.f)
                overlap = 1;
        }
        if (overlap) continue;
        scene.point = node;
        scene.heading = h;
        return 1;
    }
    return 0;
}

static int find_partners(const PeoFrameCtx *ctx) {
    switch (scene.id) {
        case CO_ROAD_HAZARD:
            return recruit(ctx, 1, 0, 14.f,NULL,0) && recruit(ctx, 1, 0, 22.f,NULL,0);
        case CO_ACCIDENT: return recruit(ctx, 1, 0, 13.f,NULL,0);
        case CO_RACING: return recruit(ctx, 1, 1, 32.f,NULL,0);
        case CO_ROADRAGE: return recruit(ctx, 1, 0, 26.f,NULL,0);
        case CO_GETAWAY: return recruit(ctx, 0, 0, 18.f,NULL,0);
        case CO_BAG_SNATCH: case CO_DISTURBANCE: case CO_DEALING:
            return recruit(ctx, 0, 0, 12.f,NULL,0);
        default: return 1;
    }
}

static int choose_people(const PeoFrameCtx *ctx) {
    if (scene.id == CO_PURSUIT_JOIN) return join_pursuit(ctx, 1) != 0;
    if (family() == CO_SHOOTOUT) return choose_site(ctx);
    int road = family() != CO_FOOT;
    float radius=peo_callouts[scene.id].place ? 55.f : 120.f;
    if (scene.id==CO_BAG_SNATCH || scene.id==CO_DISTURBANCE) radius=85.f;
    /* The nearest driver or pedestrian may be alone. Try other anchors
     * before giving up on a pair. No participant is tasked during planning. */
    uint32_t skip[3];
    for (unsigned n=0; n<3; ++n) {
        scene.point=scene.site;
        scene.count=0;
        if (!recruit(ctx,road,family()!=CO_CRASH,radius,skip,n)) break;
        if (find_partners(ctx)) return 1;
        skip[n]=scene.actors[0].slot;
    }
    return 0;
}

/* A street event must still have a subject on an empty block.
 * Never substitute a scripted, busy or ineligible passerby. Start over with
 * our own verified pedestrians, or let dispatch retry as the area streams. */
static int plan_walkups(const PeoFrameCtx *ctx) {
    if (family() != CO_FOOT) return 0;
    scene.count = 0;
    scene.point = scene.site;
    if (!choose_site(ctx)) return 0;
    /* Streets with only traffic still have loaded civilian models. The
     * drivers are never recruited, stopped, moved or given scene tasks. */
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (protected_ref(ctx,p->ref) || !peo_law_eligible(p) || peo_is_gang_member_slot(p->slot) ||
            !peo_ped_snapshot_current(p) || !peo_ped_is_ambient(p->ref) ||
            !peo_ped_is_human(p->ref) || !civilian_role(ctx,p->ref,0,0)) continue;
        uint64_t model = peo_ent_model(p->ref);
        if (model && !gang_model_faction(model)) {
            scene.walkup_model = model;
            scene.walkup_group = peo_ped_get_default_rel_group(p->ref);
            break;
        }
    }
    if (!scene.walkup_model) {
        scene.walkup_model = peo_pick_loaded_civilian_model(ctx);
        if (scene.walkup_model) scene.walkup_group = PEO_REL_CIVMALE;
    }
    if (!scene.walkup_model || gang_model_faction(scene.walkup_model)) return 0;
    scene.walkups = scene.id == CO_BAG_SNATCH || scene.id == CO_DISTURBANCE ||
                    scene.id == CO_DEALING ? 2 : 1;
    return 1;
}

int callout_scene_start(const PeoFrameCtx *ctx, int id, PeoVec3 near, uint32_t seed) {
    callout_scene_drain(ctx);
    if (!callout_scene_available() || !playable(ctx) || ctx->mission_suspended ||
        id <= CO_NONE || id >= CO_COUNT || !(peo_dist_sq(near, ctx->player_pos) < 40000.f)) return 0;
    scene.id = id;
    scene.owner = ctx->player_ref;
    scene.seed = seed;
    scene.start_ms = ctx->now_ms;
    scene.site = scene.point = near;
    if (choose_people(ctx) || plan_walkups(ctx)) return 1;
    /* The counters are attempts, not distinct people. The same candidate
     * can be rechecked for the second or third role. */
    if (family()!=CO_SHOOTOUT && id!=CO_PURSUIT_JOIN)
        peo_logf("[Scene] no_cast kind=%d checked=%u free=%u ambient=%u role=%u idle=%u driver=%u t=%u",
                 id,(unsigned)scene.cast.sampled,(unsigned)scene.cast.free,(unsigned)scene.cast.ambient,
                 (unsigned)scene.cast.role,(unsigned)scene.cast.idle,(unsigned)scene.cast.driver,ctx->now_ms);
    peo_memset(&scene, 0, sizeof(scene));
    return 0;
}

/* Current samples exist only on the stack for the duration of a scene step.
 * A stale ref, a missing frame and a confirmed casualty are distinct results. */
static const PeoPedSnap *sample(const PeoFrameCtx *ctx, Actor *a) {
    if (a->gone || protected_ref(ctx, a->ref)) return NULL;
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!peo_ref_equal(a->ref, p->ref)) continue;
        if (p->slot != a->slot || p->is_player || p->is_partner || p->is_cop != a->officer ||
            !peo_ped_snapshot_current(p) || (a->owned && peo_ent_model(a->ref) != a->model))
            return NULL;
        a->seen_ms = ctx->now_ms;
        if (p->is_dead || peo_ent_is_dead(a->ref)) {
            a->gone = 1;
            return NULL;
        }
        if (!a->handed && !a->officer &&
            (peo_ped_is_fatally_injured(a->ref) || !peo_law_eligible(p) ||
             has_case(p) || duty_field_owns(a->ref) ||
             peo_ped_is_cuffed(a->ref) || peo_ped_is_being_arrested(a->ref) ||
             peo_is_gang_member_slot(p->slot) || (!a->owned && !peo_ped_is_ambient(a->ref))))
            a->handed = 1;
        return p;
    }
    return NULL;
}

static int commandable(const PeoFrameCtx *ctx, Actor *a) {
    return !a->handed && !a->officer && !a->gone && !duty_field_owns(a->ref) &&
           !peo_ped_incapacitated(ctx, a->ref) && !peo_ped_is_getting_up(a->ref) &&
           !peo_ped_is_in_combat(a->ref) && !peo_ped_is_shooting(a->ref) &&
           !peo_ped_is_in_melee(a->ref) && !peo_ped_is_fleeing(a->ref) &&
           peo_task_can_issue(a->ref);
}

static PeoEntityRef nearby_officer(const PeoFrameCtx *ctx, PeoVec3 pos, float range) {
    float best = range * range;
    PeoEntityRef r = {0};
    if (ctx->player_on_duty && peo_dist_sq(ctx->player_pos, pos) < best) {
        best = peo_dist_sq(ctx->player_pos, pos);
        r = ctx->player_ref;
    }
    for (int i = 0; i < ctx->ped_count; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->is_cop || p->is_dead || p->is_player || p->is_partner || p->is_cuffed) continue;
        float d = peo_dist_sq(p->pos, pos);
        if (d < best && peo_ped_snapshot_current(p) && !peo_ped_is_fatally_injured(p->ref)) {
            best = d;
            r = p->ref;
        }
    }
    return r;
}

/* Giving a weapon is asynchronous. Confirm inventory before drawing, with
 * a bounded wait and no duplicate grants. */
static int equip(Actor *a, uint32_t weapon, uint32_t now) {
    if (a->armed) return 1;
    if (peo_ped_has_weapon(a->ref, weapon)) {
        peo_weapon_select(a->ref, weapon);
        a->weapon = weapon;
        a->armed = 1;
        return 1;
    }
    if (!a->weapon) {
        if (!peo_weapon_give_finite(a->ref, weapon, weapon == K17 ? 24 : 72)) return -1;
        a->weapon = weapon;
        a->order_ms = now;
    }
    return now - a->order_ms < 3500U ? 0 : -1;
}

static void brake(Actor *a, int seconds) {
    float d = 1.5f + peo_ent_speed(a->car) * 0.8f;
    peo_veh_halt(a->car, d < 22.f ? d : 22.f, seconds);
    a->halted = 1;
}

#include "callout_inspection.h"

/* Cars stop in place, the occupants get out, check the other party, then
 * return to their own cars. Never warp a driver or claim an occupied seat. */
static int crash(const PeoFrameCtx *ctx, const PeoPedSnap **p, uint32_t age) {
    int free_road = 1;
    int checking = inspection_active(ctx);
    for (int i = 0; i < scene.count; ++i) {
        Actor *a = &scene.actors[i];
        if (!p[i] || a->handed || !same_car(ctx,a)) return -1;
        PeoEntityRef driver = peo_veh_ped_in_seat(a->car,-1);
        if (peo_ref_valid(driver) && !peo_ref_equal(driver,a->ref)) return -1;
    }
    if (!scene.stage && checking) inspect_crash(ctx);
    /* Inspecting the cars is optional. The drivers leave on the same schedule
     * with an officer present, off duty, or no response at all. */
    if (!scene.stage && age >= CRASH_WAIT_MS) {
        scene.stage = 1;
        scene.phase_ms = ctx->now_ms;
    }
    for (int i = 0; i < scene.count; ++i) {
        Actor *a = &scene.actors[i];
        if (a->step == 5) {
            /* Task accepted is not proof that the vehicle has moved. */
            if (!driving(ctx,a) || !(peo_ent_speed(a->car) >= 1.f &&
                peo_dist_sq(peo_ent_coords(a->car),a->stopped) >= 16.f)) free_road = 0;
            else a->step = 6;
            continue;
        }
        if (a->step == 6) continue;
        if (!commandable(ctx, a)) { free_road = 0; continue; }
        if (!a->step && driving(ctx, a)) {
            brake(a, CRASH_WAIT_MS / 1000 + 5);
            a->step = 1;
        } else if (a->step == 1 && driving(ctx, a) && peo_ent_speed(a->car) < 0.8f) {
            a->stopped = peo_ent_coords(a->car);
            peo_task_leave_any_vehicle(a->ref, 0, 0);
            a->step = 2;
        } else if (a->step == 2 && !p[i]->in_vehicle) {
            peo_task_gang_face(a->ref, p[(i+1) % scene.count]->ref);
            a->step = 3;
        } else if (scene.stage && ctx->now_ms - scene.phase_ms >= (uint32_t)i * 1200U) {
            unbrake(ctx, a);
            if (driving(ctx, a)) {
                peo_task_veh_drive_wander(a->ref, a->car, 10.f, DRIVE_NORMAL);
                a->step = 5;
            } else if (!p[i]->in_vehicle && a->step < 4 &&
                       peo_veh_seat_free(a->car, -1) &&
                       peo_dist_sq(p[i]->pos, peo_ent_coords(a->car)) <= 900.f) {
                peo_task_enter_vehicle(a->ref, a->car, 9500, -1, 1.4f, 0);
                a->step = 4;
            }
        }
        free_road = 0;
    }
    if (free_road) return 2;
    return scene.stage && ctx->now_ms - scene.phase_ms > 16000U ? -1 : 1;
}

static int gunman(const PeoFrameCtx *ctx, Actor *a, const PeoPedSnap *p) {
    PeoEntityRef law = nearby_officer(ctx, p->pos, 32.f);
    if (!a->step) {
        if (!driving(ctx, a)) return -1;
        if (!peo_ref_valid(law)) return 1;
        brake(a, 8);
        a->order_ms = ctx->now_ms;
        a->step = 1;
    } else if (a->step == 1 && driving(ctx, a) && peo_ent_speed(a->car) < 1.f) {
        peo_task_leave_any_vehicle(a->ref, 0, 0);
        a->step = 2;
    } else if (a->step <= 2 && !p->in_vehicle) {
        unbrake(ctx, a);
        a->step = 3;
    } else if (a->step <= 2 && ctx->now_ms - a->order_ms > 9000U) return -1;
    if (a->step == 3) {
        int ready = equip(a, K17, ctx->now_ms);
        if (ready < 0) return -1;
        if (ready && peo_ref_valid(law) && peo_ent_has_los(a->ref, law)) {
            peo_task_combat_ped(a->ref, law);
            a->step = 4;
        }
    }
    return 1;
}

static int getaway(const PeoFrameCtx *ctx, const PeoPedSnap **p, uint32_t age) {
    Actor *a = scene.actors, *rider = a + 1;
    if (a->step == 3) return 1;
    if (!driving(ctx,a) || !p[1] || rider->handed || age >= 11000U) {
        unbrake(ctx,a);
        return -1;
    }
    if (!a->step) {
        brake(a,12);
        a->step = 1;
    } else if (p[1]->in_vehicle) {
        /* An enter task, a timeout or a stranger in the front seat never
         * counts as a pickup. Check both directions on the original car. */
        if (a->step != 2 || !peo_ref_equal(peo_ped_get_vehicle(rider->ref),a->car) ||
            !peo_ref_equal(peo_veh_ped_in_seat(a->car,0),rider->ref)) {
            unbrake(ctx,a);
            return -1;
        }
        unbrake(ctx,a);
        peo_task_veh_flee_coord(a->ref,a->car,scene.site,34.f);
        a->step = 3;
    } else if (a->step == 1 && peo_ent_speed(a->car) < 1.f &&
               peo_veh_seat_free(a->car,0) && commandable(ctx,rider)) {
        peo_task_enter_vehicle(rider->ref,a->car,7500,0,2.f,0);
        a->step = 2;
    }
    return 1;
}

static PeoVec3 course(Actor *a, PeoVec3 pos, float forward) {
    PeoVec3 end = offset(pos, peo_ent_heading(a->car), forward, 0.f);
    PeoVec3 road;
    float h;
    if (peo_path_closest_veh_node(end, &road, &h) && peo_dist_sq(road, end) < 1600.f)
        return road;
    return end;
}

/* Only the original driver gets commands. Field stops, recognition of a
 * refusal and any collision report remain with their existing owners. */
static int staged_drive(const PeoFrameCtx *ctx, const PeoPedSnap **p, uint32_t age) {
    Actor *a=scene.actors;
    if (a->step==3) return 1;
    if (!driving(ctx,a)) return -1;
    if (!commandable(ctx,a)) return scene.started;
    PeoEntityRef r=a->ref, car=a->car;
    PeoVec3 pos=p[0]->pos;
    switch (scene.id) {
        case CO_TRAFFIC:
            if (!a->step) {
                peo_task_veh_drive_to_dest(r,car,course(a,pos,110.f),28.f,DRIVE_NORMAL);
                a->step=1;
                return 1;
            }
            if (age < 8000U && peo_dist_sq(pos,scene.point)<75.f*75.f) return 1;
            peo_task_veh_drive_wander(r,car,14.f,DRIVE_NORMAL);
            break;
        case CO_HITRUN: case CO_ROADRAGE:
            if (!a->step) {
                if (scene.id==CO_ROADRAGE) {
                    if (!p[1] || a[1].handed || !driving(ctx,a+1)) return -1;
                    peo_task_veh_chase(r,p[1]->ref);
                } else {
                    /* Never target a pedestrian or cause a forced collision. */
                    peo_task_veh_drive_to_dest(r,car,course(a,pos,160.f),22.f,DRIVE_NORMAL);
                }
                a->step=1;
                return 1;
            }
            if (scene.impact && ctx->now_ms-scene.impact_ms<=1500U) {
                peo_task_veh_flee_coord(r,car,pos,32.f);
                break;
            }
            if (age<10000U && (scene.id==CO_HITRUN ||
                (p[1] && !a[1].handed && driving(ctx,a+1)))) return 1;
            peo_task_veh_drive_wander(r,car,13.f,DRIVE_NORMAL);
            break;
        case CO_PURSUIT: {
            float detect_range = (scene.inspect.attending || ctx->player_on_duty) ? 135.f : 35.f;
            PeoEntityRef law=nearby_officer(ctx,pos,detect_range);
            if (peo_ref_valid(law) && (scene.inspect.attending || ctx->player_on_duty || peo_ent_has_los(r,law))) {
                PeoVec3 origin=peo_ref_equal(law,ctx->player_ref) ? ctx->player_pos : peo_ent_coords(law);
                peo_task_veh_flee_coord(r,car,origin,42.f);
                break;
            }
            if (!a->step) peo_task_veh_drive_wander(r,car,15.f,DRIVE_NORMAL);
            a->step=1;
            return 1;
        }
        case CO_ROBBERY: {
            int ready=equip(a,K17,ctx->now_ms);
            if (ready<1) return ready;
            peo_task_veh_flee_coord(r,car,scene.site,35.f);
            break;
        }
        case CO_DRIVEOFF:
            /* Simulate a stopped car leaving the station. There is no fuel
             * transaction API, so this action can never prove non-payment. */
            if (!a->step) { brake(a,8); a->step=1; return 1; }
            if (age>=7500U || peo_dist_sq(pos,scene.site)>30.f*30.f) {
                unbrake(ctx,a);
                return -1;
            }
            if (!(peo_ent_speed(car)<.8f)) { a->step=1; return 1; }
            if (a->step==1) { a->order_ms=ctx->now_ms; a->step=2; return 1; }
            if (ctx->now_ms-a->order_ms<2500U) return 1;
            unbrake(ctx,a);
            peo_task_veh_flee_coord(r,car,scene.site,29.f);
            break;
        default: return -1;
    }
    a->step=3;
    return 1;
}

/* The record (license, registration, stolen flag, etc.) is kept by dispatch.
 * Driving tasks describe only observed behaviour. No police orders here. */
static int traffic(const PeoFrameCtx *ctx, const PeoPedSnap **p, uint32_t age) {
    Actor *a = scene.actors;
    if (scene.id == CO_PURSUIT_JOIN) {
        PeoDutyCase c;
        if (!peo_law_duty_case(p[0], &c) || c.incident != scene.original_incident ||
            c.reported_ms != scene.original_report) return -1;
        return 1;
    }
    if (scene.id == CO_WRONGWAY && !a->handed && age <= 22000U)
        inspect_direction(ctx,a,p[0]->pos);
    if (scene.id == CO_RECKLESS || scene.id == CO_RACING || scene.id == CO_TRAFFIC ||
        (scene.id == CO_ROADRAGE && !scene.impact) ||
        ((scene.id == CO_PURSUIT || scene.id == CO_ROBBERY || scene.id == CO_GETAWAY ||
          scene.id == CO_DRIVEOFF) && a->step == 3)) inspect_speed(ctx,p);
    if (!a->handed && (scene.id == CO_TRAFFIC || scene.id == CO_HITRUN || scene.id == CO_ROADRAGE ||
        scene.id == CO_PURSUIT || scene.id == CO_ROBBERY || scene.id == CO_DRIVEOFF))
        return staged_drive(ctx,p,age);
    if (a->handed || (a->step && scene.id != CO_DUI && scene.id != CO_SHOOTER &&
                      scene.id != CO_GETAWAY)) return 1;
    if (!commandable(ctx, a)) return scene.started;
    if (scene.id == CO_SHOOTER) return gunman(ctx, a, p[0]);
    if (scene.id == CO_GETAWAY) return getaway(ctx, p, age);
    if (!driving(ctx, a)) return a->step ? 1 : -1;
    PeoEntityRef r = a->ref, car = a->car;
    switch (scene.id) {
        case CO_RECKLESS: peo_task_veh_drive_wander(r, car, 31.f, DRIVE_PASS); break;
        case CO_STOLEN: peo_task_veh_drive_wander(r, car, 21.f, DRIVE_FAST); break;
        case CO_DUI:
            if (a->step >= 4 || (a->step && ctx->now_ms - a->order_ms < 4600U)) return 1;
            peo_task_veh_drive_wander(r, car, a->step % 2 ? 18.f : 7.f, DRIVE_FAST);
            a->order_ms = ctx->now_ms;
            break;
        case CO_SUSPENDED: peo_task_veh_drive_wander(r, car, 12.f, DRIVE_NORMAL); break;
        case CO_EXPIRED: peo_task_veh_drive_wander(r, car, 15.f, DRIVE_NORMAL); break;
        case CO_FUGITIVE: peo_task_veh_drive_wander(r, car, 17.f, DRIVE_FAST); break;
        case CO_RACING: {
            if (!p[1] || !driving(ctx, a+1) || !commandable(ctx, a+1)) return -1;
            PeoVec3 end = course(a, p[0]->pos, 170.f);
            peo_task_veh_drive_to_dest(r, car, end, 35.f, DRIVE_PASS);
            peo_task_veh_drive_to_dest(a[1].ref, a[1].car, end, 34.f, DRIVE_PASS);
            break;
        }
        case CO_WRONGWAY: {
            /* Read an existing wrong-way driver without overriding the AI.
             * Otherwise ask the normal road planner for the reverse route.
             * A legal turn or a journey without corroboration grants no proof. */
            if (!against_flow(a)) {
                PeoVec3 back = course(a, p[0]->pos, -110.f);
                peo_task_veh_drive_to_dest(r, car, back, 16.f, DRIVE_NORMAL);
            }
            break;
        }
        default: return -1;
    }
    ++a->step;
    return 1;
}

static PeoVec3 away(PeoVec3 pos, PeoVec3 from, float distance) {
    float dx = pos.x - from.x, dy = pos.y - from.y;
    float len = peo_sqrtf(dx * dx + dy * dy);
    if (len < 0.5f) return offset(pos, (float)(scene.seed % 6), distance, 0.f);
    pos.x += dx / len * distance;
    pos.y += dy / len * distance;
    return pos;
}

static int street_pair(const PeoFrameCtx *ctx, const PeoPedSnap **p, uint32_t age) {
    Actor *a = scene.actors, *other = a+1;
    if (a->step >= 3) return 1;
    if (!p[1] || other->handed || p[1]->in_vehicle) return a->step >= 2 ? 1 : -1;
    int theft = scene.id == CO_BAG_SNATCH;
    if (!a->step) {
        if (!commandable(ctx, other)) return -1;
        peo_task_go_to_entity(a->ref, other->ref, 5800, 1.f, theft ? 2.5f : 1.5f);
        peo_task_stand_still(other->ref, theft ? 2500 : 5600);
        a->step = 1;
    } else if (a->step == 1) {
        if (peo_dist_sq(p[0]->pos, p[1]->pos) > 6.25f ||
            !peo_ent_has_los(a->ref,other->ref)) return age < 6500U ? 1 : -1;
        if (scene.id == CO_DISTURBANCE) {
            peo_task_combat_ped(a->ref, other->ref);
            a->step = 3;
            return 1;
        }
        peo_task_gang_face(a->ref, other->ref);
        if (commandable(ctx, other)) peo_task_gang_face(other->ref, a->ref);
        scene.inspect.contact_seen = both_visible(ctx,p);
        a->step = 2;
        a->order_ms = ctx->now_ms;
    } else if (ctx->now_ms - a->order_ms >= (theft ? 350U : 2300U)) {
        if (peo_dist_sq(p[0]->pos,p[1]->pos) > 6.25f ||
            !peo_ent_has_los(a->ref,other->ref)) return -1;
        scene.inspect.contact = p[0]->pos;
        if (both_visible(ctx,p)) scene.inspect.contact_seen = 1;
        a->order_ms = ctx->now_ms;
        peo_task_gang_run_to(a->ref, away(p[0]->pos, p[1]->pos, theft ? 33.f : 15.f));
        if (commandable(ctx, other)) {
            if (theft) peo_task_go_to_entity(other->ref, a->ref, 5200, 2.f, 2.f);
            else peo_task_gang_run_to(other->ref, away(p[1]->pos, p[0]->pos, 12.f));
        }
        a->step = 3;
    }
    return 1;
}

static int foot(const PeoFrameCtx *ctx, const PeoPedSnap **p, uint32_t age) {
    Actor *a = scene.actors;
    if (a->step == 3 && (scene.id == CO_BAG_SNATCH || scene.id == CO_DEALING)) {
        inspect_exchange(ctx,p);
        return 1;
    }
    if (a->handed || p[0]->in_vehicle || !commandable(ctx, a)) return 1;
    PeoEntityRef r = a->ref;
    PeoVec3 pos = p[0]->pos;
    switch (scene.id) {
        case CO_BAG_SNATCH: case CO_DISTURBANCE: case CO_DEALING:
            return street_pair(ctx, p, age);
        case CO_SHOPLIFT:
            if (!a->step) peo_task_gang_run_to(r, away(pos, scene.site, 26.f));
            else return 1;
            break;
        case CO_DRUNK:
            if (a->step >= 5 || (a->step && ctx->now_ms - a->order_ms < 3300U)) return 1;
            if (a->step % 2) peo_task_stand_still(r, 2700);
            else peo_task_gang_run_to(r, offset(pos, (float)(scene.seed % 6), 3.f,
                                                a->step == 2 ? -3.f : 3.f));
            break;
        case CO_SUSPICIOUS:
            if (!a->step) peo_task_stand_still(r, 13000);
            else if (a->step == 1) {
                PeoEntityRef officer = nearby_officer(ctx,pos,15.f);
                if (!peo_ref_valid(officer)) return 1;
                peo_task_gang_face(r,officer);
            } else return 1;
            break;
        case CO_WEAPON: {
            if (a->step) return 1;
            int ready = equip(a, K17, ctx->now_ms);
            if (ready < 1) return ready;
            peo_task_stand_still(r, 9000);
            break;
        }
        case CO_TRESPASS:
            if (!a->step) peo_task_gang_run_to(r, scene.site);
            else if (a->step == 1 && (peo_dist_sq(pos, scene.site) < 16.f || age > 6200U))
                peo_task_stand_still(r, 18000);
            else return 1;
            break;
        default: return -1;
    }
    ++a->step;
    a->order_ms = ctx->now_ms;
    return 1;
}

/* Team counts are supplied by the catalogue. Separate factions per side
 * let the existing accomplice logic distinguish enemies from allies. */
typedef struct Formation {
    uint8_t officers, spacing, spread;
    uint32_t weapons[4];
} Formation;
static const Formation formations[CO_COUNT] = {
    [CO_GANG_CROSSFIRE] = {0, 10, 4, {K17, PD90, K17, PD90}},
    [CO_PARKING_AMBUSH] = {1, 12, 5, {KVGA, K17, PD90, K17}},
    [CO_GANG_RECKONING] = {0, 15, 3, {DUKE, K17, PD90, K17}},
    [CO_GAS_EXCHANGE] = {0, 14, 4, {PD90, K17, K17, KVGA}},
    [CO_SHOP_HOLD_UP] = {1, 11, 3, {K17, KVGA, PD90, K17}},
    [CO_WORKSHOP_CLASH] = {0, 18, 3, {KVGA, PD90, K17, DUKE}},
    [CO_BAR_EXCHANGE] = {0, 9, 4, {K17, K17, PD90, K17}},
    [CO_BANK_ALERT] = {1, 19, 4, {DUKE, PD90, KVGA, K17}},
    [CO_STREET_CLASH] = {0, 16, 5, {PD90, K17, DUKE, K17}},
    [CO_OFFICERDOWN] = {1, 11, 3, {DUKE, PD90, KVGA, K17}},
    [CO_PATROL_AMBUSH] = {2, 14, 4, {DUKE, PD90, KVGA, K17}},
    [CO_SWAT_ASSIST] = {3, 21, 4, {DUKE, PD90, KVGA, DUKE}},
};

static uint64_t gang_model(int team, int index) {
    static const uint8_t groups[] = {PEO_FACTION_M7, PEO_FACTION_FINAL_CHAPTER,
                                    PEO_FACTION_SAN4SAN, PEO_FACTION_BLACK_MOTH};
    uint8_t faction = groups[(scene.seed + team) % 4];
    return g_faction_peds[faction][index % 3];
}

static int spawn_point(const PeoFrameCtx *ctx, int side, int index, int count, PeoVec3 *out) {
    const Formation *f = &formations[scene.id];
    float along = scene.walkups ? index * 3.f : (side ? 0.5f : -0.5f) * f->spacing;
    float across = scene.walkups ? 3.f : (index - (count-1) * 0.5f) * f->spread;
    for (int attempt = 0; attempt < 7; ++attempt) {
        /* A road node supplies a known surface, not an arbitrary map elevation. */
        PeoVec3 pos = offset(scene.point, scene.heading,
                             along + (side || scene.walkups ? 1 : -1) * attempt * 2.f, across);
        if (!(peo_dist_sq(pos, ctx->player_pos) >= 144.f)) continue;
        int clear = 1;
        for (int i = 0; i < ctx->ped_count; ++i) {
            const PeoPedSnap *p = &ctx->peds[i];
            if (peo_dist_sq(pos, p->pos) < (p->in_vehicle ? 16.f : 3.f)) { clear = 0; break; }
        }
        if (clear) { *out = pos; return 1; }
    }
    return 0;
}

static int setup_failure(const char *reason) {
    peo_logf("[Scene] setup_failed kind=%d ready=%d reason=%s tag=%u request=%u",
             scene.id, scene.count, reason, (unsigned)scene.queue.tag, scene.queue.raw_handle);
    return -1;
}

static int prepare_cast(const PeoFrameCtx *ctx) {
    const PeoCalloutDef *def = &peo_callouts[scene.id];
    int total = scene.walkups ? scene.walkups : def->team_a + def->team_b + formations[scene.id].officers;
    if (total > CAST_MAX || total <= def->team_a) return setup_failure("composition");
    if (ctx->now_ms - scene.start_ms > SETUP_MS) return setup_failure("timeout");
    if (peo_dist_sq(ctx->player_pos, scene.point) > 22500.f) return setup_failure("out_of_range");
    if (scene.count == total) return 1;
    int side = !scene.walkups && scene.count >= def->team_a;
    int police = side && !def->team_b;
    int index = side ? scene.count - def->team_a : scene.count;
    uint64_t model = scene.walkups ? scene.walkup_model :
                     police ? (scene.id == CO_SWAT_ASSIST ? 0x805B0BB8D215893FULL
                                                         : 0x905A787467808668ULL) :
                              gang_model(side, index + scene.retries);
    if (!scene.queue.active) {
        /* Exactly one in-flight spawn across all scenes, including a late
         * arrival on a draining slot. Never race to claim the same new ped. */
        for (unsigned i=0; i<PEO_SCENE_CAP; ++i)
            if (scenes[i].queue.active) return 0;
        PeoVec3 pos;
        int count = scene.walkups ? total : side ? total - def->team_a : def->team_a;
        if (!spawn_point(ctx, side, index, count, &pos)) return 0;
        float h = scene.heading;
        if (side) h += h < 0 ? 3.141593f : -3.141593f;
        int rc = peo_async_ped_start(&scene.queue, ctx, model, pos, h,
                                     police ? PEO_DUTY_BUDDY_TAG : SCENE_SPAWN_TAG, 0);
        return rc < 0 ? setup_failure("invalid_request") : 0;
    }
    PeoEntityRef ref;
    void *ptr;
    int rc = peo_async_ped_poll(&scene.queue, ctx, &ref, &ptr);
    if (!rc) return 0;
    if (rc < 0) {
        /* 枪战场景已有至少 2 名就位人员时直接开战，避免单名刷人异常导致整场流产 */
        if (family() == CO_SHOOTOUT && scene.count >= 2) {
            peo_logf("[Scene] partial_cast kind=%d ready=%d/%d, starting firefight", scene.id, scene.count, total);
            for (int i = 0; i < scene.count; ++i) scene.actors[i].seen_ms = ctx->now_ms;
            scene.start_ms = ctx->now_ms;
            return 1;
        }
        /* A submitted request may still materialize. Never double-spawn it. */
        if (scene.queue.spawn_sent) return setup_failure("unmatched_spawn");
        if (++scene.retries > 2) return setup_failure("model_or_queue");
        peo_logf("[Scene] retry kind=%d actor=%d attempt=%u", scene.id, scene.count+1,
                 (unsigned)scene.retries);
        return 0;
    }
    if (!ptr || protected_ref(ctx, ref) || resolve(ref, 0) != ptr || callout_scene_has_actor(ref) ||
        peo_ent_model(ref) != model || !peo_entity_slot(ptr)) return setup_failure("identity");
    scene.retries = 0;
    Actor *a = &scene.actors[scene.count++];
    *a = (Actor){.ref=ref, .model=model, .slot=peo_entity_slot(ptr), .owned=1,
                 .suspect=scene.walkups ? index == 0 : !police, .officer=police, .seen_ms=ctx->now_ms};
    if (peo_ent_is_dead(ref) || !!peo_ped_is_cop_fast(ptr, ref) != police)
        return setup_failure("wrong_role");
    if (scene.walkups && (!peo_ped_is_human(ref) || peo_ped_is_armed(ref,7) ||
        !civilian_role(ctx,ref,scene.walkup_group,1))) {
        peo_logf("[Scene] role kind=%d model=%llX base=%X current=%X source=%X",
                 scene.id,(unsigned long long)model,peo_ped_get_default_rel_group(ref),
                 peo_ped_get_rel_group(ref),scene.walkup_group);
        return setup_failure("walkup_role");
    }
    peo_logf("[Scene] actor kind=%d ready=%d/%d slot=0x%X cop=%d", scene.id,scene.count,total,a->slot,police);
    if (police && scene.id != CO_OFFICERDOWN)
        peo_ped_set_armour(ref, scene.id == CO_SWAT_ASSIST ? 100 : 40);
    if (!police && peo_task_can_issue(ref)) peo_task_stand_still(ref, 18000);
    if (scene.count == total) {
        /* The first actor may already be seconds old. Let all enter the
         * normal snapshot before counting a missed frame or timing a task. */
        for (int i=0; i<total; ++i) scene.actors[i].seen_ms = ctx->now_ms;
        scene.start_ms = ctx->now_ms;
    }
    return 0;
}

/* A and B engage each other, not unrelated passersby. A one-sided encounter
 * uses its responding officers. The engine alone directs the police. */
static int shootout(const PeoFrameCtx *ctx, const PeoPedSnap **p) {
    const PeoCalloutDef *def = &peo_callouts[scene.id];
    int active = 0, missing = 0, lead = -1, pending = 0, ready = 0;
    int sides = 0, busy = 0;
    for (int i = 0; i < scene.count; ++i) {
        Actor *a = &scene.actors[i];
        if (a->gone) continue;
        if (!p[i]) { if (!a->officer) ++missing; continue; }
        if (!p[i]->is_cuffed) {
            sides |= i < def->team_a ? 1 : 2;
            if (p[i]->is_being_arrested || peo_is_suspect_in_arrest_session(a->slot) ||
                peo_ped_is_shooting(a->ref) || peo_ped_is_in_combat(a->ref)) busy = 1;
        }
        if (a->officer) {
            if ((!scene.started || a->weapon) && !a->armed && !peo_ped_is_in_combat(a->ref))
                equip(a, scene.id == CO_SWAT_ASSIST ? DUKE : K17, ctx->now_ms);
            continue;
        }
        if (p[i]->is_cuffed) continue;
        if (a->armed || (!scene.started && peo_ped_is_in_combat(a->ref))) ready = 1;
        if (lead < 0 || i == scene.lead) lead = i;
        ++active;
        if (a->handed || p[i]->is_being_arrested ||
            peo_is_suspect_in_arrest_session(a->slot)) continue;
        if (a->armed && !peo_ped_has_weapon(a->ref, a->weapon)) {
            /* Don't rearm or redirect a disarmed person. They are still
             * alive and unsecured until custody or a confirmed death. */
            a->handed = 1;
            continue;
        }
        if (peo_ref_valid(a->opponent)) {
            int prev = member_index(a->opponent);
            /* A unit that already has a live target never gets retasked. */
            if (prev < 0 || (p[prev] && !p[prev]->is_cuffed && !p[prev]->is_being_arrested))
                continue;
        }
        if (!commandable(ctx, a)) continue;
        int side = i >= def->team_a;
        int start = side ? 0 : def->team_a;
        int size = side ? def->team_a : scene.count - start;
        PeoEntityRef target = {0};
        for (int j = 0; j < size; ++j) {
            int k = start + (i + j) % size;
            if (p[k] && !p[k]->is_cuffed && !p[k]->is_being_arrested &&
                !peo_is_suspect_in_arrest_session(p[k]->slot)) {
                target = p[k]->ref;
                break;
            }
        }
        if (!peo_ref_valid(target)) target = nearby_officer(ctx, p[i]->pos, 35.f);
        int armed = equip(a, formations[scene.id].weapons[i % 4], ctx->now_ms);
        if (armed < 0) {
            /* An unavailable weapon must not cancel the other live fighters. */
            peo_logf("[Scene] equip_failed kind=%d slot=0x%X",scene.id,a->slot);
            a->handed = 1;
            continue;
        }
        if (!armed) ++pending;
        if (armed > 0) ready = 1;
        if (armed > 0 && peo_ref_valid(target)) {
            peo_task_combat_ped(a->ref, target);
            a->opponent = target;
        }
    }
    if (!active) return missing ? -1 : (scene.started ? 2 : -1);
    /* If one side has been neutralized and the surviving side has disengaged,
     * the encounter ends by itself. This is not a custody or LAW receipt. */
    if (scene.started && !missing && sides != 3 && !busy) {
        if (!scene.quiet) { scene.quiet = 1; scene.phase_ms = ctx->now_ms; }
        else if (ctx->now_ms - scene.phase_ms >= 2000U) return 2;
    } else scene.quiet = 0;
    scene.lead = lead;
    if (scene.started || ready) return 1;
    return pending || ctx->now_ms - scene.start_ms < MISSING_MS ? 0 : setup_failure("no_armed_actor");
}

static int step_scene(const PeoFrameCtx *ctx, PeoEntityRef controlled) {
    if (!playable(ctx) || ctx->mission_suspended ||
        !peo_ref_equal(scene.owner, ctx->player_ref)) return -1;
    int owned = member_index(controlled);
    if (owned >= 0) scene.actors[owned].handed = 1;
    if (scene.checked && ctx->now_ms - scene.last_ms < STEP_MS) return scene.started;
    scene.last_ms = ctx->now_ms;
    scene.checked = 1;
    if ((family() == CO_SHOOTOUT || scene.walkups) && !scene.started) {
        int rc = prepare_cast(ctx);
        if (rc < 1) return rc;
    }
    scene.inspect.guiding = 0;
    const PeoPedSnap *p[CAST_MAX] = {0};
    for (int i = 0; i < scene.count; ++i) {
        Actor *a = &scene.actors[i];
        p[i] = sample(ctx, a);
        if (p[i] || a->gone) continue;
        if (ctx->now_ms - a->seen_ms <= MISSING_MS) {
            if (family() != CO_SHOOTOUT) clear_guide();
            return scene.started;
        }
        /* A single missing fighter cannot cancel a live firefight. Never
         * count a missing hostile as dead or in custody at clearance. */
        if (family() != CO_SHOOTOUT && i == 0) return setup_failure("lost_subject");
    }
    if (family() != CO_SHOOTOUT && scene.actors[0].gone) return 2;
    if (family() != CO_SHOOTOUT && !p[0]) return -1;
    uint32_t age = ctx->now_ms - scene.start_ms;
    int result;
    switch (family()) {
        case CO_VEHICLE: result = traffic(ctx, p, age); break;
        case CO_FOOT:
            result = foot(ctx, p, age);
            if (result == 1) guide_foot(ctx,p);
            break;
        case CO_CRASH: result = crash(ctx, p, age); break;
        case CO_SHOOTOUT: result = shootout(ctx, p); break;
        default: return -1;
    }
    if (!scene.inspect.guiding) clear_guide();
    if (result == 1) scene.started = 1;
    return result;
}

int callout_scene_tick(const PeoFrameCtx *ctx, PeoEntityRef controlled) {
    if (!selected || !scene.id || scene.draining) return -1;
    if (scene.terminal) return scene.terminal;
    int state = step_scene(ctx,controlled);
    if (state < 0 || state == 2) {
        scene.terminal = (int8_t)state;
        if (playable(ctx)) clear_guide();
    }
    return state;
}
