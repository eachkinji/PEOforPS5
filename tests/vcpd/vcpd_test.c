/* Run the production VCPD state machine with local game/dispatch doubles only. */
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "game_api.h"
#include "law_events.h"

static PeoControlPage page;
static PeoFrameCtx ctx;
static PeoPedSnap player, npc, anchor;
static int direct_calls, reports, player_clears, npc_clears, engine_stars, delayed;
static int model_present, start_result, starts, polls, poll_result, cancels;
static int scanner, dispatches, registered, deleted, components_ok;
static int reject_report, scanner_starts;
static int manual_report, queue_dispatch;
static uint32_t manual_ms, manual_incident;
static int submitted_only, anchor_fault, fault_after_raise, anchor_missing, anchor_raises;
static char hud[192];
static uint32_t crime;
static PeoVec3 call_pos, spawn_pos;
static PeoEntityRef dispatched_ref;

#define peo_ctrl() (&page)
#define peo_memset memset
#define peo_snprintf snprintf
void peo_logf(const char *fmt, ...) {}
void peo_set_status(const char *fmt, ...) {}
#define peo_hud_show_text(text) snprintf(hud, sizeof(hud), "%s", (text))
static int chinese = 1;
int peo_language_chinese(void) { return chinese; }
#include "dispatch_radio.c"
#include "mod_callvcpd.c"

float peo_sqrtf(float x) { return sqrtf(x); }
void peo_scanner_audio_apply(int active) {
    if (active && !scanner) ++scanner_starts;
    scanner = active;
}
void *peo_resolve_entity_ref(const PeoEntityRef *ref) {
    if (peo_ref_equal(*ref, player.ref)) return &player;
    if (peo_ref_equal(*ref, npc.ref)) return &npc;
    if (!deleted && peo_ref_equal(*ref, anchor.ref)) return &anchor;
    return NULL;
}
int peo_ent_exists(PeoEntityRef ref) { return peo_ref_valid(ref) && peo_resolve_entity_ref(&ref) != NULL; }
int peo_ent_is_dead(PeoEntityRef ref) { return ((PeoPedSnap *)peo_resolve_entity_ref(&ref))->is_dead; }
int peo_ped_is_fatally_injured(PeoEntityRef ref) { return 0; }
PeoVec3 peo_ent_coords(PeoEntityRef ref) { return ((PeoPedSnap *)peo_resolve_entity_ref(&ref))->pos; }
uint32_t peo_entity_slot(void *p) { return ((PeoPedSnap *)p)->slot; }
void *peo_get_c4a(uint32_t slot) {
    if (slot == player.slot) return &player;
    if (slot == npc.slot) return &npc;
    if (slot == anchor.slot && !deleted && !anchor_missing) return &anchor;
    return NULL;
}
void *peo_incident_resolve(uint32_t id) {
    if (!peo_law_has_incident(id)) return NULL;
    if (id == player.incident_id) return &player;
    if (id == npc.incident_id) return &npc;
    return NULL;
}
int32_t peo_c4a_get_wanted_score(void *c) { return ((PeoPedSnap *)c)->wanted_score; }
int32_t peo_c4a_get_wanted_level(void *c) { return ((PeoPedSnap *)c)->wanted_level; }
uint32_t peo_c4a_get_incident_id(void *c) { return ((PeoPedSnap *)c)->incident_id; }
uint32_t peo_c4a_get_jurisdiction(void *c) { assert(c == &anchor); return 8; }
int peo_ped_is_armed(PeoEntityRef ref, int flags) { return 0; }

static void set_case(PeoPedSnap *ped, int stars, uint32_t id) {
    ped->incident_id = id;
    ped->wanted_score = 100 * stars;
    ped->wanted_level = (uint8_t)stars;
}
int peo_player_get_wanted(PeoEntityRef ref) { return engine_stars; }
void peo_player_set_wanted(PeoEntityRef ref, int stars) {
    assert(peo_ref_equal(ref, player.ref));
    ++direct_calls;
    engine_stars = stars;
    if (!delayed) set_case(&player, stars, 110);
}
void peo_player_clear_wanted(PeoEntityRef ref) {
    assert(peo_ref_equal(ref, player.ref) && player.incident_id == 110);
    ++player_clears;
    engine_stars = 0;
    set_case(&player, 0, PEO_INCIDENT_NONE);
}
PeoLawResult peo_law_submit(const PeoFrameCtx *frame, PeoEntityRef ref, PeoVec3 pos,
                            uint32_t hash, int stars, int nonlethal) {
    assert(peo_ref_equal(ref, npc.ref) && !frame->mission_suspended);
    if (reject_report || npc.wanted_level || peo_law_has_incident(npc.incident_id)) return PEO_LAW_REJECTED;
    /* VCPD calls the manual LAW path, which signals acceptance before raising stars. */
    dispatch_radio_report(frame, 1);
    ++reports;
    if (!delayed) set_case(&npc, stars, 220);
    manual_report = 1;
    manual_ms = frame->now_ms;
    manual_incident = delayed ? PEO_INCIDENT_NONE : 220;
    if (submitted_only == 2) return PEO_LAW_NATIVE_HANDOFF;
    if (submitted_only) return PEO_LAW_SUBMITTED;
    return queue_dispatch ? PEO_LAW_DISPATCH_QUEUED : PEO_LAW_DISPATCH_REQUESTED;
}
PeoLawResult peo_law_submit_manual(const PeoFrameCtx *frame, PeoEntityRef ref, PeoVec3 pos,
                                   uint32_t hash, int stars, int nonlethal) {
    return peo_law_submit(frame, ref, pos, hash, stars, nonlethal);
}
int peo_law_manual_receipt(PeoEntityRef ref, uint32_t slot, uint32_t reported_ms, uint32_t *incident) {
    if (!manual_report || !peo_ref_equal(ref, npc.ref) || slot != npc.slot || reported_ms != manual_ms)
        return 0;
    *incident = manual_incident;
    return 1;
}
void peo_law_clear(const PeoFrameCtx *frame, PeoEntityRef ref) {
    assert(peo_ref_equal(ref, npc.ref) && npc.incident_id == 220);
    ++npc_clears;
    manual_report = 0;
    set_case(&npc, 0, PEO_INCIDENT_NONE);
}
void peo_law_note_player_offense(uint32_t now_ms) { (void)now_ms; }
void peo_law_release_player_shield(const PeoFrameCtx *frame) { (void)frame; }

uint64_t peo_pick_loaded_civilian_model(const PeoFrameCtx *frame) { return model_present ? 777 : 0; }
int peo_async_ped_start(PeoAsyncPedSpawn *r, const PeoFrameCtx *frame,
                        uint64_t model, PeoVec3 pos, float heading, uint8_t tag, uint8_t extra) {
    assert(!frame->mission_suspended && frame->player_valid && !r->active);
    ++starts;
    if (start_result == 1) {
        *r = (PeoAsyncPedSpawn){.owner=frame->player_ref, .active=1, .pos=pos, .extra_u8=extra};
    }
    return start_result;
}
void peo_async_ped_cancel(PeoAsyncPedSpawn *r) {
    if (r->active) ++cancels;
    r->active = 0;
}
int peo_async_ped_poll(PeoAsyncPedSpawn *r, const PeoFrameCtx *frame, PeoEntityRef *out, void **ptr) {
    assert(r->active && !frame->mission_suspended);
    ++polls;
    if (poll_result) r->active = 0;
    if (poll_result == 1) {
        *out = anchor.ref;
        *ptr = &anchor;
    }
    return poll_result;
}
void peo_register_virtual_anchor_slot(uint32_t slot) {
    assert(slot == anchor.slot && !registered);
    registered = 1;
}
void peo_unregister_virtual_anchor_slot(uint32_t slot) { assert(registered); registered = 0; }
void peo_ent_delete(PeoEntityRef ref) { assert(peo_ref_equal(ref, anchor.ref) && !deleted); ++deleted; }
void peo_clear_wanted(void *ptr, PeoEntityRef ref) { assert(ptr == &anchor); }
static void interrupt_anchor(void) {
    if (anchor_fault == 1) anchor_missing = 1;
    if (anchor_fault == 2) ++anchor.ref.hi;
    if (anchor_fault == 3) ++anchor.slot;
}
void peo_raise_wanted(void *ptr, int stars) {
    assert(ptr == &anchor);
    ++anchor_raises;
    set_case(&anchor, stars, 330);
    if (fault_after_raise) interrupt_anchor();
}
int peo_ensure_npc_law_components(void *p) { assert(p == &anchor); return components_ok; }
void peo_c4a_set_can_arrest(void *p, int enabled) { assert(p == &anchor && !enabled); }
void peo_submit_report_crime(PeoEntityRef ref, PeoVec3 pos, uint32_t hash) {
    assert(peo_ref_equal(ref, anchor.ref) && scanner);
    crime = hash;
    if (!fault_after_raise) interrupt_anchor();
}
void peo_create_dispatch_response(PeoEntityRef ref, PeoVec3 pos, uint32_t jurisdiction) {
    dispatched_ref = ref;
    call_pos = pos;
    ++dispatches;
}
void peo_ent_set_coords(PeoEntityRef ref, PeoVec3 pos) { assert(peo_ref_equal(ref, anchor.ref)); spawn_pos = pos; }
#define ANCHOR_ONLY(name) void name(PeoEntityRef ref, int arg) { assert(peo_ref_equal(ref, anchor.ref)); }
ANCHOR_ONLY(peo_ent_set_mission)
ANCHOR_ONLY(peo_ent_set_visible)
ANCHOR_ONLY(peo_ent_set_alpha)
ANCHOR_ONLY(peo_ent_set_invincible)
ANCHOR_ONLY(peo_ent_set_collision)
ANCHOR_ONLY(peo_ent_freeze)
ANCHOR_ONLY(peo_ped_set_block_events)
ANCHOR_ONLY(peo_ped_set_can_law_arrest)

static void reset(void) {
    memset(&page, 0, sizeof(page));
    page.magic = PEO_CTRL_MAGIC;
    peo_config_set_defaults(&page.cfg);
    page.cfg.vcpd_scanner_audio = 1;
    page.cfg.vcpd_fake_call_enabled = 1;
    player = (PeoPedSnap){.ref={1,1}, .slot=1, .incident_id=PEO_INCIDENT_NONE};
    npc = (PeoPedSnap){.ref={2,1}, .slot=2, .incident_id=PEO_INCIDENT_NONE};
    anchor = (PeoPedSnap){.ref={3,1}, .slot=3, .incident_id=PEO_INCIDENT_NONE};
    memset(&ctx, 0, sizeof(ctx));
    ctx.player_valid = 1;
    ctx.player_ref = player.ref;
    ctx.player_ptr = &player;
    ctx.player_pos = (PeoVec3){10,20,35};
    direct_calls = reports = player_clears = npc_clears = engine_stars = delayed = 0;
    starts = polls = poll_result = cancels = 0;
    scanner = dispatches = registered = deleted = 0;
    reject_report = scanner_starts = 0;
    manual_report = queue_dispatch = 0;
    manual_ms = 0;
    manual_incident = PEO_INCIDENT_NONE;
    submitted_only = anchor_fault = fault_after_raise = anchor_missing = anchor_raises = 0;
    hud[0] = 0;
    model_present = start_result = components_ok = 1;
    mod_callvcpd_init();
    mod_callvcpd_set_scanner_override(0);
}

static void test_guards(void) {
    reset();
    ctx.mission_suspended = 1;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 0));
    assert(!mod_callvcpd_dispatch(&ctx, 2, 1));
    assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    ctx.mission_suspended = 0;
    ctx.player_valid = 0;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 0));
    assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    ctx.player_valid = 1;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 7));
    page.cfg.vcpd_enabled = 0;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 0));
    assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    assert(!direct_calls && !reports && !starts && !dispatches);
}

static void test_unrelated(void) {
    reset();
    set_case(&player, 3, 123);
    set_case(&npc, 2, 234);
    assert(!mod_callvcpd_dispatch(&ctx, 1, 0));
    assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    mod_callvcpd_cancel_all(&ctx);
    assert(!player_clears && !npc_clears && !direct_calls && !reports);
    assert(player.wanted_level == 3 && npc.wanted_level == 2);

    reset();
    engine_stars = 2;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 0));
    engine_stars = 0;
    ctx.player_wanted_level = 1;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 0));
    ctx.player_wanted_level = 0;
    player.wanted_level = 1;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 0));
    player.wanted_level = 0;
    npc.wanted_score = 50;
    assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    player.wanted_score = 100;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 0));
    assert(!direct_calls);

    reset();
    delayed = 1;
    assert(mod_callvcpd_dispatch(&ctx, 3, 0));
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    set_case(&player, 3, 110);
    set_case(&npc, 1, 220);
    mod_callvcpd_tick(&ctx);
    mod_callvcpd_cancel_all(&ctx);
    assert(!player_clears && !npc_clears);
}

static void test_case_ownership(void) {
    reset();
    assert(mod_callvcpd_dispatch(&ctx, 2, 0));
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    mod_callvcpd_tick(&ctx);
    mod_callvcpd_cancel_all(&ctx);
    mod_callvcpd_cancel_all(&ctx);
    assert(player_clears == 1 && npc_clears == 1 && !engine_stars);
    assert(!player.wanted_level && !npc.wanted_level);

    for (int change = 0; change < 5; ++change) {
        reset();
        assert(mod_callvcpd_dispatch(&ctx, 2, 0));
        assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
        switch (change) {
            case 0: player.incident_id++; npc.incident_id++; break;
            case 1: player.wanted_score++; npc.wanted_score++; break;
            case 2: player.wanted_level++; npc.wanted_level++; break;
            case 3: player.ref.hi++; npc.ref.hi++; break;
            case 4: engine_stars++; npc.slot = 5; break;
        }
        if (change == 1) {
            mod_callvcpd_tick(&ctx);
            /* Seeing an intervening change permanently revokes ownership. */
            player.wanted_score--;
            npc.wanted_score--;
        }
        mod_callvcpd_cancel_all(&ctx);
        assert(!player_clears && !npc_clears);
    }
    /* R-06: 案件自然消退后不应永久置位 g_unconfirmed 污染后续正常撤回提示 */
    reset();
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    set_case(&npc, 0, PEO_INCIDENT_NONE);
    mod_callvcpd_tick(&ctx);
    assert(!g_unconfirmed);
    assert(mod_callvcpd_dispatch(&ctx, 2, 0));
    mod_callvcpd_cancel_all(&ctx);
    assert(player_clears == 1 && !strcmp(hud, "VCPD 已撤回可确认的报警"));
}

static void test_manual_receipts(void) {
    for (int cancel_immediately = 0; cancel_immediately <= 1; ++cancel_immediately) {
        reset();
        delayed = queue_dispatch = 1;
        ctx.now_ms = cancel_immediately ? UINT32_MAX - 10U : 0U;
        assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
        assert(strstr(hud, "举报已受理") && !strstr(hud, "等待"));
        mod_callvcpd_tick(&ctx);
        ctx.now_ms += 100;
        set_case(&npc, 2, 220);
        mod_callvcpd_tick(&ctx); /* A matching component alone cannot authorize cancellation. */
        assert(!npc_clears && !g_unconfirmed);
        manual_incident = 220;
        if (!cancel_immediately) mod_callvcpd_tick(&ctx);
        mod_callvcpd_cancel_all(&ctx);
        mod_callvcpd_cancel_all(&ctx);
        assert(npc_clears == 1 && !npc.wanted_level);
    }
    for (int change = 0; change < 7; ++change) {
        reset();
        delayed = 1;
        assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
        set_case(&npc, 2, 220);
        mod_callvcpd_tick(&ctx);
        manual_incident = 220;
        switch (change) {
            case 0: manual_report = 0; break; /* expired or external */
            case 1: ++manual_ms; break; /* same person, different report */
            case 2: ++manual_incident; break;
            case 3: ++npc.wanted_score; break;
            case 4: ++npc.wanted_level; break;
            case 5: ++npc.incident_id; ++manual_incident; break;
            case 6: mod_callvcpd_tick(&ctx); ++manual_ms; break; /* receipt replaced after binding */
        }
        mod_callvcpd_cancel_all(&ctx);
        assert(!npc_clears && npc.wanted_level && strstr(hud, "保留"));
    }
    reset();
    delayed = 1;
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    mod_callvcpd_cancel_all(&ctx);
    set_case(&npc, 2, 220);
    manual_incident = 220;
    mod_callvcpd_tick(&ctx);
    mod_callvcpd_cancel_all(&ctx);
    assert(!npc_clears);
    puts("PASS late manual receipt, cancellation ownership, expiry, replacement and early withdrawal");
}

static void test_spawn_lifecycle(void) {
    reset();
    start_result = 0;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 1));
    start_result = -1;
    assert(!mod_callvcpd_dispatch(&ctx, 2, 1));
    mod_callvcpd_tick(&ctx);
    assert(!polls && !dispatches && !mod_callvcpd_active_anchor_count());
    start_result = 1;
    assert(mod_callvcpd_dispatch(&ctx, 2, 1));
    ctx.now_ms += 1500;
    assert(!mod_callvcpd_dispatch(&ctx, 3, 1) && starts == 3);
    mod_callvcpd_cancel_all(&ctx);
    poll_result = 1;
    mod_callvcpd_tick(&ctx);
    assert(cancels == 1 && !polls && !dispatches && !deleted);

    for (int disabled = 0; disabled <= 1; ++disabled) {
        reset();
        assert(mod_callvcpd_dispatch(&ctx, 1, 1));
        poll_result = 1;
        ctx.mission_suspended = !disabled;
        page.cfg.vcpd_enabled = !disabled;
        mod_callvcpd_tick(&ctx);
        ctx.mission_suspended = 0;
        page.cfg.vcpd_enabled = 1;
        mod_callvcpd_tick(&ctx);
        assert(cancels == 1 && !polls && !dispatches && !scanner);
    }

    reset();
    assert(mod_callvcpd_dispatch(&ctx, 1, 1));
    poll_result = -1;
    mod_callvcpd_tick(&ctx);
    mod_callvcpd_tick(&ctx);
    /* An unconfirmed spawn may only use coordinate dispatch, never adopt an NPC. */
    assert(polls == 1 && dispatches == 1 && !registered && !deleted);
    assert(peo_ref_equal(dispatched_ref, ctx.player_ref) && !direct_calls && !reports);

    reset();
    assert(mod_callvcpd_dispatch(&ctx, 1, 1));
    poll_result = 1;
    components_ok = 0;
    mod_callvcpd_tick(&ctx);
    assert(deleted == 1 && !registered && !dispatches);
}

static void test_anchor(void) {
    reset();
    PeoVec3 center = {0};
    mod_callvcpd_set_crime_index(4);
    assert(mod_callvcpd_dispatch(&ctx, 3, 1));
    assert(!peo_ref_valid(mod_callvcpd_anchor_at(0, &center)));
    mod_callvcpd_set_crime_index(6);
    ctx.player_pos.z = 38;
    poll_result = 1;
    mod_callvcpd_tick(&ctx);
    assert(dispatches == 1 && peo_ref_equal(dispatched_ref, anchor.ref));
    assert(anchor.wanted_level == 3 && crime == peo_crime_hash_by_idx(4));
    assert(call_pos.z == 35 && spawn_pos.z == 35 + page.cfg.vcpd_anchor_z_offset);
    assert(registered && mod_callvcpd_active_anchor_count() == 1);
    assert(peo_ref_equal(mod_callvcpd_anchor_at(0, &center), anchor.ref));
    assert(peo_dist_sq(center, call_pos) == 0.f);
    assert(!peo_ref_valid(mod_callvcpd_anchor_at(PEO_MAX_ANCHORS, &center)));
    set_case(&player, 2, 777);
    mod_callvcpd_cancel_all(&ctx);
    mod_callvcpd_cancel_all(&ctx);
    assert(!registered && deleted == 1 && !player_clears && player.wanted_level == 2);
    assert(!peo_ref_valid(mod_callvcpd_anchor_at(0, &center)));

    reset();
    assert(mod_callvcpd_dispatch(&ctx, 1, 1));
    poll_result = 1;
    mod_callvcpd_tick(&ctx);
    assert(registered && dispatches == 1);
    anchor.slot++;
    mod_callvcpd_tick(&ctx);
    assert(!registered && !deleted && !mod_callvcpd_active_anchor_count());

    reset();
    model_present = 0;
    assert(mod_callvcpd_dispatch(&ctx, 1, 1));
    assert(!starts && dispatches == 1 && !mod_callvcpd_active_anchor_count());
    set_case(&player, 1, 778);
    mod_callvcpd_cancel_all(&ctx);
    assert(!player_clears && player.wanted_level == 1);
}

static void radio_after(uint32_t elapsed, int expected) {
    ctx.now_ms += elapsed;
    mod_callvcpd_tick(&ctx);
    assert(scanner == expected);
}

static void test_interrupted_reports(void) {
    reset();
    submitted_only = 2;
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    assert(reports == 1 && strstr(hud, "原生调度") && !g_unconfirmed);
    mod_callvcpd_cancel_all(&ctx);
    assert(npc_clears == 1);

    reset();
    submitted_only = 1;
    assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    assert(reports == 1 && strstr(hud, "未请求派警") && g_unconfirmed);
    radio_after(5999, 1);
    radio_after(1, 0);
    mod_callvcpd_cancel_all(&ctx);
    assert(!npc_clears && npc.incident_id == 220);

    reset();
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    assert(strstr(hud, "已请求派警"));
    mod_callvcpd_cancel_all(&ctx);
    assert(npc_clears == 1);

    for (int stage = 0; stage <= 1; ++stage) {
        for (int why = 1; why <= 3; ++why) {
            reset();
            anchor_fault = why;
            fault_after_raise = stage;
            assert(mod_callvcpd_dispatch(&ctx, 2, 1));
            assert(!hud[0]); /* 请求处理中只更新手机状态，等派警结果再提示。 */
            poll_result = 1;
            radio_after(50, 1);
            assert(anchor_raises == stage && !dispatches && !registered && g_unconfirmed);
            assert(deleted == (why == 1) && strstr(hud, "未请求派警"));
            radio_after(6000, 0);
            mod_callvcpd_cancel_all(&ctx);
            assert(deleted == (why == 1));
        }
    }
}

static void test_radio_report(void) {
    /* A report is accepted before the next frame has any active incidents.
     * Both a zero start time and a clock wrap in the middle are valid. */
    for (int wrap = 0; wrap <= 1; ++wrap) {
        reset();
        delayed = 1;
        ctx.now_ms = wrap ? UINT32_MAX - 1023U : 0U;
        assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
        assert(scanner && !ctx.active_incidents);
        radio_after(0, 1);
        radio_after(16, 1);
        radio_after(5983, 1);
        reject_report = 1; /* a refused retry cannot extend the original hold */
        assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
        radio_after(1, 0);
        assert(reports == 1 && !dispatches && scanner_starts == 1);
    }

    reset();
    reject_report = 1;
    assert(!mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    radio_after(0, 0);
    assert(!reports && !scanner_starts);

    reset();
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    ctx.active_incidents = 1;
    radio_after(6000, 1);
    ctx.active_incidents = 0;
    radio_after(1, 0);
    assert(scanner_starts == 1 && reports == 1);

    reset();
    assert(mod_callvcpd_dispatch(&ctx, 2, 0));
    radio_after(0, 0); /* direct player wanted mode has no non-player radio hold */
}

static void test_radio_dispatch_paths(void) {
    reset();
    model_present = 0;
    assert(mod_callvcpd_dispatch(&ctx, 2, 1));
    radio_after(0, 1);
    radio_after(5999, 1);
    radio_after(1, 0);
    assert(dispatches == 1 && !starts && scanner_starts == 1);

    for (int anchored = 0; anchored <= 1; ++anchored) {
        reset();
        assert(mod_callvcpd_dispatch(&ctx, 2, 1));
        radio_after(1400, 0); /* a pending model request cannot start the timer */
        poll_result = anchored ? 1 : -1;
        radio_after(200, 1);
        assert(registered == anchored);
        if (anchored) anchor.is_dead = 1;
        radio_after(1, 1);
        assert(!registered && !ctx.active_incidents);
        radio_after(5998, 1);
        radio_after(1, 0);
        assert(dispatches == 1 && scanner_starts == 1);
    }

    reset();
    assert(mod_callvcpd_dispatch(&ctx, 2, 1));
    poll_result = 1;
    radio_after(50, 1);
    radio_after(6000, 1); /* a live anchor still keeps the radio on */
    mod_callvcpd_cancel_all(&ctx);
    assert(!scanner && !registered);

    reset();
    assert(mod_callvcpd_dispatch(&ctx, 2, 1));
    mod_callvcpd_cancel_all(&ctx);
    poll_result = -1;
    radio_after(50, 0);
    assert(!dispatches && !scanner_starts);
}

static void test_radio_interruptions(void) {
    for (int reason = 0; reason < 7; ++reason) {
        reset();
        assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
        radio_after(100, 1);
        switch (reason) {
            case 0: mod_callvcpd_cancel_all(&ctx); break;
            case 1: ctx.mission_suspended = 1; break;
            case 2: ctx.player_valid = 0; break;
            case 3: page.cfg.vcpd_enabled = 0; break;
            case 4: page.cfg.vcpd_scanner_audio = 0; break;
            case 5: mod_callvcpd_init(); break;
            case 6: mod_callvcpd_shutdown(&ctx); break;
        }
        radio_after(16, 0);
        ctx.mission_suspended = 0;
        ctx.player_valid = 1;
        page.cfg.vcpd_enabled = page.cfg.vcpd_scanner_audio = 1;
        radio_after(16, 0);
        assert(reports == 1 && scanner_starts == 1);
    }
}

static void test_radio_modes(void) {
    reset();
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    mod_callvcpd_set_scanner_override(2);
    ctx.active_incidents = 1;
    radio_after(50, 0);
    ctx.active_incidents = 0;
    mod_callvcpd_set_scanner_override(0);
    radio_after(50, 0);

    reset();
    page.cfg.vcpd_scanner_audio = 0;
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    radio_after(50, 0);
    page.cfg.vcpd_scanner_audio = 1;
    radio_after(50, 0);
    assert(!scanner_starts);

    reset();
    page.cfg.vcpd_scanner_audio = 0;
    mod_callvcpd_set_scanner_override(1);
    radio_after(0, 1);
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 2, 0));
    mod_callvcpd_cancel_all(&ctx);
    radio_after(1, 1);
    radio_after(6100, 1);
    mod_callvcpd_set_scanner_override(0);
    radio_after(1, 0);
    assert(scanner_starts == 1);
}

static void test_radio_overlap(void) {
    reset();
    dispatch_radio_report(&ctx, 0);
    assert(scanner);
    radio_after(1500, 1);
    assert(mod_callvcpd_report_npc(&ctx, npc.ref, 1, 0));
    mod_callvcpd_cancel_all(&ctx);
    assert(npc_clears == 1 && scanner);
    radio_after(4499, 1);
    radio_after(1, 0);
    assert(scanner_starts == 1);

    reset();
    page.cfg.vcpd_enabled = 0;
    dispatch_radio_report(&ctx, 0);
    assert(!scanner && !scanner_starts);
    page.cfg.vcpd_enabled = 1;
    radio_after(1, 0);
}

static void test_radio_preferences(void) {
    reset();
    page.cfg.vcpd_scanner_mode = 1;
    mod_callvcpd_init();
    assert(page.tel.scanner_override == 1 && mod_callvcpd_get_scanner_override() == 1);
    mod_callvcpd_set_scanner_override(2);
    assert(page.tel.scanner_override == 2 && page.cfg.vcpd_scanner_mode == 2);
    mod_callvcpd_init();
    assert(page.tel.scanner_override == 2 && mod_callvcpd_get_scanner_override() == 2);
    mod_callvcpd_set_scanner_override(0);
    assert(!page.cfg.vcpd_scanner_mode && !page.tel.scanner_override);
    chinese = 0;
    assert(mod_callvcpd_dispatch(&ctx, 2, 0));
    assert(strstr(hud, "wanted level"));
    mod_callvcpd_cancel_all(&ctx);
    assert(strstr(hud, "withdrew"));
    for (unsigned i = 0; i < PEO_CRIME_CATALOG_COUNT; ++i) {
        assert(vcpd_crime_name(i, 1)[0] && !strcmp(vcpd_crime_name(i, 0), peo_crime_entry(i)->cn_name));
    }
    chinese = 1;
}

int main(void) {
    test_interrupted_reports();
    test_guards();
    test_unrelated();
    test_case_ownership();
    test_manual_receipts();
    test_spawn_lifecycle();
    test_anchor();
    test_radio_report();
    test_radio_dispatch_paths();
    test_radio_interruptions();
    test_radio_modes();
    test_radio_overlap();
    test_radio_preferences();
    puts("VCPD guards, case ownership, spawn lifecycle and anchor cleanup passed");
    puts("PASS native scanner hold, dispatch fallback, clock wrap, rejection, cancellation and overrides");
    return 0;
}
