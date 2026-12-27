#include <assert.h>
#include <stdio.h>
#include "rollback.h"

static uint8_t mem[3][16];
static int writes, mode;
static PeoControlPage page;
static unsigned waited;
static void simulate_frame(void) {
    ++waited;
    if (waited >= 2) page.script_cleanup_done = 1;
    if (!mode && waited >= 12) page.gfx_cleanup_done = 1;
}
int ps5dbg_read(Ps5DbgClient *c, uint64_t n, void *b, uint32_t len) {
    if (n == 1000) {
        assert(len <= sizeof(page));
        memcpy(b, &page, len);
        return 0;
    }
    assert(n < 3 && len == 16);
    if (mode == 1) return -1;
    memcpy(b, mem[n], len);
    return 0;
}
int ps5dbg_write(Ps5DbgClient *c, uint64_t n, const void *b, uint32_t len) {
    if (n == 1000 + offsetof(PeoControlPage, shutdown_req)) {
        assert(len == 4);
        if (mode == 2) return -1;
        page.shutdown_req = *(const uint32_t *)b;
        return 0;
    }
    ++writes;
    if (mode == 2) return -1;
    if (mode != 3) memcpy(mem[n], b, len);
    return 0;
}
int main(void) {
    Ps5DbgClient c = {.patch_count = 3};
    for (unsigned i = 0; i < 3; ++i) {
        c.patches[i].aligned_addr = i;
        c.patches[i].span = 16;
        memset(c.patches[i].installed, 1, 16);
        memset(mem[i], 1, 16);
    }
    mem[1][12] = 2;  /* 第三方改了后半段 */
    memset(mem[0], 0, 16);  /* 原样，不应写 */
    assert(peo_restore_owned(&c) == -1 && c.patch_count == 1);
    assert(writes == 1 && mem[1][12] == 2 && !mem[2][0] && c.patches[0].aligned_addr == 1);
    mem[1][12] = 1;
    for (mode = 1; mode <= 3; ++mode)
        assert(peo_restore_owned(&c) == -1 && c.patch_count == 1);
    mode = 0;
    assert(peo_restore_owned(&c) == 0 && !c.patch_count && !mem[1][12]);
    assert(peo_restore_owned(&c) == 0);
    page.magic = PEO_CTRL_MAGIC;
    page.version = PEO_CTRL_VERSION;
    page.resident_base = 7000;
    assert(!peo_request_cleanup(&c, 1000, 8000, simulate_frame) && !page.shutdown_req);
    mode = 2;
    assert(!peo_request_cleanup(&c, 1000, 7000, simulate_frame) && !waited);
    mode = 1;
    assert(!peo_request_cleanup(&c, 1000, 7000, simulate_frame));
    assert(waited == 100 && page.script_cleanup_done && !page.gfx_cleanup_done);
    mode = 0;
    waited = 0;
    assert(peo_request_cleanup(&c, 1000, 7000, simulate_frame) && waited == 12);
    puts("PASS shutdown identity, request failure, timeout and delayed GFx confirmation");
    puts("PASS restore ownership, read/write/verification failure, retry and idempotence");
}
