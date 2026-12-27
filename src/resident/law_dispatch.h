/* 每案的派警计时与预算。这里不访问角色、案号、配置页或游戏接口。 */
#pragma once
#include <stdint.h>

#define LAW_REPORT_WAIT_MS 4000U
/* 只在原人已得到星级、LAW 编号或角色案号时等待另一侧，绝不重复补报。 */
#define LAW_BIND_WAIT_MS 12000U
#define LAW_CASE_RECOVERY_MS 1200U
#define LAW_DISPATCH_RETRY_MS 200U
#define LAW_REINFORCE_GAP_MS 5000U

typedef struct LawDispatch {
    uint32_t last_attempt_ms;
    uint32_t rounds;
    uint32_t pursuit_rounds;
    uint32_t support_check_ms;
    uint8_t issued;
    uint8_t recovery_blocked;
    uint8_t acknowledged;
    uint8_t support_checked;
} LawDispatch;

typedef enum LawDispatchKind {
    LAW_FIRST_DISPATCH,
    LAW_BACKUP,
    LAW_PURSUIT_BACKUP
} LawDispatchKind;

typedef enum LawRetry {
    LAW_RETRY_WAIT,
    LAW_RETRY_DISPATCH,
    LAW_RETRY_ALLOW_RECOVERY
} LawRetry;

/* 当角色案号还没有绑定时，先查询 LAW 编号。仅两边都没有编号才可补交。 */
LawRetry law_dispatch_retry(const LawDispatch *d, uint32_t now, uint32_t reported_ms, int bound);
int law_dispatch_backup_due(const LawDispatch *d, uint32_t now, uint8_t limit);
/* 仅限未进入追捕轨迹的原案。检查本身不消耗增援轮数。 */
int law_dispatch_support_due(LawDispatch *d, uint32_t now, uint32_t first_ms, uint32_t repeat_ms);
int law_dispatch_full(const LawDispatch *d, uint8_t limit, uint32_t pursuit_limit);
void law_dispatch_record(LawDispatch *d, uint32_t now, LawDispatchKind kind);
