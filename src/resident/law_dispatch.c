#include "law_dispatch.h"

LawRetry law_dispatch_retry(const LawDispatch *d, uint32_t now, uint32_t reported_ms, int bound) {
    uint32_t age = now - reported_ms;
    uint32_t deadline = bound || d->acknowledged ? LAW_BIND_WAIT_MS : LAW_REPORT_WAIT_MS;
    if (d->issued || age >= deadline) return LAW_RETRY_WAIT;
    /* 保留最后半秒用于接收案号。不让上一次查询推迟一次性的补交机会。 */
    if (!bound && !d->recovery_blocked && age >= LAW_CASE_RECOVERY_MS &&
        age < LAW_REPORT_WAIT_MS - 500U) return LAW_RETRY_ALLOW_RECOVERY;
    return now - d->last_attempt_ms >= LAW_DISPATCH_RETRY_MS ? LAW_RETRY_DISPATCH : LAW_RETRY_WAIT;
}

int law_dispatch_backup_due(const LawDispatch *d, uint32_t now, uint8_t limit) {
    if (law_dispatch_full(d, limit, 0)) return 0;
    return !d->issued || now - d->last_attempt_ms >= LAW_REINFORCE_GAP_MS;
}

int law_dispatch_support_due(LawDispatch *d, uint32_t now, uint32_t first_ms, uint32_t repeat_ms) {
    if (!d->issued) return 0;
    if (first_ms < LAW_REINFORCE_GAP_MS) first_ms = LAW_REINFORCE_GAP_MS;
    if (repeat_ms < first_ms) repeat_ms = first_ms;
    if (now - d->last_attempt_ms < (d->rounds ? repeat_ms : first_ms) ||
        (d->support_checked && now - d->support_check_ms < first_ms)) return 0;
    d->support_checked = 1;
    d->support_check_ms = now;
    return 1;
}

/* 停车、短时失去驾驶席或重新建追捕槽都不能刷新同一案件的两个上限。 */
int law_dispatch_full(const LawDispatch *d, uint8_t limit, uint32_t pursuit_limit) {
    return (limit != 255U && d->rounds >= limit) ||
           (pursuit_limit && d->pursuit_rounds >= pursuit_limit);
}

/* 只记录游戏接受的请求。未取得案号、被拒绝和警力充足不消耗增援。 */
void law_dispatch_record(LawDispatch *d, uint32_t now, LawDispatchKind kind) {
    d->issued = 1;
    d->support_checked = 0;
    d->last_attempt_ms = now;
    if (kind != LAW_FIRST_DISPATCH) ++d->rounds;
    if (kind == LAW_PURSUIT_BACKUP) ++d->pursuit_rounds;
}
