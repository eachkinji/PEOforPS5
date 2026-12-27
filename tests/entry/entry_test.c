/* Exercise IPC dispatch and cleanup with no real script or graphics thread. */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "entry.c"

static PeoControlPage page;
void mod_duty_update(PeoFrameCtx *ctx) { ctx->player_on_duty = 0; }
void mod_duty_reset(void) {}
void mod_duty_publish(const PeoFrameCtx *ctx, PeoPhoneState *out) {
    out->value[PH_DUTY_ACTIVE] = ctx->player_on_duty;
}
int mod_duty_command(PeoFrameCtx *ctx, int field, int value) {
    if (field != PH_DUTY_SET || ctx->player_on_duty == (value & 1)) return 0;
    ctx->player_on_duty = (uint8_t)(value & 1);
    return 1;
}
static unsigned calls, invalidations, cleanups, canceled;
static int dead, in_call, gang_active;
static int hud_ready, welcome_accept, welcome_attempts;
static int gang_phase, gang_current;
static int32_t gang_serial, pending_id;
int32_t mod_gang_hit_order_id(void) { return gang_active ? gang_serial : 0; }
int32_t mod_interact_gang_order_id(void) { return pending_id; }
int mod_gang_hit_faction(void) { return gang_active ? gang_current : 0; }
int mod_gang_hit_phase(void) { return gang_phase; }
int mod_gang_hit_order_phase(void) { return gang_phase; }
static uint8_t selected = 2, scanner;
uint64_t peo_ctrl_page_va;
int peo_ent_is_dead(PeoEntityRef ref) { assert(g_frame.player_valid); return dead; }
int mod_interact_is_calling(void) { return in_call; }
int mod_gang_hit_is_active(void) { return gang_active; }
void mod_callvcpd_set_selected_stars(uint8_t stars) { selected = stars; }
uint8_t mod_callvcpd_get_selected_stars(void) { return selected; }
void mod_callvcpd_set_crime_index(uint16_t index) { page.cfg.vcpd_crime_index = index; }
uint8_t mod_callvcpd_get_scanner_override(void) { return scanner; }
int mod_callvcpd_dispatch(const PeoFrameCtx *ctx, int level, int mode) {
    assert(page.cmd_ack != page.cmd_seq);
    ++calls;
    return level == 2 && mode == 1;
}
void mod_interact_cancel_pending(const PeoFrameCtx *ctx, int gang) {
    if (gang && pending_id) pending_id = in_call = 0;
    ++canceled;
}
void mod_callvcpd_cancel_all(const PeoFrameCtx *ctx) { ++canceled; }
void mod_gang_hit_cancel_all(const PeoFrameCtx *ctx) { gang_active = 0; ++canceled; }
void mod_arrest_invalidate_snapshot(void) { ++invalidations; }
void mod_phone_ui_shutdown(void) { /* GFx ack intentionally delayed. */ }
void mod_callvcpd_set_scanner_override(uint8_t mode) { ++calls; scanner = mode; }
int mod_arrest_spawn_test(const PeoFrameCtx *ctx) { ++calls; return 1; }
int mod_pursuit_spawn_test(const PeoFrameCtx *ctx) { ++calls; return 1; }
static int app_handsets;
void mod_interact_app_handset(const PeoFrameCtx *ctx) { assert(in_call); ++app_handsets; }
int mod_interact_begin_vcpd_call(const PeoFrameCtx *ctx, uint8_t stars, uint16_t crime, uint8_t mode) {
    assert(crime == page.cfg.vcpd_crime_index);
    ++calls;
    return in_call = stars == 2 && mode == 1;
}
static char trace_line[256];
static unsigned trace_count;
void peo_logf(const char *fmt, ...) {
    if (strncmp(fmt, "[Startup]", 9)) return;
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(trace_line, sizeof(trace_line), fmt, ap);
    va_end(ap);
    assert(len > 0 && (size_t)len < sizeof(trace_line));
    ++trace_count;
}
void peo_set_status(const char *fmt, ...) {}
int peo_language_chinese(void) { return 1; }
void peo_hud_show_text(const char *s) {}
int peo_hud_is_ready(void) { return hud_ready; }
int peo_hud_show_welcome(void) { ++welcome_attempts; return welcome_accept; }
static uint32_t mock_game_time_ms;
uint32_t peo_game_time_ms(void) { return mock_game_time_ms; }
void peo_rand_seed(uint32_t entropy) { (void)entropy; }
static int shutdown_reads, law_ticks, law_resets;
void peo_frame_refresh(PeoFrameCtx *ctx) { assert(ctx == &g_frame); ++shutdown_reads; }
void peo_law_restore_targets(PeoFrameCtx *ctx) { assert(ctx == &g_frame); }
void peo_law_frame_begin(const PeoFrameCtx *ctx) {
    if (ctx) ++law_ticks;
    else ++law_resets;
}
void peo_law_release_player_shield(const PeoFrameCtx *ctx) {}
void peo_law_update_player_shield(const PeoFrameCtx *ctx) {}
uint8_t peo_patches_verify_in_memory(void) { return 0; }
static int watching, requested, requested_mount;
int mod_fpv_phone_request(const PeoFrameCtx *ctx, int bodycam, int position) {
    if (requested) return 0;
    requested = 1 + bodycam;
    requested_mount = position;
    return 1;
}
void mod_fpv_phone_publish(const PeoFrameCtx *ctx, PeoPhoneState *state) {
    state->value[PH_CAMERA_STATE] = requested ? PEO_CAMERA_BUSY : PEO_CAMERA_READY;
}
static int watching;
static uint32_t pose_ms, overlay_ms;
void mod_fpv_tick(const PeoFrameCtx *ctx, uint32_t now_ms) {
    assert(page.tel.script_stage == (watching ? PEO_STAGE_BODYCAM : PEO_STAGE_FPV));
    pose_ms = now_ms;
}
void mod_fpv_reset(void) {}
int mod_fpv_active(void) { return watching; }
int mod_fpv_is_bodycam(void) { return watching; }
void mod_phone_ui_init(void) {}
void mod_phone_ui_suspend(void) {}
void mod_phone_ui_script_tick(const PeoFrameCtx *ctx) {}
void mod_interact_invalidate(void) {}
void mod_hud_gfx_init(void) {}
void mod_hud_gfx_invalidate(void) {}
void mod_hud_gfx_shutdown(void) {}
void mod_hud_gfx_draw_frame(uint32_t now_ms) {
    assert(page.tel.script_stage == PEO_STAGE_HUD);
    if (watching) assert(pose_ms == now_ms);
    overlay_ms = now_ms;
}
static unsigned audio_discards, audio_releases;
void mod_phone_audio_init(void) {}
void mod_phone_audio_invalidate(void) { ++audio_discards; }
void mod_phone_audio_tick(uint32_t now_ms) { (void)now_ms; }
void mod_phone_audio_shutdown(void) { assert(g_frame.player_valid); ++audio_releases; }

static void test_audio_recovery(void) {
    g_world_lost = 1;
    g_last_player = (PeoEntityRef){1, 1};
    g_frame.player_valid = 1;
    g_frame.player_ref = g_last_player;
    release_phone_audio();
    assert(audio_releases == 1 && !audio_discards);
    g_frame.player_ref.hi++;
    release_phone_audio();
    assert(audio_releases == 1 && audio_discards == 1);
    g_world_lost = 0;
    g_last_player = (PeoEntityRef){0};
    g_frame = (PeoFrameCtx){0};
}

#define MOCK_MODULE(mod) \
    void mod##_init(void) {} \
    void mod##_tick(const PeoFrameCtx *ctx) {} \
    void mod##_shutdown(const PeoFrameCtx *ctx) { \
        assert(ctx->player_valid && !page.script_cleanup_done); ++cleanups; \
    }
MOCK_MODULE(mod_arrest)
MOCK_MODULE(mod_callvcpd)
MOCK_MODULE(mod_gang_hit)
MOCK_MODULE(mod_interact_call)
MOCK_MODULE(mod_npc_crime)
void mod_ambient_crime_reset(void) {}
void mod_ambient_crime_tick(const PeoFrameCtx *ctx) {
    assert(page.tel.script_stage == PEO_STAGE_AMBIENT);
}
int mod_ambient_crime_status(void) { return PEO_RANDOM_WAIT; }
MOCK_MODULE(mod_police_ai)
MOCK_MODULE(mod_pursuit)
void pursuit_intercept_reset(void) {}
void pursuit_intercept_tick(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    assert(page.tel.script_stage == PEO_STAGE_INTERCEPT);
}
#define ZERO(fn) uint32_t fn(void) {return 0;}
ZERO(mod_callvcpd_active_anchor_count)
ZERO(mod_npc_crime_report_total)
ZERO(mod_police_ai_engaged_count)
ZERO(mod_pursuit_active_count)
ZERO(mod_arrest_active_count)
uint32_t mod_gang_hit_active_members(void) { assert(g_frame.player_valid); return gang_active ? 3 : 0; }
uint32_t mod_gang_hit_current_wave(void) { return gang_active ? 2 : 0; }

static int send_cmd(uint32_t type, int a, int b) {
    page.cmd_type = type;
    page.cmd_arg0 = a;
    page.cmd_arg1 = b;
    ++page.cmd_seq;
    handle_remote_commands(&page, &g_frame);
    assert(page.cmd_ack == page.cmd_seq);
    return page.cmd_rejected != page.cmd_seq;
}

static int phone(int field, int value) { return send_cmd(PEO_CMD_PHONE, field, value); }

static void test_startup_trace(void) {
    PeoFrameCtx ctx = {0};
    assert(!startup_begin(&ctx) && !startup_trace.started && !trace_count);
    const uint32_t start = UINT32_MAX - 777;
    ctx.player_valid = 1;
    ctx.ped_count = 1;
    ctx.peds[0].is_player = 1;
    for (unsigned ms = 0; ms <= 70000; ms += 50) {
        ctx.now_ms = start + ms;
        unsigned before = trace_count;
        unsigned first = startup_begin(&ctx);
        assert(!first);
        startup_done(&ctx, first);
        int due = (ms <= 24000 && ms % 2000 == 0) || ms == 30000 || ms == 45000 || ms == 60000;
        assert(trace_count == before + due);
    }
    assert(trace_count == 16 && strstr(trace_line, "done ms=60000"));
    memset(&startup_trace, 0, sizeof(startup_trace));
    trace_count = 0;
    ctx.ped_count = 3; ctx.cop_count = 1;
    ctx.active_incidents = 2; ctx.mission_suspended = 1;
    unsigned first = startup_begin(&ctx);
    assert(first == (FIRST_PED | FIRST_COP) && trace_count == 1);
    assert(strstr(trace_line, "before-law ms=0 peds=3 cops=1 inc=2 mission=1 firstPed=1 firstCop=1"));
    startup_done(&ctx, first);
    assert(trace_count == 2 && strstr(trace_line, "done ms=0"));
    ctx.now_ms += 44700;
    assert(!startup_begin(&ctx));
    startup_done(&ctx, 0);
    assert(trace_count == 3 && strstr(trace_line, "done ms=44700"));
    memset(&startup_trace, 0, sizeof(startup_trace));
    ctx.cop_count = 0;
    assert(startup_begin(&ctx) == FIRST_PED);
    ctx.cop_count = 1;
    assert(startup_begin(&ctx) == FIRST_COP);
    assert(!startup_begin(&ctx));
    puts("PASS bounded startup logs, simultaneous and separate arrivals, skipped ticks and clock wrap");
}

static void welcome_frames(unsigned n) {
    while (n--) {
        g_frame.now_ms += 100;
        tick_welcome(&g_frame);
    }
}

static void test_welcome(void) {
    g_frame.player_ref = (PeoEntityRef){1, 1};
    g_frame.player_pos.x = -42.f;
    welcome_frames(24); /* world unavailable */
    g_frame.player_valid = 1;
    welcome_frames(24); /* HUD not ready */
    hud_ready = 1;
    g_frame.player_pos.x = 0;
    welcome_frames(24);
    g_frame.player_pos.y = 12.f;
    g_frame.mission_suspended = 1;
    welcome_frames(24);
    g_frame.mission_suspended = 0;
    dead = 1;
    welcome_frames(24);
    dead = 0;
    welcome_frames(19);
    g_frame.player_valid = 0;
    welcome_frames(1);
    g_frame.player_valid = 1;
    welcome_frames(19);
    ++g_frame.player_ref.hi;
    welcome_frames(19);
    g_frame.now_ms += 5000; /* no samples during load */
    welcome_frames(20);
    assert(!welcome_attempts);
    welcome_frames(1); /* frontend unavailable at submission */
    assert(welcome_attempts == 1);
    welcome_accept = 1;
    welcome_frames(1);
    assert(welcome_attempts == 2);
    g_frame.player_valid = 0;
    welcome_frames(1);
    g_frame.player_valid = 1;
    ++g_frame.player_ref.hi;
    welcome_frames(50);
    assert(welcome_attempts == 2);
    g_frame = (PeoFrameCtx){0};
    puts("PASS one welcome only after two stable gameplay seconds, including reload and player changes");
}

static void test_phone(void) {
    int32_t *v = page.tel.phone.value;
    page.cfg.fruitbasket_enabled = 0;
    assert(!page.cfg.fruitbasket_enabled && !phone(PH_CALL, 0));
    assert(!phone(PH_FPV_START, 0) && !requested);
    page.cfg.fruitbasket_enabled = 1;
    assert(!phone(PH_FPV_START, 1) && !requested);
    assert(phone(PH_FPV_START, 0) && requested == 1 && v[PH_CAMERA_STATE] == PEO_CAMERA_BUSY);
    assert(!phone(PH_BODYCAM_START, 0) && requested == 1);
    requested = 0;
    assert(!phone(PH_BODYCAM_START, PEO_BODYCAM_OPTIONS) && !requested);
    assert(phone(PH_BODYCAM_START, PEO_BODYCAM_LEFT) && requested == 2 && requested_mount == PEO_BODYCAM_LEFT);
    requested = 0;
    page.cfg.vcpd_phone_app_enabled = 0;
    assert(!phone(PH_AI, 1) && v[PH_SUSPENDED]);
    page.cfg.vcpd_phone_app_enabled = 1;
    refresh_phone_state(&page, &g_frame);
    assert(!v[PH_SUSPENDED] && v[PH_STARS] == 2 && v[PH_CRIME] == 117 && !v[PH_AI]);
    assert(!phone(-1, 1) && !phone(PH_COUNT, 0));
    for (int i = PH_VCPD_ENABLED; i < PH_COUNT; ++i)
        if (i != PH_RANDOM_MODE && i != PH_FPV_START && i != PH_BODYCAM_START) assert(!phone(i, 0));
    assert(!phone(PH_RANDOM_MODE, -1) && !phone(PH_RANDOM_MODE, 3));
    assert(phone(PH_RANDOM_MODE, 2) && v[PH_RANDOM_MODE] == 2 && v[PH_RANDOM_STATUS] == PEO_RANDOM_WAIT);
    assert(phone(PH_RANDOM_MODE, 0) && !v[PH_RANDOM_MODE] && !v[PH_RANDOM_STATUS]);
    page.expired_phone_seq = page.cmd_seq + 1U;
    assert(!phone(PH_DUTY_SET, 3) && !g_frame.player_on_duty);
    assert(phone(PH_DUTY_SET, 3) && g_frame.player_on_duty && v[PH_DUTY_ACTIVE]);
    assert(phone(PH_DUTY_SET, 4) && !g_frame.player_on_duty && !v[PH_DUTY_ACTIVE]);
    unsigned before = calls, old_cancel = canceled;
    page.expired_phone_seq = page.cmd_seq + 1U;
    assert(!phone(PH_CALL, 0) && calls == before);
    for (int i = 0; i < PH_VCPD_ENABLED; ++i) {
        assert(!phone(i, -1) && !phone(i, INT32_MAX));
    }
    assert(!phone(PH_STARS, 0) && !phone(PH_STARS, 6) && !phone(PH_CRIME, 120));
    assert(!phone(PH_REINFORCE, 11) && !phone(PH_SCANNER, 3));
    assert(!phone(PH_GANG_SIZE, 0) && !phone(PH_GANG_SIZE, 13));
    assert(!phone(PH_GANG_AIR, -1) && !phone(PH_GANG_AIR, 2));
    assert(!phone(PH_GANG_FACTION, -1) && !phone(PH_GANG_FACTION, 9));
    assert(!phone(PH_GANG_REINFORCE, 11) && !phone(PH_GANG_VEHICLE, 4));
    assert(!phone(PH_GANG_HOLD_RADIUS, 4) && !phone(PH_GANG_HOLD_RADIUS, 31));
    assert(!phone(PH_GANG_WEAPON, -1) && !phone(PH_GANG_WEAPON, PEO_GANG_WEAPON_MAX + 1));
    assert(!phone(PH_CALL, 1) && !phone(PH_GANG_CANCEL, 1));
    assert(!phone(PH_PHOTO_POLICE, 0) && !phone(PH_PHOTO_POLICE, 1) && !phone(PH_PHOTO_POLICE, 2));
    assert(!phone(PH_PHOTO_GANG, 0) && !phone(PH_PHOTO_GANG, 1) && !phone(PH_PHOTO_GANG, 2));
    assert(!phone(PH_GANG_CALL, 0) && !phone(PH_GANG_CALL, 1));
    assert(calls == before && canceled == old_cancel && v[PH_STARS] == 2 && v[PH_CRIME] == 117);

    const int changes[][2] = {
        {PH_STARS, 5}, {PH_CRIME, 119}, {PH_REINFORCE, 255}, {PH_DISPATCH, 0},
        {PH_SCANNER, 2}, {PH_FAKE, 0}, {PH_REPORT, 0}, {PH_AI, 1}, {PH_HIDEOUT, 0},
        {PH_PURSUIT, 0}, {PH_ARREST, 0}, {PH_GUARD, 0}, {PH_GANG_ENABLED, 0},
        {PH_GANG_SIZE, 12}, {PH_GANG_REINFORCE, 10}, {PH_GANG_HOLD_RADIUS, 25}, {PH_GANG_WEAPON, 3}, {PH_GANG_VEHICLE, 2},
        {PH_GANG_WEAPON, 4}, {PH_GANG_WEAPON, 5}, {PH_GANG_WEAPON, 6},
        {PH_GANG_WEAPON, 7}, {PH_GANG_WEAPON, 8}, {PH_GANG_WEAPON, 9},
        {PH_GANG_FACTION, 8}, {PH_GANG_FACTION, 0},
        {PH_GANG_AIR, 1}, {PH_GANG_AIR, 0}
    };
    for (unsigned i = 0; i < sizeof(changes) / sizeof(*changes); ++i) {
        int field = changes[i][0], value = changes[i][1];
        assert(phone(field, value) && v[field] == value);
    }
    assert(!phone(PH_TEST_ARREST, 0) && !phone(PH_TEST_PURSUIT, 0));
    assert(!phone(PH_PHOTO_POLICE, 1) && !phone(PH_PHOTO_GANG, 2));
    page.threat_hooks_ready = 0;
    assert(!phone(PH_ARREST, 1) && !page.cfg.arrest_enabled);
    page.threat_hooks_ready = 1;
    assert(phone(PH_ARREST, 1) && phone(PH_TEST_ARREST, 0));
    assert(phone(PH_PURSUIT, 1) && phone(PH_TEST_PURSUIT, 0));
    assert(phone(PH_GANG_ENABLED, 1));
    assert(phone(PH_FAKE, 1));
    assert(!phone(PH_CALL, 0)); /* call rejected */
    assert(phone(PH_STARS, 2) && phone(PH_DISPATCH, 1));
    assert(send_cmd(PEO_CMD_SET_MODULE, PEO_MOD_VCPD, 0) && !v[PH_VCPD_ENABLED]);
    assert(!phone(PH_CALL, 0) && !phone(PH_SCANNER, 1) && !phone(PH_PHOTO_POLICE, 2));
    assert(send_cmd(PEO_CMD_SET_MODULE, PEO_MOD_VCPD, 1) && v[PH_VCPD_ENABLED]);
    before = calls;
    in_call = 1;
    assert(!phone(PH_CALL, 0) && !phone(PH_PHOTO_GANG, 1) && !phone(PH_PHOTO_POLICE, 1) && v[PH_CALLING]);
    in_call = 0;
    dead = 1;
    assert(!phone(PH_PHOTO_GANG, 2) && !phone(PH_PHOTO_POLICE, 1) &&
           !phone(PH_GUARD, 1) && v[PH_SUSPENDED]);
    dead = 0;
    assert(phone(PH_CALL, 0) && !v[PH_SUSPENDED]);
    handle_remote_commands(&page, &g_frame);
    assert(calls == before + 1 && app_handsets == 1 && v[PH_CALLING]);
    in_call = 0;
    assert(!phone(PH_GANG_CALL, 0)); /* retired nearest-pedestrian action */
    assert(!phone(PH_PHOTO_POLICE, 1) && !phone(PH_PHOTO_GANG, 2)); /* retired phone camera actions */
    gang_current = 7;
    gang_phase = PEO_GANG_PHASE_SUPPORT;
    gang_active = 1;
    ++gang_serial;
    refresh_phone_state(&page, &g_frame);
    assert(v[PH_GANG_ACTIVE] && v[PH_WAVE] == 2 && v[PH_MEMBERS] == 3);
    assert(v[PH_GANG_PHASE] == PEO_GANG_PHASE_SUPPORT);
    assert(v[PH_GANG_CURRENT] == 7 && v[PH_GANG_FACTION] == 0);
    assert(!phone(PH_PHOTO_GANG, 1) && calls == before + 1);
    int32_t first = v[PH_GANG_ORDER_ID];
    assert(first > 0 && !phone(PH_GANG_CANCEL, 0));
    /* A second order can replace the first before the snapshot refreshes. */
    ++gang_serial;
    assert(v[PH_GANG_ORDER_ID] == first);
    assert(!phone(PH_GANG_CANCEL, first) && gang_active && canceled == old_cancel);
    int32_t second = v[PH_GANG_ORDER_ID];
    assert(second != first && second == gang_serial);
    g_frame.player_valid = 0;
    assert(!phone(PH_GANG_CANCEL, second) && !v[PH_GANG_ORDER_ID] && !v[PH_MEMBERS] && !v[PH_GANG_ACTIVE] && v[PH_SUSPENDED]);
    assert(v[PH_GANG_PHASE] == PEO_GANG_PHASE_IDLE);
    gang_phase = PEO_GANG_PHASE_IDLE;
    g_frame.player_valid = 1;
    g_frame.mission_suspended = 1;
    assert(!phone(PH_CALL, 0) && !phone(PH_GUARD, 1) && v[PH_SUSPENDED]);
    assert(!phone(PH_PHOTO_GANG, 1) && !phone(PH_PHOTO_POLICE, 2));
    assert(phone(PH_GANG_CANCEL, second) && !v[PH_GANG_ACTIVE] && !v[PH_GANG_ORDER_ID]);
    assert(!phone(PH_GANG_CANCEL, second) && canceled == old_cancel + 1);
    g_frame.mission_suspended = 0;
    in_call = 1;
    pending_id = ++gang_serial;
    assert(!send_cmd(PEO_CMD_GANG_CALL, 0, 0) && v[PH_GANG_ORDER_ID] == pending_id);
    assert(!phone(PH_GANG_CANCEL, second) && in_call);
    assert(phone(PH_GANG_CANCEL, pending_id) && !in_call && !v[PH_GANG_ORDER_ID]);
    in_call = 1; /* 911 has no gang order to cancel. */
    assert(!phone(PH_GANG_CANCEL, gang_serial) && in_call);
    in_call = 0;
    assert(phone(PH_CANCEL, 0) && canceled == old_cancel + 4);
    in_call = 1;
    pending_id = ++gang_serial;
    assert(send_cmd(PEO_CMD_GANG_CANCEL, 0, 0) && !in_call && !pending_id);
    assert(canceled == old_cancel + 5); /* Only hang up. There is no crew to recall. */
    g_frame.player_wanted_level = 3;
    page.tel.scanner_active = 1;
    refresh_phone_state(&page, &g_frame);
    assert(v[PH_WANTED] == 3 && v[PH_SCANNER_ACTIVE] && !v[PH_SUSPENDED]);
    puts("PASS FruitBasket settings, retired photo rejection, call results, telemetry, duplicate, malformed and suspended requests");
}

int main(void) {
    peo_ctrl_page_va = (uintptr_t)&page;
    peo_config_set_defaults(&page.cfg);
    watching = g_frame.player_valid = 1;
    tick_camera_and_hud(&page, 100, 1);
    assert(overlay_ms == 100);
    tick_camera_and_hud(&page, 116, 0);
    assert(overlay_ms == 116);
    watching = 0;
    tick_camera_and_hud(&page, 133, 0);
    assert(overlay_ms == 133 && pose_ms == 116);
    g_frame.player_valid = 0;
    tick_camera_and_hud(&page, 150, 1);
    assert(overlay_ms == 133 && pose_ms == 150);
    puts("PASS same-frame officer view and HUD, fast path, invalid player");
    test_audio_recovery();
    test_startup_trace();
    test_welcome();
    assert(!send_cmd(PEO_CMD_CALL_VCPD, 2, 1));
    g_frame.player_valid = 1;
    g_frame.mission_suspended = 1;
    assert(!send_cmd(PEO_CMD_CALL_VCPD, 3, 0));
    assert(!send_cmd(PEO_CMD_GANG_CALL, 0, 0));
    assert(!send_cmd(PEO_CMD_SPAWN_TEST_PUR, 0, 0));
    assert(!send_cmd(PEO_CMD_SPAWN_TEST_ARR, 0, 0));
    assert(!calls && send_cmd(PEO_CMD_CANCEL_VCPD, 0, 0));
    assert(canceled == 2);
    gang_active = 1;
    assert(send_cmd(PEO_CMD_GANG_CANCEL, 0, 0) && !gang_active && canceled == 3);
    g_frame.mission_suspended = 0;
    handle_remote_commands(&page, &g_frame);
    assert(!calls && canceled == 3);
    assert(send_cmd(PEO_CMD_CALL_VCPD, 2, 1) && calls == 1);
    handle_remote_commands(&page, &g_frame);
    assert(calls == 1);
    assert(!send_cmd(PEO_CMD_CALL_VCPD, 3, 1) && calls == 2);
    assert(!send_cmd(PEO_CMD_SET_MODULE, PEO_MOD_AI, 5));
    page.cfg.vcpd_crime_index = 117;
    assert(send_cmd(PEO_CMD_SET_MODULE, PEO_MOD_AI, 0));
    assert(!page.cfg.ai_enabled && page.cfg.vcpd_crime_index == 117);
    assert(send_cmd(PEO_CMD_SET_MODULE, PEO_MOD_ARREST, 0) && invalidations);
    assert(!send_cmd(PEO_CMD_SET_MODULE, PEO_MOD_ARREST, 1));
    page.threat_hooks_ready = 1;
    assert(send_cmd(PEO_CMD_SET_MODULE, PEO_MOD_ARREST, 1));
    test_phone();
    assert(send_cmd(PEO_CMD_SHUTDOWN, 0, 0) && page.shutdown_req);
    assert(page.tel.phone.value[PH_SUSPENDED] && !phone(PH_CALL, 0));
    g_initialized = 1;
    g_last_player = (PeoEntityRef){1, 1};
    g_frame.player_valid = 0;
    shutdown_from_script(&page);
    assert(shutdown_reads == 1 && !law_ticks && law_resets == 1);
    assert(!page.script_cleanup_done && !cleanups);
    g_frame.player_valid = 1;
    g_frame.player_ref = g_last_player;
    shutdown_from_script(&page);
    assert(shutdown_reads == 2 && !law_ticks && law_resets == 1);
    shutdown_all_modules(&page);
    assert(cleanups == 7 && page.script_cleanup_done && !page.gfx_cleanup_done);

    /* R-04: 读档期长期 player_valid==0 时，按真实时钟 1500ms 超时落盘；时钟冻结则 200 次调用兜底 */
    g_shut_down = 0;
    g_shutdown_wait_armed = 0;
    g_shutdown_wait_ticks = 0;
    page.script_cleanup_done = 0;
    page.tel.resident_alive = 1;
    g_initialized = 1;
    g_last_player = (PeoEntityRef){1, 1};
    g_frame.player_valid = 0;
    mock_game_time_ms = 10000U;
    shutdown_all_modules(&page);
    assert(!page.script_cleanup_done && page.tel.resident_alive == 1);
    mock_game_time_ms = 11499U;
    for (unsigned i = 0; i < 50; ++i) {
        shutdown_all_modules(&page);
        assert(!page.script_cleanup_done && page.tel.resident_alive == 1);
    }
    mock_game_time_ms = 11500U;
    shutdown_all_modules(&page);
    assert(page.script_cleanup_done == 1 && !page.tel.resident_alive && cleanups == 7);

    /* 时钟完全冻结兜底验证 */
    g_shut_down = 0;
    g_shutdown_wait_armed = 0;
    g_shutdown_wait_ticks = 0;
    page.script_cleanup_done = 0;
    page.tel.resident_alive = 1;
    for (unsigned i = 0; i < 199; ++i) {
        shutdown_all_modules(&page);
        assert(!page.script_cleanup_done && page.tel.resident_alive == 1);
    }
    shutdown_all_modules(&page);
    assert(page.script_cleanup_done == 1 && !page.tel.resident_alive && cleanups == 7);
    puts("PASS remote guards, single-field changes, action acknowledgements and deferred cleanup");
    return 0;
}
