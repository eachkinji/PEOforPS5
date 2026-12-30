/* One process per app. Simulate the game, HUD, audio, clock and console I/O.
 * The SDK events, PEO file exchange, WAiNK targeting and call state machine are real. */
#include <string.h>
#include "phone_desktop.h"
#include "app_gen.h"
#ifndef TEST_VCPD
#include "peo_gang_weapons.h"
#endif

#include <assert.h>
#include <stdarg.h>
#include "entry.c"
#include "mod_interact_call.c"
#include "duty_dependencies.h"
#include "duty_dispatch.c"
#include "mod_duty.c"

static PeoControlPage page;
uint64_t peo_ctrl_page_va;
static unsigned calls, canceled;
static int missing, no_los;
static int slots[8], sent;
static float px[14], py[14];
static int gang_active, gang_phase, gang_current;
static int32_t gang_serial;
static int kidnap_orders, ringing, spoken_lines;
static PeoHudScanState scan_hud;
static PeoHudCallState call_hud;
static int handset = 4, ui_closes;
static int waink_open, hl_on_cnt, hl_off_cnt, hl_active;
static PeoEntityRef hl_ref;
static uint32_t hw_buttons;
static const PeoEntityRef target = {7, 1};
static uint8_t npc[14][OFF_ENTITY_TYPE_BYTE + 1];
/* Opt-in driving fixture. Keep normal phone scenarios on foot. */
enum { PATROL_CAR=9, SECOND_CAR=10, FRONT_DRIVER=11, FRONT_CAR=12 };
typedef struct {
    unsigned car;
    int civilian, passenger, shooting, traffic;
    float speed;
} PatrolFixture;
static PatrolFixture patrol;

int peo_ped_is_phone_active(PeoEntityRef ref) { return handset != -1 && handset != 9 && handset != 13 && handset != 14; }
int peo_mobile_begin_call(PeoEntityRef ref) {
    if (handset != -1) return 0;
    handset = 5;
    return 1;
}
int peo_mobile_get_state(PeoEntityRef ref) { return handset; }
void peo_mobile_set_state(PeoEntityRef ref, int state) {
    assert(peo_ref_equal(ref, g_frame.player_ref));
    assert(((handset == 4 || handset == 9) && (state == 7 || state == 8)) ||
           (handset == 5 && (state == 7 || state == 8)) ||
           (handset == 7 && (state == 4 || state == 9 || state == 8)));
    handset = state;
}
void peo_mobile_destroy(PeoEntityRef ref) {
    assert(handset == 8);
    handset = -1;
}

int mod_callvcpd_dispatch_crime(const PeoFrameCtx *ctx, int stars, int mode, uint16_t crime) {
    assert(!mod_interact_is_calling() && handset == 4 && stars == 2 && mode == 1 && crime == 29);
    ++calls;
    return 1;
}
int mod_callvcpd_dispatch(const PeoFrameCtx *ctx, int stars, int mode) { assert(0); return 0; }
int mod_callvcpd_report_npc(const PeoFrameCtx *ctx, PeoEntityRef ref, int stars, uint16_t crime) {
    assert(!mod_interact_is_calling() && handset == -1 && !hl_active && stars == 2 && crime == 29);
    assert(peo_ref_equal(ref, target) && sent < 8);
    ++calls;
    slots[sent++] = (int)ref.lo;
    return 1;
}
void mod_callvcpd_cancel_all(const PeoFrameCtx *ctx) { ++canceled; }
uint8_t mod_callvcpd_get_selected_stars(void) { return 2; }
void mod_callvcpd_set_selected_stars(uint8_t stars) { assert(0); }
static uint8_t panel_scanner;
uint8_t mod_callvcpd_get_scanner_override(void) { return panel_scanner; }
void mod_callvcpd_set_scanner_override(uint8_t mode) { assert(mode<=2); panel_scanner=mode; }
void mod_callvcpd_set_crime_index(uint16_t index) { page.cfg.vcpd_crime_index = index; }
uint16_t mod_callvcpd_get_crime_index(void) { return page.cfg.vcpd_crime_index; }

int32_t mod_gang_hit_reserve_id(void) { return ++gang_serial; }
static int accept_order(PeoEntityRef ref, int32_t id) {
    assert(peo_ref_equal(ref, target) && sent < 8);
    slots[sent++] = (int)ref.lo;
    assert(!mod_interact_is_calling() && handset == -1 && !hl_active);
    assert(!ringing && spoken_lines == 4 && call_hud == PEO_HUD_CALL_NONE);
    assert(!gang_active && id > 0 && id == gang_serial);
    ++calls;
    gang_phase = PEO_GANG_PHASE_ASSEMBLING;
    return gang_active = 1;
}
int mod_gang_hit_start_group(const PeoFrameCtx *ctx, const PeoEntityRef *refs, int count, int32_t id) {
    assert(count == 1 && refs);
    return accept_order(refs[0], id);
}
int mod_gang_hit_start_kidnap(const PeoFrameCtx *ctx, PeoEntityRef ref, int32_t id) {
    ++kidnap_orders;
    return accept_order(ref, id);
}
int mod_gang_hit_start_hold(const PeoFrameCtx *ctx, PeoVec3 center, int32_t id) {
    (void)ctx; (void)center;
    return accept_order(target, id);
}

/* Exercise the real duty module with two simulated law cases. Ped 7 appears
 * twice in the snapshot and moves to the front when selected as primary. */
PeoSharedArrestSlot g_peo_shared_arrests[PEO_MAX_ARREST_SLOTS];
static uint32_t backup_ms, gun_report_ms = 1;
int32_t peo_law_get_wanted_incident(PeoEntityRef ref) { return -1; }
void peo_player_clear_wanted(PeoEntityRef ref) { assert(peo_ref_equal(ref, g_frame.player_ref)); }
int peo_law_report_pending(PeoEntityRef ref) { return 0; }
int peo_law_submit_busy(const PeoFrameCtx *ctx) { return 0; }
PeoLawResult peo_law_submit_officer(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos,
                                    uint32_t crime, int stars, int nonlethal) {
    assert(0); /* Merely opening the desk cannot start a case. */
    return PEO_LAW_REJECTED;
}
int mod_police_ai_busy_elsewhere(PeoEntityRef cop, PeoEntityRef suspect) { return 0; }
int mod_police_ai_engaged_with(PeoEntityRef cop, PeoEntityRef suspect) { return 0; }
int peo_law_duty_snapshot(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoPedSnap *out) { return 0; }
int peo_law_duty_case(const PeoPedSnap *p, PeoDutyCase *out) {
    if (p->slot != 2 && p->slot != 7) return 0;
    int gun = p->slot == 7;
    *out = (PeoDutyCase){
        .last_seen = {3.f, 4.f, 0.f}, .incident = 7000 + p->slot, .reported_ms = gun ? gun_report_ms : 1,
        .crime = gun ? PEO_CRIME_DISCHARGE_GUN : PEO_CRIME_ASSAULT_ARMED,
        .stars = gun ? 3 : 2, .visible = gun,
        .dispatch_ms = gun ? backup_ms : 0, .dispatched = gun && backup_ms
    };
    return 1;
}
int peo_law_police_sight(const PeoFrameCtx *ctx, PeoEntityRef ref, uint32_t incident) {
    return peo_ref_equal(ref, target) && incident == 7007;
}
int peo_law_reinforce(const PeoFrameCtx *ctx, PeoEntityRef ref, PeoVec3 pos) {
    assert(peo_ref_equal(ref, target) && pos.x == 3.f && pos.y == 4.f && !backup_ms);
    backup_ms = ctx->now_ms;
    return 1;
}

PeoVec3 peo_ent_coords(PeoEntityRef ref) {
    if (patrol.car && ref.lo==patrol.car) return g_frame.player_pos;
    if (patrol.traffic && ref.lo==FRONT_CAR) {
        PeoVec3 pos=g_frame.player_pos;
        pos.y+=30.f;
        return pos;
    }
    return (PeoVec3){10.0f, 0.0f, 0.0f};
}
int mod_gang_hit_is_active(void) { return gang_active; }
int mod_gang_hit_phase(void) { return gang_phase; }
int mod_gang_hit_order_phase(void) { return gang_phase; }
int mod_gang_hit_faction(void) { return gang_active ? gang_current : 0; }
int32_t mod_gang_hit_order_id(void) { return gang_active ? gang_serial : 0; }
uint32_t mod_gang_hit_active_members(void) { return gang_active ? 3 : 0; }
uint32_t mod_gang_hit_current_wave(void) { return gang_active ? 2 : 0; }
void mod_gang_hit_cancel_all(const PeoFrameCtx *ctx) { gang_active = 0; ++canceled; }

void *peo_memset(void *dst, int v, size_t n) { return memset(dst, v, n); }
void *peo_memcpy(void *dst, const void *src, size_t n) { return memcpy(dst, src, n); }
float peo_fabsf(float v) { return v < 0.0f ? -v : v; }
float peo_sqrtf(float v) { return __builtin_sqrtf(v); }
void peo_rand_seed(uint32_t entropy) { (void)entropy; }
int peo_snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    int len = vsnprintf(buf, n, fmt, args);
    va_end(args);
    return len;
}
void peo_logf(const char *fmt, ...) {}
void peo_set_status(const char *fmt, ...) {}
int peo_language_chinese(void) { return 1; }
void peo_hud_show_text(const char *text) {}
int peo_hud_try_notice(const char *text) { return 1; }
int peo_hud_is_ready(void) { return 0; }
int peo_hud_show_welcome(void) { assert(0); return 0; }
int peo_ent_exists(PeoEntityRef ref) { return peo_ref_valid(ref) && ref.lo != (unsigned)missing; }
int peo_ent_is_dead(PeoEntityRef ref) { return 0; }
int peo_ped_in_combat_with(PeoEntityRef ref, PeoEntityRef other) { return 0; }
int peo_ent_on_screen(PeoEntityRef ref) { return 1; }
float peo_ent_speed(PeoEntityRef ref) {
    if (patrol.car && ref.lo==patrol.car) return patrol.speed;
    return patrol.traffic && ref.lo==FRONT_CAR ? 20.f : 0.f;
}
float peo_ent_heading(PeoEntityRef ref) { return 0.f; }
int peo_veh_is_police_ptr(void *veh,PeoEntityRef ref) {
    return patrol.car && !patrol.civilian && ref.lo==patrol.car && veh==npc[patrol.car];
}
int peo_ped_snapshot_current(const PeoPedSnap *p) {
    return p && p->ptr && peo_resolve_entity_ref(&p->ref)==p->ptr && p->slot==peo_entity_slot(p->ptr);
}
int peo_path_closest_veh_node(PeoVec3 pos, PeoVec3 *out, float *heading) {
    *out = pos;
    *heading = 0.f;
    return 1;
}
static int pin_live[3];
static PeoVec3 pin_point[3];
int32_t peo_blip_add_radius(uint32_t style, PeoVec3 pos, float radius) {
    assert(style == PEO_BLIP_STYLE_RADIUS && (radius == 30.f || radius == 22.f));
    int id = radius == 30.f ? 1 : 2;
    assert(!pin_live[id]);
    pin_point[id] = pos;
    pin_live[id] = 1;
    return id;
}
int peo_blip_exists(int32_t id) { return id > 0 && id <= 2 && pin_live[id]; }
void peo_blip_set_coords(int32_t id, PeoVec3 pos) { assert(peo_blip_exists(id)); pin_point[id] = pos; }
void peo_blip_add_modifier(int32_t id, uint32_t hash) { assert(peo_blip_exists(id) && hash == PEO_BLIP_MOD_YELLOW); }
void peo_blip_remove(int32_t id) { assert(peo_blip_exists(id)); pin_live[id] = 0; }
void *peo_resolve_entity_ref(const PeoEntityRef *ref) { return ref->lo < 14 && ref->hi == 1 ? npc[ref->lo] : NULL; }
uint32_t peo_entity_slot(void *entity) { for (int i=1;i<14;++i) if (entity==npc[i]) return i; assert(0); return 0; }
int peo_ped_is_human(PeoEntityRef ref) { return 1; }
int peo_ped_is_ambient(PeoEntityRef ref) { return 1; }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef ref) {
    if (patrol.car && peo_ref_equal(ref,g_frame.player_ref)) return (PeoEntityRef){patrol.car,1};
    if (patrol.traffic && ref.lo==FRONT_DRIVER) return (PeoEntityRef){FRONT_CAR,1};
    return (PeoEntityRef){0};
}
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef veh, int seat) {
    if (patrol.car && veh.lo==patrol.car && seat==(patrol.passenger ? 0 : -1)) return g_frame.player_ref;
    if (patrol.traffic && veh.lo==FRONT_CAR && seat==-1) return (PeoEntityRef){FRONT_DRIVER,1};
    return (PeoEntityRef){0};
}
uint64_t peo_ent_model(PeoEntityRef ref) { return 0x1122334455667788ULL; }
int peo_ped_is_cop_fast(void *obj, PeoEntityRef ref) { return 0; }
int peo_ped_is_armed(PeoEntityRef ref, int flags) { return 0; }
void peo_ped_holster(PeoEntityRef ref) { assert(0); }
uint32_t peo_speech_pick_gang_voice_hash(const PeoFrameCtx *ctx, PeoEntityRef ref) {
    assert(peo_ref_equal(ref, target));
    return 123U;
}
int peo_speech_is_ped_playing(PeoEntityRef ref) { return 0; }
void peo_speech_stop_ped(PeoEntityRef ref) { assert(peo_ref_equal(ref, g_frame.player_ref)); }
int peo_ped_is_cuffed(PeoEntityRef ref) { return 0; }
int peo_ped_is_being_arrested(PeoEntityRef ref) { return 0; }
int peo_ped_is_in_any_vehicle(PeoEntityRef ref) { return peo_ref_valid(peo_ped_get_vehicle(ref)); }
int peo_ped_is_shooting(PeoEntityRef ref) { return patrol.shooting && peo_ref_equal(ref,g_frame.player_ref); }
int peo_is_virtual_anchor_slot(uint32_t slot) { return 0; }
int peo_is_local_player_slot(uint32_t slot) { return 0; }
int peo_is_gang_member_slot(uint32_t slot) { return 0; }
int peo_is_suspect_in_arrest_session(uint32_t slot) { return 0; }
int peo_pad_pressed(uint32_t key) { return 0; }
int peo_pad_just_pressed(uint32_t key) { return 0; }
void peo_pad_disable_action(uint32_t key) { (void)key; }
int peo_cell_cam_active(PeoEntityRef ped) { return 0; }
int peo_ui_close_all(void) { ++ui_closes; waink_open = 0; return 1; }
int peo_uiapp_is_running(uint32_t app_hash) { return app_hash == PS5_UIAPP_HASH_CELL_CAMERA && waink_open; }
uint32_t peo_hw_pad_buttons(void) { return hw_buttons; }
void peo_ent_set_highlight(PeoEntityRef ref, int enable, float r, float g, float b, float a) {
    (void)r; (void)g; (void)b; (void)a;
    if (enable) {
        ++hl_on_cnt;
        hl_active = 1;
        hl_ref = ref;
    } else {
        ++hl_off_cnt;
        hl_active = 0;
        hl_ref = (PeoEntityRef){0};
    }
}
int peo_photo_project(PeoEntityRef ref, PeoVec3 p, float *x, float *y) {
    assert(waink_open && ref.lo < 14);
    (void)p;
    *x = px[ref.lo]; *y = py[ref.lo]; return *x >= 0.f;
}
int peo_ent_has_los(PeoEntityRef from, PeoEntityRef to) { return to.lo != (unsigned)no_los; }
void mod_arrest_invalidate_snapshot(void) {}
void mod_fpv_tick(const PeoFrameCtx *ctx, uint32_t now_ms) {}
void mod_fpv_reset(void) {}
int mod_fpv_phone_request(const PeoFrameCtx *ctx, int bodycam, int position) { assert(0); return 0; }
void mod_fpv_phone_publish(const PeoFrameCtx *ctx, PeoPhoneState *state) {}
int mod_fpv_active(void) { return 0; }
int mod_fpv_is_bodycam(void) { return 0; }
void mod_phone_ui_init(void) {}
static DutyDisplay panel_view;
static int panel_input, panel_visible=1;
int mod_phone_ui_take_panel(void) { return DUTY_PANEL_NONE; }
void mod_phone_ui_set_panel(int open) { panel_input=open; }
void mod_phone_ui_panel_frame(const PeoFrameCtx *ctx, uint32_t now_ms) {}
void mod_hud_gfx_panel(const DutyDisplay *snapshot) {
    panel_view = snapshot ? *snapshot : (DutyDisplay){0};
}
int mod_hud_gfx_panel_visible(void) { return panel_visible; }
int peo_world_clock(PeoWorldClock *out) {
    *out=(PeoWorldClock){.hour=17,.minute=9};
    return 1;
}
void mod_hud_gfx_set_duty(const PeoPhoneState *phone) {}
void dispatch_radio_report(const PeoFrameCtx *ctx, int from_vcpd) {}
void mod_phone_ui_shutdown(void) {}
void mod_phone_ui_suspend(void) {}
void mod_phone_ui_script_tick(const PeoFrameCtx *ctx) {}
void mod_hud_gfx_init(void) {}
void mod_hud_gfx_shutdown(void) {}
void mod_hud_gfx_invalidate(void) {}
void mod_hud_gfx_draw_frame(uint32_t now_ms) {}
/* Desktop phone events run the camera/HUD fast path without an audio source. */
void mod_hud_radio_update(const PeoRadioFrame *f) { assert(!f || !f->police_count); }
void mod_hud_radio_intel(const PeoRadioFrame *f, uint32_t now_ms) { assert(!f || !f->police_count); }
void mod_hud_radio_pause(void) {}
/* This fixture has no external reports, gang encounters or LAW records. */
void mod_hud_radio_case(const PeoRadioCase *s, uint32_t now_ms) { assert(!s || s->count<=PEO_RADIO_PERSON_CAP); }
int mod_npc_crime_external(const PeoFrameCtx *ctx, int i, uint8_t *stars, uint8_t *visible) { return 0; }
uint32_t crime_group_radio(const PeoPedSnap *p, uint8_t *faction) { *faction=0; return 0; }
uint8_t callout_scene_radio(const PeoPedSnap *p, uint8_t *faction, uint8_t *attending) {
    *faction=0;
    *attending=0;
    return 0;
}
int32_t patrol_progress_native_case(const PeoFrameCtx *ctx, const PeoPedSnap *p) { return -1; }
void mod_hud_gfx_set_scan(PeoHudScanState state, float progress, uint8_t color) { scan_hud = state; }
void mod_hud_gfx_set_call(PeoHudCallState state, uint32_t elapsed) { call_hud = state; }
void mod_phone_audio_init(void) {}
void mod_phone_audio_shutdown(void) {}
void mod_phone_audio_invalidate(void) {}
void mod_phone_audio_tick(uint32_t now_ms) {}
int mod_phone_audio_play_sfx(uint32_t hash, uint32_t now_ms) { return 1; }
int mod_phone_audio_start_ring(uint32_t now_ms) {
    assert(!ringing);
    spoken_lines = 0;
    ringing = 1;
    return 1;
}
void mod_phone_audio_stop_ring(void) { ringing = 0; }
int mod_phone_audio_play_jason_line(const PeoFrameCtx *ctx, int index) {
    assert(!ringing && spoken_lines == 2 * index);
    ++spoken_lines;
    return 1;
}
int mod_phone_audio_play_gang_line(const PeoFrameCtx *ctx, uint32_t voice, int index) {
    assert(!ringing && voice == 123U && spoken_lines == 2 * index + 1);
    ++spoken_lines;
    return 1;
}
void peo_frame_refresh(PeoFrameCtx *ctx) { assert(0); }
void peo_law_restore_targets(PeoFrameCtx *ctx) {}
void peo_law_frame_begin(const PeoFrameCtx *ctx) {}
void peo_law_update_player_shield(const PeoFrameCtx *ctx) {}
void peo_law_release_player_shield(const PeoFrameCtx *ctx) {}
uint8_t peo_patches_verify_in_memory(void) { return 0; }
uint32_t peo_game_time_ms(void) { return g_frame.now_ms; }
uint32_t mod_callvcpd_active_anchor_count(void) { return 0; }
uint32_t mod_npc_crime_report_total(void) { return 0; }
uint32_t mod_police_ai_engaged_count(void) { return 0; }
uint32_t mod_pursuit_active_count(void) { return 0; }
uint32_t mod_arrest_active_count(void) { return 0; }
#define UNUSED_MODULE(mod) \
    void mod##_init(void) {} \
    void mod##_tick(const PeoFrameCtx *ctx) {} \
    void mod##_shutdown(const PeoFrameCtx *ctx) {}
UNUSED_MODULE(mod_arrest)
UNUSED_MODULE(mod_callvcpd)
UNUSED_MODULE(mod_gang_hit)
UNUSED_MODULE(mod_npc_crime)
UNUSED_MODULE(mod_police_ai)
UNUSED_MODULE(mod_pursuit)
void pursuit_intercept_reset(void) {}
void pursuit_intercept_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {}
void pursuit_roadblock_init(void) {}
void pursuit_roadblock_reset(const PeoFrameCtx *ctx) {}
void pursuit_roadblock_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {}
int pursuit_roadblock_active(void) { return 0; }
void duty_music_init(void) {}
void duty_music_invalidate(void) {}
void duty_music_shutdown(void) {}
void duty_music_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {}
uint8_t duty_music_state(void) { return 0; }
uint8_t duty_music_stars(void) { return 0; }
#undef UNUSED_MODULE

#define PEO_PHONE_DIR "."
static uint64_t time_us = 100000000;
#define PEO_PHONE_NOW_US() time_us
#include "phone_files.c"
#include "../phone/common/peo_client.c"

#define PEO_WEB_UNIT_TEST
#ifdef _WIN32
typedef int pthread_mutex_t;
typedef int pthread_t;
#endif
#include "web_ui.h"
static int locked, paused;
static volatile int stop;
static PeoWebContext host = { .stop_flag = &stop };
#define pthread_mutex_lock(p) do { assert(!locked); locked = 1; } while (0)
#define pthread_mutex_unlock(p) do { assert(locked); locked = 0; } while (0)
#define usleep(x) do { if (!paused) handle_remote_commands(&page, &g_frame); } while (0)
#include "web_ui.c"

int ps5dbg_read(Ps5DbgClient *c, uint64_t off, void *dst, uint32_t n) {
    assert(locked && off + n <= sizeof(page));
    memcpy(dst, (const char *)&page + off, n);
    return 0;
}
int ps5dbg_write(Ps5DbgClient *c, uint64_t off, const void *src, uint32_t n) {
    assert(locked && off + n <= sizeof(page));
    memcpy((char *)&page + off, src, n);
    return 0;
}

static void advance(unsigned ms) {
    time_us += ms * 1000U;
    if (!paused) {
        g_frame.now_ms += ms;
        mod_duty_update(&g_frame);
        mod_interact_call_tick(&g_frame);
        ++page.tel.tick_count;
        refresh_phone_state(&page, &g_frame);
    }
    peo_phone_files_poll(peo_phone_submit, peo_phone_snapshot, &host);
    desktop_advance(ms);
}

#ifdef TEST_VCPD
#include "phone_duty_panel.h"
static void duty_press(int event) {
    desktop_event(event);
    assert(peo_client_result() == PEO_PENDING);
    advance(300);
    assert(peo_client_result() == PEO_ACCEPTED);
    assert(!calls && !canceled && !mod_interact_is_calling());
}

static void duty_page(int event, int destination) {
    desktop_event(event);
    advance(0);
    assert(desktop_screen()->page == destination && !peo_client_waiting());
}

static void end_shift(void) {
    duty_page(EV_DUTY_SET, 2);
    assert(g_frame.player_on_duty);
    advance(400);
    duty_press(EV_APPLY);
    assert(desktop_screen()->page == 3 && !g_frame.player_on_duty);
}

static void test_shift_setup(void) {
    const struct desktop_screen *screen = desktop_screen();
    duty_page(EV_DUTY_SETUP, 11);
    duty_page(EV_DUTY_SET, 11);
    assert(!g_frame.player_on_duty && strstr(screen->texts[TXT_MODE], "VCPD"));
    duty_press(EV_DUTY_AGENCY);
    assert(peo_client_get(PH_DUTY_AGENCY) == 1);
    duty_press(EV_DUTY_UNIFORM);
    assert(peo_client_get(PH_DUTY_UNIFORM) == 1 && strstr(screen->texts[TXT_GUARD], "水警"));
    duty_press(EV_DUTY_AGENCY | PHONE_EV_LEFT);
    assert(!peo_client_get(PH_DUTY_AGENCY) && strstr(screen->texts[TXT_GUARD], "摩巡"));
    duty_press(EV_DUTY_AGENCY | PHONE_EV_LEFT);
    assert(peo_client_get(PH_DUTY_AGENCY) == 2);
    duty_press(EV_DUTY_UNIFORM);
    assert(peo_client_get(PH_DUTY_UNIFORM) == 2 && !g_frame.player_on_duty);
    duty_page(EV_SETUP_BACK, 3);
    duty_page(EV_DUTY_UNIFORM, 3);
    assert(strstr(screen->texts[TXT_REVIEW], "保留原装"));
}

static void test_duty_buttons(void) {
    const struct desktop_screen *screen = desktop_screen();
    desktop_event(EV_DUTY);
    advance(0);
    assert(screen->page == 3 && !peo_client_get(PH_DUTY_ACTIVE));
    assert(page.cfg.callout_mask == 15 && peo_client_get(PH_CALLOUT_MASK) == 15);
    assert(!peo_client_send(PH_RETIRED_MODE, 1) && !peo_client_send(PH_RETIRED_ARREST, 0));
    assert(!peo_client_send(PH_RETIRED_PURSUIT, 0) && !peo_client_send(PH_CALLOUT_MASK, 16));
    duty_page(EV_DUTY_CALLOUTS, 8);
    duty_press(EV_CALLOUT_FOOT);
    assert(page.cfg.callout_mask == 13 && strstr(screen->texts[TXT_GUARD], "已关闭"));
    duty_press(EV_CALLOUT_SWITCH);
    assert(!peo_client_get(PH_CALLOUT_MASK) && !g_frame.player_on_duty);
    duty_press(EV_CALLOUT_SWITCH);
    assert(page.cfg.callout_mask == 15);
    duty_page(EV_CALLOUT_BACK, 3);
    assert(peo_client_get(PH_DUTY_REASON) == DUTY_STATION);
    duty_page(EV_DUTY_SET, 3);
    assert(!g_frame.player_on_duty && strstr(screen->texts[TXT_WAVES], "30 米"));
    duty_press(EV_DUTY_PIN);
    assert(pin_live[1] && peo_client_get(PH_DUTY_PINNED));
    g_frame.player_pos = (PeoVec3){-1258.06f, -1411.74f, 5.77f};
    advance(300);
    assert(peo_client_get(PH_DUTY_REASON) == DUTY_OK && peo_client_get(PH_DUTY_POST) == 6);
    assert(peo_client_get(PH_DUTY_POST_M) == 0 && pin_point[1].x == g_frame.player_pos.x);
    test_shift_setup();
    duty_press(EV_DUTY_SET);
    assert(!pin_live[1] && peo_client_get(PH_DUTY_ROLE) == DUTY_ROLE_PATROL);
    assert(peo_client_get(PH_DUTY_IDENTITY) == 1 && peo_client_get(PH_DUTY_BADGE) == 16);
    assert(g_frame.duty_agency == 2 && simulated_agency == 2 && simulated_uniform == 2);
    assert(!peo_client_send(PH_DUTY_UNIFORM, 0) && !peo_client_send(PH_DUTY_AGENCY, 1));
    puts("PASS VCPD pre-shift agency and outfit applied at sign-in, preferences locked while active");
    page.career.pay = 750;
    advance(300);
    duty_page(EV_DUTY_UNIT, 5);
    int car_key = peo_client_get(PH_DUTY_KEY);
    duty_press(EV_DUTY_GARAGE);
    assert(peo_client_get(PH_DUTY_CAR) == DUTY_UNIT_PENDING);
    assert(!peo_client_send(PH_DUTY_GARAGE,car_key)); /* Stale request cannot cancel the car. */
    duty_press(EV_DUTY_GARAGE);
    assert(peo_client_get(PH_DUTY_CAR) == DUTY_UNIT_NONE);
    puts("PASS VCPD garage via mailbox, stale duplicate, cancellation");
    int issue_key = peo_client_get(PH_DUTY_KEY);
    duty_page(EV_DUTY_EQUIP, 10);
    assert(!strcmp(screen->texts[TXT_CRIME], "K17"));
    duty_page(EV_EQUIP_BACK, 5);
    assert(peo_client_get(PH_DUTY_KEY) == issue_key);
    duty_page(EV_DUTY_EQUIP, 10);
    advance(400);
    duty_press(EV_EQUIP_APPLY);
    assert(g_frame.player_on_duty && screen->page == 5 && peo_client_get(PH_DUTY_KEY) != issue_key);
    assert(!peo_client_send(PH_DUTY_EQUIP, issue_key));
    assert(peo_client_send(PH_DUTY_EQUIP, peo_client_get(PH_DUTY_KEY)));
    advance(300);
    assert(peo_client_result() == PEO_REJECTED); /* once per shift, even with a fresh key */
    int supply_key = peo_client_get(PH_DUTY_KEY);
    duty_page(EV_DUTY_BUY, 10);
    assert(strstr(screen->texts[TXT_CRIME], "KVGA-12") && strstr(screen->texts[TXT_WAVES], "$750"));
    advance(400);
    duty_press(EV_EQUIP_APPLY);
    assert(screen->page == 5 && peo_client_get(PH_DUTY_KEY) != supply_key);
    assert(!peo_client_send(PH_DUTY_BUY, supply_key));
    duty_page(EV_UNIT_BACK, 3);
    g_frame.player_pos = (PeoVec3){0};
    advance(300);
    duty_page(EV_DUTY_CASES, 4);
    assert(g_frame.player_on_duty && peo_client_get(PH_DUTY_COUNT) == 2);
    int first = peo_client_get(PH_DUTY_AT(0, DUTY_TOKEN));
    int second = peo_client_get(PH_DUTY_AT(1, DUTY_TOKEN));
    assert(first > 0 && second > 0 && first != second);
    assert(strstr(screen->texts[TXT_WAVES], "最后目击 · 东北  5 米"));
    duty_press(EV_DUTY_FOCUS);
    assert(peo_client_get(PH_DUTY_SELECTED) == first);
    desktop_event(EV_DUTY_BROWSE);
    assert(strstr(screen->texts[TXT_CRIME], "枪击") && !strstr(screen->texts[TXT_CRIME], "主案"));
    duty_press(EV_DUTY_FOCUS);
    assert(peo_client_get(PH_DUTY_SELECTED) == second && strstr(screen->texts[TXT_CRIME], "主案"));
    assert(peo_client_get(PH_DUTY_AT(0, DUTY_TOKEN)) == second);
    duty_page(EV_CASES_BACK, 3);
    duty_page(EV_DUTY_CALLOUTS, 8);
    duty_press(EV_CALLOUT_SHOOTOUT);
    assert(page.cfg.callout_mask == 7 && strstr(screen->texts[TXT_RADIO], "已关闭"));
    assert(peo_client_get(PH_DUTY_SELECTED) == second && peo_client_get(PH_DUTY_COUNT) == 2);
    assert(!backup_ms && !calls);
    duty_press(EV_CALLOUT_SHOOTOUT);
    assert(page.cfg.callout_mask == 15 && g_frame.player_on_duty);
    duty_page(EV_CALLOUT_BACK, 3);
    duty_page(EV_DUTY_CASES, 4);
    duty_page(EV_DUTY_CHECKS, 7);
    assert(strstr(screen->texts[TXT_CRIME], "枪击"));
    duty_page(EV_CHECKS_BACK, 4);
    duty_press(EV_DUTY_BACKUP);
    assert(backup_ms && strstr(screen->texts[TXT_MODE], "已请求支援"));
    duty_press(EV_DUTY_LEAVE);
    assert(!peo_client_get(PH_DUTY_SELECTED) && peo_client_get(PH_DUTY_COUNT) == 2);
    /* A new report arrives for the same ped after the tap but before the
     * host consumes the command. No silent retarget by slot or list index. */
    desktop_event(EV_DUTY_FOCUS);
    assert(peo_client_result() == PEO_PENDING);
    ++gun_report_ms;
    advance(300);
    assert(peo_client_result() == PEO_REJECTED && !peo_client_get(PH_DUTY_SELECTED));
    assert(strstr(screen->texts[TXT_CRIME], "警情已变化"));
    duty_page(EV_CASES_BACK, 3);
    advance(51000);
    int next = peo_client_get(PH_DUTY_OFFER);
    assert(next && next != second && peo_client_get(PH_DUTY_SECONDS) == 20);
    assert(strstr(screen->texts[TXT_CRIME], "枪击") && strstr(screen->texts[TXT_REVIEW], "20 秒"));
    duty_press(EV_DUTY_DECLINE);
    assert(!peo_client_get(PH_DUTY_OFFER) && !peo_client_get(PH_DUTY_SELECTED));
    advance(51000);
    assert(peo_client_get(PH_DUTY_OFFER) == first);
    duty_press(EV_DUTY_ACCEPT);
    assert(peo_client_get(PH_DUTY_SELECTED) == first && !peo_client_get(PH_DUTY_OFFER));
    duty_page(EV_DUTY_REPORT, 6);
    assert(!strcmp(screen->texts[TXT_STARS], "2")); /* Taking a case twice counts once. */
    duty_page(EV_REPORT_BACK, 3);
    end_shift();
    assert(!g_frame.player_on_duty && !peo_client_get(PH_DUTY_ACTIVE));
    desktop_event(EV_DUTY_BACK);
    advance(0);
    assert(!screen->page && peo_client_get(PH_CRIME) == 29);
    assert(strstr(screen->texts[TXT_RADIO], "调度电台"));
    puts("PASS VCPD station, shift, real-case offers, callout filters, checks, backup, stale replacement and report via mailbox");
}

static void test_patrol_buttons(void) {
    const struct desktop_screen *screen = desktop_screen();
    int saved_count = g_frame.ped_count;
    g_frame.ped_count = 0;
    g_frame.player_pos = (PeoVec3){-1258.06f, -1411.74f, 5.77f};
    advance(300);
    duty_page(EV_DUTY, 3);
    /* The three routine patrols are the fallback with callouts disabled. */
    duty_page(EV_DUTY_CALLOUTS, 8);
    duty_press(EV_CALLOUT_SWITCH);
    assert(!peo_client_get(PH_CALLOUT_MASK));
    duty_page(EV_CALLOUT_BACK, 3);
    duty_press(EV_DUTY_SET);
    int resolved = peo_client_get(PH_DUTY_RESOLVED);
    for (int kind = 1; kind <= 3; ++kind) {
        advance(51000);
        assert(peo_client_get(PH_DUTY_EVENT) == kind && !peo_client_get(PH_DUTY_COUNT));
        int token = peo_client_get(PH_DUTY_OFFER);
        assert(token > 0 && !pin_live[2]);
        duty_press(EV_DUTY_ACCEPT);
        assert(pin_live[2] && peo_client_get(PH_DUTY_EVENT_ACTIVE) == token);
        assert(!peo_client_get(PH_DUTY_SELECTED));
        g_frame.player_pos = pin_point[2];
        advance(300);
        if (kind > 1) {
            assert(strstr(screen->texts[TXT_CRIME], kind == 2 ? "下车徒步巡逻 8 秒" : "停稳 15 秒"));
            advance(kind == 2 ? 7600 : 14600);
            assert(pin_live[2]);
            advance(500);
        }
        assert(!pin_live[2] && !peo_client_get(PH_DUTY_EVENT_ACTIVE));
        assert(peo_client_get(PH_DUTY_RESOLVED) == resolved + kind);
    }
    advance(51000);
    duty_press(EV_DUTY_ACCEPT);
    duty_page(EV_DUTY_CASES, 4);
    duty_press(EV_DUTY_LEAVE);
    assert(!pin_live[2] && peo_client_get(PH_DUTY_RESOLVED) == resolved + 3);
    duty_page(EV_CASES_BACK, 3);
    duty_page(EV_DUTY_CALLOUTS, 8);
    duty_press(EV_CALLOUT_SWITCH);
    assert(peo_client_get(PH_CALLOUT_MASK) == 15);
    duty_page(EV_CALLOUT_BACK, 3);
    simulated_callout = (PeoCalloutInfo){.id=CO_ACCIDENT, .serial=55, .stage=2, .site=1, .noticed=1,
                                          .point={12.f, 8.f, 0.f}};
    advance(300);
    int scene = peo_client_get(PH_DUTY_OFFER);
    assert(scene > 0 && peo_client_get(PH_DUTY_EVENT) == 4 && strstr(screen->texts[TXT_CRIME], "双车事故"));
    duty_press(EV_DUTY_ACCEPT);
    assert(simulated_callout.accepted && peo_client_get(PH_DUTY_EVENT_ACTIVE) == scene);
    duty_page(EV_DUTY_CASES, 4);
    assert(strstr(screen->texts[TXT_RADIO], "自动结束") && strstr(screen->texts[TXT_MODE], "现场处置"));
    assert(strstr(screen->texts[TXT_STATS], "警方继续处置"));
    assert(!peo_client_get(PH_DUTY_RADIO));
    page.cfg.vcpd_scanner_audio = 0;
    advance(300);
    assert(!peo_client_get(PH_DUTY_RADIO) && peo_client_get(PH_DUTY_EVENT_ACTIVE) == scene);
    page.cfg.vcpd_scanner_audio = 1;
    g_frame.player_pos = simulated_callout.point;
    advance(300);
    assert(peo_client_get(PH_DUTY_EVENT_ACTIVE) == scene); /* Arrival alone cannot clear the scene. */
    simulated_callout.resolved = 1;
    advance(300);
    assert(!simulated_callout.id && !peo_client_get(PH_DUTY_EVENT_ACTIVE));
    duty_page(EV_CASES_BACK, 3);
    duty_page(EV_DUTY_REPORT, 6);
    duty_page(EV_DUTY_HISTORY, 9);
    assert(strstr(screen->texts[TXT_CRIME], "双车事故") && strstr(screen->texts[TXT_WAVES], "现场处置"));
    duty_page(EV_LOG_BACK, 6);
    duty_page(EV_REPORT_BACK, 3);

    PeoPedSnap saved = g_frame.peds[0];
    g_frame.peds[0] = g_frame.peds[5]; /* Civilian 8, outside of the active LAW cases. */
    g_frame.ped_count = 1;
    advance(300);
    assert(!peo_client_get(PH_DUTY_COUNT));
    duty_press(EV_DUTY_INSPECT);
    int manual = peo_client_get(PH_DUTY_SELECTED);
    assert(manual > 0 && peo_client_get(PH_DUTY_AT(0, DUTY_STATE)) == DUTY_INQUIRY);
    assert(!peo_client_get(PH_DUTY_AT(0, DUTY_STARS)) && !peo_client_send(PH_DUTY_BACKUP, manual));
    duty_page(EV_DUTY_CASES, 4);
    assert(strstr(screen->texts[TXT_CRIME], "主动盘查") && !strstr(screen->texts[TXT_CRIME], "★"));
    duty_page(EV_DUTY_CHECKS, 7);
    assert(strstr(screen->texts[TXT_STATS], "核查身份"));
    duty_page(EV_CHECKS_BACK, 4);
    duty_press(EV_DUTY_LEAVE);
    assert(!peo_client_get(PH_DUTY_SELECTED) && !peo_client_get(PH_DUTY_COUNT));
    duty_page(EV_CASES_BACK, 3);
    simulated_callout = (PeoCalloutInfo){.id=CO_SUSPICIOUS, .serial=56, .stage=2, .slot=8,
                                          .target=g_frame.peds[0].ref, .last_seen=g_frame.peds[0].pos};
    advance(300);
    assert(!peo_client_get(PH_DUTY_COUNT) && !peo_client_get(PH_DUTY_OFFER));
    simulated_callout.noticed=1;
    advance(300);
    int inquiry = peo_client_get(PH_DUTY_OFFER);
    assert(inquiry > 0 && inquiry != manual && strstr(screen->texts[TXT_CRIME], "可疑人员"));
    duty_press(EV_DUTY_ACCEPT);
    assert(simulated_callout.accepted && peo_client_get(PH_DUTY_SELECTED) == inquiry);
    duty_page(EV_DUTY_CASES, 4);
    duty_press(EV_DUTY_LEAVE);
    assert(simulated_callout.serial==56 && !simulated_callout.accepted && !peo_client_get(PH_DUTY_SELECTED));
    advance(300);
    assert(!peo_client_get(PH_DUTY_OFFER) && simulated_callout.id==CO_SUSPICIOUS);
    simulated_callout=(PeoCalloutInfo){0};
    duty_page(EV_CASES_BACK, 3);
    end_shift();
    duty_page(EV_DUTY_BACK, 0);
    g_frame.peds[0] = saved;
    g_frame.ped_count = saved_count;
    g_frame.player_pos = (PeoVec3){0};
    advance(300);
    puts("PASS patrol objectives, scene clearance, duty log, manual stop and zero-star dispatch via phone");
}
#endif

/* A mission begins after a tap. Both apps should still show the rejection
 * when the first published acknowledgement is briefly unreadable. */
static void test_reply_recovery(void) {
    advance(300);
    uint64_t session = peo_client_session();
#ifdef TEST_VCPD
    desktop_event(EV_CALL);
#else
    desktop_event(EV_SIZE);
#endif
    assert(peo_client_result() == PEO_PENDING);
    g_frame.mission_suspended = 1;
    time_us += 100000;
    peo_phone_files_poll(peo_phone_submit, peo_phone_snapshot, &host);
    assert(hub.model.ack[client.app].code == 422);
    uint32_t seq = page.cmd_seq;
    assert(!rename(PEO_PHONE_MODEL, PEO_PHONE_MODEL ".held"));
    desktop_advance(100);
    assert(!peo_client_online() && peo_client_waiting());
    assert(!rename(PEO_PHONE_MODEL ".held", PEO_PHONE_MODEL));
    g_frame.mission_suspended = 0;
    advance(350);
    assert(peo_client_session() == session && peo_client_result() == PEO_REJECTED);
    assert(!strcmp(desktop_screen()->texts[TXT_STATS], "请求被拒绝"));
    advance(350); /* Pass the 650 ms duplicate-tap guard before the next action. */
    assert(page.cmd_seq == seq && !peo_client_waiting());
}

static void invoke_cancel(void) {
    desktop_event(EV_CANCEL);
#ifdef TEST_VCPD
    assert(!desktop_screen()->page && peo_client_result() == PEO_PENDING);
    desktop_event(EV_CANCEL);
#else
    assert(peo_client_result() != PEO_PENDING);
    advance(450);
    assert(desktop_screen()->page == 2 && peo_client_result() != PEO_PENDING);
    desktop_event(EV_APPLY);
#endif
    assert(peo_client_result() == PEO_PENDING);
    advance(300);
    assert(!desktop_screen()->page);
}

static int32_t waink_trigger(uint32_t confirm_btn, int via_gang_submenu) {
    unsigned before = calls;
    handset = -1;
    hw_buttons = 0U;
    waink_open = 1;
    int closes_before = ui_closes;
    advance(50);
    /* 偏置警察(3)、同伴(4)后精确锁中准星中心路人(7)。 */
    assert(g_waink.active && g_waink.hl_on && hl_active && peo_ref_equal(hl_ref, target));
    advance(250);
    /* 保护时间已过，但直接按确认键仍不能绕过 R1 分析。 */
    hw_buttons = confirm_btn;
    advance(50);
    assert(scan_hud == PEO_HUD_SCAN_DETECTED && waink_open && !mod_interact_is_calling());
    hw_buttons = PS5_IO_PAD_BTN_R1;
    advance(50);
    advance(899);
    assert(scan_hud == PEO_HUD_SCAN_ANALYZING && !mod_interact_is_calling());
    advance(1);
    assert(scan_hud == PEO_HUD_SCAN_SELECTED && peo_ref_equal(hl_ref, target));
    if (via_gang_submenu) {
        hw_buttons = PS5_IO_PAD_BTN_SQUARE;
        advance(50);
        hw_buttons = 0U;
        assert(g_waink.stage == WAINK_STAGE_GANG_SUBMENU && waink_open);
    }
    hw_buttons = confirm_btn;
    advance(50);
    hw_buttons = 0U;
    assert(!g_waink.active && !g_waink.hl_on && !hl_active && !waink_open);
    assert(ui_closes == closes_before + 1 && mod_interact_is_calling() && handset == 5);
    assert(scan_hud == PEO_HUD_SCAN_NONE);
    if (!via_gang_submenu)
        assert(!ringing && call_hud == PEO_HUD_CALL_NONE);
    else
        assert(ringing && call_hud == PEO_HUD_CALL_DIALING);
    advance(300);
    assert(handset == 7 && calls == before);
    advance(200);
    assert(g_call.at_ear && calls == before && peo_client_get(PH_CALLING));
    return peo_client_get(PH_GANG_ORDER_ID);
}

#ifndef TEST_VCPD
static void finish_gang_call(int32_t order) {
    unsigned before = calls;
    /* 以脚本节奏走完四句对话。直到挂断结束，手机端仅持有待派发订单号。 */
    for (int i = 0; i < 400 && call_hud != PEO_HUD_CALL_HANGUP; ++i) {
        advance(50);
        assert(mod_interact_is_calling() && calls == before && !gang_active);
        assert(peo_client_get(PH_CALLING) && peo_client_get(PH_GANG_ORDER_ID) == order);
        assert(!peo_client_get(PH_GANG_ACTIVE));
    }
    assert(call_hud == PEO_HUD_CALL_HANGUP && spoken_lines == 4 && handset == -1);
    advance(GANG_HANGUP_MS - 1);
    assert(calls == before && !gang_active && peo_client_get(PH_CALLING));
    if (g_call.kind == CALL_KIND_GANG_HIT) {
        missing = 7;
        advance(1);
        assert(!gang_active && calls == before && g_call.target_missing);
        assert(peo_client_get(PH_CALLING) && peo_client_get(PH_GANG_ORDER_ID) == order);
        missing = 0;
        advance(250);
    } else advance(1);
    assert(!mod_interact_is_calling() && calls == before + 1 && gang_active);
    assert(mod_gang_hit_order_id() == order);
}
#endif

static void test_camera_roles(void) {
    handset = -1;
    waink_open = 1;
    hw_buttons = 0U;
    int count = g_frame.ped_count;
    g_frame.ped_count = 1; /* ordinary bystander retained by the law snapshot */
    g_frame.camera_extra = &g_frame.peds[1];
    g_frame.camera_extra_count = 2;
    int ids[] = {2, 3, 4, 2};
    for (int i = 0; i < 4; ++i) {
        px[2] = px[3] = px[4] = .58f;
        px[ids[i]] = .50f;
        g_frame.now_ms += 50;
        mod_interact_call_tick(&g_frame);
        assert(hl_active && hl_ref.lo == (unsigned)ids[i]);
    }
    g_frame.camera_extra = NULL;
    g_frame.camera_extra_count = 0;
    g_frame.ped_count = count;
    px[2] = .35f;
    px[3] = px[4] = -1.f;
    waink_open = 0;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(!hl_active);
    puts("PASS civilian, cop and partner selectable in the same camera session");
}

static void test_waink_guards(void) {
    /* 瞄准有效目标时进入任务，立即熄灭高亮；目标消失立即熄灭。 */
    handset = -1;
    waink_open = 1;
    hw_buttons = 0U;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(hl_active && peo_ref_equal(hl_ref, target));
    g_frame.mission_suspended = 1;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(!hl_active && !g_waink.active);
    g_frame.mission_suspended = 0;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(hl_active && peo_ref_equal(hl_ref, target));
    /* 短暂投影失败保留显示，超出宽限期后必须清除。 */
    px[7] = -1.f; px[8] = -1.f; px[9] = -1.f; px[10] = -1.f; px[2] = -1.f;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(hl_active && g_waink.hl_on && peo_ref_equal(hl_ref, target));
    g_frame.now_ms += WAINK_PROJECT_GRACE_MS - 50U;
    mod_interact_call_tick(&g_frame);
    assert(hl_active && g_waink.hl_on && peo_ref_equal(hl_ref, target));
    ++g_frame.now_ms;
    mod_interact_call_tick(&g_frame);
    assert(!hl_active && !g_waink.hl_on);
    /* 目标重新回到中心点亮，随后实体被游戏销毁时仅清本地态、不向失效实体发 Native。 */
    px[7] = .50f;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(hl_active && g_waink.hl_on);
    int off_before = hl_off_cnt;
    missing = 7;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(!g_waink.hl_on && hl_off_cnt == off_before);
    hl_active = 0;
    missing = 0;
    px[8] = .53f; px[9] = .56f; px[10] = .59f; px[2] = .35f;
    waink_open = 0;
    g_frame.now_ms += 50;
    mod_interact_call_tick(&g_frame);
    assert(!g_waink.active && !hl_active);
    handset = 4;
    puts("PASS WAiNK LOS/dead filter, highlight cleanup on mission and target loss");
}

int main(void) {
    peo_ctrl_page_va = (uintptr_t)&page;
    peo_config_set_defaults(&page.cfg);
    page.cfg.fruitbasket_enabled = 1;
    page.tel.resident_alive = 1;
    g_frame.player_valid = 1;
    g_frame.player_ref = (PeoEntityRef){1, 1};
    g_frame.player_ptr = npc[1];
    g_frame.ped_count = 10;
    const int ids[] = {2, 3, 4, 5, 6, 8, 9, 10, 7, 7};
    for (int i=0; i<10; ++i) {
        int id = ids[i];
        npc[id][OFF_ENTITY_TYPE_BYTE] = 3;
        g_frame.peds[i] = (PeoPedSnap){.ref={id,1}, .ptr=npc[id], .slot=id,
                           .pos={0.f, 6.f, 0.f},
                           .is_cop=id==3, .is_partner=id==4, .is_dead=id==5};
        px[id] = .50f + (id - 7) * .03f; py[id] = .5f;
    }
    no_los = 6;
    px[6] = px[3] = .5f;
    mod_interact_call_init();
    test_camera_roles();
    test_waink_guards();
    desktop_start();
    desktop_caps(PH_CAP_EXT | PH_CAP_SHOWN);
    desktop_phone(1, 0, 1);
    assert(!peo_client_online());
    peo_phone_files_init();
    advance(300);
    assert(peo_client_result() == PEO_READY);
#ifdef TEST_VCPD
    assert(!strcmp(desktop_screen()->texts[TXT_STATS], "当前: 持械冲突(★★)"));
    desktop_event(EV_CATEGORY);
    advance(300);
    assert(!desktop_screen()->page && peo_client_result() == PEO_READY);
    desktop_event(EV_SETTINGS);
    advance(0);
    assert(desktop_screen()->page == 1);
    desktop_event(PHONE_EV_TAB_L1);
    advance(0);
    assert(!desktop_screen()->page);
    desktop_event(PHONE_EV_TAB_R1);
    advance(0);
    assert(desktop_screen()->page == 1);
    desktop_event(EV_BACK);
    advance(0);
    assert(!desktop_screen()->page);
    desktop_event(EV_OPTIONS);
    advance(0);
    assert(desktop_screen()->page == 1 && !calls && peo_client_result() == PEO_READY);
    assert(peo_client_get(PH_REINFORCE) == 255 && !strcmp(desktop_screen()->texts[TXT_WAVES], "不限"));
    desktop_event(EV_CALL);
    advance(300);
    assert(!calls && desktop_screen()->page == 1 && peo_client_result() == PEO_READY);
    desktop_event(EV_CATEGORY);
    advance(300);
    assert(page.cfg.vcpd_crime_index == 29 && peo_client_get(PH_CRIME) == 29);
    desktop_event(EV_WAVES);
    advance(300);
    assert(!page.cfg.vcpd_max_reinforce && peo_client_get(PH_REINFORCE) == 0);
    desktop_event(EV_WAVES | PHONE_EV_LEFT);
    advance(300);
    assert(page.cfg.vcpd_max_reinforce == 255 && peo_client_get(PH_REINFORCE) == 255);
    desktop_event(EV_BACK);
    advance(0);
    assert(!desktop_screen()->page);

    test_duty_buttons();
    test_patrol_buttons();
    test_standalone_panel();

    /* 普通报警通话与中途撤回 */
    handset = 4;
    desktop_event(EV_CALL);
    assert(peo_client_result() == PEO_PENDING);
    advance(300);
    assert(peo_client_result() == PEO_ACCEPTED && peo_client_get(PH_CALLING) && !calls);
    assert(!strcmp(desktop_screen()->texts[TXT_STATS], "通话中"));
    advance(300);
    assert(handset == 7 && !calls);
    advance(200);
    assert(g_call.at_ear && !calls);
    invoke_cancel();
    assert(peo_client_result() == PEO_ACCEPTED && !mod_interact_is_calling() && handset == 4 && !calls);
    advance(CALL_VCPD_DURATION_MS);
    assert(!calls);

    /* AI爽窥 一级按 × 举报路人 7 -> 自动退出 AI爽窥 -> 贴耳 3.2s -> 派警 */
    assert(!waink_trigger(PS5_IO_PAD_BTN_CROSS, 0));
    advance(CALL_VCPD_DURATION_MS - 501);
    assert(!calls && peo_client_get(PH_CALLING));
    advance(1);
    assert(!mod_interact_is_calling() && handset == -1 && calls == 1);
    assert(sent == 1 && slots[0] == 7);

    /* 暂停与离线保护 */
    g_frame.mission_suspended = 1;
    advance(350);
    desktop_event(EV_CALL);
    advance(400);
    assert(!desktop_screen()->page && calls == 1);
    invoke_cancel();
    assert(peo_client_result() == PEO_ACCEPTED && canceled == 2);
    g_frame.mission_suspended = 0;
    advance(350);
    test_reply_recovery();
    paused = 1;
    desktop_event(EV_CALL);
    advance(300);
    assert(calls == 1 && peo_client_result() == PEO_TIMEOUT);
    paused = 0;
    handle_remote_commands(&page, &g_frame);
    assert(calls == 1 && page.cmd_rejected == page.cmd_seq);
    advance(400);
    uint32_t seq = page.cmd_seq;
    peo_phone_files_stop();
    desktop_event(EV_CALL);
    advance(350);
    desktop_event(EV_CANCEL);
    assert(page.cmd_seq == seq && !desktop_screen()->page);
    assert(calls == 1 && !peo_client_online());
#else
    assert(!strcmp(desktop_screen()->texts[TXT_SIZE], "每波人数: 3 人"));
    desktop_event(EV_WEAPON);
    advance(300);
    assert(!desktop_screen()->page && peo_client_result() == PEO_READY);
    assert(page.cfg.gang_weapon_tier == PEO_GANG_TEAM_FACTION && !calls);
    desktop_event(EV_OPTIONS);
    advance(0);
    assert(desktop_screen()->page == 1);
    desktop_event(EV_SIZE | PHONE_EV_LEFT);
    advance(300);
    assert(desktop_screen()->page == 1 && !calls && peo_client_result() == PEO_READY);
    assert(page.cfg.gang_wave_size == 3 && peo_client_get(PH_GANG_SIZE) == 3);
    assert(!peo_client_send(PH_CALLOUT_MASK, 0));
    assert(peo_client_result() == PEO_REJECTED && page.cfg.callout_mask == 15);
    for (int tier = 0; tier <= PEO_GANG_WEAPON_MAX; ++tier) {
        desktop_event(EV_WEAPON);
        advance(300);
        assert(peo_client_result() == PEO_ACCEPTED);
        assert(page.cfg.gang_weapon_tier == tier && peo_client_get(PH_GANG_WEAPON) == tier);
    }
    for (int id = 1; id <= PEO_GANG_FACTION_MAX + 1; ++id) {
        int expected = id % (PEO_GANG_FACTION_MAX + 1);
        desktop_event(EV_FACTION);
        advance(300);
        assert(peo_client_result() == PEO_ACCEPTED && page.cfg.gang_faction == expected);
    }
    desktop_event(PHONE_EV_TAB_L1);
    advance(0);
    assert(!desktop_screen()->page);
    desktop_event(EV_SIZE);
    advance(300);
    assert(page.cfg.gang_wave_size == 4 && peo_client_get(PH_GANG_SIZE) == 4);

    /* AI爽窥 进滴滴子菜单按 × 下单 -> 手机撤回挂断 */
    int32_t revoked = waink_trigger(PS5_IO_PAD_BTN_CROSS, 1);
    assert(revoked > 0 && !peo_client_get(PH_GANG_ACTIVE));
    missing = 7;
    advance(50);
    assert(g_call.target_missing && peo_client_get(PH_GANG_ORDER_ID) == revoked);
    invoke_cancel();
    missing = 0;
    assert(peo_client_result() == PEO_ACCEPTED && !mod_interact_is_calling());
    assert(!peo_client_get(PH_CALLING) && !peo_client_get(PH_GANG_ORDER_ID) && handset == -1 && !calls);
    assert(!ringing && !spoken_lines && call_hud == PEO_HUD_CALL_NONE);
    for (int i = 0; i < 20; ++i) advance(1000);
    assert(!calls && !gang_active);

    /* 再次进滴滴子菜单按 × 下单，四句通话结束再派车，手机实时同步各阶段状态并支持撤回。 */
    int32_t order = waink_trigger(PS5_IO_PAD_BTN_CROSS, 1);
    assert(order > 0 && order != revoked);
    finish_gang_call(order);
    assert(!mod_interact_is_calling() && handset == -1 && calls == 1);
    assert(sent == 1 && slots[0] == 7 && !kidnap_orders);
    gang_current = PEO_FACTION_BLACK_MOTH;
    advance(500);
    assert(calls == 1 && !peo_client_get(PH_CALLING));
    assert(peo_client_get(PH_GANG_ORDER_ID) == order && peo_client_get(PH_GANG_ACTIVE));
    assert(!strcmp(desktop_screen()->texts[TXT_STATS], "正在集结 · 第 2 波 · 3 人 · 黑蛾帮"));
    for (int phase = PEO_GANG_PHASE_DRIVING; phase <= PEO_GANG_PHASE_SUPPORT; ++phase) {
        gang_phase = phase;
        advance(350);
        assert(peo_client_get(PH_GANG_PHASE) == phase && calls == 1);
        assert(strstr(desktop_screen()->texts[TXT_STATS], peo_gang_phase_name(phase)));
        assert(strstr(desktop_screen()->texts[TXT_STATS], "黑蛾帮"));
    }
    g_frame.mission_suspended = 1;
    advance(350);
    invoke_cancel();
    assert(peo_client_result() == PEO_ACCEPTED && canceled == 1);
    assert(!gang_active && !peo_client_get(PH_GANG_ACTIVE) && !peo_client_get(PH_GANG_ORDER_ID));
    g_frame.mission_suspended = 0;
    advance(350);

    /* 进滴滴子菜单按 △ 经同一通话流程进入独立的绑架派单接口，手机可按本单编号撤回。 */
    int32_t kidnap = waink_trigger(PS5_IO_PAD_BTN_TRIANGLE, 1);
    assert(kidnap > 0 && kidnap != order && kidnap != revoked);
    finish_gang_call(kidnap);
    advance(500);
    assert(kidnap_orders == 1 && calls == 2 && sent == 2 && slots[1] == 7);
    assert(!peo_client_get(PH_CALLING) && peo_client_get(PH_GANG_ACTIVE));
    assert(peo_client_get(PH_GANG_ORDER_ID) == kidnap);
    for (int phase = PEO_GANG_PHASE_CONTROL; phase < PEO_GANG_PHASE_DONE; ++phase) {
        gang_phase = phase;
        advance(350);
        assert(peo_client_get(PH_GANG_PHASE) == phase && calls == 2);
        assert(strstr(desktop_screen()->texts[TXT_STATS], peo_gang_phase_name(phase)));
    }
    invoke_cancel();
    assert(peo_client_result() == PEO_ACCEPTED && canceled == 2);
    assert(!gang_active && !peo_client_get(PH_GANG_ACTIVE) && !peo_client_get(PH_GANG_ORDER_ID));
    test_reply_recovery();
    peo_phone_files_stop();
    advance(350);
    assert(calls == 2 && !peo_client_online());
#endif
    desktop_stop();
    puts("PASS " APP_SLUG " phone UI, WAiNK highlight targeting, handset, deferred dispatch, recall, pause and disconnect");
    return 0;
}
