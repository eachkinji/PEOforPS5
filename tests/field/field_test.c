/* Run the same simulated world, officer ownership and actual AI sessions as
 * the arrest tests. Only player-specific command receipts differ. */
#define main other_arrest_tests
#include "../arrest/arrest_test.c"
#undef main
#include "police_assignment.c"

static struct {
    int visible, on_screen, leaves, stands, hands, enters, item, gun, rear, recovered, pending, escapes, reports;
    uint32_t reported;
    char text[144];
} obs;

int peo_law_duty_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoPedSnap *out) {
    if (!obs.recovered || ref.lo != SUS || m.stale) return 0;
    *out = ctx->peds[0];
    return 1;
}
int peo_law_duty_case(const PeoPedSnap *p, PeoDutyCase *c) {
    if (m.closed || p->ref.lo != SUS || p->incident_id != CASE_ID || CASE_ID == PEO_INCIDENT_NONE ||
        OWNER != ((uintptr_t)actors[SUS] | 3))
        return 0;
    *c = (PeoDutyCase){.reported_ms=obs.reported, .incident=CASE_ID, .stars=STARS,
                       .visible=obs.visible, .custody=m.cuffed};
    return 1;
}
int peo_language_chinese(void) { return 0; }
int peo_ent_on_screen(PeoEntityRef ref) { return ref.lo == SUS && obs.on_screen; }
int peo_ped_has_weapon(PeoEntityRef ref, uint32_t weapon) { return obs.item && weapon == 0xB46F4EFEU; }
int peo_snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    int n = vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    assert(n > 0 && (size_t)n < cap);
    return n;
}
static void say(const char *text) { snprintf(obs.text, sizeof(obs.text), "%s", text); }
static int weapon(PeoEntityRef ref, int flags) {
    assert(ref.lo == SUS);
    return (obs.gun && (flags & 4)) || (m.melee_weapon && (flags & 1));
}
int peo_law_report(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos, uint32_t crime, int stars, int lethal) {
    ++obs.reports;
    return 1;
}
int peo_law_report_pending(PeoEntityRef ref) { return obs.pending; }
int peo_ped_is_ambient(PeoEntityRef ref) { return ref.lo == SUS; }
uint64_t peo_ent_model(PeoEntityRef ref) { return ref.lo == PLAYER ? 0x1122334455667788ULL : 0; }
static void order(PeoEntityRef ref) {
    assert(ref.lo == SUS && ctrl.tel.script_stage == PEO_STAGE_ARREST);
    assert((peo_is_suspect_in_arrest_session(SUS) || CASE_ID == PEO_INCIDENT_NONE) &&
           !mod_arrest_active_count());
    assert(!mod_arrest_has_officer(SUS) && !m.stale && !m.grappler && !m.arresting);
}
static void hands(PeoEntityRef ref, int ms, PeoEntityRef player) {
    order(ref);
    assert(ms > 0 && player.lo == PLAYER && !m.cuffed);
    ++obs.hands;
}
static void stand(PeoEntityRef ref, int ms) { order(ref); assert(ms > 0); ++obs.stands; }
static void stop_car(PeoEntityRef car, float dist, int seconds) {
    assert(car.lo == CAR && m.seats[0].lo == SUS && dist > 0 && seconds > 0);
    ++m.halts; m.braking = 1;
}
void peo_task_leave_any_vehicle(PeoEntityRef ref, int delay, int flags) {
    order(ref);
    assert(m.vehicles[SUS].lo == CAR && m.speed[CAR] <= .5f);
    ++obs.leaves;
}
static void field_board(PeoEntityRef ref, PeoEntityRef car, int ms, int seat, float speed, int opts) {
    order(ref);
    assert(car.lo == CAR && m.seats[0].lo == PLAYER && m.cuffed && seat >= 1 && seat <= 2);
    assert(!m.seats[seat + 1].lo && m.speed[CAR] <= .5f);
    ++obs.enters; obs.rear = seat;
}
#define peo_hud_show_text say
#define peo_ped_is_armed weapon
#define peo_task_hands_up hands
#define peo_task_stand_still stand
#define peo_veh_halt stop_car
#define peo_task_enter_vehicle field_board
static void escape_on_foot(PeoEntityRef ref, PeoVec3 to) {
    order(ref);
    assert(!m.guards[SUS] && !m.cuffed && !m.vehicles[SUS].lo);
    ++obs.escapes;
}
void peo_task_veh_flee_coord(PeoEntityRef ref, PeoEntityRef car, PeoVec3 from, float speed) {
    order(ref);
    assert(!m.guards[SUS] && !m.cuffed && m.vehicles[SUS].lo == car.lo);
    ++obs.escapes;
}
#define peo_task_gang_run_to escape_on_foot
#include "duty_field.c"
#undef peo_task_gang_run_to
#include "peo_callout.h"

static void start(void) {
    duty_field_reset(NULL);
    duty_evidence_reset();
    reset();
    memset(&obs, 0, sizeof(obs));
    obs.visible = obs.on_screen = 1;
    obs.reported = 7700;
    m.owned = frame.player_on_duty = 1;
    ctrl.tel.script_stage = PEO_STAGE_PHONE;
}

static void advance(uint32_t ms) {
    clock_ms = frame.now_ms += ms;
    duty_field_update(&frame, 0);
    assert(ctrl.tel.script_stage == PEO_STAGE_PHONE);
}

static int command(int action, int station) {
    int ok = duty_field_command(&frame, action, &frame.peds[0], 123, station);
    assert(ctrl.tel.script_stage == PEO_STAGE_PHONE);
    return ok;
}

static void cuffs(void) {
    assert(command(PH_DUTY_SURRENDER, 0));
    assert(!command(PH_DUTY_CUFF, 0));
    advance(650);
    assert(command(PH_DUTY_CUFF, 0));
    assert(duty_field_stage() == DUTY_F_HANDS_UP && !command(PH_DUTY_ESCORT, 0));
    advance(180);
    assert(duty_field_stage() == DUTY_F_CUFFED && m.cuffed && m.guards[SUS]);
    assert(!command(PH_DUTY_CUFF, 0) && !command(PH_DUTY_STOP, 0));
    frame.peds[0].is_cuffed = 1;
}

static void rejection(void) {
#define DENY(x) do { start(); x; assert(!command(PH_DUTY_SURRENDER, 0)); \
    assert(!obs.hands && !m.guards[SUS] && !m.cuffs_on && !obs.reports && !m.clears); } while (0)
    DENY(frame.player_on_duty=0);
    DENY(frame.mission_suspended=1);
    DENY(frame.player_wanted_level=1);
    DENY(frame.partner_ref=REF(SUS));
    DENY(frame.peds[0].is_cop=1);
    DENY(frame.peds[0].is_dead=1);
    DENY(frame.peds[0].incident_id=PEO_INCIDENT_NONE);
    DENY(CASE_ID=124);
    DENY(OWNER=0);
    DENY(m.owned=0);
    DENY(m.stale=1);
    DENY(m.crew=SUS);
    DENY(m.kidnapped=1);
    DENY(m.cuffed=1);
    DENY(m.grappler=COP);
    DENY(m.task_owner=SUS);
    DENY(m.arresting=1);
    DENY(FLAGS=8; ARREST_COP=COP);
    DENY(m.stunned=1);
    DENY(obs.visible=0);
    DENY(obs.on_screen=0);
    DENY(m.blocked=1);
    DENY(m.pos[SUS].x=16.f);
#undef DENY
    start(); tick(1);
    assert(mod_arrest_active_count() && !command(PH_DUTY_SURRENDER, 0));
    start(); m.shooting=1;
    assert(command(PH_DUTY_SURRENDER, 0) && duty_field_stage() == DUTY_F_RESIST);
    assert(!m.guards[SUS] && !obs.hands && !peo_is_suspect_in_arrest_session(SUS));
    advance(5100); assert(duty_field_stage() == DUTY_F_IDLE);
    start(); m.speed[SUS]=3.f;
    assert(command(PH_DUTY_SURRENDER, 0)); advance(900);
    assert(!command(PH_DUTY_CUFF, 0) && duty_field_stage() == DUTY_F_STOPPING);
    advance(2200);
    assert(duty_field_stage() == DUTY_F_RESIST && !m.guards[SUS] && !m.cuffs_on);
}

static void traffic(void) {
    start();
    m.vehicles[SUS] = REF(CAR);
    assert(!command(PH_DUTY_STOP, 0));
    m.seats[0] = REF(SUS);
    m.speed[CAR] = 14.f;
    assert(command(PH_DUTY_STOP, 0) && !command(PH_DUTY_STOP, 0));
    advance(500);
    assert(m.halts == 1 && !obs.leaves && m.braking);
    m.speed[CAR] = 0;
    advance(200); advance(200);
    assert(obs.leaves == 1 && !obs.stands && duty_field_stage() == DUTY_F_STOPPING);
    m.seats[0] = m.vehicles[SUS] = (PeoEntityRef){0};
    advance(200);
    assert(m.resumed == 1 && !m.braking && obs.stands == 1 && duty_field_stage() == DUTY_F_STOPPED);
    obs.item = 1;
    assert(command(PH_DUTY_CHECK, 0) && strstr(obs.text, "Firearm found"));
    obs.item = 0;
    assert(command(PH_DUTY_CHECK, 0) && strstr(obs.text, "No common weapon"));
    assert(!command(PH_DUTY_CUFF, 0));
    obs.visible=0; /* the shared custody reservation removes ambient sight */
    cuffs();
    advance(500); tick(1);
    assert(!mod_arrest_active_count() && duty_field_owns(REF(SUS)));
    assert(g_peo_shared_arrests[0].cuffed && !g_peo_shared_arrests[0].cop_slot);
}

static int inquiry(int field) {
    int ok = duty_field_command(&frame, field, &frame.peds[0], PEO_INCIDENT_NONE, 0);
    assert(ctrl.tel.script_stage == PEO_STAGE_PHONE);
    return ok;
}

static void contact(int id, unsigned seed) {
    start();
    CASE_ID = frame.peds[0].incident_id = PEO_INCIDENT_NONE;
    STARS = frame.peds[0].wanted_level = 0;
    assert(!inquiry(PH_DUTY_STOP));
    duty_evidence_begin(&frame, frame.peds, id, seed);
    assert(!inquiry(PH_DUTY_ID) && !inquiry(PH_DUTY_CUFF));
}

static void no_stars(void) {
    int released = 0, cited = 0, warned = 0;
    for (unsigned i=0; i<80 && !(released && cited && warned); ++i) {
        contact(CO_DRUNK, i);
        obs.on_screen = 0;
        assert(!inquiry(PH_DUTY_STOP));
        obs.on_screen = 1;
        assert(inquiry(PH_DUTY_STOP));
        assert(duty_field_owns(REF(SUS)) && !peo_is_suspect_in_arrest_session(SUS));
        advance(250);
        assert(duty_field_stage() == DUTY_F_STOPPED);
        assert(!inquiry(PH_DUTY_RELEASE) && !inquiry(PH_DUTY_LICENSE));
        assert(!inquiry(PH_DUTY_PLATE) && !inquiry(PH_DUTY_CUFF));
        assert(inquiry(PH_DUTY_ID));
        /* A complaint and an ID check alone cannot justify a citation. */
        assert(!inquiry(PH_DUTY_WARN) && !inquiry(PH_DUTY_TICKET));
        assert(inquiry(PH_DUTY_BREATH));
        obs.pending = 1;
        assert(!inquiry(PH_DUTY_WARN) && !inquiry(PH_DUTY_RELEASE) && !inquiry(PH_DUTY_TICKET));
        obs.pending = 0;
        if (!warned && inquiry(PH_DUTY_WARN)) {
            assert(duty_field_take_result() == 4);
            warned = 1;
        } else if (inquiry(PH_DUTY_TICKET)) {
            assert(!inquiry(PH_DUTY_TICKET) && !duty_field_take_result() && m.guards[SUS]);
            assert(inquiry(PH_DUTY_BREATH) && inquiry(PH_DUTY_DRUG));
            assert(inquiry(PH_DUTY_RELEASE) && duty_field_take_result() == 5);
            cited = 1;
        } else if (inquiry(PH_DUTY_RELEASE)) {
            assert(duty_field_take_result() == 6);
            released = 1;
        } else continue;
        assert(!duty_field_take_result() && !m.guards[SUS] && !m.cuffed && !obs.reports && !m.clears);
        assert(!inquiry(PH_DUTY_STOP) && !inquiry(PH_DUTY_RELEASE));
    }
    assert(released && cited && warned);
    contact(CO_SUSPICIOUS, 18);
    assert(inquiry(PH_DUTY_SURRENDER));
    advance(650);
    assert(duty_field_stage() == DUTY_F_HANDS_UP && !inquiry(PH_DUTY_CUFF));
    assert(!m.cuffs_on && !obs.reports && !m.clears);
    frame.player_valid = 0; duty_field_reset(&frame);
    assert(m.guards[SUS]);
    frame.player_valid = 1; advance(200);
    assert(!m.guards[SUS] && !duty_field_owns(REF(SUS)));
    contact(CO_SUSPICIOUS, 5);
    assert(inquiry(PH_DUTY_STOP));
    advance(250);
    frame.ped_count = 0;
    advance(250); advance(700);
    assert(duty_field_owns(REF(SUS)) && obs.stands == 1 && !obs.reports);
    frame.ped_count = 2;
    advance(250);
    assert(inquiry(PH_DUTY_ID));
    frame.ped_count = 0;
    advance(250); advance(1600);
    assert(!duty_field_owns(REF(SUS)) && !m.guards[SUS] && !m.cuffed);
}

static void investigate_and_promote(void) {
    int promoted = 0;
    for (unsigned seed=0; seed<30 && !promoted; ++seed) {
        contact(CO_DUI, seed);
        m.vehicles[SUS] = REF(CAR);
        assert(!inquiry(PH_DUTY_PLATE)); /* passenger */
        m.seats[0] = REF(SUS);
        m.pos[SUS].x = frame.peds[0].pos.x = 24.f;
        assert(inquiry(PH_DUTY_PLATE));
        assert(inquiry(PH_DUTY_STOP)); advance(300);
        assert(obs.leaves == 1);
        m.seats[0] = m.vehicles[SUS] = (PeoEntityRef){0};
        m.pos[SUS].x = frame.peds[0].pos.x = 1.5f;
        advance(300);
        assert(inquiry(PH_DUTY_ID) && inquiry(PH_DUTY_LICENSE));
        assert(inquiry(PH_DUTY_SEARCH) && inquiry(PH_DUTY_BREATH));
        int stars;
        if (!duty_evidence_crime(REF(SUS), &stars)) continue;
        assert(stars == 1 && !inquiry(PH_DUTY_RELEASE) && !inquiry(PH_DUTY_WARN));
        assert(!inquiry(PH_DUTY_CUFF) && !m.cuffs_on && !obs.reports);
        STARS = frame.peds[0].wanted_level = 1;
        obs.pending = 1;
        advance(300);
        assert(duty_field_owns(REF(SUS)) && !inquiry(PH_DUTY_CUFF));
        obs.pending = 0;
        CASE_ID = frame.peds[0].incident_id = 123;
        advance(200);
        assert(duty_field_stage() == DUTY_F_STOPPED && peo_is_suspect_in_arrest_session(SUS));
        assert(!duty_evidence_crime(REF(SUS), &stars) && !inquiry(PH_DUTY_CUFF));
        cuffs();
        assert(command(PH_DUTY_HANDOVER, 1) && duty_field_take_result() == 1);
        assert(duty_evidence_verdict(REF(SUS)) == 1);
        promoted = 1;
    }
    assert(promoted);
}

static void witnessed_flight(void) {
    contact(CO_PURSUIT, 24);
    m.vehicles[SUS] = REF(CAR); m.seats[0] = REF(SUS);
    m.speed[CAR] = m.speed[SUS] = 20.f;
    m.fleeing = 1;
    assert(inquiry(PH_DUTY_STOP) && !m.halts && !obs.escapes && !inquiry(PH_DUTY_STOP));
    assert(!duty_evidence_crime(REF(SUS), NULL));
    frame.peds[0].pos.x = m.pos[SUS].x = 8.f;
    advance(500);
    assert(!obs.escapes && duty_evidence_crime(REF(SUS), NULL) == 0x4A2F4E5AU);
    for (int arrived=0; arrived<2; ++arrived) {
        int flight=0;
        for (unsigned seed=0; seed<60 && !flight; ++seed) {
            contact(CO_FUGITIVE, seed);
            assert(inquiry(PH_DUTY_STOP)); advance(220);
            for (int i=0; i<51 && !obs.escapes; ++i) {
                advance(1000);
                duty_evidence_tick(&frame, frame.peds);
            }
            if (!obs.escapes) continue;
            assert(obs.escapes == 1 && !m.guards[SUS] && !duty_evidence_crime(REF(SUS), NULL));
            m.pos[SUS].x = frame.peds[0].pos.x = 8.f;
            m.speed[SUS] = 3.f;
            obs.on_screen = arrived;
            advance(500); advance(500);
            assert(obs.escapes == 1 && !!duty_evidence_crime(REF(SUS), NULL) == arrived);
            flight = 1;
        }
        assert(flight);
    }
}

static void booking(void) {
    start(); cuffs();
    assert(command(PH_DUTY_ESCORT, 0));
    frame.peds[0].pos.x = 3.f;
    advance(200); advance(200);
    assert(m.approaches == 1);
    frame.duty_car = REF(CAR);
    assert(!valid_cruiser(&frame, REF(CAR)));
    m.vehicles[PLAYER] = REF(CAR);
    advance(4100); assert(!obs.enters);
    m.seats[0] = REF(PLAYER); m.speed[CAR] = 4.f;
    advance(200); assert(!obs.enters);
    m.speed[CAR] = 0; m.seats[2] = REF(OTHER);
    advance(200); advance(500);
    assert(obs.enters == 1 && obs.rear == 2 && duty_field_stage() == DUTY_F_FOLLOW);
    m.vehicles[SUS] = REF(CAR); advance(200);
    assert(duty_field_stage() == DUTY_F_FOLLOW && !command(PH_DUTY_HANDOVER, 1));
    m.seats[3] = REF(SUS); advance(200);
    assert(duty_field_stage() == DUTY_F_IN_CAR && !command(PH_DUTY_HANDOVER, 0));
    m.seats[3] = (PeoEntityRef){0}; advance(250);
    assert(!command(PH_DUTY_HANDOVER, 1) && !m.clears && m.cuffed);
    m.seats[3] = REF(SUS); advance(250);
    m.speed[CAR] = 2.f; assert(!command(PH_DUTY_HANDOVER, 1) && !m.clears);
    m.speed[CAR] = 0; m.slow_clear = 1;
    assert(command(PH_DUTY_HANDOVER, 1) && m.clears == 1 && !duty_field_take_result());
    assert(duty_field_stage() == DUTY_F_TRANSFER && !command(PH_DUTY_HANDOVER, 1));
    advance(500); assert(!duty_field_take_result());
    STARS = 0; advance(200);
    assert(duty_field_take_result() == 1 && !duty_field_take_result());
    assert(obs.leaves == 1 && !m.cuffed && !m.guards[SUS] && !duty_field_owns(REF(SUS)));
    start(); cuffs(); m.slow_clear = 1;
    assert(command(PH_DUTY_HANDOVER, 1)); advance(4050);
    assert(!duty_field_take_result() && !m.guards[SUS] && !m.cuffed && m.clears == 1);
    start(); cuffs(); assert(command(PH_DUTY_ESCORT, 0));
    m.vehicles[PLAYER]=REF(CAR); m.seats[0]=REF(PLAYER);
    advance(200); advance(10100); advance(4100); advance(10100); advance(5000);
    assert(obs.enters == 2 && duty_field_stage() == DUTY_F_CUFFED && !m.clears && m.cuffed);
}

static void handoff(void) {
    for (int level=1; level<=2; ++level) {
        start(); STARS = frame.peds[0].wanted_level = level; cuffs();
        frame.ped_count=1;
        assert(!command(PH_DUTY_HANDOVER, 0) && m.cuffed && !duty_field_take_result());
        frame.ped_count=2;
        frame.duty_buddy=REF(COP);
        assert(!command(PH_DUTY_HANDOVER, 0) && m.cuffed && !duty_field_take_result());
        frame.duty_buddy=(PeoEntityRef){0};
        m.assigned_to[COP]=REF(OTHER);
        assert(!command(PH_DUTY_HANDOVER, 0) && duty_field_owns(REF(SUS)));
        m.assigned_to[COP]=(PeoEntityRef){0};
        assert(command(PH_DUTY_HANDOVER, 0) && !duty_field_owns(REF(SUS)));
        assert(duty_field_take_result() == 2 && !duty_field_take_result());
        assert(mod_arrest_active_count() == 1 && g_sessions[0].owned_cuffs && g_sessions[0].cop_slot == COP);
        duty_field_reset(&frame);
        assert(!m.clears && m.cuffed && !m.cuffs_off && m.guards[SUS] && m.guards[COP]);
        tick(100);
        assert(m.enters == 1 && m.cuffed);
        mod_arrest_shutdown(&frame);
        assert(m.cuffs_off == 1 && !m.guards[SUS] && !m.guards[COP]);
    }
}

static void invalidation(void) {
    start(); cuffs();
    frame.ped_count=0; obs.recovered=1;
    advance(200); assert(duty_field_owns(REF(SUS)));
    ++obs.reported; advance(200);
    assert(!duty_field_owns(REF(SUS)) && !m.guards[SUS] && m.cuffs_off == 1 && !m.clears);
    start(); cuffs(); m.stale=1; advance(200);
    assert(!m.cuffs_off && !m.clears && !duty_field_owns(REF(SUS)));
    start(); cuffs(); FLAGS=8; ARREST_COP=COP; advance(200);
    assert(!m.cuffs_off && !m.guards[SUS] && !duty_field_owns(REF(SUS)));
    start(); cuffs(); frame.player_on_duty=0; advance(200);
    assert(m.cuffs_off == 1 && !m.guards[SUS] && !m.clears);
    start(); cuffs(); frame.player_valid=0; duty_field_reset(&frame);
    assert(duty_field_stage() == DUTY_F_IDLE && !m.cuffs_off && m.guards[SUS]);
    frame.player_valid=1; frame.player_on_duty=0; advance(200);
    assert(m.cuffs_off == 1 && !m.guards[SUS] && !m.clears && !duty_field_owns(REF(SUS)));
    start(); m.ignore_cuffs=1;
    assert(command(PH_DUTY_SURRENDER, 0)); advance(650);
    assert(command(PH_DUTY_CUFF, 0)); advance(2100);
    assert(!m.cuffed && !m.cuffs_off && !m.guards[SUS] && !m.clears);
}

/* Exercise the actual dispatch -> field -> shared arrest slot -> station
 * receipt boundary, including a phone refresh between close and native ack. */
#define TEST_REAL_FIELD
#include "../duty_dependencies.h"
static int attacking_officer(PeoEntityRef who, PeoEntityRef officer) {
    assert(who.lo == SUS && officer.lo == PLAYER);
    return m.shooting;
}
#define peo_ped_in_combat_with attacking_officer
#include "mod_duty.c"
#undef peo_ped_in_combat_with
void *peo_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
int mod_gang_hit_is_active(void) { return 0; }
int mod_interact_is_calling(void) { return 0; }
int32_t mod_interact_gang_order_id(void) { return 0; }
int mod_police_ai_engaged_with(PeoEntityRef cop, PeoEntityRef suspect) { return 0; }
int32_t peo_law_get_wanted_incident(PeoEntityRef ref) { return -1; }
int peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t id) { return 0; }
int peo_law_reinforce(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos) { return 0; }
void peo_law_release_player_shield(const PeoFrameCtx *ctx) {}
void peo_law_update_player_shield(const PeoFrameCtx *ctx) { assert(ctx->player_on_duty); }
static int cleared_officer;
void peo_player_clear_wanted(PeoEntityRef ref) {
    assert(peo_ref_equal(frame.player_ref,ref) && ref.lo != SUS);
    cleared_officer++;
}
int peo_hud_try_notice(const char *s) { return 1; }
int32_t peo_blip_add_radius(uint32_t style, PeoVec3 pos, float radius) { return 0; }
int peo_blip_exists(int32_t h) { return 0; }
void peo_blip_set_coords(int32_t h, PeoVec3 pos) { assert(0); }
void peo_blip_add_modifier(int32_t h, uint32_t hash) { assert(0); }
void peo_blip_remove(int32_t h) { assert(0); }

static int32_t *refresh_shift(uint32_t ms) {
    clock_ms = frame.now_ms += ms;
    mod_duty_update(&frame);
    mod_duty_publish(&frame, &ctrl.tel.phone);
    return ctrl.tel.phone.value;
}

static void manual_via_dispatch(void) {
    start();
    mod_duty_reset(NULL);
    ctrl.cfg.vcpd_enabled = ctrl.cfg.fruitbasket_enabled = ctrl.cfg.vcpd_phone_app_enabled = 1;
    frame.player_pos = frame.peds[0].pos = m.pos[SUS] = (PeoVec3){-1258.06f,-1411.74f,5.77f};
    CASE_ID = frame.peds[0].incident_id = PEO_INCIDENT_NONE;
    STARS = frame.peds[0].wanted_level = 0;
    int32_t *v = refresh_shift(0);
    assert(mod_duty_command(&frame, PH_DUTY_SET, v[PH_DUTY_KEY]));
    refresh_shift(250);
    assert(!v[PH_DUTY_SELECTED] && mod_duty_command(&frame, PH_DUTY_INSPECT, v[PH_DUTY_KEY]));
    int token = refresh_shift(250)[PH_DUTY_SELECTED];
    assert(token && v[PH_DUTY_AT(0,DUTY_STATE)] == DUTY_INQUIRY);
    assert(mod_duty_command(&frame, PH_DUTY_STOP, token) && refresh_shift(350)[PH_DUTY_FIELD] == DUTY_F_STOPPED);
    frame.ped_count = 0;
    assert(refresh_shift(250)[PH_DUTY_SELECTED] == token && !mod_duty_command(&frame, PH_DUTY_ID, token));
    frame.ped_count = 2;
    assert(refresh_shift(400)[PH_DUTY_SELECTED] == token && v[PH_DUTY_TAKEN] == 1);
    assert(mod_duty_command(&frame, PH_DUTY_ID, token) && refresh_shift(300)[PH_DUTY_TESTS] & DE_ID);
    assert(!mod_duty_command(&frame, PH_DUTY_CUFF, token));
    duty_evidence_fled(REF(SUS));
    assert(duty_evidence_crime(REF(SUS), NULL));
    assert(!mod_duty_command(&frame, PH_DUTY_RELEASE, token));
    CASE_ID = frame.peds[0].incident_id = 123;
    STARS = frame.peds[0].wanted_level = 1;
    assert(refresh_shift(300)[PH_DUTY_SELECTED] == token);
    assert(v[PH_DUTY_EVIDENCE] & DE_FLIGHT);
    assert(!duty_evidence_crime(REF(SUS), NULL));
    assert(mod_duty_command(&frame, PH_DUTY_SURRENDER, token) && refresh_shift(750)[PH_DUTY_FIELD] == DUTY_F_HANDS_UP);
    assert(mod_duty_command(&frame, PH_DUTY_CUFF, token) && refresh_shift(300)[PH_DUTY_FIELD] == DUTY_F_CUFFED);
    assert(mod_duty_command(&frame, PH_DUTY_HANDOVER, token) && refresh_shift(300)[PH_DUTY_BOOKED] == 1);
    assert(duty_evidence_verdict(REF(SUS)) == 1);
    assert(!v[PH_DUTY_SELECTED] && m.clears == 1 && !obs.reports);
    assert(mod_duty_command(&frame, PH_DUTY_SET, v[PH_DUTY_KEY]));
    puts("PASS manual inspection, field commands, token continuity and confirmed arrest");
}

static void booking_via_dispatch(void) {
    start();
    mod_duty_reset(NULL);
    ctrl.cfg.vcpd_enabled = ctrl.cfg.fruitbasket_enabled = ctrl.cfg.vcpd_phone_app_enabled = 1;
    frame.player_pos = frame.peds[0].pos = m.pos[SUS] = (PeoVec3){-1258.06f,-1411.74f,5.77f};
    int32_t *v = refresh_shift(0);
    assert(v[PH_DUTY_REASON] == DUTY_OK && v[PH_DUTY_POST] == 6);
    assert(mod_duty_command(&frame, PH_DUTY_SET, v[PH_DUTY_KEY]));
    /* 免接单直派模式：上岗后首帧刷新即自动绑定当前活跃嫌犯为主案，无需手动接警 */
    int token = refresh_shift(250)[PH_DUTY_SELECTED];
    assert(token && !v[PH_DUTY_OFFER]);
    cleared_officer = 0;
    frame.player_wanted_level = 1;
    assert(refresh_shift(300)[PH_DUTY_SELECTED] == token);
    assert(cleared_officer == 1 && !frame.player_wanted_level && frame.player_on_duty);
    assert(mod_duty_command(&frame, PH_DUTY_SURRENDER, token));
    obs.visible = 0; /* Shared custody ownership replaces the initial witness check. */
    assert(refresh_shift(750)[PH_DUTY_FIELD] == DUTY_F_HANDS_UP);
    assert(peo_duty_action_current(&ctrl.tel.phone, PH_DUTY_CUFF, token));
    assert(mod_duty_command(&frame, PH_DUTY_CUFF, token));
    frame.peds[0].is_cuffed = 1;
    assert(refresh_shift(300)[PH_DUTY_FIELD] == DUTY_F_CUFFED);
    assert(peo_duty_action_current(&ctrl.tel.phone, PH_DUTY_HANDOVER, token));
    m.slow_clear = 1;
    assert(mod_duty_command(&frame, PH_DUTY_HANDOVER, token));
    assert(!refresh_shift(300)[PH_DUTY_SELECTED] && v[PH_DUTY_FIELD] == DUTY_F_TRANSFER);
    assert(!v[PH_DUTY_BOOKED] && m.clears == 1 && m.cuffed);
    STARS = 0;
    assert(refresh_shift(300)[PH_DUTY_BOOKED] == 1 && !m.cuffed && !m.guards[SUS]);
    assert(!mod_duty_command(&frame, PH_DUTY_HANDOVER, token));
    assert(refresh_shift(2000)[PH_DUTY_RESOLVED] == 1 && v[PH_DUTY_XP] == 80);
    assert(mod_duty_command(&frame, PH_DUTY_SET, v[PH_DUTY_KEY]));
    assert(!refresh_shift(250)[PH_DUTY_ACTIVE] && v[PH_DUTY_BOOKED] == 1);
    puts("PASS dispatch -> field custody -> delayed booking, single payment and shift end");
}

static void test_field_anim_and_down_cuff(void) {
    /* 1. 停稳满 600ms 后无需额外点投降即可直接双人上铐 */
    start();
    mock_scene.allow = 1;
    assert(command(PH_DUTY_STOP, 0));
    advance(200);
    assert(duty_field_stage() == DUTY_F_STOPPED);
    assert(!command(PH_DUTY_CUFF, 0)); /* 刚停稳未满 600ms */
    advance(650);
    assert(command(PH_DUTY_CUFF, 0));
    assert(mock_scene.starts == 1 && mock_scene.last_player == 1 && mock_scene.last_prone == 0);
    assert(duty_field_stage() == DUTY_F_HANDS_UP);
    advance(3000); /* 动画播放超过 2 秒普通回读窗口不会被误踢 */
    assert(duty_field_stage() == DUTY_F_HANDS_UP && !m.cuffs_off);
    mock_scene.applied = 1;
    m.cuffed = 1;
    mock_scene.state = ARREST_SCENE_DONE;
    advance(200);
    assert(duty_field_stage() == DUTY_F_CUFFED && mock_scene.consumes == 1);

    /* 2. 嫌犯遭电击倒地时，玩家靠近可直接发起倒地跪压上铐，下岗中断强制脱附 */
    start();
    mock_scene.allow = 1;
    m.stunned = 1;
    m.pos[SUS].x = frame.peds[0].pos.x = 2.4f;
    assert(command(PH_DUTY_CUFF, 0));
    assert(mock_scene.starts == 1 && mock_scene.last_player == 1 && mock_scene.last_prone == 1);
    assert(duty_field_owns(REF(SUS)) && duty_field_stage() == DUTY_F_HANDS_UP);
    frame.player_on_duty = 0;
    advance(200);
    assert(mock_scene.cancels == 1 && !duty_field_owns(REF(SUS)));

    /* 3. 动画回退时自动走常规手铐回读兜底 */
    start();
    mock_scene.allow = 1;
    assert(command(PH_DUTY_SURRENDER, 0));
    advance(650);
    assert(command(PH_DUTY_CUFF, 0) && mock_scene.starts == 1 && !m.cuffed);
    mock_scene.state = ARREST_SCENE_FALLBACK;
    advance(200);
    assert(mock_scene.consumes == 1 && m.cuffed && duty_field_stage() == DUTY_F_CUFFED);
    puts("PASS player field standing/prone cuff scene, direct cuff after stop and fallback");
}

int main(void) {
    test_field_anim_and_down_cuff();
    booking_via_dispatch();
    manual_via_dispatch();
    rejection();
    traffic();
    no_stars();
    investigate_and_promote();
    witnessed_flight();
    booking();
    handoff();
    invalidation();
    puts("PASS player stop, search, resistance, custody, rear seat, booking and exclusive AI transfers");
    return 0;
}
