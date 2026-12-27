/*
 * 原生 2D HUD 图集上传与每帧无闪烁绘制实现
 * Gallery 锁序、TxdStore 查重、64 槽位校验与 retire 归还严格对齐 FruitBasket owntex.asm
 */
#include "mod_hud_gfx.h"
#include "game_api.h"
#include "ps5_offsets.h"
#include "hud_atlas_dds.h"
#include "bodycam_overlay_dds.h"
#include "bodycam_badges.h"

/* Independent 256x256 sheets. Only submit the camera textures during a live feed. */
#define PEO_HUD_ATLAS_NAME "peo_hud_atlas6"
#define PEO_RECORD_SHEET "peo_rec_136"
enum { BADGE_PAGES = 4 };
static const char badge_names[BADGE_PAGES][15] = {
    "peo_bd137_0", "peo_bd137_1", "peo_bd137_2", "peo_bd137_3"
};
#define PEO_HUD_GALLERY_SLOTS 64U
#define PEO_HUD_GALLERY_STRIDE 0x108U
#define PEO_HUD_RETRY_COOLDOWN_MS 3000U
#define PEO_HUD_DECODE_POLL_MS 100U
#define PEO_HUD_DECODE_TIMEOUT_MS 5000U
_Static_assert(sizeof(g_peo_bodycam_overlay_dds) == PEO_HUD_ATLAS_DDS_SIZE &&
               sizeof(g_peo_badges_dds) == BADGE_PAGES * PEO_HUD_ATLAS_DDS_SIZE, "Camera sheet format");
_Static_assert(sizeof(PEO_RECORD_SHEET) <= 15 && sizeof(badge_names[0]) <= 15 &&
               sizeof(PEO_HUD_ATLAS_NAME) <= 15, "Gallery short name includes terminator");
_Static_assert(sizeof(g_peo_hud_atlas_dds) == 128U + 64U * 64U * 16U, "256x256 BC7 single mip");

typedef struct GallerySubmitReq {
    uint64_t       dict_key;   /* +0x00 */
    uint8_t        eng_str[16];/* +0x08: 引擎内联短字符串（<=14 字节不走堆分配） */
    const uint8_t *dds_ptr;    /* +0x18 */
    uint32_t       dds_size;   /* +0x20 */
    uint32_t       flag24;     /* +0x24 = 1 */
    uint8_t        flag28;     /* +0x28 = 1 */
    uint8_t        pad29[7];
} GallerySubmitReq;
_Static_assert(sizeof(GallerySubmitReq) == 0x30 &&
               __builtin_offsetof(GallerySubmitReq, eng_str) == 0x08 &&
               __builtin_offsetof(GallerySubmitReq, dds_ptr) == 0x18 &&
               __builtin_offsetof(GallerySubmitReq, dds_size) == 0x20 &&
               __builtin_offsetof(GallerySubmitReq, flag24) == 0x24 &&
               __builtin_offsetof(GallerySubmitReq, flag28) == 0x28,
               "gallery submit request ABI");

typedef struct HudAtlasSlot {
    uint8_t   submitted;
    uint8_t   ready;
    uint8_t   owned;
    uint8_t   polled;
    int32_t   slot_idx;
    uint32_t  last_try_ms;
    uint32_t  last_poll_ms;
    uint32_t  tex_hash;
    uint64_t  dict_key;
    void     *mgr;
    void     *companion;
    uint8_t  *entries;
} HudAtlasSlot;

_Static_assert(PEO_MAX_SCANNED_PEDS <= 999, "Wanted count fits three digits");

typedef struct HudVisualState {
    uint8_t  scan_state;
    uint8_t  scan_color;
    uint8_t  call_state;
    uint8_t  draw_logged;
    uint8_t  miss_logged;
    uint8_t  fpv_mode;
    uint8_t  fpv_distance;
    int8_t   fpv_height;
    uint8_t  bodycam_mode, bodycam_vehicle, badge;
    uint16_t bodycam_index, bodycam_count;
    uint32_t bodycam_source, bodycam_seconds;
    PeoBodycamInfo bodycam;
    float    scan_progress;
    uint32_t call_phase_ms;
    uint32_t last_draw_ms;
    int32_t  last_write_idx;
    uint32_t last_queue_cnt;
    uint16_t wanted[PEO_HUD_WANTED_ROWS];
} HudVisualState;

static HudAtlasSlot   g_atlas, g_camera_sheet, g_badge_sheet[BADGE_PAGES];
static HudVisualState g_vis;

static inline int hud_ptr_ok(const void *p) {
    uint64_t v = (uint64_t)(uintptr_t)p;
    return (v >= 0x10000ULL && v < 0x0000800000000000ULL && (v & 7ULL) == 0ULL) ? 1 : 0;
}

static inline void lock_take(void *lock_obj) {
    typedef void (*LockFn)(void *);
    ((LockFn)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_LOCK_FN))(lock_obj);
}

static inline void lock_drop(void *lock_obj) {
    typedef void (*LockFn)(void *);
    ((LockFn)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_UNLOCK_FN))(lock_obj);
}

static int txdstore_has_key(uint64_t dict_key) {
    uint32_t buckets = *(const volatile uint32_t *)(uintptr_t)PS5_VA(PS5_RVA_TXD_BUCKETS);
    const int32_t *heads = *(const int32_t *const volatile *)(uintptr_t)PS5_VA(PS5_RVA_TXD_HEADS);
    const uint8_t *nodes = *(const uint8_t *const volatile *)(uintptr_t)PS5_VA(PS5_RVA_TXD_NODES);
    uint32_t capacity = *(const volatile uint32_t *)(uintptr_t)PS5_VA(PS5_RVA_TXD_CAPACITY);
    if (!buckets || !hud_ptr_ok(heads) || !hud_ptr_ok(nodes) || !capacity) return -1;

    uint32_t b = (uint32_t)(dict_key % (uint64_t)buckets);
    int32_t idx = heads[b];
    for (int step = 0; step < 128; ++step) {
        if (idx == -1) return 0;
        if ((uint32_t)idx >= capacity) return -1;
        const uint8_t *node = nodes + ((size_t)(uint32_t)idx << 4);
        if (*(const uint64_t *)node == dict_key) return 1;
        idx = *(const int32_t *)(node + 12U);
    }
    return -1;
}

static void atlas_try_submit(HudAtlasSlot *sheet, const char *name, const uint8_t *dds, uint32_t now_ms) {
    if (sheet->submitted || sheet->ready) return;
    if (sheet->last_try_ms && now_ms - sheet->last_try_ms < PEO_HUD_RETRY_COOLDOWN_MS) return;
    sheet->last_try_ms = now_ms;

    void *native_lock = (void *)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_LOCK);
    lock_take(native_lock);

    void *companion = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_COMPANION);
    uint8_t *mgr = *(uint8_t *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_MGR);
    if (!hud_ptr_ok(companion) || !hud_ptr_ok(mgr)) {
        lock_drop(native_lock);
        return;
    }

    lock_take(mgr + 0x7E70U);

    void *companion2 = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_COMPANION);
    uint8_t *mgr2 = *(uint8_t *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_MGR);
    uint8_t *entries = *(uint8_t *const *)(mgr + 0x3B90U);
    if (mgr2 != mgr || companion2 != companion ||
        *(const uint32_t *)(mgr + 0x3B8CU) != PEO_HUD_GALLERY_SLOTS ||
        !hud_ptr_ok(entries)) {
        lock_drop(mgr + 0x7E70U);
        lock_drop(native_lock);
        return;
    }

    typedef uint64_t (*Hash2Fn)(int, const char *);
    typedef void (*StrInitFn)(void *, const char *, size_t);
    typedef void (*StrClearFn)(void *);
    typedef void (*StrAssignFn)(void *, const char *);
    typedef int32_t (*SubmitFn)(void *, int32_t *, void *);

    _Alignas(16) GallerySubmitReq req;
    peo_memset(&req, 0, sizeof(req));
    ((StrInitFn)(uintptr_t)PS5_VA(PS5_RVA_FN_STR_INIT))(req.eng_str, NULL, 0U);
    ((StrClearFn)(uintptr_t)PS5_VA(PS5_RVA_FN_STR_CLEAR))(req.eng_str);

    uint64_t dict_key = ((Hash2Fn)(uintptr_t)PS5_VA(PS5_RVA_FN_GALLERY_HASH2))(2, name);
    uint32_t tex_hash = peo_joaat(name);
    req.dict_key = dict_key;

    int in_txd = txdstore_has_key(dict_key);
    if (in_txd == 1) {
        /* 已驻留 TxdStore（例如同会话重载），直接复用不重复占位 */
        ((StrClearFn)(uintptr_t)PS5_VA(PS5_RVA_FN_STR_CLEAR))(req.eng_str);
        lock_drop(mgr + 0x7E70U);
        lock_drop(native_lock);
        sheet->dict_key  = dict_key;
        sheet->tex_hash  = tex_hash;
        sheet->mgr       = mgr;
        sheet->companion = companion;
        sheet->entries   = entries;
        sheet->submitted = 1U;
        sheet->ready     = 1U;
        sheet->owned     = 0U;
        sheet->slot_idx  = -1;
        peo_logf("[HudGfx] 复用已有 HUD 图集 dict=0x%llx tex=0x%X",
                 (unsigned long long)dict_key, tex_hash);
        return;
    }
    if (in_txd != 0) {
        ((StrClearFn)(uintptr_t)PS5_VA(PS5_RVA_FN_STR_CLEAR))(req.eng_str);
        lock_drop(mgr + 0x7E70U);
        lock_drop(native_lock);
        return;
    }

    uint32_t free_slots = 0U;
    int dup_slot = 0;
    for (uint32_t i = 0; i < PEO_HUD_GALLERY_SLOTS; ++i) {
        const uint8_t *e = entries + (size_t)i * PEO_HUD_GALLERY_STRIDE;
        if (*(const uint32_t *)e == 10U) {
            ++free_slots;
            continue;
        }
        if (*(const uint64_t *)(e + 0x08U) == dict_key) {
            dup_slot = 1;
            break;
        }
    }

    int has_track = (*(void *const *)(mgr + 0x7E10U) != (void *)(mgr + 0x7E18U));
    int32_t rc = -1;
    int32_t out_idx = -1;
    if (!dup_slot && free_slots > 0U && has_track) {
        ((StrAssignFn)(uintptr_t)PS5_VA(PS5_RVA_FN_STR_ASSIGN))(req.eng_str, name);
        req.dds_ptr  = dds;
        req.dds_size = PEO_HUD_ATLAS_DDS_SIZE;
        req.flag24   = 1U;
        req.flag28   = 1U;
        rc = ((SubmitFn)(uintptr_t)PS5_VA(PS5_RVA_FN_GALLERY_SUBMIT))(mgr, &out_idx, &req);
    }

    ((StrClearFn)(uintptr_t)PS5_VA(PS5_RVA_FN_STR_CLEAR))(req.eng_str);
    lock_drop(mgr + 0x7E70U);
    lock_drop(native_lock);

    if (rc == 4 && out_idx >= 0 && (uint32_t)out_idx < PEO_HUD_GALLERY_SLOTS) {
        sheet->submitted = 1U;
        sheet->ready     = 0U;
        sheet->owned     = 1U;
        sheet->slot_idx  = out_idx;
        sheet->dict_key  = dict_key;
        sheet->tex_hash  = tex_hash;
        sheet->mgr       = mgr;
        sheet->companion = companion;
        sheet->entries   = entries;
        peo_logf("[HudGfx] 提交 HUD 图集成功 slot=%d dict=0x%llx tex=0x%X",
                 out_idx, (unsigned long long)dict_key, tex_hash);
    } else {
        peo_logf("[HudGfx] 提交 HUD 图集暂未就绪 rc=%d free=%u dup=%d track=%d",
                 rc, free_slots, dup_slot, has_track);
    }
}

static int sheet_ready(HudAtlasSlot *sheet, const char *name, const uint8_t *dds, uint32_t now_ms) {
    if (!sheet->submitted) {
        atlas_try_submit(sheet, name, dds, now_ms);
        if (!sheet->submitted) return 0;
    }

    void *companion = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_COMPANION);
    uint8_t *mgr = *(uint8_t *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_MGR);
    if (!hud_ptr_ok(companion) || !hud_ptr_ok(mgr) ||
        mgr != sheet->mgr || companion != sheet->companion) {
        peo_memset(sheet, 0, sizeof(*sheet));
        return 0;
    }
    if (sheet->ready) return 1;
    if (!sheet->owned || sheet->slot_idx < 0 || (uint32_t)sheet->slot_idx >= PEO_HUD_GALLERY_SLOTS) {
        return 0;
    }

    /* Don't acquire two locks every frame for a slow decode. A pending
     * request may still finish after the deadline, so do not retire it. */
    int overdue = now_ms - sheet->last_try_ms >= PEO_HUD_DECODE_TIMEOUT_MS;
    uint32_t interval = overdue ? PEO_HUD_RETRY_COOLDOWN_MS : PEO_HUD_DECODE_POLL_MS;
    if (sheet->polled && now_ms - sheet->last_poll_ms < interval) return 0;
    sheet->last_poll_ms = now_ms;
    sheet->polled = 1U;

    void *native_lock = (void *)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_LOCK);
    lock_take(native_lock);
    lock_take(mgr + 0x7E70U);

    int ready_now = 0, still_owned = 0, decode_failed = 0;
    uint32_t st = 0U, kind = 0U, handle = 0U, fmt = 0U, w = 0U, h = 0U, mips = 0U, worker = 0U;
    uint8_t retire = 0U;
    const void *tex = NULL;
    if (*(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_MGR) == mgr &&
        *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_COMPANION) == companion &&
        *(const uint32_t *)(mgr + 0x3B8CU) == PEO_HUD_GALLERY_SLOTS &&
        *(uint8_t *const *)(mgr + 0x3B90U) == sheet->entries) {
        uint8_t *e = sheet->entries + (size_t)(uint32_t)sheet->slot_idx * PEO_HUD_GALLERY_STRIDE;
        st     = *(const uint32_t *)e;
        kind   = *(const uint32_t *)(e + 0x04U);
        handle = *(const uint32_t *)(e + 0x90U);
        tex    = *(const void *const *)(e + 0xD8U);
        fmt    = *(const uint32_t *)(e + 0xE0U);
        w      = *(const uint32_t *)(e + 0xE4U);
        h      = *(const uint32_t *)(e + 0xE8U);
        mips   = *(const uint32_t *)(e + 0xECU);
        worker = *(const uint32_t *)(e + 0xF8U);
        retire = e[0x104U];
        still_owned = st != 10U && *(const uint64_t *)(e + 0x08U) == sheet->dict_key &&
                      *(const uint8_t *const *)(e + 0x98U) == dds;
        if (still_owned && (st == 6U || st == 7U)) {
            /* An error can arrive before the decoder releases its input.
             * Keep polling our slot until it can be retired. Forgetting it
             * early blocks every retry on the duplicate dictionary key. */
            if (worker == 0U && retire == 0U && e[0x105U] == 1U &&
                *(const uint32_t *)(e + 0xFCU) == (uint32_t)sheet->slot_idx &&
                *(const uint32_t *)(e + 0xA0U) == PEO_HUD_ATLAS_DDS_SIZE) {
                e[0x104U] = 1U;
            }
            decode_failed = e[0x104U] != 0U;
        } else {
            ready_now = still_owned && st == 9U && worker == 0U && retire == 0U &&
                        kind == 2U && fmt == 0x62U && w == 256U && h == 256U && mips == 1U &&
                        hud_ptr_ok(tex) && txdstore_has_key(sheet->dict_key) == 1;
        }
    }

    lock_drop(mgr + 0x7E70U);
    lock_drop(native_lock);

    if (decode_failed) {
        peo_logf("[HudGfx] HUD 图集解码失败 slot=%d st=%u fmt=0x%X %ux%u",
                 sheet->slot_idx, st, fmt, w, h);
        peo_memset(sheet, 0, sizeof(*sheet));
        sheet->last_try_ms = now_ms;
        return 0;
    }
    if (ready_now) {
        sheet->ready = 1U;
        peo_logf("[HudGfx] HUD 图集就绪 slot=%d st=%u fmt=0x%X %ux%u handle=0x%X tex=%p",
                 sheet->slot_idx, st, fmt, w, h, handle, tex);
    } else if (overdue && !still_owned) {
        /* 槽位已被回收或释放，仅清除本地记录，下次尝试前仍会查字典表。 */
        peo_logf("[HudGfx] 图集槽已失效，稍后重试 slot=%d", sheet->slot_idx);
        peo_memset(sheet, 0, sizeof(*sheet));
        sheet->last_try_ms = now_ms;
    } else if (overdue) {
        peo_logf("[HudGfx] 图集等待超时 slot=%d st=%u worker=%u retire=%u",
                 sheet->slot_idx, st, worker, (unsigned)retire);
    }
    return ready_now;
}

static void atlas_retire(HudAtlasSlot *sheet, const uint8_t *dds) {
    if (!sheet->submitted || !sheet->owned ||
        sheet->slot_idx < 0 || (uint32_t)sheet->slot_idx >= PEO_HUD_GALLERY_SLOTS) {
        peo_memset(sheet, 0, sizeof(*sheet));
        return;
    }

    void *native_lock = (void *)(uintptr_t)PS5_VA(PS5_RVA_NATIVE_LOCK);
    lock_take(native_lock);

    void *companion = *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_COMPANION);
    uint8_t *mgr = *(uint8_t *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_MGR);
    if (hud_ptr_ok(companion) && hud_ptr_ok(mgr) &&
        companion == sheet->companion && mgr == sheet->mgr) {
        lock_take(mgr + 0x7E70U);
        if (*(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_MGR) == mgr &&
            *(void *volatile *)(uintptr_t)PS5_VA(PS5_RVA_GALLERY_COMPANION) == companion &&
            *(const uint32_t *)(mgr + 0x3B8CU) == PEO_HUD_GALLERY_SLOTS &&
            *(uint8_t *const *)(mgr + 0x3B90U) == sheet->entries) {
            uint8_t *e = sheet->entries + (size_t)(uint32_t)sheet->slot_idx * PEO_HUD_GALLERY_STRIDE;
            uint32_t st = *(const uint32_t *)e;
            if (*(const uint32_t *)(e + 0xFCU) == (uint32_t)sheet->slot_idx &&
                *(const uint64_t *)(e + 0x08U) == sheet->dict_key &&
                *(const uint8_t *const *)(e + 0x98U) == dds &&
                *(const uint32_t *)(e + 0xA0U) == PEO_HUD_ATLAS_DDS_SIZE &&
                e[0x105U] == 1U && st >= 6U && st <= 9U &&
                *(const uint32_t *)(e + 0xF8U) == 0U &&
                e[0x104U] == 0U) {
                e[0x104U] = 1U;
                peo_logf("[HudGfx] 已标记归还 HUD 图集 slot=%d", sheet->slot_idx);
            }
        }
        lock_drop(mgr + 0x7E70U);
    }

    lock_drop(native_lock);
    peo_memset(sheet, 0, sizeof(*sheet));
}

static int atlas_ensure_ready(uint32_t now_ms) {
    return sheet_ready(&g_atlas, PEO_HUD_ATLAS_NAME, g_peo_hud_atlas_dds, now_ms);
}

void mod_hud_gfx_init(void) {
    peo_memset(&g_atlas, 0, sizeof(g_atlas));
    peo_memset(&g_camera_sheet, 0, sizeof(g_camera_sheet));
    peo_memset(g_badge_sheet, 0, sizeof(g_badge_sheet));
    peo_memset(&g_vis, 0, sizeof(g_vis));
}

void mod_hud_gfx_invalidate(void) {
    /* A reload may keep the same gallery manager but recycle its slots.
     * Recheck our slot on the next draw. Borrowed textures need a fresh
     * store lookup and must never be retired by this module. */
    for (unsigned i = 0; i < BADGE_PAGES + 2; ++i) {
        HudAtlasSlot *sheet = i == 0 ? &g_atlas : i == 1 ? &g_camera_sheet : &g_badge_sheet[i-2];
        if (sheet->owned) {
            sheet->ready = 0U;
            sheet->polled = 0U;
        } else if (sheet->submitted) {
            peo_memset(sheet, 0, sizeof(*sheet));
        }
    }
    g_vis.scan_state    = PEO_HUD_SCAN_NONE;
    g_vis.call_state    = PEO_HUD_CALL_NONE;
    g_vis.scan_progress = 0.0f;
    g_vis.call_phase_ms = 0U;
    mod_hud_gfx_set_fpv(PEO_HUD_FPV_NONE, 0, 0);
    mod_hud_gfx_set_bodycam(PEO_HUD_BODYCAM_NONE, 0, 0, 0, 0, 0, (PeoBodycamInfo){0});
    peo_memset(g_vis.wanted, 0, sizeof(g_vis.wanted));
}

void mod_hud_gfx_shutdown(void) {
    mod_hud_gfx_invalidate();
    for (unsigned i = 0; i < BADGE_PAGES; ++i)
        atlas_retire(&g_badge_sheet[i], g_peo_badges_dds[i]);
    atlas_retire(&g_camera_sheet, g_peo_bodycam_overlay_dds);
    atlas_retire(&g_atlas, g_peo_hud_atlas_dds);
}

void mod_hud_gfx_set_scan(PeoHudScanState state, float progress, uint8_t color_mode) {
    if (!(progress >= 0.0f)) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    g_vis.scan_state    = (uint8_t)state;
    g_vis.scan_progress = progress;
    g_vis.scan_color    = color_mode;
}

void mod_hud_gfx_set_call(PeoHudCallState state, uint32_t phase_elapsed_ms) {
    g_vis.call_state    = (uint8_t)state;
    g_vis.call_phase_ms = phase_elapsed_ms;
}

void mod_hud_gfx_set_fpv(unsigned mode, unsigned distance_m, int height_m) {
    g_vis.fpv_mode = mode == PEO_HUD_FPV_FLIGHT ? PEO_HUD_FPV_FLIGHT : PEO_HUD_FPV_NONE;
    g_vis.fpv_distance = (uint8_t)(distance_m > 100U ? 100U : distance_m);
    g_vis.fpv_height = (int8_t)(height_m > 100 ? 100 : height_m < -100 ? -100 : height_m);
}

void mod_hud_gfx_set_bodycam(unsigned mode, unsigned source_id, unsigned index, unsigned count,
                             unsigned elapsed_s, int in_vehicle, PeoBodycamInfo info) {
    g_vis.bodycam_mode = mode == PEO_HUD_BODYCAM_ACTIVE && info.feed <= PEO_HUD_FEED_AIR &&
                         source_id && index && index <= count && count <= 999U
                       ? PEO_HUD_BODYCAM_ACTIVE : PEO_HUD_BODYCAM_NONE;
    g_vis.bodycam_source = source_id;
    g_vis.bodycam_index = (uint16_t)index;
    g_vis.bodycam_count = (uint16_t)count;
    g_vis.bodycam_seconds = elapsed_s > 359999U ? 359999U : elapsed_s; /* 99:59:59 */
    int officer = info.feed == PEO_HUD_FEED_BODY;
    g_vis.bodycam_vehicle = officer && in_vehicle;
    if (!officer || (unsigned)info.status >= OFFICER_STATUS_COUNT) info.status = OFFICER_UNKNOWN;
    if (!officer || info.status == OFFICER_FALLEN) info.speaking = 0;
    if (info.feed != PEO_HUD_FEED_DASH) info.speed_kmh = 0;
    if (info.feed != PEO_HUD_FEED_AIR) info.zoom_x10 = 0;
    else if (info.zoom_x10 < 10U) info.zoom_x10 = 10U;
    else if (info.zoom_x10 > 60U) info.zoom_x10 = 60U;
    if (info.model != g_vis.bodycam.model || !info.model)
        g_vis.badge = (uint8_t)bodycam_badge_index(info.model);
    g_vis.bodycam = info;
}

void mod_hud_gfx_set_wanted(unsigned stars, unsigned count) {
    if (!stars || stars > PEO_HUD_WANTED_ROWS) return;
    g_vis.wanted[stars-1U] = count > PEO_MAX_SCANNED_PEDS ? PEO_MAX_SCANNED_PEDS : (uint16_t)count;
}

int mod_hud_gfx_is_active(void) {
    if (g_vis.scan_state || g_vis.call_state || g_vis.fpv_mode || g_vis.bodycam_mode) return 1;
    for (unsigned i = 0; i < PEO_HUD_WANTED_ROWS; ++i)
        if (g_vis.wanted[i]) return 1;
    return 0;
}

static void draw_quad(float x, float y, float w, float h, float rot,
                      int r, int g, int b, int a,
                      float u1, float v1, float u2, float v2) {
    peo_gfx_draw_sprite_uv(g_atlas.dict_key, g_atlas.tex_hash,
                           x, y, w, h, rot, r, g, b, a, u1, v1, u2, v2);
}

/* 使用 1920 × 1080 设计坐标，边界对齐整数像素。扫描阶段只切换颜色和进度，
 * 图标不跟随每次投影结果移动。拨号、接听、挂断共用同一套屏幕坐标。 */
static void draw_scan_reticle(void) {
    int r = 165, g = 240, b = 255;
    int analyzing = g_vis.scan_state == PEO_HUD_SCAN_ANALYZING;
    int selected = g_vis.scan_state == PEO_HUD_SCAN_SELECTED;
    if (analyzing) {
        r = 255; g = 180; b = 48;
    } else if (selected) {
        r = 74; g = 242; b = 138;
        if (g_vis.scan_color == 1U) { r = 255; g = 104; b = 78; }
        else if (g_vis.scan_color == 2U) { r = 82; g = 178; b = 255; }
        else if (g_vis.scan_color >= 3U) { r = 185; g = 190; b = 198; }
    }

    /* 裁掉留给道具的空白区域，保持三片原有的中心和像素比例。 */
    draw_quad(0.5f, 0.5f, 96.f/1920.f, (112.f*96.f/120.f)/1080.f, 0.f, r, g, b, 245,
              4.f/256.f, 8.f/256.f, 124.f/256.f, 120.f/256.f);
    draw_quad(0.5f, 0.5f, (64.f*44.f/120.f)/1920.f, (80.f*44.f/120.f)/1080.f, 0.f, 242, 250, 255, 230,
              160.f/256.f, 24.f/256.f, 224.f/256.f, 104.f/256.f);
    draw_quad(0.5f, 0.5f, 120.f/1920.f, 112.f/1080.f, 0.f, r, g, b, analyzing ? 230 : 145,
              4.f/256.f, 136.f/256.f, 124.f/256.f, 248.f/256.f);
    if (!analyzing) return;

    /* 进度条只向右延伸，左边界固定在设计坐标 894。 */
    draw_quad(0.5f, 618.f/1080.f, 140.f/1920.f, 10.f/1080.f, 0.f, 12, 16, 22, 185,
              194.f/256.f, 246.f/256.f, 214.f/256.f, 254.f/256.f);
    unsigned fill = (unsigned)(132.f * g_vis.scan_progress + 0.5f);
    if (fill) {
        draw_quad((894.f + 0.5f * fill)/1920.f, 618.f/1080.f, fill/1920.f, 6.f/1080.f, 0.f,
                  255, 186, 52, 245, 194.f/256.f, 246.f/256.f, 214.f/256.f, 254.f/256.f);
    }
}

static void draw_call_badge(void) {
    const float y = 938.f/1080.f;
    int alpha = 245;
    int r = 66, g = 224, b = 118;
    switch (g_vis.call_state) {
        case PEO_HUD_CALL_DIALING: r = 175; g = 225; b = 165; break;
        case PEO_HUD_CALL_JASON: r = 212; g = 248; b = 255; break;
        case PEO_HUD_CALL_PAUSE: r = 110; g = 195; b = 135; break;
        case PEO_HUD_CALL_HANGUP:
            if (g_vis.call_phase_ms >= 520U) return;
            alpha -= (int)(g_vis.call_phase_ms * 245U / 520U);
            r = 238; g = 76; b = 76;
            break;
        default: break;
    }

    draw_quad(1686.f/1920.f, y, 204.f/1920.f, 60.f/1080.f, 0.f, 255, 255, 255, alpha,
              131.f/256.f, 133.f/256.f, 253.f/256.f, 195.f/256.f);
    draw_quad(1630.f/1920.f, y, 46.f/1920.f, 40.f/1080.f, 0.f, r, g, b, alpha,
              132.f/256.f, 203.f/256.f, 188.f/256.f, 252.f/256.f);
    /* 固定听筒和声波的外形，发言方用颜色区分。 */
    static const float heights[5] = {12.f, 22.f, 28.f, 20.f, 12.f};
    for (int i = 0; i < 5; ++i) {
        draw_quad((1678.f + 18.f * i)/1920.f, y, 8.f/1920.f, heights[i]/1080.f, 0.f,
                  r, g, b, alpha, 194.f/256.f, 246.f/256.f, 214.f/256.f, 254.f/256.f);
    }
}

/* 与 gen_hud_atlas.py 的 glyph_origin 一致。0-8 排成九宫格，9 和 x 在星星下方。 */
static void draw_count_glyph(unsigned index, float x, float y) {
    float u = index < 9 ? 220.f + (index % 3U) * 12.f : 192.f + (index - 9U) * 12.f;
    float v = index < 9 ? 200.f + (index / 3U) * 16.f : 228.f;
    draw_quad(x/1920.f, y, 18.f/1920.f, 24.f/1080.f, 0.f, 255, 255, 255, 255,
              u/256.f, v/256.f, (u + 12.f)/256.f, (v + 16.f)/256.f);
}

/* 镜头信息和扫描、通话、通缉行共用图集。位置及图块大小均用像素表示。 */
static void camera_icon(float x, float y, float w, float h, float u, float v, float du, float dv,
                     int r, int g, int b) {
    draw_quad(x/1920.f, y/1080.f, w/1920.f, h/1080.f, 0.f, r, g, b, 255,
              u/256.f, v/256.f, (u+du)/256.f, (v+dv)/256.f);
}

static void fpv_meters(float x, int meters) {
    unsigned n = (unsigned)(meters < 0 ? -meters : meters);
    camera_icon(x + 18.f, 92.f, 20, 24, 176, 104, 20, 24, 208, 226, 232);
    do {
        draw_count_glyph(n % 10U, x, 92.f/1080.f);
        x -= 15.f;
        n /= 10U;
    } while (n);
    if (meters < 0) camera_icon(x, 92.f, 20, 24, 196, 104, 20, 24, 255, 255, 255);
}

/* 整组提交后才给通缉行分配剩余队列，避免只画一半数字或缺少操作键。 */
static unsigned draw_fpv(unsigned remaining) {
    unsigned d = g_vis.fpv_distance;
    int h = g_vis.fpv_height;
    unsigned cost = 10U + (d >= 10) + (d >= 100) + (h < 0) +
                    (h >= 10 || h <= -10) + (h >= 100 || h <= -100);
    if (remaining < cost) return remaining;
    camera_icon(960, 540, 44, 44, 224, 32, 32, 32, 255, 255, 255);
    camera_icon(960, 92, 374, 68, 131, 133, 122, 62, 255, 255, 255);
    camera_icon(830, 92, 48, 24, 128, 0, 48, 24, 156, 239, 255);
    int warn = d >= 90U;
    camera_icon(877, 92, 24, 24, 128, 104, 24, 24, warn ? 255 : 156, warn ? 180 : 239, warn ? 64 : 255);
    fpv_meters(927, (int)d);
    camera_icon(977, 92, 24, 24, 152, 104, 24, 24, 156, 239, 255);
    fpv_meters(1042, h);
    camera_icon(1098, 92, 30, 30, 128, 64, 32, 32, 255, 149, 148);
    return remaining - cost;
}

#include "hud_bodycam.h"

static unsigned draw_camera_overlay(unsigned remaining) {
    if (g_vis.bodycam_mode) return g_camera_sheet.ready ? draw_bodycam(remaining) : remaining;
    if (g_vis.fpv_mode) return draw_fpv(remaining);
    return remaining;
}

/* 雷达上方固定五行，右对齐人数。最多 15 颗星、5 个 x 和 15 个数字。
 * 01.002.001 的共享队列上限为 400（RVA 0x06B7F6AE）。空间不足时整行跳过。 */
static void draw_wanted(unsigned remaining) {
    for (unsigned i = 0; i < PEO_HUD_WANTED_ROWS; ++i) {
        unsigned n = g_vis.wanted[i];
        if (!n) continue;
        unsigned cost = i + 3U + (n >= 10U) + (n >= 100U);
        if (remaining < cost) continue;
        remaining -= cost;
        float y = (746.f - i * 32.f)/1080.f;
        for (unsigned j = 0; j <= i; ++j) {
            draw_quad((106.f + j * 25.f)/1920.f, y, 28.f/1920.f, 28.f/1080.f, 0.f,
                      135, 209, 255, 255, 192.f/256.f, 200.f/256.f, 220.f/256.f, 228.f/256.f);
        }
        float x = 282.f;
        do {
            draw_count_glyph(n % 10U, x, y);
            x -= 15.f;
            n /= 10U;
        } while (n);
        draw_count_glyph(10U, x - 2.f, y);
    }
}

static int sprite_queue_state(int32_t *out_idx, uint32_t *out_cnt) {
    int32_t idx = *(const volatile int32_t *)(uintptr_t)PS5_VA(PS5_RVA_SPRITE_WRITE_IDX);
    if (idx < 0 || idx > 1) return 0;
    const uint8_t *q = (const uint8_t *)(uintptr_t)PS5_VA(PS5_RVA_SPRITE_QUEUE);
    uint32_t cnt = *(const volatile uint32_t *)(q + (size_t)idx * 0x7D08U + 0x7D00U);
    if (cnt > 400U) return 0;
    if (out_idx) *out_idx = idx;
    if (out_cnt) *out_cnt = cnt;
    return 1;
}

void mod_hud_gfx_draw_frame(uint32_t now_ms) {
    if (!mod_hud_gfx_is_active()) return;
    int32_t write_idx = -1;
    uint32_t cnt = 0U;
    int have_q = sprite_queue_state(&write_idx, &cnt);
    /* 仅在同帧同缓冲且队列未清空时去重，防止引擎清队后漏画。 */
    if (now_ms == g_vis.last_draw_ms &&
        (!have_q || (write_idx == g_vis.last_write_idx && cnt >= g_vis.last_queue_cnt)))
        return;

    if (!atlas_ensure_ready(now_ms)) return;
    if (g_vis.bodycam_mode && !g_vis.call_state && !g_vis.scan_state && have_q) {
        /* Wait for the clock before loading a badge. Absence of a badge cannot block the clock. */
        if (sheet_ready(&g_camera_sheet, PEO_RECORD_SHEET, g_peo_bodycam_overlay_dds, now_ms)
            && g_vis.badge < 15U) {
            unsigned page = g_vis.badge / 4U;
            /* Only fetch the current unit's four-emblem page. Never switch
             * a texture out from under sprites already in the game's queue. */
            sheet_ready(&g_badge_sheet[page], badge_names[page], g_peo_badges_dds[page], now_ms);
        }
    }

    /* Pass 4 最顶层，确保在 AI爽窥 全屏 UIApp 之后绘制，帧末走持锁接口恢复默认层级 4。 */
    peo_gfx_set_draw_order(11);
    if (!g_vis.scan_state && !g_vis.call_state && have_q) draw_wanted(draw_camera_overlay(400U - cnt));
    if (g_vis.scan_state != PEO_HUD_SCAN_NONE &&
        (!have_q || cnt <= (g_vis.scan_state == PEO_HUD_SCAN_ANALYZING ? 395U : 397U))) {
        draw_scan_reticle();
    }
    if (g_vis.call_state != PEO_HUD_CALL_NONE) {
        draw_call_badge();
    }
    peo_gfx_set_draw_order(4);

    uint32_t cnt_after = cnt;
    if (have_q) sprite_queue_state(NULL, &cnt_after);
    g_vis.last_draw_ms = now_ms;
    g_vis.last_write_idx = write_idx;
    g_vis.last_queue_cnt = cnt_after;

    if (have_q && ((!g_vis.draw_logged && cnt_after > cnt) ||
                   (!g_vis.miss_logged && cnt_after == cnt))) {
        int32_t rt = *(const volatile int32_t *)(uintptr_t)PS5_VA(PS5_RVA_GFX_RENDER_TARGET);
        const volatile uint8_t *align = (const volatile uint8_t *)(uintptr_t)PS5_VA(PS5_RVA_GFX_ALIGN_XY);
        if (cnt_after > cnt) g_vis.draw_logged = 1U;
        else g_vis.miss_logged = 1U;
        peo_logf("[HudGfx] 精灵提交 scan=%u call=%u fpv=%u bodycam=%u order=11 idx=%d cnt=%u->%u rt=%d align=%02X/%02X",
                 (unsigned)g_vis.scan_state, (unsigned)g_vis.call_state, (unsigned)g_vis.fpv_mode,
                 (unsigned)g_vis.bodycam_mode, write_idx, cnt, cnt_after, rt, (unsigned)align[0], (unsigned)align[1]);
    }
}
