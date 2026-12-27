/* No game headers, world state or Native calls. */
#include <assert.h>
#include <stdio.h>
#include "law_dispatch.h"

static void test_window(uint32_t start) {
    LawDispatch d = {.last_attempt_ms = start};
    assert(law_dispatch_retry(&d, start + 199U, start, 0) == LAW_RETRY_WAIT);
    assert(law_dispatch_retry(&d, start + 200U, start, 0) == LAW_RETRY_DISPATCH);
    d.last_attempt_ms = start + 1199U;
    assert(law_dispatch_retry(&d, start + 1200U, start, 1) == LAW_RETRY_WAIT);
    assert(law_dispatch_retry(&d, start + 1200U, start, 0) == LAW_RETRY_ALLOW_RECOVERY);
    assert(law_dispatch_retry(&d, start + 3499U, start, 0) == LAW_RETRY_ALLOW_RECOVERY);
    assert(law_dispatch_retry(&d, start + 3500U, start, 0) == LAW_RETRY_DISPATCH);
    d.recovery_blocked = 1;
    assert(law_dispatch_retry(&d, start + 1399U, start, 0) == LAW_RETRY_DISPATCH);
    assert(law_dispatch_retry(&d, start + 3999U, start, 1) == LAW_RETRY_DISPATCH);
    assert(law_dispatch_retry(&d, start + 4000U, start, 0) == LAW_RETRY_WAIT);
    assert(law_dispatch_retry(&d, start + 4000U, start, 1) == LAW_RETRY_DISPATCH);
    d.acknowledged = 1;
    assert(law_dispatch_retry(&d, start + 4100U, start, 0) == LAW_RETRY_DISPATCH);
    assert(law_dispatch_retry(&d, start + LAW_BIND_WAIT_MS, start, 0) == LAW_RETRY_WAIT);
    assert(law_dispatch_retry(&d, start + LAW_BIND_WAIT_MS, start, 1) == LAW_RETRY_WAIT);
    d.acknowledged = 0;
}

static void test_rounds(uint32_t start) {
    LawDispatch d = {0};
    assert(!law_dispatch_backup_due(&d, start, 0));
    assert(law_dispatch_backup_due(&d, start, 1)); /* native case */
    law_dispatch_record(&d, start, LAW_FIRST_DISPATCH);
    assert(!d.rounds && law_dispatch_retry(&d, start + 2000U, start, 1) == LAW_RETRY_WAIT);
    assert(!law_dispatch_backup_due(&d, start + 4999U, 255));
    assert(law_dispatch_backup_due(&d, start + 5000U, 1));
    law_dispatch_record(&d, start + 5000U, LAW_BACKUP);
    assert(!d.pursuit_rounds && !law_dispatch_full(&d, 2, 1));
    assert(!law_dispatch_backup_due(&d, start + 10000U, 1));
    assert(law_dispatch_backup_due(&d, start + 10000U, 2));
    law_dispatch_record(&d, start + 10000U, LAW_PURSUIT_BACKUP);
    assert(d.rounds == 2 && d.pursuit_rounds == 1);
    assert(law_dispatch_full(&d, 2, 0) && law_dispatch_full(&d, 255, 1));
    assert(!law_dispatch_full(&d, 3, 0) && !law_dispatch_full(&d, 255, 0));
    d.rounds = 255;
    assert(law_dispatch_backup_due(&d, start + 15000U, 255));
}

static void test_support_clock(uint32_t start) {
    LawDispatch d = {0};
    assert(!law_dispatch_support_due(&d, start, 1000, 10000));
    law_dispatch_record(&d, start, LAW_FIRST_DISPATCH);
    assert(!law_dispatch_support_due(&d, start + 4999, 1000, 10000));
    assert(law_dispatch_support_due(&d, start + 5000, 1000, 10000));
    assert(!law_dispatch_support_due(&d, start + 9999, 1000, 10000));
    assert(law_dispatch_support_due(&d, start + 10000, 1000, 10000));
    assert(!d.rounds && !d.pursuit_rounds); /* a failed scan is not a dispatch */
    law_dispatch_record(&d, start + 10000, LAW_PURSUIT_BACKUP);
    assert(!law_dispatch_support_due(&d, start + 19999, 5000, 10000));
    assert(law_dispatch_support_due(&d, start + 20000, 5000, 10000));
    assert(d.rounds == 1 && d.pursuit_rounds == 1);
}

int main(void) {
    test_window(0);
    test_window(UINT32_MAX - 175U);
    test_rounds(0);
    test_rounds(UINT32_MAX - 250U);
    test_support_clock(0);
    test_support_clock(UINT32_MAX - 175U);
    puts("PASS independent dispatch timing, recovery cutoff, shared budget and clock wrap");
}
