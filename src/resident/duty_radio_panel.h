/* Script-thread radio console. Only confirmed snapshots and local command
 * replies enter the transcript. No native scanner lines are invented. */
#pragma once
#include "duty_dispatch.h"
#include "duty_crime.h"
#include "mod_duty.h"

enum {
    DUTY_RADIO_BUSY = 1, DUTY_RADIO_AVAILABLE, DUTY_RADIO_REQUEST,
    DUTY_RADIO_STATUS, DUTY_RADIO_COPY
};
enum { RADIO_LOG_SIZE = 12, RADIO_LOG_CELLS = 36 };
typedef struct { char line[2][RADIO_LOG_CELLS * 2 + 1]; } DutyTransmission;
static struct {
    DutyTransmission log[RADIO_LOG_SIZE];
    PeoEntityRef owner;
    int count, head, offer, job, kind, state, support, field, result, scanner;
    int active;
} duty_air;

static int duty_radio_count(void) { return duty_air.count; }

static const char *duty_radio_line(int newest_offset, int en) {
    if ((unsigned)newest_offset >= (unsigned)duty_air.count) return "";
    int slot = (duty_air.head + RADIO_LOG_SIZE - 1 - newest_offset) % RADIO_LOG_SIZE;
    return duty_air.log[slot].line[!!en];
}

/* Limit to one panel row. Never split a UTF-8 glyph. */
static void duty_radio_compose(char *out, const char *prefix, const char *body) {
    const char *parts[] = {prefix, body};
    int left = RADIO_LOG_CELLS;
    for (int i = 0; i < 2; ++i) {
        const unsigned char *p = (const unsigned char *)parts[i];
        while (p && *p) {
            int width = *p < 128 ? 1 : 2;
            if (left < width) { *out = 0; return; }
            left -= width;
            do { *out++ = (char)*p++; } while ((*p & 0xc0) == 0x80);
        }
    }
    *out = 0;
}

static void duty_radio_log(const char *zh, const char *en, int kind) {
    if (!duty_air.active) return;
    DutyTransmission *t = &duty_air.log[duty_air.head];
    for (int lang = 0; lang < 2; ++lang) {
        const char *body = NULL;
        if (kind >= 0) body = peo_duty_crime((unsigned)kind, lang);
        else if (kind == -2) body = lang ? "Patrol" : "巡逻到场";
        else if (kind == -3) body = lang ? "Foot patrol" : "下车步巡";
        else if (kind == -4) body = lang ? "Observe" : "停车观察";
        duty_radio_compose(t->line[lang], lang ? en : zh, body);
    }
    duty_air.head = (duty_air.head + 1) % RADIO_LOG_SIZE;
    if (duty_air.count < RADIO_LOG_SIZE) ++duty_air.count;
}

static void duty_radio_support(int kind, int ok) {
    static const char *const labels[DUTY_BACKUP_COUNT][2] = {
        [DUTY_BACKUP_POLICE] = {"已请求巡警支援", "Patrol requested"},
        [DUTY_BACKUP_SWAT] = {"已请求特警支援", "SWAT requested"},
        [DUTY_BACKUP_CHASE] = {"已请求追捕支援", "Pursuit support requested"},
        [DUTY_BACKUP_LANE] = {"已请求道路警戒", "Road security requested"},
        [DUTY_BACKUP_EMS] = {"已请求救护车", "Ambulance requested"},
        [DUTY_BACKUP_TOW] = {"已请求拖车", "Tow truck requested"},
        [DUTY_BACKUP_CANCEL] = {"Code 4 已撤回增援", "Code 4 - backup recalled"}
    };
    if ((unsigned)kind >= DUTY_BACKUP_COUNT || !labels[kind][0]) return;
    if (ok) duty_radio_log(labels[kind][0], labels[kind][1], -1);
    else duty_radio_log("增援指令未受理", "Backup command unavailable", -1);
}

static int duty_radio_kind(const int32_t *v, int token, const int32_t **row) {
    *row = NULL;
    if (!token) return -1;
    for (int i = 0; i < v[PH_DUTY_COUNT] && i < PEO_DUTY_MAX; ++i) {
        const int32_t *r = v + PH_DUTY_AT(i, 0);
        if (r[DUTY_TOKEN] == token) {
            *row = r;
            return r[DUTY_KIND];
        }
    }
    if (v[PH_DUTY_EVENT] == 4) return DUTY_CALLOUT_BASE + v[PH_CALLOUT_ID];
    return v[PH_DUTY_EVENT] >= 1 && v[PH_DUTY_EVENT] <= 3 ? -1 - v[PH_DUTY_EVENT] : -1;
}

static void duty_radio_result(const int32_t *v, int at) {
    static const char *const labels[][2] = {
        {"", ""}, {"收押 ", "Booked "}, {"移交 ", "Handover "}, {"巡逻完成", "Patrol complete"},
        {"警告 ", "Warning "}, {"罚单 ", "Ticket "}, {"放行 ", "Released "},
        {"协助结案 ", "Assisted "}, {"中断 ", "Interrupted "}, {"现场安全 ", "Secure "}, {"现场自行结束 ", "Cleared before arrival "}
    };
    unsigned outcome = (unsigned)v[PH_DUTY_LOG(at,DUTY_LOG_OUTCOME)];
    if (!outcome || outcome >= sizeof(labels)/sizeof(labels[0])) return;
    int kind = v[PH_DUTY_LOG(at,DUTY_LOG_KIND)];
    if (v[PH_DUTY_LOG(at,DUTY_LOG_VERDICT)] == 3)
        duty_radio_log("处置驳回 ", "Rejected ", kind);
    else duty_radio_log(labels[outcome][0], labels[outcome][1], kind || outcome != 3 ? kind : -1);
}

static void duty_radio_sync(const PeoFrameCtx *ctx, const int32_t *v) {
    if (!ctx || !v || !ctx->player_valid || !ctx->player_on_duty ||
        ctx->mission_suspended || !v[PH_DUTY_ACTIVE]) {
        if (duty_air.active) peo_memset(&duty_air, 0, sizeof(duty_air));
        return;
    }
    if (!duty_air.active || !peo_ref_equal(ctx->player_ref, duty_air.owner)) {
        peo_memset(&duty_air, 0, sizeof(duty_air));
        duty_air.active = 1;
        duty_air.owner = ctx->player_ref;
        duty_air.result = v[PH_DUTY_RESULT_SEQ];
        duty_air.scanner = v[PH_SCANNER];
        duty_radio_log("10-8 上岗", "10-8 On duty", -1);
    }
    if (v[PH_SCANNER] != duty_air.scanner) {
        duty_air.scanner = v[PH_SCANNER];
        if (duty_air.scanner == 1) duty_radio_log("调度电台开启", "Scanner on", -1);
        else if (duty_air.scanner == 2) duty_radio_log("调度电台关闭", "Scanner off", -1);
        else duty_radio_log("调度电台自动", "Scanner auto", -1);
    }
    /* Scene clearance and individual booking may be published together. */
    int latest = v[PH_DUTY_RESULT_SEQ];
    if (latest > 0 && duty_air.result != latest) {
        int n = latest >= duty_air.result ? latest - duty_air.result :
                INT32_MAX - duty_air.result + latest;
        if (n > PEO_DUTY_HISTORY_MAX) n = PEO_DUTY_HISTORY_MAX;
        if (n > v[PH_DUTY_HISTORY_COUNT]) n = v[PH_DUTY_HISTORY_COUNT];
        while (n > 0) duty_radio_result(v, --n);
    }
    duty_air.result = latest;
    int offer = v[PH_DUTY_OFFER];
    int job = v[PH_DUTY_SELECTED] ? v[PH_DUTY_SELECTED] : v[PH_DUTY_EVENT_ACTIVE];
    const int32_t *row;
    if (duty_air.offer != offer) {
        if (duty_air.offer && duty_air.offer != job) {
            if (duty_board_declined(duty_air.offer)) duty_radio_log("已拒绝派单", "Call declined", -1);
            else duty_radio_log("派单已撤销", "Offer withdrawn", -1);
        }
        if (offer) duty_radio_log("派单 ", "Dispatch ", duty_radio_kind(v, offer, &row));
        duty_air.offer = offer;
    }
    int kind = duty_radio_kind(v, job, &row);
    int state = row ? row[DUTY_STATE] : -1;
    int support = row ? row[DUTY_SUPPORT] : DUTY_NONE;
    if (job && job != duty_air.job) duty_radio_log("接案 ", "Assigned ", kind);
    else if (job && kind != duty_air.kind) duty_radio_log("案情更新 ", "Update ", kind);
    else if (job && state != duty_air.state && state == DUTY_SEARCH)
        duty_radio_log("失去目击 ", "Last seen ", kind);
    else if (job && state != duty_air.state && state == DUTY_VISIBLE)
        duty_radio_log("重新目击 ", "In sight ", kind);
    if (support > DUTY_NONE && support <= DUTY_INITIAL &&
        (support != duty_air.support || job != duty_air.job))
        duty_radio_log(duty_support_text[support][0], duty_support_text[support][1], -1);
    if (duty_air.field != v[PH_DUTY_FIELD]) {
        if (v[PH_DUTY_FIELD] == DUTY_F_CUFFED) duty_radio_log("嫌疑人已上铐", "Suspect cuffed", -1);
        if (v[PH_DUTY_FIELD] == DUTY_F_IN_CAR) duty_radio_log("嫌疑人已上车", "Prisoner on board", -1);
        if (v[PH_DUTY_FIELD] == DUTY_F_TRANSFER) duty_radio_log("等待移交回执", "Awaiting handover receipt", -1);
    }
    duty_air.job = job;
    duty_air.kind = kind;
    duty_air.state = state;
    duty_air.support = support;
    duty_air.field = v[PH_DUTY_FIELD];
}

static int duty_radio_command(PeoFrameCtx *ctx, const int32_t *v, int action) {
    if (!ctx || !v || !ctx->player_valid || !ctx->player_on_duty || !v[PH_DUTY_ACTIVE] ||
        ctx->mission_suspended || ctx->player_wanted_level || !duty_air.active ||
        !peo_ref_equal(ctx->player_ref, duty_air.owner)) return 0;
    int busy = v[PH_DUTY_SELECTED] || v[PH_DUTY_EVENT_ACTIVE] || v[PH_DUTY_FIELD];
    if (action == DUTY_RADIO_STATUS) {
        if (busy) duty_radio_log("处置中 ", "Assigned ", duty_air.kind);
        else if (v[PH_DUTY_OFFER]) duty_radio_log("等待接警确认", "Awaiting reply", -1);
        else if (duty_board_held()) duty_radio_log("10-6 暂停接警", "10-6 Busy", -1);
        else duty_radio_log("10-8 可接警", "10-8 Available", -1);
    } else if (action == DUTY_RADIO_COPY) {
        duty_radio_log("10-4 收到", "10-4 Copy", -1);
    } else if (action == DUTY_RADIO_AVAILABLE) {
        if (busy || !duty_board_hold(ctx, 0)) return 0;
        duty_radio_log("10-8 恢复接警", "10-8 Available", -1);
    } else if (busy || v[PH_DUTY_OFFER]) {
        return 0;
    } else if (action == DUTY_RADIO_BUSY) {
        if (!duty_board_hold(ctx, 1)) return 0;
        duty_radio_log("10-6 暂停接警", "10-6 Busy", -1);
    } else if (action == DUTY_RADIO_REQUEST) {
        /* The board alone decides what existing work is dispatchable. */
        if (!duty_board_request(ctx)) {
            duty_radio_log("当前无可用警情", "No calls available", -1);
            return 0;
        }
        duty_radio_log("已请求派单", "Dispatch requested", -1);
    } else return 0;
    return 1;
}
