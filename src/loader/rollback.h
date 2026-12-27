/* 只在确认同一进程、通信正常后调用。测试使用内存替身。 */
#pragma once
#include "ps5dbg.h"
#include <string.h>
#include "peo_ipc.h"

static inline int peo_restore_owned(Ps5DbgClient *c) {
    if (c->patch_count < 0 || c->patch_count > PS5DBG_MAX_PATCH_LOG) return -1;
    for (int i = c->patch_count - 1; i >= 0; --i) {
        const Ps5PatchEntry *e = &c->patches[i];
        uint8_t current[24];
        if (!e->span || e->span > sizeof(current) || c->broken) return -1;
        if (ps5dbg_read(c, e->aligned_addr, current, e->span) != 0) continue;
        if (memcmp(current, e->original, e->span)) {
            /* 包括相邻字节在内，只要第三方改变了该范围就不再写入。 */
            if (memcmp(current, e->installed, e->span)) continue;
            if (ps5dbg_write(c, e->aligned_addr, e->original, e->span) ||
                ps5dbg_read(c, e->aligned_addr, current, e->span) ||
                memcmp(current, e->original, e->span)) continue;
        }
        --c->patch_count;
        if (i < c->patch_count)
            memmove(&c->patches[i], &c->patches[i + 1],
                    (size_t)(c->patch_count - i) * sizeof(*e));
    }
    return c->patch_count ? -1 : 0;
}

static inline int peo_request_cleanup(Ps5DbgClient *dbg, uint64_t ctrl, uint64_t base,
                                      void (*wait_frame)(void)) {
    PeoControlPage page;
    const uint32_t header = offsetof(PeoControlPage, cfg);
    if (ps5dbg_read(dbg, ctrl, &page, header) || page.magic != PEO_CTRL_MAGIC ||
        page.version != PEO_CTRL_VERSION || page.resident_base != base) return 0;
    const uint32_t stop = 1;
    if (ps5dbg_write(dbg, ctrl + offsetof(PeoControlPage, shutdown_req), &stop, sizeof(stop))) return 0;
    for (int i = 0; i < 100; ++i) {
        if (ps5dbg_read(dbg, ctrl, &page, header) ||
            page.magic != PEO_CTRL_MAGIC || page.version != PEO_CTRL_VERSION ||
            page.resident_base != base || page.shutdown_req != stop) return 0;
        if (page.script_cleanup_done == 1 && page.gfx_cleanup_done == 1) return 1;
        wait_frame();
    }
    return 0;
}
