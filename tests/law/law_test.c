/* Compile the real scripts against a simulated entity pool. No game code runs. */
#include <assert.h>
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#if defined(_MSC_VER) && !defined(__clang__)
#define __attribute__(x)
#endif
#include "game_api.h"
#include "mod_callvcpd.h"

static PeoFrameCtx frame;
static PeoControlPage page;
PeoSharedArrestSlot g_peo_shared_arrests[PEO_MAX_ARREST_SLOTS];
static PeoEntityRef car = {99, 1}, seated;
static float car_speed = 3.f;
static float traffic_car_y;
static PeoEntityRef traffic_cruiser, cruiser_driver;
static int parked_queries;
static int dispatches[16], reports, clears, raises, scanner, tasks, drives, created, removed;
static int prepare_count, prepare_fault, intake_count;
static int hostile, area_tasks, target_slot, settled, settled_cop, recovery;
static int busy, seat_free, models_released, cars_released, canceled, gave_up_ped, valid_world;
static uint32_t color, crime;
static PeoVec3 blip_pos, circle_pos[128];
static int circle_live[128], refused_circles;
static int warnings, anchor, position_updates, down_checks;
static PeoVec3 updated_pos;
static PeoVec3 exit_pos;
static PeoEntityRef warned;
PeoEntityRef mod_callvcpd_anchor_at(unsigned index, PeoVec3 *center) {
    *center = (PeoVec3){0};
    return anchor && !index ? (PeoEntityRef){100, (uint32_t)anchor} : (PeoEntityRef){0};
}
static PeoEntityRef shield_removed;
static PeoEntityRef shield_reaction_owner;
static unsigned shield_reaction_calls, shield_strong_calls;
static int shield_ignore, shield_suppress, shield_action, shield_clears;
static int mock_gang_active;
int mod_gang_hit_is_active(void) { return mock_gang_active; }
void peo_player_clear_wanted(PeoEntityRef ref) { (void)ref; ++shield_clears; }
void peo_law_set_all_police_ignore_ped(PeoEntityRef ped, int ignore) {
    if (!ignore) shield_removed = ped;
    shield_ignore = ignore;
    ++shield_strong_calls;
}
void peo_law_suppress_reactions_to_ped(PeoEntityRef ped, int suppress) {
    shield_reaction_owner = ped;
    shield_suppress = suppress;
    ++shield_reaction_calls;
}
void peo_law_set_wanted_action_ignored(PeoEntityRef ped, int ignore) {
    (void)ped;
    shield_action = ignore;
    ++shield_strong_calls;
}
static float mock_heading;
enum { REPORT_UNSET, REPORT_SEARCH, REPORT_SPOTTED };
typedef struct MockPed {
    _Alignas(16) PeoPedSnap *p;
    uintptr_t owner;
    uint32_t incident, jurisdiction;
    int stars, armed, shooting, spotted, knocked, damaged_by, nonhuman, fleeing, forbidden;
    int occluded, fighting, interior;
    int crew, melee_weapon, jacking;
    int observed_action, stolen, plate_checks;
    int native_case, stunned, ragdoll, getting_up;
    int initial_report_mode;
    int arresting, task_clears;
    float speed;
    int on_screen;
    uint32_t rel_group;
    uint64_t gang_model;
    int released_faction, model_reads, invalidate_on_model;
    PeoEntityRef victim, vehicle, grappler;
} MockPed;
_Static_assert(offsetof(MockPed, owner) == OFF_C4A_OWNER_PED, "mock owner offset");
static MockPed entities[16];
static struct {
    uint8_t padding[OFF_INCIDENT_TARGET_HANDLE];
    uint32_t target;
} incident;
static int missing_incident, interrupt_reinforce;
static uint32_t alternate_target;
static int delay_dispatch;
static void *resolve_incident(uint32_t id) {
    if (missing_incident) return NULL;
    for (uint32_t i = 1; i < 16; ++i) {
        if (!entities[i].p || entities[i].incident != id) continue;
        incident.target = alternate_target ? alternate_target : i;
        return &incident;
    }
    return NULL;
}
static int targets(uint32_t h, const void *ped) {
    if (h == car.lo) return ped == &car;
    return h && h < 16 && ped == &entities[h];
}
static MockPed *entity(PeoEntityRef ref) {
    assert(valid_world && ref.lo && ref.lo < 16);
    return &entities[ref.lo];
}
static void disperse(PeoEntityRef ref, PeoVec3 dest) {
    if (ref.lo && ref.lo < 16 && entities[ref.lo].stars > 0) return;
    ++warnings;
    warned = ref;
    exit_pos = dest;
}
static PeoPedSnap *add(int i, float y, int cop) {
    PeoPedSnap *p = &frame.peds[frame.ped_count++];
    entities[i].p = p;
    entities[i].owner = (uintptr_t)&entities[i] | 3U;
    entities[i].jurisdiction = 1;
    p->ptr = &entities[i];
    p->slot = (uint32_t)i;
    p->ref = (PeoEntityRef){(uint64_t)i, 1};
    p->is_cop = (uint8_t)cop;
    p->pos.y = y;
    return p;
}
static void wanted(unsigned i, int stars, uint32_t id) {
    MockPed *m = &entities[i];
    m->stars = stars;
    m->p->wanted_level = (uint8_t)stars;
    m->incident = m->p->incident_id = id;
}
static int exists(PeoEntityRef ref) {
    assert(valid_world);
    return peo_ref_equal(ref, car) || (ref.lo && ref.lo < 16 && entity(ref)->p &&
                                     peo_ref_equal(entity(ref)->p->ref, ref));
}
static unsigned paired_sight_calls;
static unsigned witness_space[16], invalidated_slot, invalidate_at_space, witness_damage, officer_submit;
int32_t peo_ent_interior(PeoEntityRef ref) {
    if (page.tel.script_stage == PEO_STAGE_WITNESS_SPACE && page.tel.sample_other == ref.lo) {
        ++witness_space[page.tel.sample_actor];
        invalidated_slot = invalidate_at_space;
    }
    return entity(ref)->interior;
}
static int mock_sight(PeoEntityRef a, PeoEntityRef b) {
    ++paired_sight_calls;
    /* No civilian collection stage can make a paired LOS call,
     * even for the player as victim. Police and duty-player sight remain separate. */
    assert(page.tel.script_stage != PEO_STAGE_WITNESS_SPACE &&
           page.tel.script_stage != PEO_STAGE_WITNESS_LOS &&
           page.tel.script_stage != PEO_STAGE_WITNESS_FACING &&
           page.tel.script_stage != PEO_STAGE_WITNESS_PICK);
    return entity(a)->occluded != (int)b.lo;
}
static int mock_damaged(PeoEntityRef victim, PeoEntityRef attacker) {
    if (page.tel.script_stage == PEO_STAGE_WITNESS_DAMAGE) {
        assert(page.tel.sample_actor == attacker.lo && page.tel.sample_other == victim.lo);
        ++witness_damage;
    }
    return entity(victim)->damaged_by == (int)attacker.lo;
}
static int spawn_start(PeoAsyncPedSpawn *r) {
    if (busy) return 0;
    r->active = 1;
    return 1;
}
static int spawn_poll(PeoAsyncPedSpawn *r, PeoEntityRef *ref, void **ptr) {
    assert(r->active);
    *ref = entities[2].p->ref;
    *ptr = &entities[2];
    r->active = 0;
    return 1;
}
static uint32_t styles[128];
static uint32_t modifiers[128];
static float radii[128];
static int add_circle(uint32_t style, PeoVec3 pos, float radius) {
    if (refused_circles) { --refused_circles; return 0; }
    ++created;
    assert(created < 128);
    styles[created] = style;
    radii[created] = radius;
    circle_live[created] = 1;
    blip_pos = circle_pos[created] = pos;
    return created;
}
enum ReportFault { NO_FAULT, GONE, NEW_REF, NEW_PTR, NEW_SLOT, DEAD, NO_COMPONENT, NEW_CASE, NEW_COMPONENT };
static enum ReportFault fault;
static int missing_component, replaced_ptr, replaced_component;
static void *resolve(const PeoEntityRef *ref) {
    if (!exists(*ref)) return NULL;
    if (peo_ref_equal(*ref, car)) return &car;
    return replaced_ptr ? &entities[3] : entity(*ref);
}
int peo_ped_snapshot_current(const PeoPedSnap *p) {
    return p && p->slot && p->slot != invalidated_slot && p->ptr &&
           resolve(&p->ref) == p->ptr && ((MockPed *)p->ptr)->p->slot == p->slot;
}
int peo_veh_is_police_ptr(void *ptr, PeoEntityRef ref) {
    return ptr && ptr == resolve(&ref) && (peo_ref_equal(ref, car) || peo_ref_equal(ref, traffic_cruiser));
}
int peo_find_police_vehicles(PeoVec3 center, float radius, PeoEntityRef *out, int capacity) {
    ++parked_queries;
    if (!peo_ref_valid(traffic_cruiser) || capacity < 1) return 0;
    out[0] = traffic_cruiser;
    return 1;
}
static MockPed *mock_c4a(uint32_t slot) {
    if (slot == 2 && missing_component) return NULL;
    return &entities[slot == 2 && replaced_component ? 3 : slot];
}
static uint32_t incident_id(MockPed *m) { return m ? m->incident : PEO_INCIDENT_NONE; }
static int wanted_level(MockPed *m) { return m ? m->stars : 0; }
static void interrupt_report(MockPed *m) {
    switch (fault) {
        case GONE: m->p = NULL; break;
        case NEW_REF: ++m->p->ref.hi; break;
        case NEW_PTR: replaced_ptr = 1; break;
        case NEW_SLOT: m->p->slot = 3; break;
        case DEAD: m->p->is_dead = 1; break;
        case NO_COMPONENT: missing_component = 1; break;
        case NEW_CASE: m->incident = 901; break;
        case NEW_COMPONENT:
            replaced_component = 1;
            entities[3].stars = 1;
            entities[3].incident = 902;
            break;
        case NO_FAULT: break;
    }
}
static int incapacitated(PeoEntityRef ref) {
    ++down_checks;
    MockPed *m = entity(ref);
    if (interrupt_reinforce) interrupt_report(m);
    return m->knocked;
}
static int prepare_law(MockPed *m) {
    if (page.tel.script_stage == PEO_STAGE_OFFICER_REPORT) {
        assert(page.tel.sample_actor == m->p->slot && !page.tel.sample_other);
        ++officer_submit;
    }
    ++prepare_count;
    if (prepare_fault == 1 || prepare_fault == 17) return 0;
    if (prepare_fault == 2) ++m->p->ref.hi;
    if (prepare_fault == 3) ++entities[3].p->ref.hi;
    if (prepare_fault == 4) m->incident = 199;
    if (prepare_fault == 5) m->native_case = 1;
    if (prepare_fault == 6) m->owner = (uintptr_t)&entities[3];
    if (prepare_fault == 7) m->stars = 1;
    if (prepare_fault == 8) m->p->is_cop = 1;
    if (prepare_fault == 9) m->p->is_cuffed = 1;
    if (prepare_fault == 10) m->p->is_being_arrested = 1;
    if (prepare_fault == 11) m->nonhuman = 1;
    if (prepare_fault == 12) invalidated_slot = m->p->slot;
    return 1;
}
static void raise_stars(MockPed *p, int stars);
static int wander(PeoEntityRef ref, PeoEntityRef vehicle, float speed) {
    assert(peo_ref_equal(ref, seated) && peo_ref_equal(car, vehicle) && speed >= 20.0f);
    return ++drives;
}

static int mock_rel_calls, mock_rel_last, mock_damage_clears, mock_temp_actions, mock_veh_exits;
static uint32_t mock_rel_g1, mock_rel_g2;
static int mock_rel_cop_to_player = 3;
static void mock_set_rel_between(int rel, uint32_t g1, uint32_t g2) {
    ++mock_rel_calls;
    mock_rel_last = rel;
    mock_rel_g1 = g1;
    mock_rel_g2 = g2;
    if (g1 == 0xC0900001U && g2 == PEO_REL_PLAYER) mock_rel_cop_to_player = rel;
}
static void mock_clear_damage(PeoEntityRef ref) {
    ++mock_damage_clears;
    entity(ref)->damaged_by = 0;
}

static int mock_hold_mode;
static int32_t mock_gang_order_id;
static int mock_max_wanted = 5, mock_police_ignore, mock_suppress_crime, mock_rel_affects_wanted = 1;
void peo_player_set_max_wanted(int max_stars) { mock_max_wanted = max_stars; }
void peo_ped_set_rel_group_affects_wanted(uint32_t g, int a) { (void)g; mock_rel_affects_wanted = a; }
void peo_player_set_police_ignore(PeoEntityRef p, int ignore) { (void)p; mock_police_ignore = ignore; }
void peo_player_suppress_crime_this_frame(PeoEntityRef p) { (void)p; ++mock_suppress_crime; }
void peo_veh_set_influences_wanted(PeoEntityRef v, int inf) { (void)v; (void)inf; }
float peo_veh_get_engine_health(PeoEntityRef v) { (void)v; return 1000.f; }
void peo_task_flee_ped(PeoEntityRef p, PeoEntityRef t, int ft, int ms) { (void)p; (void)t; (void)ft; (void)ms; }
void peo_veh_set_cheat_power(PeoEntityRef v, float m) { (void)v; (void)m; }
void peo_veh_modify_top_speed(PeoEntityRef v, float pct) { (void)v; (void)pct; }
void peo_ped_set_driver_ability(PeoEntityRef p, float v) { (void)p; (void)v; }
void peo_ped_set_driver_aggr(PeoEntityRef p, float v) { (void)p; (void)v; }
void peo_task_set_drive_cruise_speed(PeoEntityRef p, float s) { (void)p; (void)s; }
void peo_task_set_drive_style(PeoEntityRef p, uint32_t st) { (void)p; (void)st; }
int mod_gang_hit_is_hold_mode(void) { return mock_hold_mode; }
int32_t mod_gang_hit_order_id(void) { return mock_gang_order_id; }
int peo_ent_on_screen(PeoEntityRef ref) { return exists(ref) && !peo_ref_equal(ref, car) && entity(ref)->on_screen; }
float peo_fabsf(float x) { return x < 0.0f ? -x : x; }
float peo_sqrtf(float x) { return sqrtf(x); }
static int duty_phone_busy, duty_gang_call;
int mod_interact_is_calling(void) { return duty_phone_busy; }
int32_t mod_interact_gang_order_id(void) { return duty_gang_call; }
#define peo_ctrl() (&page)
#define peo_memset memset
#define peo_memcpy memcpy
#define peo_snprintf snprintf
#define peo_sqrtf sqrtf
static char receipt_log[256];
static void capture_receipt(const char *format, ...) {
    if (!strstr(format, "[Law] suspect_unconfirmed ")) return;
    va_list ap;
    va_start(ap, format);
    vsnprintf(receipt_log, sizeof(receipt_log), format, ap);
    va_end(ap);
}
#define peo_logf capture_receipt
#define peo_set_status(...) ((void)0)
#define peo_hud_show_text(...) ((void)0)
static unsigned report_notices;
static int report_hud_busy, report_chinese;
int peo_language_chinese(void) { return report_chinese; }
static const char *last_report_notice;
int peo_hud_try_notice(const char *text) {
    assert(text && *text);
    if (report_hud_busy) return 0;
    ++report_notices;
    last_report_notice = text;
    return 1;
}
#define peo_ent_exists exists
#define peo_resolve_entity_ref resolve
#define peo_entity_slot(ptr) (((MockPed *)(ptr))->p->slot)
#define peo_is_virtual_anchor_slot(slot) 0
#define peo_is_gang_member_slot(slot) (entities[(slot)].crew)
#define peo_is_cop_in_arrest_session(slot) (g_peo_shared_arrests[0].active && g_peo_shared_arrests[0].cop_slot == (slot))
#define peo_is_suspect_in_arrest_session(slot) (g_peo_shared_arrests[0].active && g_peo_shared_arrests[0].suspect_slot == (slot))
#define peo_get_c4a(slot) mock_c4a(slot)
#define peo_get_c40(slot) (prepare_fault == 17 ? NULL : &entities[(slot)])
#define peo_c4a_get_incident_id(ptr) incident_id(ptr)
#define peo_c4a_get_wanted_level(ptr) wanted_level(ptr)
#define peo_c4a_get_jurisdiction(ptr) (((MockPed *)(ptr))->jurisdiction)
#define peo_incident_resolve resolve_incident
#define peo_incident_targets targets
#define peo_c4a_can_arrest(ptr) (!((MockPed *)(ptr))->forbidden)
#define peo_ensure_npc_law_components(ptr) prepare_law(ptr)
#define peo_submit_report_crime(r,pos,hash) do { \
    if ((hash) == PEO_CRIME_DISCHARGE_GUN) { \
        assert((r).lo == 2 && (pos).y == 2); ++intake_count; \
    } else { \
        assert(recovery == 1 && (r).lo == 2 && (hash) == 123 && (pos).y == 2); ++recovery; \
    } \
} while (0)
#define peo_raise_wanted(ptr,level) raise_stars((MockPed *)(ptr),(level))
/* 旧用例允许无模拟回执时模拟派警成功。设定 native_case 后严格核对实际编号。 */
static int mock_case_dispatch(PeoEntityRef ref, int32_t expected, int32_t *used_id) {
    int32_t id = entity(ref)->native_case - 1;
    *used_id = -1;
    if (delay_dispatch || (expected >= 0 && expected != id)) return 0;
    ++dispatches[ref.lo];
    *used_id = id;
    return 1;
}
#define peo_law_request_case_dispatch mock_case_dispatch
#define peo_clear_wanted(ptr,ref) (++clears)
static void mock_scanner_apply(int active) {
    scanner = active;
    if (active && prepare_fault == 13) entities[2].native_case = 1;
    if (active && prepare_fault == 14) entities[2].p->is_cuffed = 1;
    if (active && prepare_fault == 15) replaced_ptr = 1;
}
#define peo_scanner_audio_apply mock_scanner_apply
#define mod_callvcpd_active_anchor_count() anchor
#define peo_law_update_position(ref,pos,expected) \
    ((expected) >= 0 && (expected) != entity(ref)->native_case - 1 ? 0 : (updated_pos = (pos), ++position_updates))
#define peo_task_gang_run_to disperse
#define peo_ent_is_dead(ref) (!peo_ref_equal((ref), car) && entity(ref)->p->is_dead)
#define peo_ent_heading(ref) mock_heading
#define peo_ent_coords(ref) (peo_ref_equal((ref), car) ? (PeoVec3){0.f,traffic_car_y,0.f} : entity(ref)->p->pos)
#define peo_ent_speed(ref) (peo_ref_equal((ref),car) ? car_speed : (entity(ref)->fleeing ? 3.f : entity(ref)->speed))
#define peo_ped_incapacitated(ctx,ref) incapacitated(ref)
#define peo_ped_down_recovery(ctx,ref) (entity(ref)->stunned ? PEO_RECOVERY_STUN : PEO_RECOVERY_NONE)
#define peo_ent_has_los(a,b) mock_sight(a,b)
#define peo_ent_damaged_by mock_damaged
#define peo_ent_clear_last_damage mock_clear_damage
#define peo_ped_is_cop_fast(ptr,ref) (entity(ref)->p->is_cop)
#define peo_ped_is_fatally_injured(ref) 0
#define peo_ped_is_cuffed(ref) (entity(ref)->p->is_cuffed)
#define peo_ped_is_being_arrested(ref) (entity(ref)->p->is_being_arrested)
#define peo_ped_is_arresting_any(ref) (entity(ref)->arresting)
#define peo_ped_is_in_combat(ref) (entity(ref)->fighting != 0)
#define peo_ped_in_combat_with(a,b) (entity(a)->fighting == (int)(b).lo)
#define peo_ped_is_shooting(ref) (entity(ref)->shooting)
#define peo_ped_is_jacking(ref) (entity(ref)->jacking)
#define peo_ped_is_in_melee(ref) peo_ref_valid(entity(ref)->victim)
#define peo_ped_get_melee_target(ref) (entity(ref)->victim)
#define peo_ped_is_human(ref) (!entity(ref)->nonhuman)
#define peo_ped_is_armed(ref,flag) ((flag) == 1 ? entity(ref)->melee_weapon : entity(ref)->armed)
#define peo_ped_is_fleeing(ref) (entity(ref)->fleeing)
#define peo_ped_is_spotted_by_law(ref) (entity(ref)->spotted)
#define peo_law_get_wanted_incident(ref) (entity(ref)->native_case - 1)
#define peo_ped_is_stunned(ref) (entity(ref)->stunned)
#define peo_ped_was_knocked_out(ref) (entity(ref)->knocked)
#define peo_ped_is_ragdoll(ref) (entity(ref)->ragdoll)
#define peo_ped_is_getting_up(ref) (entity(ref)->getting_up)
#define peo_ped_grappler(ref) (entity(ref)->grappler)
#define peo_ped_get_vehicle(ref) (entity(ref)->vehicle)
#define peo_ped_is_in_any_vehicle(ref) peo_ref_valid(entity(ref)->vehicle)
#define peo_veh_ped_in_seat(v,s) (peo_ref_valid(traffic_cruiser) && peo_ref_equal(v, traffic_cruiser) ? cruiser_driver : seated)
#define peo_ped_get_rel_group(ref) (entity(ref)->rel_group ? entity(ref)->rel_group : PEO_REL_CIVMALE)
#define peo_ped_get_rel_between_peds(a,b) (hostile ? 5 : ((entity(a)->rel_group == 0xC0900001U || entity(b)->rel_group == 0xC0900001U) ? mock_rel_cop_to_player : 0))
#define peo_ped_set_rel_between mock_set_rel_between
#define peo_ped_set_flee_attr(r,a,e) ((void)0)
#define peo_joaat(key) 0u
#define peo_ped_register_target(a,b) ((void)0)
#define peo_ped_set_wanted_ai_combat_info(ref,key) assert((key) == PEO_COMBAT_INFO_LETHAL && entity(ref)->armed)
static unsigned task_blocked_slot;
#define peo_task_can_issue(ref) ((ref).lo != task_blocked_slot)
#define peo_task_combat_ped(a,b) (target_slot=(int)(b).lo, ++tasks)
#define peo_task_clear(ref) (++entity(ref)->task_clears)
#define peo_task_stand_still(r,ms) (assert(ms == 1200), settled_cop = (int)(r).lo, ++settled)
#define peo_task_combat_hated(a,radius) (++area_tasks, ++tasks)
#define peo_task_veh_drive_wander(ref,veh,speed,style) wander(ref,veh,speed)
#define peo_task_veh_flee_coord(ref,veh,pos,speed) wander(ref,veh,speed)
#define peo_task_veh_temp_action(ref,veh,act,ms) (++mock_temp_actions)
#define peo_task_leave_any_vehicle(ref,d,f) (++mock_veh_exits)
#define peo_blip_add_radius(style,pos,radius) add_circle(style,pos,radius)
#define peo_blip_exists(h) (circle_live[h])
#define peo_blip_remove(h) (assert(circle_live[h]), circle_live[h]=0, ++removed)
#define peo_blip_set_coords(h,pos) (assert(circle_live[h]), blip_pos=circle_pos[h]=(pos))
#define peo_blip_remove_modifier(h,key) do { if (modifiers[(h)] == (key)) modifiers[(h)] = 0; } while (0)
#define peo_blip_add_modifier(h,key) (assert((key) == PEO_BLIP_MOD_BLUE || (key) == PEO_BLIP_MOD_YELLOW), modifiers[(h)] = color = (key))
#define peo_rand_u32() 1U
#define peo_rand_range(lo,hi) ((lo)+(hi)-(hi))
#define peo_pick_loaded_civilian_model(ctx) 1ULL
#define peo_path_closest_veh_node(pos,out,hdg) 0
#define peo_async_veh_start(req,key,pos,hdg,now) ((req)->model_key=(key))
#define peo_async_veh_poll(req,now,out) (*(out)=car,1)
#define peo_async_veh_release(req) do { if ((req)->model_key) ++models_released; (req)->model_key=0; } while (0)
#define peo_veh_seat_count(ref) 4
#define peo_ent_set_mission(ref,yes) ((void)0)
#define peo_veh_set_on_ground(ref) ((void)0)
#define peo_veh_set_engine_on(ref,yes) ((void)0)
#define peo_veh_set_no_longer_needed(ref) (++cars_released)
#define peo_ped_set_no_longer_needed(ref) (++gave_up_ped)
#define peo_veh_seat_free(v,s) seat_free
#define peo_ped_set_into_vehicle(...) ((void)0)
#define peo_async_ped_start(req,ctx,key,pos,hdg,tag,n) ((void)(pos),spawn_start(req))
#define peo_async_ped_poll(req,ctx,ref,ptr) spawn_poll(req,ref,ptr)
#define peo_async_ped_cancel(req) do { if ((req)->active) ++canceled; (req)->active=0; } while (0)

static int takeover;
int mod_arrest_other_officer(uint32_t suspect_slot, uint32_t cop_slot) {
    return takeover && suspect_slot == 2 && cop_slot == 3;
}
#include "dispatch_radio.c"
int peo_read_reported_ped(const PeoFrameCtx *ctx, PeoEntityRef ref, const void *actor,
                          uint32_t slot, PeoPedSnap *out) {
    assert(ctx == &frame && !ctx->mission_suspended);
    const PeoPedSnap *p = entity(ref)->p;
    if (!p || p->slot != slot || p->ptr != actor || !peo_ref_equal(p->ref, ref)) return 0;
    *out = *p;
    return 1;
}
#include "law_events.c"
void peo_raise_wanted_report(void *ped, int stars, int police_witness) {
    MockPed *p = ped;
    assert(police_witness == 0 || police_witness == 1);
    p->initial_report_mode = police_witness ? REPORT_SPOTTED : REPORT_SEARCH;
    raise_stars(p, stars);
    if (prepare_fault == 16) p->native_case = 1;
}
static void raise_stars(MockPed *p, int stars) {
    ++raises;
    if (!p->stars) {
        const LawCase *c = find_case(p->p->ref);
        assert(valid_world && scanner == (page.cfg.vcpd_enabled && dispatch_radio_mode() != 2));
        assert(c && c->reported && c->report_slot == p->p->slot);
        ++reports;
        crime = c->crime;
    }
    p->stars = stars;
    interrupt_report(p);
}
#include "crime_evidence.c"
#include "crime_traffic.c"
#include "crime_search.c"
#include "mod_npc_crime.c"
#include "crime_reports.c"
#include "crime_group.c"
#include "patrol_progress.c"
#include "mod_police_ai.c"
#include "mod_pursuit.c"
#undef peo_path_closest_veh_node
static int allow_duty_node;
static int duty_node(PeoVec3 pos, PeoVec3 *out, float *heading) {
    *out = pos;
    *heading = 0;
    return allow_duty_node;
}
#define peo_path_closest_veh_node duty_node
#include "../duty_dependencies.h"
#include "duty_dispatch.c"
#include "mod_duty.c"
#undef peo_path_closest_veh_node
#define peo_path_closest_veh_node(pos,out,hdg) 0
static int ambient_story, ambient_scripted;
int peo_mission_active(void) { return ambient_story; }
int peo_ped_is_ambient(PeoEntityRef ref) { return ref.lo != (unsigned)ambient_scripted; }
uint32_t peo_ped_get_default_rel_group(PeoEntityRef ref) { return PEO_REL_CIVMALE; }
int peo_ped_is_phone_active(PeoEntityRef ref) { return 0; }
uint32_t mod_arrest_active_count(void) { return g_peo_shared_arrests[0].active; }

static void reset(void) {
    paired_sight_calls = 0;
    memset(witness_space, 0, sizeof(witness_space));
    invalidated_slot = invalidate_at_space = witness_damage = officer_submit = 0;
    ambient_story = ambient_scripted = 0;
    peo_law_release_player_shield(&frame);
    mod_duty_reset(NULL);
    mod_callouts_reset(NULL);
    allow_duty_node = duty_phone_busy = duty_gang_call = 0;
    task_blocked_slot = 0;
    report_hud_busy = report_notices = 0;
    report_chinese = 1;
    last_report_notice = NULL;
    prepare_count = prepare_fault = intake_count = 0;
    car_speed = 3.f;
    traffic_car_y = 16.f;
    traffic_cruiser = cruiser_driver = (PeoEntityRef){0};
    parked_queries = 0;
    takeover = 0;
    peo_law_frame_begin(NULL);
    mod_police_ai_init();
    mod_npc_crime_init();
    mod_pursuit_init();
    memset(&page, 0, sizeof(page));
    page.magic = PEO_CTRL_MAGIC;
    peo_config_set_defaults(&page.cfg);
    /* Existing task ownership, pursuit and escape regressions use the legacy dispatcher. */
    page.cfg.pursuit_response_mode = PEO_RESPONSE_LEGACY;
    page.cfg.vcpd_scanner_audio = 1;
    dispatch_radio_init();
    memset(&frame, 0, sizeof(frame));
    memset(entities, 0, sizeof(entities));
    memset(g_peo_shared_arrests, 0, sizeof(g_peo_shared_arrests));
    memset(dispatches, 0, sizeof(dispatches));
    warnings = anchor = position_updates = down_checks = 0;
    fault = NO_FAULT;
    missing_component = replaced_ptr = replaced_component = 0;
    interrupt_reinforce = missing_incident = 0;
    alternate_target = delay_dispatch = 0;
    mock_heading = 0;
    memset(circle_live, 0, sizeof(circle_live));
    memset(styles, 0, sizeof(styles));
    memset(modifiers, 0, sizeof(modifiers));
    shield_ignore = shield_suppress = shield_action = shield_clears = 0;
    shield_reaction_calls = shield_strong_calls = 0;
    mock_gang_active = 0;
    mock_gang_order_id = 0;
    scanner = reports = clears = raises = tasks = drives = created = removed = refused_circles = 0;
    recovery = settled = settled_cop = hostile = area_tasks = target_slot = 0;
    busy = models_released = cars_released = canceled = gave_up_ped = 0;
    seat_free = valid_world = 1;
    seated = (PeoEntityRef){0};
    frame.now_ms = 10000U;
    frame.player_valid = 1;
    PeoPedSnap *player = add(1, 0, 0);
    player->is_player = 1;
    frame.player_ref = player->ref;
    frame.player_ptr = player->ptr;
    add(2, 2, 0);
}
static void tick(uint32_t advance) {
    frame.now_ms += advance;
    peo_law_frame_begin(&frame);
    mod_police_ai_tick(&frame);
    mod_npc_crime_tick(&frame);
    mod_pursuit_tick(&frame);
}

static void test_clear_handoff(void) {
    for (int when = 0; when < 3; ++when) {
        reset();
        peo_law_frame_begin(&frame);
        PeoPedSnap *p = entities[2].p;
        assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
        wanted(2, 1, 812);
        tick(50);
        assert(peo_law_case_owned(p->ref, 812));
        PeoSharedArrestSlot *s = &g_peo_shared_arrests[0];
        *s = (PeoSharedArrestSlot){ .active = 1, .cuffed = 1, .suspect_slot = 2,
                                    .suspect_ref = p->ref, .cop_slot = 3 };
        takeover = when == 0;
        peo_law_clear(&frame, p->ref);
        assert(clears == (when != 0));
        s->active = 0;
        takeover = when != 2;
        tick(50);
        takeover = 0;
        tick(1000);
        assert(clears == when);
        if (when != 2)
            assert(!peo_law_case_owned(p->ref, 812) && !peo_law_case_closed(p->ref, 812));
    }
    puts("PASS officer takeover before and after a delayed clearance request");
}

static void test_officer_receipt_guards(void) {
    /* The same eligibility checks apply to officer evidence and an indirect
     * automatic report, including changes after component and radio work. */
    for (int direct = 0; direct < 2; ++direct) {
        for (int mode = 1; mode <= 15; ++mode) {
            if (mode == 3) continue; /* witness-only replacement */
            reset();
            peo_law_frame_begin(&frame);
            PeoPedSnap *p = entities[2].p;
            PeoEntityRef original = p->ref;
            prepare_fault = mode;
            PeoLawResult result = direct ?
                peo_law_submit_officer(&frame, original, p->pos, 123, 3, 0) :
                peo_law_submit(&frame, original, p->pos, 123, 3, 0);
            assert(result == PEO_LAW_REJECTED && prepare_count == 1);
            assert(!peo_law_report_pending(original) && !peo_law_submit_busy(&frame));
            assert(!reports && !raises && !dispatches[2] && !tasks);
        }
        reset();
        peo_law_frame_begin(&frame);
        PeoPedSnap *p = entities[2].p;
        peo_law_note_sighting(p);
        PeoLawResult result = direct ?
            peo_law_submit_officer(&frame, p->ref, p->pos, 123, 3, 0) :
            peo_law_submit(&frame, p->ref, p->pos, 123, 3, 0);
        assert(result == PEO_LAW_DISPATCH_REQUESTED);
        assert(entities[2].initial_report_mode == (direct ? REPORT_SPOTTED : REPORT_SEARCH));
        assert(find_case(p->ref)->visible);
    }
    /* ID zero can arrive synchronously. A different LAW incident cannot
     * inherit that receipt while the C4A handle is still pending. */
    for (int replace = 0; replace < 2; ++replace) {
        reset();
        peo_law_frame_begin(&frame);
        PeoPedSnap *p = entities[2].p;
        prepare_fault = 16;
        assert(peo_law_submit_officer(&frame, p->ref, p->pos, 123, 3, 0) == PEO_LAW_DISPATCH_REQUESTED);
        assert(find_case(p->ref)->receipt_native == 0);
        entities[2].native_case += replace;
        wanted(2, 3, 917);
        tick(250);
        assert(peo_law_case_owned(p->ref, 917) == !replace);
        assert(reports == 1 && raises == 1 && dispatches[2] == 1 && !clears);
    }
    puts("PASS direct and indirect evidence, mid-submit invalidation and officer receipt replacement");
}

static void test_report_results(void) {
    test_officer_receipt_guards();
    /* One targeted wanted request. Revalidate the actor and component before
     * dispatch even if the request completed synchronously. */
    for (int why = GONE; why <= NO_COMPONENT; ++why) {
        reset();
        peo_law_frame_begin(&frame);
        PeoEntityRef ref = entities[2].p->ref;
        PeoVec3 pos = entities[2].p->pos;
        fault = (enum ReportFault)why;
        assert(peo_law_submit(&frame, ref, pos, 123, 1, 1) == PEO_LAW_SUBMITTED);
        assert(scanner && reports == 1 && raises == 1 && !dispatches[2] && !dispatches[3]);
        assert(peo_law_report_pending(ref) && !find_case(ref)->dispatch.issued);
        assert(!peo_law_auto_allowed(&frame, 1));
        assert(peo_law_submit(&frame, ref, pos, 123, 1, 1) == PEO_LAW_REJECTED && reports == 1);
        if (why == NEW_REF) assert(!peo_law_report_pending(entities[2].p->ref));
    }
    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *suspect = entities[2].p;
    fault = NEW_COMPONENT;
    assert(peo_law_submit(&frame, suspect->ref, suspect->pos, 123, 1, 1) == PEO_LAW_SUBMITTED);
    assert(reports == 1 && raises == 1 && !dispatches[2] && !dispatches[3]);
    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    missing_component = 1;
    assert(peo_law_submit(&frame, p->ref, p->pos, 123, 1, 1) == PEO_LAW_REJECTED);
    assert(!reports && !scanner && !peo_law_report_pending(p->ref));
    missing_component = 0;
    fault = GONE;
    assert(!peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    assert(reports == 1 && raises == 1 && !dispatches[2]);

    reset();
    peo_law_frame_begin(&frame);
    p = entities[2].p;
    assert(peo_law_submit(&frame, p->ref, p->pos, 123, 1, 1) == PEO_LAW_DISPATCH_REQUESTED);
    assert(reports == 1 && raises == 1 && dispatches[2] == 1);
    assert(!peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    assert(reports == 1 && dispatches[2] == 1);
}

static void test_report_ownership_window(void) {
    for (int mode = 0; mode < 6; ++mode) {
        reset();
        delay_dispatch = 1;
        tick(0);
        PeoPedSnap *actor = entities[2].p;
        assert(peo_law_submit(&frame, actor->ref, actor->pos, 123, 1, 1) == PEO_LAW_DISPATCH_QUEUED);
        wanted(2, 1, PEO_INCIDENT_NONE);
        tick(LAW_CASE_RECOVERY_MS - 1);
        assert(!recovery && !dispatches[2] && raises == 1);
        if (mode == 0) recovery = 1;
        if (mode == 1) wanted(2, 1, 623);
        if (mode == 2) entities[2].native_case = 1;
        if (mode == 3) entities[2].owner = 0;
        if (mode == 4) actor->is_cuffed = 1;
        if (mode == 5) ++actor->ref.hi;
        delay_dispatch = 0;
        tick(1);
        tick(300);
        assert(recovery == (mode == 0 ? 2 : 0) && raises == 1);
        assert(dispatches[2] == (mode == 1 || mode == 2));
        if (mode == 0) {
            wanted(2, 1, 624);
            tick(200);
            assert(dispatches[2] == 1 && recovery == 2 && raises == 1);
        }
    }
    puts("PASS targeted wanted, delayed incident, single unbound recovery and identity checks");
    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    delay_dispatch = 1;
    assert(peo_law_submit(&frame, p->ref, p->pos, 123, 1, 1) == PEO_LAW_DISPATCH_QUEUED);
    wanted(2, 1, 900);
    tick(50);
    assert(peo_law_case_owned(p->ref, 900) && !dispatches[2]);
    delay_dispatch = 0;
    wanted(2, 1, 901); /* The first confirmed incident was replaced before dispatch. */
    tick(50);
    assert(!peo_law_case_owned(p->ref, 901));
    tick(LAW_IDLE_MS);
    assert(!clears && !peo_law_case_closed(p->ref, 901));

    for (int offscreen = 0; offscreen <= 1; ++offscreen) {
        reset();
        frame.now_ms = UINT32_MAX - 50U;
        peo_law_frame_begin(&frame);
        p = entities[2].p;
        assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
        if (offscreen) --frame.ped_count;
        tick(LAW_REPORT_WAIT_MS - 1);
        assert(peo_law_report_pending(p->ref));
        if (offscreen) {
            tick(1);
            assert(!peo_law_report_pending(p->ref));
            tick(LAW_MAX_REPORT_MS);
            ++frame.ped_count;
        }
        wanted(2, 1, 905);
        tick(50);
        assert(!peo_law_case_owned(p->ref, 905));
        tick(LAW_IDLE_MS);
        assert(!clears && !peo_law_case_closed(p->ref, 905));
    }
    puts("PASS replacement during report and late incident ownership isolation");
}

/* A manual call can complete outside the law snapshot. No part of a previous
 * unbound report may suppress dispatch on the next report for the same actor. */
static void test_reuse_after_unbound_expiry(void) {
    reset();
    tick(0);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_submit(&frame, p->ref, p->pos, 123, 1, 1) == PEO_LAW_DISPATCH_REQUESTED);
    wanted(2, 0, PEO_INCIDENT_NONE);
    --frame.ped_count;
    tick(LAW_REPORT_WAIT_MS);
    assert(!peo_law_report_pending(p->ref));
    delay_dispatch = 1;
    assert(peo_law_submit_manual(&frame, p->ref, p->pos, 123, 1, 1) == PEO_LAW_DISPATCH_QUEUED);
    assert(dispatches[2] == 1 && reports == 2);
    ++frame.ped_count;
    wanted(2, 1, 911);
    delay_dispatch = 0;
    tick(LAW_DISPATCH_RETRY_MS);
    assert(peo_law_case_owned(p->ref, 911) && dispatches[2] == 2);
    tick(LAW_DISPATCH_RETRY_MS);
    assert(dispatches[2] == 2);
    puts("PASS repeated report after an earlier unbound case expired outside the snapshot");
}

static void test_late_receipts(void) {
    /* 两种原生编号顺序不定。先获得星级、LAW 编号（含 0）或角色句柄时均能继续。 */
    for (int first = 0; first < 3; ++first) {
        reset();
        frame.now_ms = UINT32_MAX - 2000U;
        tick(0);
        PeoPedSnap *p = entities[2].p;
        uint32_t submitted = frame.now_ms, receipt;
        delay_dispatch = 1;
        assert(peo_law_submit_manual(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
        wanted(2, first == 1 ? 0 : 2, first == 2 ? 832 : PEO_INCIDENT_NONE);
        if (first == 1) entities[2].native_case = 1;
        tick(300);
        assert(peo_law_manual_receipt(p->ref, p->slot, submitted, &receipt));
        assert(receipt == (first == 2 ? 832 : PEO_INCIDENT_NONE));
        assert(!peo_law_manual_receipt(p->ref, p->slot, submitted + 1, &receipt));
        tick(4100);
        assert(created == 1 && !removed && !dispatches[2] && !recovery);
        delay_dispatch = 0;
        wanted(2, 2, 832);
        tick(250);
        tick(250);
        assert(peo_law_manual_receipt(p->ref, p->slot, submitted, &receipt) && receipt == 832);
        assert(reports == 1 && dispatches[2] == 1 && created == 1 && !removed);
        entities[2].owner = 0;
        assert(!peo_law_manual_receipt(p->ref, p->slot, submitted, &receipt));
    }
    for (int replace = 0; replace <= 1; ++replace) {
        reset();
        tick(0);
        PeoPedSnap *p = entities[2].p;
        delay_dispatch = 1;
        assert(peo_law_submit_manual(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
        wanted(2, 2, PEO_INCIDENT_NONE);
        entities[2].native_case = 1;
        tick(300);
        entities[2].native_case += replace;
        wanted(2, 2, 833);
        delay_dispatch = 0;
        tick(replace ? 200U : LAW_BIND_WAIT_MS - 300U);
        assert(!peo_law_case_owned(p->ref, 833) && !dispatches[2] && !clears);
    }
    puts("PASS delayed receipt on either channel, finite grace, changed LAW id and clock wrap");
}

static void test_manual_snapshot_restore(void) {
    reset();
    tick(0);
    PeoPedSnap *p = entities[2].p;
    --frame.ped_count;
    delay_dispatch = 1;
    assert(peo_law_submit_manual(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
    frame.mission_suspended = 1;
    peo_law_restore_targets(&frame);
    frame.mission_suspended = 0;
    ++p->ref.hi;
    peo_law_restore_targets(&frame);
    assert(frame.ped_count == 1);
    --p->ref.hi;
    frame.player_on_duty=1; /* confirmed player sight requires a shift */
    entities[2].on_screen = 1;
    p->pos.y = 206;
    wanted(2, 2, PEO_INCIDENT_NONE);
    peo_law_restore_targets(&frame);
    peo_law_restore_targets(&frame);
    assert(frame.ped_count == 2);
    tick(300);
    assert(created == 1 && blip_pos.y == 206);
    --frame.ped_count;
    p->pos.y = 208;
    wanted(2, 2, 845);
    delay_dispatch = 0;
    peo_law_restore_targets(&frame);
    tick(300);
    assert(peo_law_case_owned(p->ref, 845) && dispatches[2] == 1 && blip_pos.y == 206);
    assert(peo_law_search_center(p).y == 208);
    tick(200);
    assert(blip_pos.y == 208);
    entities[2].on_screen = 0;
    page.cfg.law_last_seen_search = 0;
    p->pos.y = 220;
    tick(600);
    assert(blip_pos.y == 208 && updated_pos.y == 208);
    puts("PASS manual target after camera close, actor generation, distant sight and independent map");
}

static void test_receipt_diagnostics(void) {
    const char *expect[] = {"last=no_snapshot", "last=identity_changed", "last=no_native_id",
                            "last=ineligible", "last=component_changed", "last=await_c4a"};
    for (unsigned mode = 0; mode < sizeof(expect) / sizeof(expect[0]); ++mode) {
        reset();
        peo_law_frame_begin(&frame);
        PeoPedSnap *p = entities[2].p;
        receipt_log[0] = 0;
        delay_dispatch = mode != 5;
        assert(peo_law_submit_manual(&frame, p->ref, p->pos, 123, 1, 1) != PEO_LAW_REJECTED);
        wanted(2, 0, PEO_INCIDENT_NONE);
        if (mode == 0) --frame.ped_count;
        if (mode == 1) ++p->slot;
        if (mode == 3) p->is_cuffed = 1;
        if (mode == 4) entities[2].owner = 0;
        frame.now_ms += 3500;
        peo_law_frame_begin(&frame);
        assert(!*receipt_log);
        frame.now_ms += 500;
        peo_law_frame_begin(&frame);
        assert(strstr(receipt_log, "manual=1") && strstr(receipt_log, expect[mode]));
        assert(reports == 1 && dispatches[2] == (mode == 5) && !recovery);
    }
    puts("PASS unconfirmed case diagnostics reuse existing observations without extra dispatch");
}

static void test_dispatch_and_radio_boundaries(void) {
    reset();
    tick(0);
    PeoPedSnap *p = entities[2].p;
    page.cfg.vcpd_enabled = 0;
    assert(peo_law_submit_officer(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_REQUESTED);
    assert(!scanner && reports == 1 && dispatches[2] == 1);

    reset();
    page.cfg.vcpd_max_reinforce = 1;
    page.cfg.law_dynamic_backup = 0;
    page.cfg.law_last_seen_search = 0;
    tick(0);
    p = entities[2].p;
    delay_dispatch = 1;
    assert(peo_law_submit_officer(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_QUEUED);
    assert(scanner);
    wanted(2, 2, 905);
    delay_dispatch = 0;
    tick(LAW_DISPATCH_RETRY_MS - 1);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos) && !dispatches[2]);
    tick(1);
    assert(dispatches[2] == 1);
    tick(LAW_REINFORCE_GAP_MS);
    assert(peo_law_reinforce(&frame, p->ref, p->pos) && dispatches[2] == 2);
    dispatch_radio_tick(&frame, 0);
    assert(scanner);
    tick(6000U - LAW_REINFORCE_GAP_MS - LAW_DISPATCH_RETRY_MS);
    dispatch_radio_tick(&frame, 0);
    assert(scanner); /* Individual warrant survives a missing global incident count. */
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos) && dispatches[2] == 2);
    puts("PASS queued first dispatch preserves the only backup and radio remains independent");
}

static void test_reinforcement(void) {
    /* The target can change while querying incapacitation, even when the first lookup succeeded. */
    for (int why = GONE; why <= NEW_COMPONENT; ++why) {
        reset();
        peo_law_frame_begin(&frame);
        wanted(2, 2, 902);
        PeoEntityRef ref = entities[2].p->ref;
        fault = (enum ReportFault)why;
        interrupt_reinforce = 1;
        assert(!peo_law_reinforce(&frame, ref, entities[2].p->pos));
        assert(!dispatches[2] && !find_case(ref)->dispatch.rounds && !find_case(ref)->dispatch.issued);
    }

    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 2, 0));
    frame.now_ms += LAW_REINFORCE_GAP_MS;
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    wanted(2, 2, PEO_INCIDENT_NONE);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    wanted(2, 2, 902);
    assert(!peo_law_reinforce(&frame, p->ref, (PeoVec3){NAN, 0, 0}));
    missing_incident = 1;
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    missing_incident = 0;
    alternate_target = 3;
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    alternate_target = (uint32_t)car.lo;
    entities[2].vehicle = car;
    seated = frame.player_ref;
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    assert(dispatches[2] == 1 && !find_case(p->ref)->dispatch.rounds);
    seated = p->ref;
    /* A replacement component must still point at the original owner and case. */
    fault = NEW_COMPONENT;
    interrupt_reinforce = 1;
    entities[3].owner = entities[2].owner;
    entities[3].jurisdiction = 17;
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    assert(dispatches[2] == 2 && !dispatches[3] && find_case(p->ref)->dispatch.rounds == 1);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos) && dispatches[2] == 2);
}

static void test_cuffed_transport(void) {
    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    wanted(2, 1, 702);
    p->is_cuffed = 1;
    PeoSharedArrestSlot *s = &g_peo_shared_arrests[0];
    *s = (PeoSharedArrestSlot){.active=1, .cuffed=1, .suspect_ref=p->ref, .suspect_slot=p->slot};
    page.cfg.vcpd_max_reinforce = 1;
    frame.now_ms += LAW_REINFORCE_GAP_MS - 1;
#define TRANSPORT(id) peo_law_request_transport(&frame, p->ref, p->pos, (id))
    assert(!TRANSPORT(702));
    ++frame.now_ms;
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    assert(!TRANSPORT(0) && !TRANSPORT(PEO_INCIDENT_NONE) && !TRANSPORT(703));
    s->active = 0; assert(!TRANSPORT(702)); s->active = 1;
    s->cuffed = 0; assert(!TRANSPORT(702)); s->cuffed = 1;
    s->in_cruiser = 1; assert(!TRANSPORT(702)); s->in_cruiser = 0;
    ++s->suspect_ref.hi; assert(!TRANSPORT(702)); --s->suspect_ref.hi;
    ++s->suspect_slot; assert(!TRANSPORT(702)); --s->suspect_slot;
    p->is_cuffed = 0; assert(!TRANSPORT(702)); p->is_cuffed = 1;
    entities[2].vehicle = car; assert(!TRANSPORT(702)); entities[2].vehicle = (PeoEntityRef){0};
    entities[2].knocked = 1; assert(!TRANSPORT(702)); entities[2].knocked = 0;
    entities[2].armed = 1; assert(!TRANSPORT(702)); entities[2].armed = 0;
    entities[2].forbidden = 1; assert(!TRANSPORT(702)); entities[2].forbidden = 0;
    wanted(2, 2, 702); assert(!TRANSPORT(702)); wanted(2, 1, 702);
    alternate_target = 3; assert(!TRANSPORT(702)); alternate_target = 0;
    page.cfg.arrest_call_backup_veh = 0; assert(!TRANSPORT(702)); page.cfg.arrest_call_backup_veh = 1;
    assert(dispatches[2] == 1 && !find_case(p->ref)->dispatch.rounds);
    assert(TRANSPORT(702) && dispatches[2] == 2 && find_case(p->ref)->dispatch.rounds == 1);
    frame.now_ms += LAW_REINFORCE_GAP_MS;
    assert(!TRANSPORT(702) && dispatches[2] == 2);
    page.cfg.vcpd_max_reinforce = 255;
    fault = NEW_CASE;
    interrupt_reinforce = 1;
    assert(!TRANSPORT(702) && dispatches[2] == 2 && find_case(p->ref)->dispatch.rounds == 1);
#undef TRANSPORT
    puts("PASS same-case cuffed transport, dispatch limits and ordinary reinforcement exclusion");
}

/* A player reports a two-star suspect and the game applies cuffs.
 * Only the verified ongoing escort can request a transport car. */
static void test_native_escort_transport(void) {
    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p, *cop = add(3, 3.f, 1);
    assert(peo_law_submit_manual(&frame, p->ref, p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_REQUESTED);
    wanted(2, 2, 702);
    peo_law_frame_begin(&frame);
    LawCase *c = find_case(p->ref);
    assert(c && c->manual && !c->arrest_request && peo_law_case_owned(p->ref, 702));
    page.cfg.vcpd_max_reinforce = 1;
    p->is_cuffed = 1;
    entities[2].forbidden = 1; /* Starting an arrest is forbidden. Already cuffed by the game. */
    PeoSharedArrestSlot *s = &g_peo_shared_arrests[0];
    *s = (PeoSharedArrestSlot){.active=1, .cuffed=1, .suspect_ref=p->ref, .suspect_slot=p->slot,
                               .cop_ref=cop->ref, .cop_slot=cop->slot,
                               .native_escort_stars=2, .escort_incident=702};
#define TRANSPORT() peo_law_request_transport(&frame, p->ref, p->pos, 702)
    frame.now_ms += LAW_REINFORCE_GAP_MS - 1;
    assert(!TRANSPORT());
    ++frame.now_ms;
    entities[2].spotted = 1;
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 0));
    s->active = 0; assert(!TRANSPORT()); s->active = 1;
    s->in_cruiser = 1; assert(!TRANSPORT()); s->in_cruiser = 0;
    s->cuffed = 0; assert(!TRANSPORT()); s->cuffed = 1;
    ++s->suspect_ref.hi; assert(!TRANSPORT()); --s->suspect_ref.hi;
    ++s->suspect_slot; assert(!TRANSPORT()); --s->suspect_slot;
    ++s->cop_ref.hi; assert(!TRANSPORT()); --s->cop_ref.hi;
    ++s->cop_slot; assert(!TRANSPORT()); --s->cop_slot;
    cop->incident_id = 703; assert(!TRANSPORT()); cop->incident_id = 702;
    cop->is_cuffed = 1; assert(!TRANSPORT()); cop->is_cuffed = 0;
    cop->is_being_arrested = 1; assert(!TRANSPORT()); cop->is_being_arrested = 0;
    ++s->escort_incident; assert(!TRANSPORT()); --s->escort_incident;
    s->native_escort_stars = 0; assert(!TRANSPORT()); s->native_escort_stars = 2;
    c->reported = 0; assert(!TRANSPORT()); c->reported = 1;
    c->closed = 1; assert(!TRANSPORT()); c->closed = 0;
    takeover = 1; assert(!TRANSPORT()); takeover = 0;
    page.cfg.arrest_native_escort = 0; assert(!TRANSPORT()); page.cfg.arrest_native_escort = 1;
    p->is_cuffed = 0; assert(!TRANSPORT()); p->is_cuffed = 1;
    entities[2].armed = 1; assert(!TRANSPORT()); entities[2].armed = 0;
    entities[2].melee_weapon = 1; assert(!TRANSPORT()); entities[2].melee_weapon = 0;
    entities[2].shooting = 1; assert(!TRANSPORT()); entities[2].shooting = 0;
    entities[2].vehicle = car; assert(!TRANSPORT()); entities[2].vehicle = (PeoEntityRef){0};
    entities[2].forbidden = 0;
    wanted(2, 1, 702); assert(!TRANSPORT());
    wanted(2, 3, 702); assert(!TRANSPORT());
    wanted(2, 2, 702);
    entities[2].forbidden = 1;
    alternate_target = 3; assert(!TRANSPORT()); alternate_target = 0;
    assert(dispatches[2] == 1 && !c->dispatch.rounds && !clears);
    assert(TRANSPORT() && dispatches[2] == 2 && c->dispatch.rounds == 1);
    frame.now_ms += LAW_IDLE_MS + 1;
    entities[2].spotted = 0;
    peo_law_frame_begin(&frame);
    assert(!TRANSPORT() && dispatches[2] == 2 && !clears && !c->closed);
    assert(c->transport_budget_logged && !TRANSPORT());
    /* A delayed first dispatch must not bypass the active native escort. */
    c->dispatch = (LawDispatch){0};
    c->reported_ms = frame.now_ms;
    frame.now_ms += LAW_DISPATCH_RETRY_MS;
    peo_law_frame_begin(&frame);
    assert(dispatches[2] == 2 && !c->dispatch.issued && !clears);
    frame.now_ms += LAW_REPORT_WAIT_MS;
    fault = NEW_CASE;
    interrupt_reinforce = 1;
    assert(!TRANSPORT() && dispatches[2] == 2 && !c->dispatch.rounds);
#undef TRANSPORT
    puts("PASS verified two-star native custody, original officer and case, transport-only dispatch");
}

static PeoPedSnap *report_case(int stars) {
    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, stars, stars == 1));
    assert(entities[2].initial_report_mode == REPORT_SEARCH);
    wanted(2, stars, 702);
    frame.active_incidents = 1;
    peo_law_frame_begin(&frame); /* Bind within the four-second acknowledgement window. */
    assert(peo_law_case_owned(p->ref, 702));
    return p;
}

/* Two passengers released by different orders have
 * different cases. A new owner can appear before the old case id vanishes. */
static void test_released_case_owner(void) {
    for (int missing = 0; missing < 2; ++missing) {
        PeoPedSnap *p = report_case(3);
        PeoEntityRef ref = p->ref;
        add(3, 6, 0);
        mod_npc_crime_tick(&frame);
        assert(created == 1 && blip_pos.y == 2);
        frame.player_on_duty=1;
        entities[2].on_screen = entities[2].spotted = 1;
        p->pos.y = 23;
        if (missing) frame.ped_count = 1;
        entities[2].owner = (uintptr_t)&entities[3] | 3U;
        frame.now_ms += 500;
        peo_law_frame_begin(&frame);
        assert(!position_updates && find_case(ref)->last_seen_pos.y == 2);
        assert(!peo_law_police_sight(&frame, ref, 702));
        PeoLawResponse call;
        assert(!peo_law_response(p, &call));
        mod_npc_crime_tick(&frame);
        assert(created == 1 && !removed && blip_pos.y == 2);
        peo_law_clear(&frame, ref);
        assert(!clears && !peo_law_case_closed(ref, 702));
        entities[2].owner = (uintptr_t)&entities[2] | 7U;
        frame.ped_count = 3;
        frame.now_ms += 500;
        peo_law_frame_begin(&frame);
        assert(position_updates == 1 && updated_pos.y == 23 && !clears);
        assert(peo_law_response(p, &call) && call.pos.y == 23);
        mod_npc_crime_tick(&frame);
        assert(created == 1 && !removed && blip_pos.y == 23);
    }
    PeoPedSnap *p = report_case(3);
    PeoEntityRef original = p->ref;
    PeoPedSnap *other = add(3, 9, 0);
    wanted(3, 3, 702);
    entities[2].spotted = 1;
    frame.ped_count = 1;
    replaced_ptr = 1;
    assert(!peo_law_police_sight(&frame, original, 702));
    peo_law_clear(&frame, original);
    assert(!clears && other->wanted_level == 3);
    puts("PASS released suspects, wrong component owner, offscreen identity and recovery");
}

static void test_last_seen(void) {
    PeoPedSnap *p = report_case(2);
    page.cfg.crime_blip_live = 0;
    assert(page.cfg.law_last_seen_search);
    tick(0); /* Start the map and incident clocks on the same frame. */
    entities[2].fleeing = 1;
    p->pos.y = 8;
    tick(250);
    assert(peo_law_searching(p->ref, 702) && !mod_pursuit_active_count());
    assert(created == 1 && blip_pos.y == 2 && peo_law_search_center(p).y == 2 && !position_updates);
    entities[2].spotted = 1;
    add(7, -20, 1);
    tick(250);
    assert(!peo_law_searching(p->ref, 702) && mod_pursuit_active_count() == 1);
    assert(blip_pos.y == 8 && updated_pos.y == 8 && position_updates == 1);
    /* The last visible movement can happen between two native position writes. */
    p->pos.y = 12;
    tick(250);
    assert(peo_law_search_center(p).y == 12 && blip_pos.y == 8 && position_updates == 1);
    entities[2].spotted = 0;
    p->pos.y = 65;
    tick(250);
    assert(peo_law_searching(p->ref, 702) && position_updates == 2 && updated_pos.y == 12);
    assert(blip_pos.y == 12 && !peo_law_searching(p->ref, 703));
    uint32_t before = find_track(p->ref)->elapsed_ms;
    tick(5000);
    assert(created == 1 && !removed && blip_pos.y == 12 && position_updates == 2);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos) && dispatches[2] == 1);
    assert(find_track(p->ref)->elapsed_ms == before);
    /* A blocked officer by the real target cannot reveal it or move the cordon. */
    add(3, 65, 1);
    entities[3].occluded = 2;
    add(4, 67, 0);
    add(5, 13, 1);
    add(6, 14, 0);
    tick(500);
    assert(!warnings && blip_pos.y == 12 && position_updates == 2);
    entities[3].occluded = 0;
    tick(500);
    assert(!peo_law_searching(p->ref, 702) && blip_pos.y == 65 && updated_pos.y == 65);
    assert(find_track(p->ref)->elapsed_ms == before);
    tick(250);
    assert(find_track(p->ref)->elapsed_ms == before + 250U);
    entities[3].occluded = 2;
    p->pos.y = 80;
    tick(250);
    assert(peo_law_search_center(p).y == 65);
    wanted(2, 2, 703);
    tick(250);
    assert(!peo_law_case_owned(p->ref, 703) && !peo_law_searching(p->ref, 703));
    assert(peo_law_search_center(p).y == 80 && !clears);

    /* Neither turning the map off nor running away unseen keeps a case alive. */
    p = report_case(1);
    page.cfg.crime_wanted_blip_enabled = 0;
    entities[2].fleeing = 1;
    tick(0);
    p->pos.y = 42;
    tick(LAW_IDLE_MS);
    assert(!created && !position_updates && !mod_pursuit_active_count() && clears == 1);
    puts("PASS initial report, last seen, sight recovery, hidden movement, cordon and new case");
}

static void test_patrol_quota(void) {
    PeoPedSnap *p = report_case(3);
    entities[2].spotted = 1;
    add(3, 0, 1)->in_vehicle = 1;
    add(4, 1, 1)->in_vehicle = 1;
    entities[3].vehicle = entities[4].vehicle = car;
    seated = entities[3].p->ref;
    page.cfg.pursuit_quota3 = 1;
    tick(LAW_REINFORCE_GAP_MS);
    assert(peo_law_patrol_count(&frame, p, p->pos, 85.f) == 0); /* just passing */
    entities[3].p->incident_id = 703;
    assert(peo_law_patrol_count(&frame, p, p->pos, 85.f) == 0);
    entities[3].p->incident_id = entities[4].p->incident_id = 702;
    assert(peo_law_patrol_count(&frame, p, p->pos, 85.f) == 1);
    assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 0));
    page.cfg.pursuit_quota3 = 2;
    assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 1));
    assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 703, 0));
    assert(peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 0));
    assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 0));
    page.cfg.pursuit_quota3 = 1;
    entities[3].fighting = 5;
    tick(LAW_REINFORCE_GAP_MS);
    assert(peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 0));
    entities[3].fighting = 0;
    page.cfg.pursuit_manual_dispatch = 1;
    page.cfg.law_last_seen_search = 0;
    entities[2].spotted = 0;
    entities[3].occluded = entities[4].occluded = 2;
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 0));
    entities[2].spotted = 1;
    assert(peo_law_pursuit_dispatch(&frame, p->ref, p->pos, 702, 0));
    assert(find_case(p->ref)->dispatch.rounds == 3 && dispatches[2] == 4 && !tasks);
    puts("PASS pursuit patrol quota counts available drivers, keeps cooldown and requires same visible incident");
}

static void test_dynamic_backup(void) {
    PeoPedSnap *p = report_case(1);
    page.cfg.vcpd_max_reinforce = 3; /* Two ordinary requests plus the reserved transport. */
    assert(page.cfg.law_dynamic_backup);
    entities[2].spotted = 1;
    add(3, 6, 1);
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    assert(!find_case(p->ref)->dispatch.rounds && dispatches[2] == 1);
    entities[3].fighting = 4;
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    entities[3].fighting = 0;
    entities[3].knocked = 1;
    tick(LAW_REINFORCE_GAP_MS);
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos) && find_case(p->ref)->dispatch.rounds == 2);
    p->is_cuffed = 1;
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){.active=1, .cuffed=1, .suspect_ref=p->ref, .suspect_slot=p->slot};
    assert(peo_law_request_transport(&frame, p->ref, p->pos, 702));
    assert(dispatches[2] == 4 && find_case(p->ref)->dispatch.rounds == 3);
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_request_transport(&frame, p->ref, p->pos, 702));

    p = report_case(1);
    entities[2].spotted = 1;
    page.cfg.vcpd_max_reinforce = 1;
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    entities[2].armed = 1;
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    page.cfg.vcpd_max_reinforce = 255;
    entities[2].armed = 0;
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    tick(LAW_REINFORCE_GAP_MS);
    page.cfg.vcpd_max_reinforce = 0;
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));

    /* Do not strand the last request when the arrest module cannot use it. */
    for (int reason = 0; reason < 4; ++reason) {
        p = report_case(1);
        page.cfg.pursuit_enabled = 0; /* test the direct request, without automatic gap filling */
        entities[2].spotted = 1;
        page.cfg.vcpd_max_reinforce = 1;
        if (reason == 0) entities[2].forbidden = 1;
        if (reason == 1) frame.player_wanted_level = 1;
        if (reason == 2) page.cfg.arrest_call_backup_veh = 0;
        if (reason == 3) page.cfg.arrest_enabled = 0;
        tick(LAW_REINFORCE_GAP_MS);
        assert(peo_law_reinforce(&frame, p->ref, p->pos));
    }

    p = report_case(2);
    entities[2].spotted = 1;
    add(3, 1, 1);
    add(4, 2, 1);
    tick(LAW_REINFORCE_GAP_MS);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    entities[4].occluded = 2;
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    tick(LAW_REINFORCE_GAP_MS);
    entities[4].occluded = 0;
    page.cfg.law_dynamic_backup = 0;
    assert(peo_law_reinforce(&frame, p->ref, p->pos));
    puts("PASS visible officer count, blocked/busy units, threat level, transport reserve and limits");
}

static void test_direct_sight_and_handoff(void) {
    PeoPedSnap *p = report_case(3);
    page.cfg.crime_blip_live = 0;
    add(3, 8, 1);
    add(4, 42, 1);
    frame.player_pos.x = 300;
    entities[2].shooting = entities[2].armed = entities[2].fleeing = 1;
    entities[3].damaged_by = entities[3].occluded = entities[4].occluded = 2;
    tick(250);
    assert(!tasks && peo_law_searching(p->ref, 702) && !mod_pursuit_active_count());
    entities[4].occluded = 0; /* Beyond assist radius, but a direct witness of the shot. */
    p->pos.y = 5;
    tick(250);
    assert(tasks && !peo_law_searching(p->ref, 702) && mod_pursuit_active_count() == 1);
    int assigned = tasks;
    tick(250);
    assert(tasks == assigned && blip_pos.y == 5);
    entities[4].occluded = 2;
    p->pos.y = 9;
    tick(250);
    tick(2100);
    assert(tasks == assigned && !mod_police_ai_engaged_count() && blip_pos.y == 5);
    assert(peo_law_searching(p->ref, 702) && find_track(p->ref)->elapsed_ms == 250);
    entities[2].shooting = 0;
    entities[3].occluded = 0; /* Near officer sight is valid even when the player is far away. */
    tick(250);
    tick(15000);
    assert(!clears && mod_pursuit_active_count() == 1 && blip_pos.y == 9);
    assert(find_track(p->ref)->elapsed_ms == 15250);
    /* A missing world snapshot must not cancel a real native observation. */
    entities[2].spotted = 1;
    frame.ped_count = 1;
    tick(250);
    tick(15000);
    assert(!clears && mod_pursuit_active_count() == 1);
    puts("PASS unseen damage, direct sight, player distance, threat and snapshot loss");
}

static void test_single_ring_and_external_cases(void) {
    reset();
    uint8_t level, visible;
    assert(!mod_npc_crime_external(&frame, -1, &level, &visible));
    assert(!mod_npc_crime_external(&frame, frame.ped_count, &level, &visible));
    assert(!mod_npc_crime_external(&frame, 1, &level, &visible));
    for (int i = 1; i <= 5; ++i) {
        wanted(2, i, 555);
        tick(50);
        assert(!created && !removed); /* Stars alone give no location. */
        assert(mod_npc_crime_external(&frame, 1, &level, &visible));
        assert(level == i && !visible);
        assert(!g_blips[0].spotted);
    }
    for (int i = 3; i <= 6; ++i) {
        add(i, (float)(7-i)*0.4f, 0);
        wanted(i, i-2, 555+i);
    }
    frame.player_on_duty = 1;
    for (int i = 2; i <= 6; ++i) entities[i].on_screen = 1;
    tick(50);
    assert(created == 5 && !removed && circle_live[1]);
    assert(styles[1] == PEO_BLIP_STYLE_RADIUS && modifiers[1] == PEO_BLIP_MOD_BLUE);
    assert(radii[1] == 22.5f);
    frame.player_on_duty = 0;
    for (int i = 2; i <= 5; ++i) {
        assert(mod_npc_crime_external(&frame, i, &level, &visible));
        assert(level == i-1);
    }
    assert(created - removed == 5 && !warnings);
    entities[3].p->is_dead = 1;
    entities[4].p->is_cuffed = 1;
    tick(50);
    assert(created - removed == 3);
    assert(!mod_npc_crime_external(&frame, 2, &level, &visible));
    assert(!mod_npc_crime_external(&frame, 3, &level, &visible));
    entities[5].p->is_being_arrested = 1;
    assert(!mod_npc_crime_external(&frame, 4, &level, &visible));
    page.cfg.crime_wanted_blip_enabled = 0;
    tick(50);
    assert(created == removed && !warnings);
    assert(mod_npc_crime_external(&frame, 5, &level, &visible) && level == 4);
    peo_law_note_sighting(entities[6].p);
    assert(mod_npc_crime_external(&frame, 5, &level, &visible) && visible);
    assert(created == removed); /* A radio read cannot create a map marker. */
    g_peo_shared_arrests[0] = (PeoSharedArrestSlot){
        .active=1, .suspect_slot=6, .suspect_ref=entities[6].p->ref
    };
    assert(!mod_npc_crime_external(&frame, 5, &level, &visible));
    g_peo_shared_arrests[0].active = 0;
    entities[6].p->is_partner = 1;
    assert(!mod_npc_crime_external(&frame, 5, &level, &visible));
    wanted(1, 4, 200);
    assert(!mod_npc_crime_external(&frame, 0, &level, &visible));
    reset();
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    wanted(2, 1, 812);
    tick(50);
    assert(peo_law_case_owned(p->ref, 812));
    assert(!mod_npc_crime_external(&frame, 1, &level, &visible));
    reset();
    page.cfg.crime_blip_radius = 43.f;
    frame.player_on_duty = entities[2].on_screen = 1;
    wanted(2, 1, 555);
    tick(50);
    assert(created == 1 && radii[1] == 30.f && modifiers[1] == PEO_BLIP_MOD_BLUE);
    --frame.ped_count;
    tick(50);
    tick(1499);
    assert(circle_live[1] && !removed && !mod_npc_crime_external(&frame, 1, &level, &visible));
    tick(1);
    assert(removed == 1 && !circle_live[1]);
    puts("PASS external cases independent of map, blue ring stability, missing grace and cleanup");
}

static void test_spot_and_map(void) {
    for (int map = 0; map <= 1; ++map) {
        reset();
        add(3, 3, 0);
        add(4, 0, 1);
        frame.active_incidents = 2;
        wanted(2, 1, 55);
        wanted(3, 1, 56);
        page.cfg.crime_wanted_blip_enabled = (uint8_t)map;
        page.cfg.crime_blip_live = 0;
        for (int i = 0; i < 20; ++i) tick(500);
        assert(dispatches[2] == 1 && dispatches[3] == 1);
        assert(created == 2 * map);
        if (!map) continue;
        assert(circle_pos[1].y == 2 && circle_pos[2].y == 3);
        assert(radii[1] == 22.5f && radii[2] == 22.5f);
        entities[2].p->pos.y = 5;
        tick(100);
        assert(blip_pos.y == 5);
        entities[2].spotted = 1;
        tick(100);
        assert(blip_pos.y == 5);
        assert(styles[1] == PEO_BLIP_STYLE_RADIUS && styles[2] == PEO_BLIP_STYLE_RADIUS);
        assert(modifiers[1] == PEO_BLIP_MOD_BLUE && modifiers[2] == PEO_BLIP_MOD_BLUE);
        tick(350);
        assert(created == 2 && !removed && g_blips[0].spotted && g_blips[1].spotted);
        assert(modifiers[1] == PEO_BLIP_MOD_BLUE && modifiers[2] == PEO_BLIP_MOD_BLUE);
        entities[2].spotted = 0;
        entities[4].occluded = 2;
        entities[3].p->is_dead = 1;
        entities[2].p->pos.y = 9;
        tick(100);
        assert(blip_pos.y == 5 && removed == 1 && circle_live[1] && !circle_live[2] && g_blips[0].spotted);
        tick(1500);
        assert(blip_pos.y == 5 && removed == 1 && circle_live[1] && !g_blips[0].spotted);
        assert(modifiers[1] == PEO_BLIP_MOD_BLUE && radii[1] == 22.5f);
        assert(!position_updates);
        entities[4].occluded = 0;
        wanted(2, 1, 77);
        tick(100);
        assert(dispatches[2] == 2 && dispatches[3] == 1);
        ++entities[2].p->ref.hi;
        tick(100);
        assert(dispatches[2] == 3 && created - removed == 1);
        tick(2000);
        assert(circle_live[created]);
    }
}

static void test_expiry_and_cordon(void) {
    /* A failed create must not starve another active case. */
    reset();
    page.cfg.crime_blip_live = 0;
    add(3, 3, 0);
    add(4, 0, 1);
    frame.active_incidents = 2;
    wanted(2, 1, 55);
    wanted(3, 1, 56);
    refused_circles = 1;
    tick(100);
    assert(created == 1 && circle_pos[1].y == 3);
    entities[4].occluded = 2;
    entities[2].p->pos.y = 15;
    tick(500);
    assert(created == 2 && circle_pos[2].y == 2 && styles[2] == PEO_BLIP_STYLE_RADIUS && color == PEO_BLIP_MOD_BLUE);
    circle_live[2] = 0;
    tick(500);
    assert(created == 3 && circle_pos[3].y == 2 && circle_live[1] && modifiers[3] == PEO_BLIP_MOD_BLUE);
    mod_npc_crime_shutdown(&frame);
    assert(removed == 2 && !circle_live[1] && !circle_live[3]);
    puts("PASS independent search circles and frozen recovery after lost handle");
    /* Pedestrians and patrol units stream in before any call. */
    reset();
    add(3, 4, 0);
    add(4, 0, 1);
    for (unsigned i = 0; i < 1000; ++i) tick(50);
    assert(!down_checks && !reports && !tasks && !clears);
    puts("PASS idle population and patrol scan does not query incapacitation");
    reset();
    tick(0);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    wanted(2, 1, 301);
    frame.active_incidents = 1;
    add(3, 4, 0);
    add(4, 0, 1);
    add(5, 40, 0);
    tick(100);
    assert(peo_law_case_owned(p->ref, 301) && !peo_law_case_owned(p->ref, 302));
    assert(!warnings && !tasks);
    p->pos.y = 8;
    tick(200);
    assert(blip_pos.y == 2 && !position_updates && peo_law_search_center(p).y == 8);
    tick(500);
    assert(!warnings && position_updates == 1 && updated_pos.y == 8 && blip_pos.y == 8);
    entities[3].victim = entities[4].p->ref;
    entities[4].damaged_by = 3;
    tick(500);
    assert(!warnings && reports == 2 && dispatches[3] == 1);
    entities[2].knocked = 1;
    tick(100);
    assert(clears == 1 && peo_law_case_closed(p->ref, 301) && removed == 1);
    assert(!peo_law_reinforce(&frame, p->ref, p->pos));
    tick(999);
    assert(clears == 1);
    tick(1);
    tick(1000);
    tick(1000);
    assert(clears == 3 && created == removed + 1 && peo_law_report_pending(entities[3].p->ref));
    tick(1000);
    assert(clears == 3 && created == removed);
    wanted(2, 2, 302);
    tick(50000);
    assert(!peo_law_case_owned(p->ref, 302) && !peo_law_case_closed(p->ref, 302) && clears == 3);

    reset();
    anchor = 1;
    add(4, 0, 1);
    tick(0);
    assert(warnings == 1 && !tasks && exit_pos.y > page.cfg.crime_blip_radius);
    reset();
    tick(0);
    p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    wanted(2, 1, 400);
    tick(0); /* Observe the assigned ID before jumping to the idle deadline. */
    tick(LAW_IDLE_MS - 1);
    assert(!clears);
    tick(1);
    assert(clears == 1);
    wanted(2, 0, PEO_INCIDENT_NONE);
    tick(1500);
    assert(!peo_law_report_pending(p->ref) && clears == 1);
    reset();
    tick(0);
    p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    wanted(2, 1, 401);
    tick(0);
    entities[2].spotted = 1;
    tick(LAW_MAX_REPORT_MS - 1);
    assert(!clears);
    tick(1);
    assert(clears == 1);
    for (int replaced = 0; replaced <= 1; ++replaced) {
        reset(); tick(0);
        p = entities[2].p;
        assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
        wanted(2, 1, 402); tick(1);
        --frame.ped_count;
        if (replaced) ++entities[2].incident;
        tick(LAW_MAX_REPORT_MS);
        assert(clears == !replaced);
    }
    puts("PASS location-only cordon, witnessed assault, incapacitation, expiry, retries and new case isolation");
}

static void test_crimes(void) {
    reset();
    add(3, 4, 0);
    entities[2].shooting = 1;
    tick(0);
    entities[2].shooting = 0;
    tick(3900);
    assert(!reports);
    tick(100);
    assert(reports == 1 && dispatches[2] == 1 && scanner);
    wanted(2, 3, 99);
    tick(500);
    wanted(2, 0, 0);
    entities[2].shooting = 1;
    tick(500);
    tick(4000);
    assert(reports == 1);
    tick(25000);
    tick(4000);
    assert(reports == 2);

    reset();
    add(3, 4, 0);
    entities[2].shooting = 1;
    tick(0);
    entities[3].p->is_dead = 1;
    tick(4000);
    assert(!reports);
    entities[3].p->is_dead = 0;
    entities[3].nonhuman = 1;
    tick(100);
    tick(4000);
    assert(!reports);
    entities[3].nonhuman = 0;
    tick(100);
    wanted(2, 3, 1);
    tick(4000);
    assert(!reports);

    reset();
    add(3, 4, 0);
    add(4, -15, 1);
    entities[2].shooting = 1;
    tick(0);
    assert(reports == 1 && tasks == 1);
    assert(!peo_law_report(&frame, entities[2].p->ref, entities[2].p->pos, 1, 3, 0));
    tick(4000);
    assert(reports == 1 && dispatches[2] == 1);
    frame.mission_suspended = 1;
    tick(4000);
    assert(!mod_police_ai_engaged_count());

    reset();
    add(3, -8, 1);
    mock_heading = 3.14159265f;
    entities[2].victim = frame.player_ref;
    tick(0);
    assert(!reports);
    mock_heading = 0;
    entities[2].forbidden = 1;
    tick(100);
    assert(reports == 1 && !tasks && crime == PEO_CRIME_ASSAULT_MELEE);
    reset();
    add(3, -8, 1);
    entities[2].damaged_by = 1;
    entities[2].victim = frame.player_ref;
    tick(100);
    assert(!reports);
    reset();
    add(3, -8, 1);
    entities[1].victim = entities[2].p->ref;
    tick(100);
    entities[2].victim = frame.player_ref;
    tick(100);
    assert(!reports);
    reset();
    add(3, -8, 1);
    entities[2].victim = frame.player_ref;
    mock_heading = 3.14159265f;
    tick(100);
    entities[2].damaged_by = 1;
    mock_heading = 0;
    tick(100);
    assert(reports == 1);

    reset();
    add(3, -8, 1);
    entities[3].shooting = 1;
    entities[2].damaged_by = 3;
    entities[3].fighting = 1; /* Officer fired at someone else. */
    tick(0);
    assert(!reports && !tasks);
    entities[3].fighting = 2;
    tick(100);
    assert(!reports && !tasks);
    entities[2].fighting = 3;
    page.cfg.crime_one_circle = 1; /* Legacy global cooldown is opt-in. */
    frame.active_incidents = 1;
    tick(0);
    frame.active_incidents = 0;
    tick(100);
    tick(14999);
    assert(!reports);
    dispatch_radio_set_mode(2);
    tick(1);
    assert(reports == 1 && !scanner && !tasks);
    reset();
    add(3, -8, 1);
    entities[3].shooting = 1;
    entities[2].damaged_by = entities[2].fighting = 3;
    entities[3].fighting = 2;
    frame.active_incidents = 2;
    tick(0);
    assert(reports == 1 && dispatches[2] == 1);
    reset();
    add(3, -2, 1);
    entities[3].damaged_by = 2;
    entities[2].victim = entities[3].p->ref;
    tick(0);
    assert(reports == 1 && crime == PEO_CRIME_COP_ASSAULT);
}

static void test_arrest_priority(void) {
    /* An unarmed assault in an active cordon can enter the threat list before the
     * new one-star report is visible in the world snapshot. No combat task may win. */
    reset();
    add(3, 0, 1);
    entities[2].victim = entities[3].p->ref;
    entities[3].damaged_by = 2;
    frame.active_incidents = 1;
    tick(0);
    assert(reports == 1 && dispatches[2] == 1 && !tasks);
    assert(peo_law_arrest_pending(&frame, entities[2].p->ref));
    wanted(2, 1, 321);
    tick(50);
    assert(!peo_law_arrest_pending(&frame, entities[2].p->ref));
    assert(!tasks && !mod_police_ai_engaged_count());
    /* A witnessed armed attack revokes the reservation and raises the case.
     * Only after the game confirms one star again can an unarmed suspect be reserved. */
    entities[2].armed = 1;
    tick(100);
    assert(entities[2].stars == 3 && tasks == 1 && target_slot == 2 && mod_police_ai_engaged_count() == 1);
    entities[2].armed = 0;
    wanted(2, 1, 321);
    tick(2100);
    assert(tasks == 1 && !mod_police_ai_engaged_count());
    /* A second armed shooter still receives a targeted response. A broad
     * attack in the same radius could include the original arrest subject. */
    hostile = 1;
    add(4, 3, 0);
    entities[4].shooting = entities[4].armed = 1;
    tick(50);
    assert(tasks == 2 && target_slot == 4 && !area_tasks);
    wanted(2, 2, 321);
    tick(2100);
    /* The former arrest subject is still attacking. Keep both threats separate. */
    assert(tasks == 3 && target_slot == 4 && !area_tasks);
    entities[2].victim = (PeoEntityRef){0};
    tick(4100);
    assert(!area_tasks);

    /* An unrelated shootout across town keeps its configured response. */
    reset();
    hostile = 1;
    wanted(2, 1, 323);
    add(3, 0, 1);
    add(4, 3, 0);
    add(5, 125, 1);
    add(6, 128, 0);
    entities[4].shooting = entities[6].shooting = 1;
    frame.active_incidents = 1;
    tick(0);
    assert(tasks == 2 && target_slot == 4 && area_tasks == 1);

    reset();
    tick(0);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    assert(peo_law_arrest_pending(&frame, p->ref));
    PeoEntityRef other = p->ref;
    ++other.hi;
    assert(!peo_law_arrest_pending(&frame, other));
    tick(LAW_REPORT_WAIT_MS);
    assert(!peo_law_arrest_pending(&frame, p->ref));

    for (int scenario = 0; scenario < 5; ++scenario) {
        reset();
        add(3, 0, 1);
        frame.active_incidents = 1;
        entities[2].victim = entities[3].p->ref;
        entities[3].damaged_by = 2;
        wanted(2, 1, 322);
        if (scenario == 0) entities[2].forbidden = 1;
        if (scenario == 1) page.cfg.arrest_enabled = 0;
        if (scenario == 2) frame.player_wanted_level = 1;
        if (scenario == 3) page.cfg.arrest_nonlethal_force = 0;
        if (scenario == 4) entities[2].shooting = 1;
        tick(0);
        /* 禁捕、逮捕关闭或玩家案件都不应把一星徒手袭警升级成致命指令。
         * 显式关闭非致命模式和真实开枪仍按战斗处理。 */
        assert(tasks == (scenario >= 3) && (!tasks || target_slot == 2));
    }
    puts("PASS close arrest before and after the first dispatch, combat memory and armed case isolation");
}

static void test_external_police_sight(void) {
    for (int search = 0; search <= 1; ++search) {
        reset();
        page.cfg.pursuit_legacy_timing = 1;
        page.cfg.law_last_seen_search = search;
        PeoPedSnap *p = entities[2].p;
        wanted(2, 1, 43);
        frame.active_incidents = 1;
        entities[2].fleeing = 1;
        frame.player_pos = p->pos;
        tick(0);
        tick(60000);
        assert(!mod_pursuit_active_count() && !dispatches[2] && !raises);
        PeoPedSnap *cop = add(3, 12, 1); /* Facing away. */
        tick(250);
        assert(!created && !mod_pursuit_active_count());
        cop->pos.y = 0;
        entities[3].occluded = 2;
        tick(250);
        assert(!created && !mod_pursuit_active_count());
        entities[3].occluded = 0;
        frame.player_pos.x = 500;
        tick(250);
        assert(created == 1 && g_blips[0].spotted && mod_pursuit_active_count() == 1 && dispatches[2] == 1);
        tick(59000);
        int sent = dispatches[2];
        entities[3].occluded = 2;
        frame.player_pos = p->pos;
        tick(250);
        tick(10000);
        assert(find_track(p->ref)->elapsed_ms == 59000 && dispatches[2] == sent && !raises);
        assert(!peo_law_case_owned(p->ref, 43) && !position_updates && !clears);
        entities[2].spotted = 1;
        tick(250);
        tick(750);
        assert(!raises);
        tick(250);
        assert(raises == 1 && entities[2].stars == 3);
        entities[2].spotted = 0;
        tick(250);
        tick(15000);
        tick(250);
        assert(!mod_pursuit_active_count() && !clears && !peo_law_case_owned(p->ref, 43));
    }

    /* A remote officer sees the shot only on this frame. This sighting cannot
     * be transferred to a new incident or to a recycled actor. */
    reset();
    PeoPedSnap *p = entities[2].p;
    wanted(2, 3, 45);
    frame.active_incidents = 1;
    add(3, 42, 1);
    entities[2].armed = entities[2].shooting = entities[2].fleeing = 1;
    tick(0);
    assert(peo_law_sight_source(&frame, p) == PEO_SIGHT_DIRECT);
    assert(created == 1 && g_blips[0].spotted && mod_pursuit_active_count() == 1 && !peo_law_case_owned(p->ref, 45));
    PeoPedSnap other = *p;
    other.incident_id++;
    assert(peo_law_sight_source(&frame, &other) == PEO_SIGHT_NONE);
    other = *p;
    other.ref.hi++;
    assert(peo_law_sight_source(&frame, &other) == PEO_SIGHT_NONE);
    entities[2].shooting = 0;
    tick(250);
    assert(!peo_law_police_sight(&frame, p->ref, 45));
    assert(find_track(p->ref)->elapsed_ms == 0 && !clears);
    frame.ped_count = 1; /* Actor still exists outside the snapshot. */
    tick(1000);
    assert(find_track(p->ref)->elapsed_ms == 0);
    entities[2].spotted = 1;
    tick(250);
    tick(250);
    assert(find_track(p->ref)->elapsed_ms == 250);
    entities[2].spotted = 0;
    tick(250);
    tick(15000);
    assert(!mod_pursuit_active_count() && !clears && !position_updates);
    puts("PASS external case needs real police sight, direct sight is per frame, subject and case");
}

static void test_pursuit(void) {
    reset();
    page.cfg.vcpd_max_reinforce = 3;
    page.cfg.pursuit_legacy_timing = 1;
    wanted(2, 1, 43);
    frame.now_ms = UINT32_MAX - 500;
    entities[2].spotted = 1;
    entities[2].fleeing = 1;
    entities[2].vehicle = car;
    seated = entities[2].p->ref;
    tick(0);
    assert(dispatches[2] == 1 && drives == 1);
    tick(1000);
    frame.mission_suspended = 1;
    tick(500000);
    frame.mission_suspended = 0;
    tick(500000);
    assert(!raises && dispatches[2] == 1 && drives == 1);
    tick(59000);
    assert(raises == 1 && dispatches[2] == 2 && drives == 1);
    assert(!peo_law_reinforce(&frame, seated, entities[2].p->pos));
    tick(120000);
    tick(120000);
    assert(dispatches[2] == 3 && drives == 1);
    entities[2].p->is_dead = 1;
    tick(500);
    peo_law_clear(&frame, seated);
    peo_law_clear(NULL, seated);
    assert(clears == 1 && !mod_pursuit_active_count());

    reset();
    wanted(2, 1, 100);
    entities[2].incident = 101;
    peo_law_frame_begin(&frame);
    peo_law_clear(&frame, entities[2].p->ref);
    assert(!clears);
    wanted(2, 1, 101);
    page.cfg.vcpd_max_reinforce = 0;
    entities[2].spotted = 1;
    entities[2].fleeing = 1;
    tick(100);
    assert(!dispatches[2]);
    frame.player_valid = valid_world = 0;
    tick(100);
    assert(!mod_pursuit_active_count());
}

static void test_owned_case_suspension(void) {
    reset();
    frame.now_ms = UINT32_MAX - 20000U;
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 2, 0));
    wanted(2, 2, 902);
    entities[2].spotted = 1;
    p->in_vehicle = 1;
    seated = p->ref;
    entities[2].vehicle = car;
    tick(0);
    tick(5000);
    assert(mod_pursuit_active_count() == 1 && !clears);
    frame.mission_suspended = 1;
    tick(50);
    tick(LAW_IDLE_MS);
    frame.mission_suspended = 0;
    tick(50);
    assert(!clears && mod_pursuit_active_count() == 1);
    assert(find_track(p->ref)->elapsed_ms == 5000 && entities[2].stars == 2);
    assert(find_track(p->ref)->step_ms == 2000U);
    for (int i = 0; i < 98; ++i) tick(1000);
    assert(!clears && entities[2].stars == 3);
    /* Mission protection cannot extend the hard lifetime of a reported case. */
    frame.mission_suspended = 1;
    tick(LAW_MAX_REPORT_MS);
    assert(!clears);
    frame.mission_suspended = 0;
    tick(50);
    assert(clears == 1 && !mod_pursuit_active_count());

    reset();
    peo_law_frame_begin(&frame);
    p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 1, 1));
    wanted(2, 1, 903);
    tick(0);
    tick(LAW_IDLE_MS - 1000U);
    frame.mission_suspended = 1;
    tick(50);
    tick(LAW_IDLE_MS);
    frame.mission_suspended = 0;
    tick(50);
    tick(999);
    assert(!clears);
    tick(1);
    assert(clears == 1);
    puts("PASS mission protection freezes case inactivity but preserves idle age and lifetime");
}

static void test_owned_driver_activity(void) {
    reset();
    page.cfg.law_last_seen_search = 0;
    peo_law_frame_begin(&frame);
    PeoPedSnap *p = entities[2].p;
    assert(peo_law_report(&frame, p->ref, p->pos, 123, 2, 0));
    wanted(2, 2, 902);
    p->in_vehicle = 1;
    seated = p->ref;
    entities[2].vehicle = car;
    tick(0);
    assert(!mod_pursuit_active_count());
    entities[2].spotted = 1;
    tick(250);
    assert(peo_law_case_owned(p->ref, 902) && mod_pursuit_active_count() == 1);
    int initial_raises = raises;
    /* Only the car reports 3 m/s. Police see it despite the missing fleeing flag. */
    for (unsigned ms = 250; ms + 250 < LAW_MAX_REPORT_MS; ms += 250) {
        p->pos.y += 0.75f;
        frame.player_pos.y += 0.75f;
        tick(250);
        p->wanted_level = (uint8_t)entities[2].stars;
        assert(!clears && mod_pursuit_active_count() == 1);
        if (ms < 55000U) assert(raises == initial_raises);
        if (ms == 55000U) assert(raises == initial_raises + 1 && p->wanted_level == 3);
    }
    assert(page.cfg.vcpd_max_reinforce == 255 && dispatches[2] > 11); /* beyond the former 10 rounds */

    /* The stepped defaults require 370s from two stars (415s from one).
     * The old six-minute cap must not cut a confirmed live chase short. */
    for (unsigned i = 0; i < 44; ++i) {
        tick(250);
        p->wanted_level = (uint8_t)entities[2].stars;
        assert(!clears && mod_pursuit_active_count() == 1);
    }
    assert(p->wanted_level == 5 && raises == initial_raises + 3);
    entities[2].spotted = 0;
    for (int i = 0; i < 60; ++i) tick(250);
    assert(!clears && mod_pursuit_active_count() == 1);
    tick(250);
    assert(clears == 1 && !mod_pursuit_active_count());
    puts("PASS owned driver completes full five-star ladder beyond six minutes, expires after losing contact");
}

static void test_witnessed_escalation(void) {
    PeoPedSnap *p = report_case(1);
    add(3, 5, 1);
    int initial = raises;
    entities[2].victim = entities[3].p->ref;
    entities[2].melee_weapon = 1;
    entities[3].damaged_by = 2;
    tick(100);
    assert(entities[2].stars == 2 && raises == initial + 1);
    p->wanted_level = 2;
    entities[2].shooting = 1;
    entities[3].occluded = 2;
    tick(100);
    assert(raises == initial + 1);
    entities[3].occluded = 0;
    tick(100);
    assert(entities[2].stars == 3 && raises == initial + 2 && reports == 1 && dispatches[2] == 1);
    entities[2].stars = 2; /* Simulate delayed native confirmation. */
    tick(3900);
    assert(raises == initial + 2);
    tick(100);
    assert(raises == initial + 3 && reports == 1 && dispatches[2] == 1);
    wanted(2, 4, 702);
    tick(5000);
    assert(entities[2].stars == 4 && raises == initial + 3);

    for (int i = 0; i < 7; ++i) {
        p = report_case(1);
        initial = raises;
        add(3, 5, 1);
        entities[2].shooting = 1;
        switch (i) {
            case 0: wanted(2, 1, 703); break;
            case 1: ++entities[2].incident; break;
            case 2: entities[2].owner = (uintptr_t)&entities[3]; break;
            case 3: peo_law_clear(&frame, p->ref); break;
            case 4: p->is_cuffed = 1; break;
            case 5: frame.mission_suspended = 1; break;
            case 6: entities[2].stars = 0; break;
        }
        tick(100);
        /* A new native case still gets its own first proximity assist. */
        assert(raises == initial && reports == 1 && dispatches[2] == 1 + (i == 0));
        if (i == 0) assert(!peo_law_case_owned(p->ref, 703));
    }
    reset();
    wanted(2, 1, 702);
    add(3, 5, 1);
    entities[2].shooting = 1;
    tick(0);
    assert(!reports && !raises && entities[2].stars == 1);
    puts("PASS direct escalation, no duplicate dispatch, visibility, external and replaced cases");
}

static void test_brawls(void) {
    for (int a = 2; a <= 3; ++a) {
        reset();
        add(3, 4, 0);
        int b = 5 - a;
        entities[a].victim = entities[b].p->ref;
        entities[b].damaged_by = a;
        tick(0);
        entities[b].victim = entities[a].p->ref;
        entities[a].damaged_by = b;
        add(4, 5, 1);
        tick(100);
        assert(crime_evidence_defense(&frame, entities[b].p));
        assert(!crime_evidence_defense(&frame, entities[a].p));
        tick(4000);
        assert(reports == 1 && dispatches[a] == 1 && !dispatches[b]);
    }
    reset();
    add(3, 4, 0);
    entities[2].victim = entities[3].p->ref;
    entities[3].victim = entities[2].p->ref;
    tick(0);
    assert(!crime_evidence_defense(&frame, entities[2].p));
    assert(!crime_evidence_defense(&frame, entities[3].p));

    for (int i = 0; i < 8; ++i) {
        reset();
        add(3, 4, 0);
        add(4, 6, 0);
        entities[3].victim = entities[2].p->ref;
        tick(0);
        entities[3].victim = (PeoEntityRef){0};
        entities[2].victim = entities[3].p->ref;
        crime_evidence_begin(&frame);
        assert(crime_evidence_defense(&frame, entities[2].p));
        switch (i) {
            case 0: entities[3].fleeing = 1; break;
            case 1: entities[3].knocked = 1; break;
            case 2: entities[2].victim = entities[4].p->ref; break;
            case 3: entities[2].melee_weapon = 1; break;
            case 4: entities[2].shooting = 1; break;
            case 5: ++entities[2].p->ref.hi; break;
            case 6: tick(5000); break;
            case 7: frame.mission_suspended = 1; tick(100); frame.mission_suspended = 0; break;
        }
        crime_evidence_begin(&frame);
        assert(!crime_evidence_defense(&frame, entities[2].p));
    }
    puts("PASS first attacker, unarmed defence, both scan orders, expiry and identity isolation");
}

static void test_current_witnesses(void) {
    for (int seen = 0; seen <= 1; ++seen) {
        reset();
        add(3, 5, 0);
        add(4, 7, 0); /* An independent witness can report the assault from the start. */
        entities[2].victim = entities[3].p->ref;
        entities[3].damaged_by = 2;
        tick(0);
        entities[2].victim = (PeoEntityRef){0};
        entities[2].shooting = 1;
        entities[3].interior = entities[4].interior = seen ? 0 : 4;
        tick(1500);
        entities[2].shooting = 0;
        tick(2500);
        assert(reports == !seen);
        tick(1500);
        assert(reports == 1 && crime == (seen ? PEO_CRIME_DISCHARGE_GUN : PEO_CRIME_ASSAULT_MELEE));
        assert(entities[2].stars == (seen ? 3 : 1));
    }
    for (int i = 0; i < 3; ++i) {
        reset();
        add(3, 5, 0);
        if (!i) entities[3].interior = 2;
        if (i == 2) add(4, 6, 0);
        entities[2].shooting = 1;
        tick(0);
        entities[2].shooting = 0;
        entities[3].interior = 0;
        if (i) ++entities[3].p->ref.hi;
        tick(4000);
        assert(reports == (i == 2));
    }
    reset();
    add(3, 5, 0);
    entities[2].victim = entities[3].p->ref;
    entities[2].melee_weapon = 1;
    entities[3].damaged_by = 2;
    tick(0);
    entities[2].victim = (PeoEntityRef){0};
    tick(100); /* The victim can start a call now. */
    tick(4000);
    assert(reports == 1 && entities[2].stars == 2 && crime == PEO_CRIME_ASSAULT_ARMED);

    for (int i = 0; i < 6; ++i) {
        reset();
        add(3, 4, i == 1);
        if (i == 2) page.cfg.crime_report_carjack = 0;
        entities[2].jacking = i != 3;
        if (i == 1 || i == 2) entities[2].victim = entities[3].p->ref;
        tick(0);
        assert(reports == (i == 1));
        entities[2].jacking = 0;
        entities[2].victim = (PeoEntityRef){0};
        entities[2].p->in_vehicle = 1;
        entities[2].vehicle = car;
        if (i == 4) ++entities[2].p->ref.hi;
        if (i == 5) { frame.mission_suspended = 1; tick(100); frame.mission_suspended = 0; }
        tick(4000);
        assert(reports == (i < 2));
        if (reports) assert(crime == PEO_CRIME_CARJACK && entities[2].stars == 2);
    }

    for (int i = 0; i < 3; ++i) {
        reset();
        add(3, 5, 0);
        entities[2].crew = entities[2].shooting = 1;
        if (i == 1) entities[3].crew = 1;
        if (i == 2) page.cfg.crime_report_gang_members = 0;
        tick(0);
        entities[2].shooting = 0;
        tick(4000);
        assert(reports == !i && !dispatches[3]);
        if (i) continue;
        wanted(2, 3, 409);
        entities[2].spotted = entities[2].p->in_vehicle = 1;
        entities[2].vehicle = car;
        seated = entities[2].p->ref;
        tick(250);
        assert(peo_law_case_owned(seated, 409) && mod_pursuit_active_count() == 0 && !drives);
    }
    reset();
    add(3, 4, 0);
    add(4, 7, 0);
    entities[2].jacking = entities[3].shooting = 1;
    tick(0);
    tick(4000);
    tick(300);
    assert(reports == 2 && entities[2].stars == 2 && entities[3].stars == 3 && !dispatches[4]);
    puts("PASS original witnesses, obstruction, carjacking, normal entry, armed melee, crew and parallel reports");
}

#include "assignment_cases.h"
#include "cordon_cases.h"
#include "crime_boundary_cases.h"
#include "traffic_cases.h"
#include "driving_cases.h"
#include "duty_witness_cases.h"
#include "witness_cases.h"
#include "peo_witness_cases.h"

static void test_player_sight_and_native_blip_cleanup(void) {
    /* 未立案犯罪即使在玩家视野内也不招警 */
    reset();
    frame.player_pos = (PeoVec3){0.f, 0.f, 0.f};
    frame.peds[0].ref = (PeoEntityRef){1, 1};
    frame.player_ref = (PeoEntityRef){1, 1};
    frame.player_ptr = &entities[1];
    entities[1].p = &frame.peds[0];
    entities[1].p->slot = 1;
    entities[1].p->ref = (PeoEntityRef){1, 1};
    entities[1].p->ptr = &entities[1];
    entities[1].p->is_player = 1;
    entities[2].on_screen = 1;
    entities[2].shooting = 1;
    tick(0);
    assert(reports == 0);

    /* 自由玩家看到嫌犯不能挪动警戒圈。在勤并且视线畅通才算警方目击。 */
    wanted(2, 2, 701);
    entities[2].shooting = 0;
    entities[2].spotted = 0;
    entities[2].on_screen = 1;
    assert(peo_law_sight_source(&frame, entities[2].p) == PEO_SIGHT_NONE);
    frame.player_on_duty=1;
    assert(peo_law_sight_source(&frame, entities[2].p) == PEO_SIGHT_PLAYER);
    tick(300);
    entities[2].on_screen = 0;
    assert(peo_law_sight_source(&frame, entities[2].p) == PEO_SIGHT_NONE);

    /* 玩家自身通缉变化不替换 NPC 的淡蓝圈。 */
    frame.player_wanted_level = 0;
    tick(300);
    assert(created == 1 && circle_live[1]);
    frame.player_wanted_level = 2;
    tick(300);
    assert(created == 1 && circle_live[1] && !removed);
    frame.player_wanted_level = 0;

    /* 无限制手动举报放行搭档/非人类；自动路径仍拦截 */
    reset();
    tick(0);
    entities[2].nonhuman = 1;
    assert(peo_law_submit(&frame, entities[2].p->ref, entities[2].p->pos, 123, 2, 0) == PEO_LAW_REJECTED);
    assert(peo_law_submit_manual(&frame, entities[2].p->ref, entities[2].p->pos, 123, 2, 0) == PEO_LAW_DISPATCH_REQUESTED);

    /* 死亡后只结原案。附近警员不驻守、不停步、不强清任务。 */
    clears = 0;
    add(3, 4.f, 1);
    wanted(2, 2, 702);
    entities[2].p->is_dead = 1;
    tick(100);
    assert(clears >= 1 && !tasks && !settled && !entities[3].task_clears);

    /* 三人同非平民关系组团伙作案：三人全部被警员直击立案 */
    reset();
    add(3, 5.f, 0);
    add(4, 6.f, 0);
    add(5, -2.f, 1); /* 警员 1，朝 +Y 面向嫌犯 */
    add(6, -3.f, 1); /* 警员 2 */
    add(7, -4.f, 1); /* 警员 3 */
    mock_heading = 0.0f;
    entities[2].rel_group = 0x55AA1122U;
    entities[3].rel_group = 0x55AA1122U;
    entities[4].rel_group = 0x55AA1122U;
    entities[2].shooting = 1;
    entities[3].shooting = 1;
    entities[4].shooting = 1;
    entities[2].fighting = 5;
    entities[3].fighting = 5;
    entities[4].fighting = 5;
    tick(0);
    assert(reports >= 1 && reports <= 3);
    tick(300);
    tick(300);
    tick(300);
    assert(reports >= 3);
    puts("PASS player sight, native blip cleanup, manual unlimited report, death clear ordering and group crime");
}

static void test_player_cordon_shield(void) {
    /* 默认不干预玩家。显式启用旧保护时再测试其行为。 */
    reset();
    frame.active_incidents = 1;
    frame.player_wanted_level = 0;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action && !shield_clears);
    page.cfg.law_player_cordon_shield = 1;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(shield_ignore == 1 && shield_suppress == 1 && shield_action == 1);

    frame.player_wanted_level = 1;
    frame.now_ms += 100U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(shield_clears == 1 && shield_ignore == 1);

    /* 2. 主动开枪 -> 立即撤销 3 项标志，12 秒内不恢复，过后恢复 */
    frame.player_wanted_level = 0;
    entities[1].shooting = 1;
    frame.now_ms += 100U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);
    entities[1].shooting = 0;
    frame.now_ms += 5000U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);
    frame.now_ms += 8000U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(shield_ignore == 1 && shield_suppress == 1 && shield_action == 1);

    /* 3. 近战 / 劫车 / 伤人分别撤销保护 */
    entities[1].victim = entities[2].p->ref;
    frame.now_ms += 100U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);
    entities[1].victim = (PeoEntityRef){0};
    frame.now_ms += 13000U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(shield_ignore == 1);

    entities[1].jacking = 1;
    frame.now_ms += 100U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);
    entities[1].jacking = 0;
    frame.now_ms += 13000U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(shield_ignore == 1);

    entities[2].damaged_by = 1;
    frame.now_ms += 100U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);
    entities[2].damaged_by = 0;
    frame.now_ms += 13000U;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(shield_ignore == 1);

    /* Releasing an old shift must never clear flags on the next character. */
    PeoFrameCtx switched = frame;
    switched.player_ref = entities[2].p->ref;
    peo_law_release_player_shield(&switched);
    assert(peo_ref_equal(shield_removed, frame.player_ref) && !shield_ignore);
    peo_law_update_player_shield(&frame);
    /* 4. 玩家角色切换 -> 旧角色标志被释放且重置 */
    entities[1].p->ref.hi += 1U;
    frame.player_ref = entities[1].p->ref;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(shield_ignore == 1 && shield_suppress == 1 && shield_action == 1);

    /* 5. 关闭开关或升到 2 星 -> 彻底关闭护盾 */
    page.cfg.law_player_cordon_shield = 0;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);

    page.cfg.law_player_cordon_shield = 1;
    frame.player_wanted_level = 2;
    peo_law_frame_begin(&frame);
    peo_law_update_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);

    peo_law_release_player_shield(&frame);
    assert(!shield_ignore && !shield_suppress && !shield_action);
    puts("PASS innocent player cordon shield, 1-star clear, offense revocation, player switch and off switch");
}

static void test_group_wanted_sync_and_hold_cop_sight(void) {
    /* 1. 3 人团伙同帧开火：单帧最多提交 1 次立案防崩，随后 250ms 周期串行补齐 */
    reset();
    add(3, 5.f, 0);
    add(4, 6.f, 0);
    add(5, -2.f, 1);
    add(6, -3.f, 1);
    add(7, -4.f, 1);
    mock_heading = 0.0f;
    entities[2].rel_group = entities[3].rel_group = entities[4].rel_group = 0x55AA1122U;
    entities[2].shooting = entities[3].shooting = entities[4].shooting = 1;
    entities[2].fighting = entities[3].fighting = entities[4].fighting = 5;
    tick(0);
    assert(reports == 1);
    tick(300);
    assert(reports == 2);
    tick(300);
    assert(reports == 3);

    /* 星级联动、独立来源和换人由 group_cases.h 覆盖。 */
    /* 4. 占点帮派持枪未开枪，35m 内正面有视线警员立刻反应立案 */
    reset();
    mock_hold_mode = 1;
    mock_gang_order_id = 9;
    add(3, -2.f, 1);
    mock_heading = 0.0f;
    entities[2].crew = 1;
    entities[2].armed = 1;
    entities[2].shooting = 0;
    tick(0);
    assert(reports == 1 && entities[2].stars >= 2);
    mock_hold_mode = 0;
    puts("PASS group crime serialization and hold armed cop sight");
}

static void test_hold_attack_identity(void) {
    for (int changed = 0; changed < 3; ++changed) {
        reset();
        mock_hold_mode = 1;
        entities[2].crew = 1;
        add(3, 5, 0);
        tick(0);
        ++frame.now_ms;
        peo_law_frame_begin(&frame);
        PeoPedSnap *p = entities[2].p;
        mod_npc_crime_note_attack(&frame, p, 1, (PeoEntityRef){0});
        assert(crime_evidence_pending() == 1);
        if (changed == 1) p->slot = 4;
        if (changed == 2) replaced_ptr = 1;
        mod_npc_crime_tick(&frame);
        assert(!crime_evidence_pending() && !reports && report_slot(p)->waiting == !changed);
        assert(page.tel.script_stage == PEO_STAGE_CRIME);
        mock_hold_mode = 0;
    }
    puts("PASS hold gunfire preserves a valid witness and rejects slot or actor replacement");
}

#include "pursuit_cases.h"
#include "duty_cases.h"
#include "duty_shield_cases.h"
#include "evidence_cases.h"
#include "firearm_cases.h"
#include "witnessed_raise_cases.h"
#include "group_cases.h"
#include "native_response_cases.h"
#include "patrol_progress_cases.h"
#include "intake_cases.h"
#include "report_gap_cases.h"
#include "fire_exchange_cases.h"

int main(void) {
    test_fire_exchange();
    test_repeated_fire_witness();
    test_witness_snapshot_gaps();
    test_no_receipt_release();
    test_pending_evidence_priority();
    test_intake_cases();
    test_patrol_progress_cases();
    test_native_response_cases();
    test_evidence_cases();
    test_firearm_cases();
    test_witnessed_raise_cases();
    test_player_duty();
    test_duty_shield();
    test_pursuit_cases();
    test_hold_attack_identity();
    test_reuse_after_unbound_expiry();
    test_receipt_diagnostics();
    test_late_receipts();
    test_manual_snapshot_restore();
    test_dispatch_and_radio_boundaries();
    test_crime_boundaries();
    test_player_sight_and_native_blip_cleanup();
    test_group_wanted_sync_and_hold_cop_sight();
    test_player_cordon_shield();
    test_peo_witness_cases();
    test_witness_cases();
    test_witnessed_escalation();
    test_brawls();
    test_current_witnesses();
    test_police_assignment();
    test_cordon_entry();
    test_traffic_cases();
    test_driving_cases();
    test_duty_witness_cases();
    test_released_case_owner();
    test_last_seen();
    test_dynamic_backup();
    test_patrol_quota();
    test_direct_sight_and_handoff();
    test_report_results();
    test_clear_handoff();
    test_report_ownership_window();
    test_reinforcement();
    test_cuffed_transport();
    test_native_escort_transport();
    test_single_ring_and_external_cases();
    test_spot_and_map();
    test_expiry_and_cordon();
    test_crimes();
    test_arrest_priority();
    test_external_police_sight();
    test_pursuit();
    test_owned_driver_activity();
    test_owned_case_suspension();
    test_group_cases();
    puts("law tests passed");
    return 0;
}
