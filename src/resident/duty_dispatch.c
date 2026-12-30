/* Player dispatch reads real LAW cases. Patrol assignments never open a
 * criminal case and never create a ped, emergency vehicle or crime circle. */
#include "duty_dispatch.h"
#include "mod_callouts.h"
#include "duty_crime.h"

/* Public station locations surveyed by Leonida Dispatch (FR.3.41).
 * The order matches peo_duty_station_name, with ID zero reserved for no fix. */
static const PeoVec3 stations[] = {
    {-2770.49f,-6238.07f,3.83f}, {-6233.28f,-6804.36f,3.03f},
    {-4980.97f,-3367.13f,4.10f}, {-3979.07f,-2426.96f,26.52f},
    {-2662.40f,-3541.31f,10.45f}, {-1258.06f,-1411.74f,5.77f},
    {1365.71f,2570.95f,2.76f}, {-789.94f,805.98f,5.73f},
    {-7016.44f,198.65f,9.41f}, {-6223.21f,3121.08f,6.24f},
    {-2829.43f,4280.30f,23.83f}, {144.16f,4118.10f,4.77f},
    {-2528.60f,7932.30f,25.18f}
};
_Static_assert(sizeof(stations)/sizeof(stations[0]) == 13, "Update station labels and phone limits");
enum { INVITE_MS = 20000, SUSPEND_MS = 120000 };
typedef struct { int32_t handle; int station; } DutyPin;
static DutyPin post_pin, route_pin;
static int32_t serial;
static uint32_t discipline_ms;
static int penalized;
static struct {
    int offer, patrol, kind, cycle, waiting, announced, held, declined, auto_focus;
    int seen[PEO_DUTY_MAX], head;
    uint32_t site_serial, actor_serial;
    struct { int token; uint32_t serial; } rows[PEO_DUTY_MAX];
    uint32_t opened, since, delay, arrived, started;
    PeoVec3 goal;
} board;

int duty_next_token(void) { return serial < INT32_MAX ? ++serial : 0; }

static void add_counter(int32_t *n, int amount) {
    *n = *n > INT32_MAX - amount ? INT32_MAX : *n + amount;
}

/* Leonida Dispatch FR.3.41, locker.luau: positive XP pays 1.5 per point
 * rounded half up. A penalty applies to both balances, each floored at 0. */
static void career_adjust(PeoDutyCareer *c, int xp) {
    if (xp > 0) {
        add_counter(&c->xp, xp);
        add_counter(&c->pay, xp + (xp + 1) / 2);
    } else {
        c->xp = c->xp > -xp ? c->xp + xp : 0;
        c->pay = c->pay > -xp ? c->pay + xp : 0;
    }
}

void duty_career_taken(void) { add_counter(&peo_ctrl()->career.taken, 1); }

/* Accounting never turns a missing actor or an abandoned route into an arrest. */
static int32_t history[PEO_DUTY_HISTORY_MAX][DUTY_LOG_STRIDE];
static int history_count;
static int32_t result_seq;

static void save_result(int kind, int result, int xp, int verdict) {
    result_seq = result_seq == INT32_MAX ? 1 : result_seq + 1;
    if (history_count < PEO_DUTY_HISTORY_MAX) ++history_count;
    for (int i = history_count - 1; i > 0; --i)
        peo_memcpy(history[i], history[i-1], sizeof(history[i]));
    history[0][DUTY_LOG_KIND] = kind;
    history[0][DUTY_LOG_OUTCOME] = result;
    history[0][DUTY_LOG_XP] = xp;
    history[0][DUTY_LOG_VERDICT] = verdict;
}

void duty_career_review(int kind, int result, int verdict) {
    static const int points[] = {0,80,40,15,10,20,5,20,0,45};
    static const char *const labels[][2] = {
        {"",""}, {"警局收押","Booked"}, {"警员接管","Handover"}, {"巡逻完成","Patrol complete"},
        {"警告放行","Warning"}, {"罚单放行","Citation"}, {"核查放行","Released"},
        {"协助结案","Assisted"}, {"任务中断","Interrupted"}, {"现场处置完毕","Scene secure"}, {"现场自行结束","Cleared before arrival"}
    };
    PeoDutyCareer *c = &peo_ctrl()->career;
    if (result < 1 || result > 10 || c->taken <= c->resolved) return;
    if (result == 8 || result == 10) { save_result(kind, result, 0, 0); return; }
    int start = c->xp, balance = c->pay;
    add_counter(&c->resolved, 1);
    if (verdict == 3) {
        career_adjust(c, -25);
        c->reputation = c->reputation > 10 ? c->reputation - 10 : 0;
    } else {
        if (result == 1) add_counter(&c->booked, 1);
        int divisor = verdict == 2 ? 2 : 1;
        career_adjust(c, points[result] / divisor);
        if (verdict == 2) c->reputation = c->reputation > 2 ? c->reputation - 2 : 0;
        else if (c->reputation < 100) ++c->reputation;
    }
    int en = !peo_language_chinese();
    save_result(kind, result, c->xp - start, verdict);
    static char line[128];
    const char *label = verdict == 3 ? (en ? "Disposition rejected" : "处置被驳回") : labels[result][en];
    int cash = c->pay - balance;
    peo_snprintf(line, sizeof(line), "%s  %s  %s%d XP  %s$%d",
                 peo_duty_agency_code(peo_ctrl()->tel.phone.value[PH_DUTY_AGENCY]), label, c->xp >= start ? "+" : "",
                 c->xp - start, cash < 0 ? "-" : "+", cash < 0 ? -cash : cash);
    peo_hud_try_notice(line);
}

void duty_career_result(int result) { duty_career_review(0, result, 0); }

void duty_career_suspend(uint32_t now) {
    penalized = 1;
    discipline_ms = now;
}

int duty_suspended(uint32_t now) {
    uint32_t elapsed = now - discipline_ms;
    if (elapsed >= SUSPEND_MS) penalized = 0;
    return penalized ? (int)((SUSPEND_MS - elapsed + 999U) / 1000U) : 0;
}

int duty_direction(PeoVec3 here, PeoVec3 there) {
    float x = there.x - here.x, y = there.y - here.y;
    float ax = x < 0.f ? -x : x, ay = y < 0.f ? -y : y;
    if (ax <= ay * 0.41421356f) return y >= 0.f ? 0 : 4;
    if (ay <= ax * 0.41421356f) return x >= 0.f ? 2 : 6;
    return x >= 0.f ? (y >= 0.f ? 1 : 3) : (y >= 0.f ? 7 : 5);
}

static int closest_post(PeoVec3 pos) {
    float best = 1.e10f;
    int id = 0;
    for (unsigned i = 0; i < sizeof(stations)/sizeof(stations[0]); ++i) {
        float d = peo_dist_sq(pos, stations[i]);
        if (d < best) { id = (int)i + 1; best = d; }
    }
    return id;
}

int duty_station_near(PeoVec3 pos) {
    int id = closest_post(pos);
    return id && peo_dist_sq(pos, stations[id-1]) <= 900.f;
}

int duty_station_nearest_pos(PeoVec3 from, int skip_index, PeoVec3 *out_pos) {
    if (!out_pos) return 0;
    enum { N = (int)(sizeof(stations) / sizeof(stations[0])) };
    int idx[N];
    float dists[N];
    for (int i = 0; i < N; ++i) {
        idx[i] = i;
        dists[i] = peo_dist_sq(from, stations[i]);
    }
    for (int i = 0; i < N - 1; ++i) {
        for (int j = i + 1; j < N; ++j) {
            if (dists[j] < dists[i]) {
                float td = dists[i]; dists[i] = dists[j]; dists[j] = td;
                int ti = idx[i]; idx[i] = idx[j]; idx[j] = ti;
            }
        }
    }
    if (skip_index < 0 || skip_index >= N) skip_index = 0;
    *out_pos = stations[idx[skip_index]];
    return 1;
}

static void clear_pin(DutyPin *pin, const PeoFrameCtx *ctx) {
    if (pin->handle && ctx && !ctx->player_valid) {
        pin->station = -1; /* Retry cleanup as soon as the world is valid. */
        return;
    }
    if (pin->handle && ctx && peo_blip_exists(pin->handle)) peo_blip_remove(pin->handle);
    *pin = (DutyPin){0};
}

static int place_pin(DutyPin *pin, PeoVec3 pos, int station) {
    int32_t h = peo_blip_add_radius(PEO_BLIP_STYLE_RADIUS, pos, station ? 30.f : 22.f);
    if (h <= 0 || !peo_blip_exists(h)) return 0;
    peo_blip_add_modifier(h, PEO_BLIP_MOD_YELLOW);
    *pin = (DutyPin){h, station};
    return 1;
}

int duty_station_pin(const PeoFrameCtx *ctx) {
    if (post_pin.handle) { clear_pin(&post_pin, ctx); return 1; }
    int id = closest_post(ctx->player_pos);
    return id && place_pin(&post_pin, stations[id-1], id);
}

static void career_snapshot(const PeoFrameCtx *ctx, int32_t *v) {
    PeoDutyCareer c = peo_ctrl()->career;
    v[PH_DUTY_HISTORY_COUNT] = history_count;
    v[PH_DUTY_RESULT_SEQ] = result_seq;
    if (history_count) {
        peo_memcpy(v+PH_DUTY_HISTORY, history, history_count * sizeof(history[0]));
        v[PH_DUTY_VERDICT] = history[0][DUTY_LOG_VERDICT];
    }
    v[PH_DUTY_XP] = c.xp;
    v[PH_DUTY_REP] = c.reputation;
    v[PH_DUTY_TAKEN] = c.taken;
    v[PH_DUTY_BOOKED] = c.booked;
    v[PH_DUTY_RESOLVED] = c.resolved;
    v[PH_DUTY_PAY] = c.pay;
    v[PH_DUTY_RANK] = peo_duty_rank(c.xp);
    v[PH_DUTY_SUSPEND] = duty_suspended(ctx->now_ms);
}

void duty_board_location(const PeoFrameCtx *ctx, int32_t *v) {
    career_snapshot(ctx, v);
    if (!ctx->player_valid || ctx->mission_suspended) return;
    if (route_pin.station < 0) clear_pin(&route_pin, ctx);
    if (post_pin.station < 0) clear_pin(&post_pin, ctx);
    int id = closest_post(ctx->player_pos);
    if (!id) return;
    if (post_pin.handle && !peo_blip_exists(post_pin.handle)) post_pin = (DutyPin){0};
    if (post_pin.handle && id != post_pin.station) {
        peo_blip_set_coords(post_pin.handle, stations[id-1]);
        post_pin.station = id;
    }
    v[PH_DUTY_POST] = id;
    v[PH_DUTY_POST_M] = (int)peo_dist(ctx->player_pos, stations[id-1]);
    v[PH_DUTY_POST_DIR] = duty_direction(ctx->player_pos, stations[id-1]);
    v[PH_DUTY_PINNED] = post_pin.handle != 0;
}

void duty_board_reset(const PeoFrameCtx *ctx) {
    mod_callouts_detach();
    if (!ctx) penalized = history_count = result_seq = 0; /* cold startup */
    clear_pin(&post_pin, ctx);
    clear_pin(&route_pin, ctx);
    peo_memset(&board, 0, sizeof(board));
}

void duty_board_start(uint32_t now) {
    board.held = 0;
    board.auto_focus = 0;
    board.since = now;
    board.delay = 25000U; /* 优先等待真实犯罪派发，25 秒仍无真实警情才兜底巡逻点 */
}

void duty_board_idle(uint32_t now) {
    board.auto_focus = 0;
    board.since = now;
    board.delay = 25000U + now % 5001U; /* 结案后优先派发真实犯罪，25-30 秒后才兜底巡逻 */
}

int duty_board_active(void) { return board.patrol != 0; }

int duty_board_offered_actor(void) { return board.kind ? 0 : board.offer; }

int duty_board_take_auto_focus(void) {
    int tok = board.auto_focus;
    board.auto_focus = 0;
    return tok;
}

/* The phone's eight rows are a projection, never the identity of a crime. */
void duty_board_track(int row, int token, uint32_t serial_id) {
    if ((unsigned)row>=PEO_DUTY_MAX) return;
    board.rows[row].token=token;
    board.rows[row].serial=serial_id;
}

static uint32_t row_serial(int row,int token) {
    return board.rows[row].token==token ? board.rows[row].serial : 0;
}

int duty_board_held(void) { return board.held; }

int duty_board_hold(const PeoFrameCtx *ctx, int busy) {
    if (!ctx->player_on_duty || (busy && (board.patrol || board.offer))) return 0;
    board.held = !!busy;
    return 1;
}

static int priority_row(const int32_t *v, int *existing);

int duty_board_request(const PeoFrameCtx *ctx) {
    if (!ctx->player_on_duty || board.offer || board.patrol) return 0;
    const int32_t *v=peo_ctrl()->tel.phone.value;
    int existing;
    if (priority_row(v,&existing)<0 && !mod_callouts_candidate(ctx,v[PH_DUTY_ROLE]==DUTY_ROLE_SWAT)->serial &&
        (v[PH_CALLOUT_MASK] || v[PH_DUTY_ROLE]==DUTY_ROLE_SWAT)) return 0;
    board.held = 0;
    board.since = ctx->now_ms;
    board.delay = 0;
    return 1;
}

int duty_board_declined(int token) { return token && token == board.declined; }

void duty_board_busy(const PeoFrameCtx *ctx) {
    clear_pin(&route_pin, ctx);
    if (board.site_serial) mod_callouts_reply(ctx, board.site_serial, 0);
    board.site_serial = board.actor_serial = 0;
    board.kind = board.patrol = board.offer = board.waiting = 0;
    duty_board_idle(ctx->now_ms);
}

int duty_board_leave(const PeoFrameCtx *ctx, int token) {
    if (!board.patrol || token != board.patrol) return 0;
    duty_career_review(board.kind == 4 ? DUTY_CALLOUT_BASE + mod_callouts_find(board.site_serial)->id : 0, 8, 0);
    duty_board_busy(ctx);
    return 1;
}

int duty_board_respond(const PeoFrameCtx *ctx, int token, int accept) {
    if (!token || token != board.offer || ctx->now_ms - board.opened >= INVITE_MS) return 0;
    if (!accept) {
        board.declined = token;
        if (board.actor_serial) mod_callouts_reply(ctx,board.actor_serial,0);
        duty_board_busy(ctx);
        return 1;
    }
    if (!board.kind) return 2; /* Revalidate the actor and incident before accepting. */
    if (board.kind == 4 && !mod_callouts_reply(ctx, board.site_serial, 1)) return 0;
    board.patrol = board.offer;
    board.offer = 0;
    board.started = ctx->now_ms;
    duty_career_taken();
    place_pin(&route_pin, board.goal, 0);
    return 1;
}

static int priority_row(const int32_t *v, int *existing) {
    int best = -1, score = -100001;
    *existing = -1;
    for (int i = 0; i < v[PH_DUTY_COUNT]; ++i) {
        const int32_t *row = v + PH_DUTY_AT(i, 0);
        int token = row[DUTY_TOKEN];
        if (token == board.offer && row[DUTY_STATE] == DUTY_PENDING) *existing = i;
        if (row[DUTY_STATE] != DUTY_VISIBLE && row[DUTY_STATE] != DUTY_SEARCH && row[DUTY_STATE] != DUTY_INQUIRY) continue;
        if (token == board.offer) *existing = i;
        const PeoCalloutInfo *event=mod_callouts_find(row_serial(i,token));
        if (event->declined || event->site) continue;
        int skip = 0;
        for (int j = 0; j < PEO_DUTY_MAX; ++j) if (board.seen[j] == token) skip = 1;
        if (skip) continue;
        int tier = duty_response_tier(row[DUTY_KIND], row[DUTY_STARS]);
        if (v[PH_DUTY_ROLE] == DUTY_ROLE_SWAT && !tier) continue;
        int s = tier * 1000000 + row[DUTY_STARS] * 100000 - row[DUTY_METERS];
        if (s > score) { best = i; score = s; }
    }
    return best;
}

/* Resolve a real road node once per invitation. No synthetic waypoint in
 * water, on a roof, or at the player's feet when the map is streaming. */
static int patrol_destination(const PeoFrameCtx *ctx) {
    static const int directions[][2] = {{1,0},{0,1},{-1,0},{0,-1},{1,1},{-1,1},{1,-1},{-1,-1}};
    const int *d = directions[(ctx->now_ms / 1000U + board.cycle) % 8];
    PeoVec3 pos = ctx->player_pos, goal = {0};
    pos.x += d[0] * 180.f;
    pos.y += d[1] * 180.f;
    float heading = 0;
    if (!peo_path_closest_veh_node(pos, &goal, &heading)) return 0;
    float d2 = peo_dist_sq(goal, ctx->player_pos);
    if (!(d2 >= 75.f*75.f && d2 <= 400.f*400.f && peo_dist_sq(pos, goal) < 120.f*120.f)) return 0;
    board.goal = goal;
    board.kind = (board.cycle++ % 3) + 1;
    board.offer = duty_next_token();
    return board.offer != 0;
}

static int patrol_done(const PeoFrameCtx *ctx, float distance) {
    if (distance > 22.f || (board.kind == 2 && peo_ped_is_in_any_vehicle(ctx->player_ref)) ||
        (board.kind == 3 && peo_ent_speed(ctx->player_ref) > 0.75f)) {
        board.waiting = 0;
        return 0;
    }
    if (!board.waiting) { board.waiting = 1; board.arrived = ctx->now_ms; }
    uint32_t duration = board.kind == 1 ? 0 : board.kind == 2 ? 8000U : 15000U;
    return ctx->now_ms - board.arrived >= duration;
}

static void dispatch_notice(const int32_t *v, int row_index) {
    if (board.announced || !peo_ctrl()->cfg.crime_notify) return;
    int en = !peo_language_chinese();
    static const char *const tasks[][2] = {{"巡逻到场","Patrol"}, {"下车步巡 8 秒","Foot patrol 8 s"},
                                          {"停车观察 15 秒","Observe 15 s"}};
    const int32_t *row = row_index >= 0 ? v + PH_DUTY_AT(row_index,0) : NULL;
    const char *what = row ? peo_duty_crime(row[DUTY_KIND], en) :
        board.kind == 4 ? peo_duty_crime(DUTY_CALLOUT_BASE + v[PH_CALLOUT_ID], en) : tasks[board.kind-1][en];
    int dir = row ? row[DUTY_BEARING] : v[PH_DUTY_EVENT_DIR];
    int m = row ? row[DUTY_METERS] : v[PH_DUTY_EVENT_M];
    static char message[168];
    peo_snprintf(message, sizeof(message), en ? "%s  Dispatch: %s  %s %d m" :
                 "%s  调度指派：%s  %s %d米",
                 peo_duty_agency_code(v[PH_DUTY_AGENCY]), what, duty_bearing_text[dir][en], m);
    board.announced = peo_hud_try_notice(message);
}

void duty_board_publish(const PeoFrameCtx *ctx, int32_t *v) {
    uint32_t now = ctx->now_ms;
    /* Only a specific, already active site may own the marker. All ordinary
     * driver/foot assignments come from real person rows in priority_row. */
    const PeoCalloutInfo *call = board.site_serial ? mod_callouts_find(board.site_serial) :
        mod_callouts_candidate(ctx,v[PH_DUTY_ROLE]==DUTY_ROLE_SWAT);
    /* Scene clearance and booking a person are independent receipts. Settle
     * the matching scene even during a long escort or a pending handover. */
    if (board.patrol && board.kind == 4 && board.site_serial && call->serial == board.site_serial &&
        call->site && call->accepted && call->resolved) {
        if (call->attended) duty_career_review(DUTY_CALLOUT_BASE + call->id, 9, 1);
        else duty_career_review(DUTY_CALLOUT_BASE + call->id, 10, 0);
        mod_callouts_complete(ctx, board.site_serial);
        duty_board_busy(ctx);
        career_snapshot(ctx, v);
        return;
    }
    if (board.site_serial && (call->serial != board.site_serial || !call->site || call->resolved)) {
        if (board.patrol) duty_career_review(0, 8, 0);
        duty_board_busy(ctx);
        return;
    }
    if (!board.patrol && (v[PH_DUTY_SELECTED] || v[PH_DUTY_FIELD] != DUTY_F_IDLE)) return;
    if (board.patrol) {
        if (board.kind == 4 && peo_dist_sq(board.goal, call->point) > 4.f) {
            board.goal = call->point;
            if (route_pin.handle && peo_blip_exists(route_pin.handle))
                peo_blip_set_coords(route_pin.handle, board.goal);
        }
        float m = peo_dist(ctx->player_pos, board.goal);
        if (!(m >= 0.f && m < 100000.f) || now - board.started >= 300000U) {
            duty_board_leave(ctx, board.patrol);
            return;
        }
        if (board.kind != 4 && patrol_done(ctx, m)) {
            duty_career_result(3);
            career_snapshot(ctx, v);
            duty_board_busy(ctx);
            return;
        }
        /* 若正在执行普通巡逻点且此时出现真实犯罪，立刻取消巡逻并切入真犯罪派发 */
        if (board.kind >= 1 && board.kind <= 3 && !board.held) {
            int existing;
            int best = priority_row(v, &existing);
            int has_row = (best >= 0 && v[PH_DUTY_AT(best, DUTY_STATE)] != DUTY_PENDING);
            int has_site = (call->site && call->stage >= 2 && !call->accepted && !call->resolved && !board.site_serial);
            if (has_row || has_site) {
                clear_pin(&route_pin, ctx);
                board.patrol = board.kind = board.waiting = 0;
            }
        }
    }
    if (!board.patrol) {
        if (board.held) return;
        int existing;
        int best = priority_row(v, &existing);
        /* 免接单直派模式：有现成活跃嫌犯行直接绑定主案；有现场大案直接激活前往，不再要求按键确认 */
        if (best >= 0 && v[PH_DUTY_AT(best, DUTY_STATE)] != DUTY_PENDING) {
            int tok = v[PH_DUTY_AT(best, DUTY_TOKEN)];
            board.kind = 0;
            board.offer = 0;
            board.auto_focus = tok;
            board.actor_serial = row_serial(best, tok);
            board.seen[board.head] = tok;
            board.head = (board.head + 1) % PEO_DUTY_MAX;
            board.announced = 0;
            const PeoCalloutInfo *actor = mod_callouts_find(board.actor_serial);
            if (actor->noticed && !actor->site) {
                v[PH_CALLOUT_ID] = actor->id;
                v[PH_CALLOUT_STAGE] = actor->stage;
            }
            dispatch_notice(v, best);
            return;
        }
        if (call->site && call->stage >= 2 && !call->accepted && !call->resolved &&
            !board.site_serial) {
            int tok = duty_next_token();
            if (tok && mod_callouts_reply(ctx, call->serial, 1)) {
                board.kind = 4;
                board.site_serial = call->serial;
                board.goal = call->point;
                board.patrol = tok;
                board.offer = 0;
                board.started = now;
                board.announced = 0;
                duty_career_taken();
                place_pin(&route_pin, board.goal, 0);
                v[PH_CALLOUT_ID] = call->id;
                v[PH_CALLOUT_STAGE] = call->stage;
                v[PH_DUTY_EVENT] = board.kind;
                v[PH_DUTY_EVENT_ACTIVE] = board.patrol;
                v[PH_DUTY_EVENT_M] = (int)peo_dist(ctx->player_pos, board.goal);
                v[PH_DUTY_EVENT_DIR] = duty_direction(ctx->player_pos, board.goal);
                dispatch_notice(v, -1);
                return;
            }
        }
        if (now - board.since >= board.delay && !call->id && !v[PH_DUTY_COUNT] &&
            v[PH_DUTY_ROLE] != DUTY_ROLE_SWAT && patrol_destination(ctx)) {
            board.patrol = board.offer;
            board.offer = 0;
            board.started = now;
            board.announced = 0;
            duty_career_taken();
            place_pin(&route_pin, board.goal, 0);
            v[PH_DUTY_EVENT] = board.kind;
            v[PH_DUTY_EVENT_ACTIVE] = board.patrol;
            v[PH_DUTY_EVENT_M] = (int)peo_dist(ctx->player_pos, board.goal);
            v[PH_DUTY_EVENT_DIR] = duty_direction(ctx->player_pos, board.goal);
            dispatch_notice(v, -1);
            return;
        }
        return;
    }
    if (board.site_serial && board.site_serial==call->serial) {
        v[PH_CALLOUT_ID]=call->id;
        v[PH_CALLOUT_STAGE]=call->stage;
    }
    v[PH_DUTY_EVENT] = board.kind;
    v[PH_DUTY_EVENT_ACTIVE] = board.patrol;
    v[PH_DUTY_EVENT_M] = (int)peo_dist(ctx->player_pos, board.goal);
    v[PH_DUTY_EVENT_DIR] = duty_direction(ctx->player_pos, board.goal);
}
