/*
 * 游戏内 3D 手机原生 VCPD、滴滴打人应用与拍照按键
 *
 * 线程分工：
 *   1. GFx 线程 (peo_on_gfx_acquire):
 *      - 识别 GTA VI 3D 手机 Scaleform 电影 (",1379793,")，按 movie 指针分槽隔离（避免后台空电影互盖）
 *      - 扫描手机桌面图标容器，计算网格坐标、列数、聚焦索引与可见性
 *      - 以与原版一致的正圆形 (drawCircle) 绘制 VCPD 桌面图标、白色聚焦发光环、半圆胶囊标题与全屏 VCPD 应用页
 *   2. 手柄底层线程 (peo_on_pad_read_state):
 *      - 挂接 scePadReadState GOT 槽并链式调用原函数
 *      - 独立 3D 手机模式接收导航键，FPV 与执法记录仪仅在手机应用确认且收起手机后接管输入
 *      - 将应用内操作事件推入无锁环形事件队列，绝不在此线程调用任何游戏脚本 Native
 *   3. 脚本主线程 (mod_phone_ui_script_tick):
 *      - 消费按键事件队列，在合法脚本线程安全执行呼叫 VCPD、撤回警情、切电台、五模块开关
 */
#include "mod_phone_ui.h"
#include "ps5_offsets.h"
#include "vcpd_text.h"
#include "mod_callvcpd.h"
#include "mod_pursuit.h"
#include "mod_arrest.h"
#include "mod_gang_hit.h"
#include "peo_gang_weapons.h"
#include "mod_interact_call.h"
#include "engine_patches.h"

#define PHONE_APP_MAX_ROWS   8
#define PHONE_FRESH_MS       500U
#define PHONE_EVT_RING_SIZE  16

/* PS5 ScePadData.buttons 标准硬件位掩码（经 eboot.bin 0x0841262B 与 LeonidaLoader 实测） */
#define PAD_BTN_L3       0x00000002U
#define PAD_BTN_R3       0x00000004U
#define PAD_BTN_OPTIONS  0x00000008U
#define PAD_BTN_UP       0x00000010U
#define PAD_BTN_RIGHT    0x00000020U
#define PAD_BTN_DOWN     0x00000040U
#define PAD_BTN_LEFT     0x00000080U
#define PAD_BTN_L2       0x00000100U
#define PAD_BTN_R2       0x00000200U
#define PAD_BTN_L1       0x00000400U
#define PAD_BTN_R1       0x00000800U
#define PAD_BTN_TRIANGLE 0x00001000U
#define PAD_BTN_CIRCLE   0x00002000U
#define PAD_BTN_CROSS    0x00004000U
#define PAD_BTN_SQUARE   0x00008000U

#define PAD_ALL_NAV_MASK (PAD_BTN_UP | PAD_BTN_RIGHT | PAD_BTN_DOWN | PAD_BTN_LEFT | PAD_BTN_CROSS | PAD_BTN_CIRCLE)

#include "vcpd_shortcut.h"

enum PhoneUiEvt {
    PEO_UI_EVT_NONE   = 0,
    PEO_UI_EVT_GANG   = 1,
    PEO_UI_EVT_OPEN   = 2,
    PEO_UI_EVT_UP     = 3,
    PEO_UI_EVT_DOWN   = 4,
    PEO_UI_EVT_LEFT   = 5,
    PEO_UI_EVT_RIGHT  = 6,
    PEO_UI_EVT_ACCEPT = 7,
    PEO_UI_EVT_CANCEL = 8,
};

/* ==================== Scaleform GFx::Value 48 字节实测结构 ==================== */
/* 经 eboot.bin 0x021489B3 / 0x021513F1 实测：+0x00=pNext, +0x08=pPrev 为双向侵入式链表节点！
 * 托管对象 (vtype & 0x40) 绝不可放栈上、绝不可按值拷贝、绝不可未摘链直接 memset！ */
typedef struct GfxVal {
    uint64_t p_next;    /* 未入链时为 0xFFFFFFFFFFFFFFFFULL */
    uint64_t p_prev;    /* 未入链时为 0xFFFFFFFFFFFFFFFFULL */
    uint64_t obj_iface; /* 入链后由 Scaleform 填写 ObjectInterface* */
    uint32_t vtype;     /* 2=bool, 5=double, 6=string; 托管对象位 0x40 */
    uint32_t pad1;      /* 0 */
    uint64_t data;      /* double 位 / const char* / 对象指针 */
    uint64_t pad2;      /* 0 */
} GfxVal;

static inline int is_valid_ptr(uint64_t p) {
    return (p >= 0x10000ULL && p < 0x800000000000ULL && (p & 7ULL) == 0ULL) ? 1 : 0;
}

static inline void gfx_val_init(GfxVal *v) {
    v->p_next    = 0xFFFFFFFFFFFFFFFFULL;
    v->p_prev    = 0xFFFFFFFFFFFFFFFFULL;
    v->obj_iface = 0ULL;
    v->vtype     = 0U;
    v->pad1      = 0U;
    v->data      = 0ULL;
    v->pad2      = 0ULL;
}

static inline int gfx_is_obj(const GfxVal *v) {
    return (v && ((v->vtype & 0x40U) != 0U) && is_valid_ptr(v->data)) ? 1 : 0;
}

static inline int gfx_is_linked_obj(const GfxVal *v) {
    return (gfx_is_obj(v) && is_valid_ptr(v->p_next) && is_valid_ptr(v->p_prev) && is_valid_ptr(v->obj_iface)) ? 1 : 0;
}

static int gfx_val_release(GfxVal *v) {
    if (!v) return 1;
    if (gfx_is_linked_obj(v)) {
        typedef void (*ReleaseFn)(GfxVal *, void *);
        ((ReleaseFn)(uintptr_t)PS5_VA(PS5_RVA_GFX_OBJ_RELEASE))(v, (void *)(uintptr_t)v->data);
    } else if ((v->vtype & 0x40U) && v->p_next != UINT64_MAX) {
        /* 链表状态异常时保留节点，不能靠清零伪造摘链成功。 */
        return 0;
    }
    gfx_val_init(v);
    return 1;
}

static inline uint64_t f64_to_u64(double d) {
    union { double d; uint64_t u; } u;
    u.d = d;
    return u.u;
}

static inline double u64_to_f64(uint64_t x) {
    union { double d; uint64_t u; } u;
    u.u = x;
    return u.d;
}

/* ==================== 5 个实测 PS5 eboot.bin GFx 函数封装 ==================== */
static int gfx_get_var(void *iface, GfxVal *out, const char *name) {
    if (!gfx_val_release(out)) return 0;
    typedef uint8_t (*Fn)(void *, GfxVal *, const char *, int, int, int);
    return ((Fn)(uintptr_t)PS5_VA(PS5_RVA_GFX_GET_VAR))(iface, out, name, 0, 0, 0) != 0 ? 1 : 0;
}

static int gfx_get_member(void *iface, const GfxVal *obj, const char *name, GfxVal *out) {
    if (!gfx_val_release(out)) return 0;
    if (!gfx_is_linked_obj(obj)) return 0;
    typedef uint8_t (*Fn)(void *, void *, const char *, GfxVal *, int, int);
    return ((Fn)(uintptr_t)PS5_VA(PS5_RVA_GFX_GET_MEMBER))(iface, (void *)(uintptr_t)obj->data, name, out, 0, 0) != 0 ? 1 : 0;
}

static int gfx_set_member(void *iface, const GfxVal *obj, const char *name, const GfxVal *val) {
    if (!gfx_is_linked_obj(obj)) return 0;
    typedef uint8_t (*Fn)(void *, void *, const char *, const GfxVal *, int, int);
    return ((Fn)(uintptr_t)PS5_VA(PS5_RVA_GFX_SET_MEMBER))(iface, (void *)(uintptr_t)obj->data, name, val, 0, 0) != 0 ? 1 : 0;
}

static uint32_t g_stopping;
static int phone_stopping(const PeoControlPage *ctrl) {
    return !ctrl || __atomic_load_n(&g_stopping, __ATOMIC_ACQUIRE) ||
           __atomic_load_n(&ctrl->shutdown_req, __ATOMIC_ACQUIRE);
}

static int gfx_create_obj(void *iface, GfxVal *out, const char *cls) {
    if (phone_stopping(peo_ctrl()) || !gfx_val_release(out)) return 0;
    typedef uint8_t (*Fn)(void *, GfxVal *, const char *, const GfxVal *, uint32_t, int);
    return ((Fn)(uintptr_t)PS5_VA(PS5_RVA_GFX_CREATE_OBJ))(iface, out, cls, NULL, 0, 0) != 0 ? 1 : 0;
}

static int gfx_invoke(void *iface, const GfxVal *obj, const char *method, const GfxVal *args, uint32_t nargs) {
    if (!gfx_is_linked_obj(obj)) return 0;
    typedef uint8_t (*Fn)(void *, void *, GfxVal *, const char *, const GfxVal *, uint32_t);
    return ((Fn)(uintptr_t)PS5_VA(PS5_RVA_GFX_INVOKE))(iface, (void *)(uintptr_t)obj->data, NULL, method, args, nargs) != 0 ? 1 : 0;
}

static void gfx_set_bool(void *iface, const GfxVal *obj, const char *name, int b) {
    GfxVal v;
    gfx_val_init(&v);
    v.vtype = 2U;
    v.data  = b ? 1ULL : 0ULL;
    gfx_set_member(iface, obj, name, &v);
}

static void gfx_set_num(void *iface, const GfxVal *obj, const char *name, double num) {
    GfxVal v;
    gfx_val_init(&v);
    v.vtype = 5U;
    v.data  = f64_to_u64(num);
    gfx_set_member(iface, obj, name, &v);
}

static void gfx_set_str(void *iface, const GfxVal *obj, const char *name, const char *str) {
    GfxVal v;
    gfx_val_init(&v);
    v.vtype = 6U;
    v.data  = (uint64_t)(uintptr_t)str;
    gfx_set_member(iface, obj, name, &v);
}

/* getMember 失败或属性类型改变时也可能写入托管值，输出必须有稳定地址。 */
static GfxVal g_number_result;
static int gfx_get_num(void *iface, const GfxVal *obj, const char *name, double *out_num) {
    GfxVal *v = &g_number_result;
    int ok = 0;
    if (gfx_get_member(iface, obj, name, v) && v->vtype == 5U) {
        *out_num = u64_to_f64(v->data);
        ok = 1;
    }
    return gfx_val_release(v) && ok;
}

static int gfx_add_child(void *iface, const GfxVal *parent, const GfxVal *child) {
    if (!gfx_is_linked_obj(parent) || !gfx_is_linked_obj(child)) return 0;
    return gfx_invoke(iface, parent, "addChild", child, 1);
}

static int gfx_make_sprite(void *iface, const GfxVal *parent, GfxVal *out) {
    if (!gfx_create_obj(iface, out, "flash.display.Sprite")) return 0;
    if (parent && !gfx_add_child(iface, parent, out)) return 0;
    return 1;
}

static int gfx_make_shape(void *iface, const GfxVal *parent, GfxVal *out_shape, GfxVal *out_gfx) {
    if (!gfx_create_obj(iface, out_shape, "flash.display.Shape")) return 0;
    if (parent && !gfx_add_child(iface, parent, out_shape)) return 0;
    return gfx_get_member(iface, out_shape, "graphics", out_gfx) && gfx_is_linked_obj(out_gfx);
}

static int gfx_make_textfield(void *iface, const GfxVal *parent, GfxVal *out_tf) {
    if (!gfx_create_obj(iface, out_tf, "flash.text.TextField")) return 0;
    gfx_set_bool(iface, out_tf, "embedFonts", 1);
    gfx_set_bool(iface, out_tf, "selectable", 0);
    gfx_set_bool(iface, out_tf, "mouseEnabled", 0);
    gfx_set_bool(iface, out_tf, "visible", 1);
    if (parent && !gfx_add_child(iface, parent, out_tf)) return 0;
    return 1;
}

/* 原生正圆形绘制（与 GTA VI 3D 手机桌面图标和 Leonida 0xbc6c1 一致） */
static void gfx_draw_circle(void *iface, const GfxVal *gfx, uint32_t rgb, double alpha,
                            double cx, double cy, double radius, int clear_first) {
    if (!gfx_is_obj(gfx)) return;
    if (clear_first) {
        gfx_invoke(iface, gfx, "clear", NULL, 0);
    }

    GfxVal fill_args[2];
    gfx_val_init(&fill_args[0]);
    fill_args[0].vtype = 5U;
    fill_args[0].data  = f64_to_u64((double)rgb);
    gfx_val_init(&fill_args[1]);
    fill_args[1].vtype = 5U;
    fill_args[1].data  = f64_to_u64(alpha);
    gfx_invoke(iface, gfx, "beginFill", fill_args, 2);

    GfxVal cargs[3];
    double vals[3] = { cx, cy, radius };
    for (int i = 0; i < 3; ++i) {
        gfx_val_init(&cargs[i]);
        cargs[i].vtype = 5U;
        cargs[i].data  = f64_to_u64(vals[i]);
    }
    gfx_invoke(iface, gfx, "drawCircle", cargs, 3);
    gfx_invoke(iface, gfx, "endFill", NULL, 0);
}

/* 圆角矩形绘制（AS3 drawRoundRect 第 5/6 参数为椭圆直径，故传入 radius * 2.0） */
static void gfx_draw_rrect(void *iface, const GfxVal *gfx, uint32_t rgb, double alpha,
                           double x, double y, double w, double h, double radius) {
    if (!gfx_is_obj(gfx)) return;
    gfx_invoke(iface, gfx, "clear", NULL, 0);

    GfxVal fill_args[2];
    gfx_val_init(&fill_args[0]);
    fill_args[0].vtype = 5U;
    fill_args[0].data  = f64_to_u64((double)rgb);
    gfx_val_init(&fill_args[1]);
    fill_args[1].vtype = 5U;
    fill_args[1].data  = f64_to_u64(alpha);
    gfx_invoke(iface, gfx, "beginFill", fill_args, 2);

    double diam = radius * 2.0;
    double max_d = (w < h) ? w : h;
    if (diam > max_d) diam = max_d;

    GfxVal rargs[6];
    double vals[6] = { x, y, w, h, diam, diam };
    for (int i = 0; i < 6; ++i) {
        gfx_val_init(&rargs[i]);
        rargs[i].vtype = 5U;
        rargs[i].data  = f64_to_u64(vals[i]);
    }
    gfx_invoke(iface, gfx, "drawRoundRect", rargs, 6);
    gfx_invoke(iface, gfx, "endFill", NULL, 0);
}

static void gfx_set_tf_html(void *iface, const GfxVal *tf, double x, double y, double w, double h, const char *html) {
    if (!gfx_is_obj(tf)) return;
    gfx_set_num(iface, tf, "x", x);
    gfx_set_num(iface, tf, "y", y);
    gfx_set_num(iface, tf, "width", w);
    gfx_set_num(iface, tf, "height", h);
    gfx_set_str(iface, tf, "htmlText", html);
    gfx_set_bool(iface, tf, "visible", 1);
}

/* ==================== 3D 手机显示树扫描（复刻实测偏移） ==================== */
static int gfx_node_children(void *node, void ***out_arr) {
    uint64_t p = (uint64_t)(uintptr_t)node;
    if (!is_valid_ptr(p)) return 0;
    uint64_t vt = *(const uint64_t *)(uintptr_t)p;
    if (vt != PS5_GFX_VT_CONTAINER_A && vt != PS5_GFX_VT_CONTAINER_B) return 0;

    uint64_t arr_p = *(const uint64_t *)(uintptr_t)(p + 0xD8ULL);
    uint32_t cnt   = *(const uint32_t *)(uintptr_t)(p + 0xE0ULL);
    if (cnt == 0U || cnt > 400U || !is_valid_ptr(arr_p)) return 0;
    *out_arr = (void **)(uintptr_t)arr_p;
    return (int)cnt;
}

static void *gfx_node_render_ptr(void *node) {
    uint64_t p = (uint64_t)(uintptr_t)node;
    if (!is_valid_ptr(p)) return NULL;
    uint64_t h = *(const uint64_t *)(uintptr_t)(p + 0x48ULL);
    if (!is_valid_ptr(h)) return NULL;
    uint32_t page_off = (uint32_t)(h & 0xFF8U);
    if (page_off < 0x30U) return NULL;
    uint64_t page = h & 0x7FFFFFFFF000ULL;
    uint64_t tbl  = *(const uint64_t *)(uintptr_t)(page + 0x20ULL);
    if (!is_valid_ptr(tbl)) return NULL;
    uint32_t idx  = (page_off - 0x30U) / 0x48U;
    uint64_t rn   = *(const uint64_t *)(uintptr_t)(tbl + (uint64_t)idx * 8ULL + 0x28ULL);
    return is_valid_ptr(rn) ? (void *)(uintptr_t)rn : NULL;
}

static int gfx_node_local_xform(void *node, float *sx, float *sy, float *tx, float *ty) {
    void *rn = gfx_node_render_ptr(node);
    if (!rn) return 0;
    *sx = *(const float *)((const uint8_t *)rn + 0x10U);
    *tx = *(const float *)((const uint8_t *)rn + 0x1CU) / 20.0f;
    *sy = *(const float *)((const uint8_t *)rn + 0x24U);
    *ty = *(const float *)((const uint8_t *)rn + 0x2CU) / 20.0f;
    return 1;
}

static int gfx_node_chain_visible(void *node) {
    void *cur = node;
    for (int depth = 0; depth < 24 && is_valid_ptr((uint64_t)(uintptr_t)cur); ++depth) {
        uint64_t vt = *(const uint64_t *)cur;
        if (vt == PS5_GFX_VT_CONTAINER_B) break;
        uint16_t flags = *(const uint16_t *)((const uint8_t *)cur + 0x6AU);
        if ((flags & (1U << 14)) == 0U) return 0;
        cur = *(void *const *)((const uint8_t *)cur + 0x38ULL);
    }
    return 1;
}

static void gfx_accumulate_world_xy(void *node, float *out_x, float *out_y) {
    void *chain[24];
    int n = 0;
    void *cur = node;
    while (n < 24 && is_valid_ptr((uint64_t)(uintptr_t)cur)) {
        uint64_t vt = *(const uint64_t *)cur;
        if (vt == PS5_GFX_VT_CONTAINER_B) break;
        chain[n++] = cur;
        cur = *(void *const *)((const uint8_t *)cur + 0x38ULL);
    }
    float cur_sx = 1.0f, cur_sy = 1.0f, cur_tx = 0.0f, cur_ty = 0.0f;
    for (int i = n - 1; i >= 0; --i) {
        float sx = 1.0f, sy = 1.0f, tx = 0.0f, ty = 0.0f;
        if (gfx_node_local_xform(chain[i], &sx, &sy, &tx, &ty)) {
            cur_tx = cur_tx + cur_sx * tx;
            cur_ty = cur_ty + cur_sy * ty;
            if (peo_fabsf(sx) > 0.01f && peo_fabsf(sx) < 20.0f) cur_sx *= sx;
            if (peo_fabsf(sy) > 0.01f && peo_fabsf(sy) < 20.0f) cur_sy *= sy;
        }
    }
    *out_x = cur_tx;
    *out_y = cur_ty;
}

static int is_leonida_running(void) {
    uint64_t slot_val = *(volatile uint64_t *)(uintptr_t)PS5_VA_GFX_ON_ACQ_VTBL;
    if (slot_val != PS5_VA_GFX_ON_ACQUIRE) return 1;
    return 0;
}

typedef struct HomeGridInfo {
    int   found;
    int   home_visible;
    int   tile_count;
    int   focus_idx;
    int   cols;
    int   slot1_idx;
    float slot_x;
    float slot_y;
    float slot2_x;
    float slot2_y;
    float tile_w;
    float tile_h;
    float screen_w;
    float screen_h;
} HomeGridInfo;

static void scan_phone_home(void *movie, HomeGridInfo *info) {
    peo_memset(info, 0, sizeof(*info));
    info->focus_idx = -1;
    info->cols      = 4;

    void *stage_node = *(void *const *)((const uint8_t *)movie + 0x58ULL);
    if (!is_valid_ptr((uint64_t)(uintptr_t)stage_node)) return;

    void *queue[128];
    int qh = 0, qt = 0;
    queue[qt++] = stage_node;

    void *best_tiles[48];
    int   best_cnt = 0;
    int   best_focus = -1;
    void *best_parent = NULL;

    int visited = 0;
    while (qh < qt && visited < 300) {
        void *cur = queue[qh++];
        visited++;
        void **arr = NULL;
        int n = gfx_node_children(cur, &arr);
        if (n <= 0) continue;

        int local_cnt = 0;
        int local_focus = -1;
        void *local_tiles[48];

        for (int i = 0; i < n && i < 64; ++i) {
            void *ch = arr[i * 2];
            if (!is_valid_ptr((uint64_t)(uintptr_t)ch)) continue;

            void **sub = NULL;
            int sn = gfx_node_children(ch, &sub);
            if (sn == 3 && local_cnt < 48) {
                void *c0 = sub[0];
                void *c1 = sub[2];
                if (is_valid_ptr((uint64_t)(uintptr_t)c0) && *(const uint64_t *)c0 != PS5_GFX_VT_CONTAINER_A) {
                    void **sub1 = NULL;
                    if (gfx_node_children(c1, &sub1) == 2) {
                        void *rn = gfx_node_render_ptr(c0);
                        if (rn && (*(const uint16_t *)((const uint8_t *)rn + 0x0AU) & 1U)) {
                            local_focus = local_cnt;
                        }
                        local_tiles[local_cnt++] = ch;
                        continue;
                    }
                }
            }
            if (sn > 0 && qt < 128 && *(const uint64_t *)ch == PS5_GFX_VT_CONTAINER_A) {
                queue[qt++] = ch;
            }
        }

        if (local_cnt >= 3 && local_cnt > best_cnt) {
            best_cnt    = local_cnt;
            best_focus  = local_focus;
            best_parent = cur;
            for (int k = 0; k < local_cnt; ++k) best_tiles[k] = local_tiles[k];
        }
    }

    if (best_cnt < 3 || !best_parent) return;

    info->found        = 1;
    info->home_visible = gfx_node_chain_visible(best_parent);
    info->tile_count   = best_cnt;
    info->focus_idx    = best_focus;

    float xs[16], ys[16];
    int m = best_cnt < 16 ? best_cnt : 16;
    for (int i = 0; i < m; ++i) {
        gfx_accumulate_world_xy(best_tiles[i], &xs[i], &ys[i]);
    }

    float dx = 0.0f, dy = 0.0f;
    int cols = 1;
    for (int i = 1; i < m; ++i) {
        if (peo_fabsf(ys[i] - ys[0]) < 18.0f) {
            cols++;
            if (dx <= 1.0f && xs[i] > xs[0] + 20.0f) dx = xs[i] - xs[0];
        } else {
            if (dy <= 1.0f && ys[i] > ys[0] + 20.0f) dy = ys[i] - ys[0];
            break;
        }
    }
    if (cols < 2 || cols > 5) cols = 4;
    if (dx < 40.0f) dx = 160.0f;
    if (dy < 40.0f) dy = dx * 1.12f;

    int extra_skip = is_leonida_running() ? 1 : 0;
    int slot_idx   = best_cnt + extra_skip;
    int col        = slot_idx % cols;
    int row        = slot_idx / cols;
    int slot2_idx  = slot_idx + 1;
    int col2       = slot2_idx % cols;
    int row2       = slot2_idx / cols;

    info->cols      = cols;
    info->slot1_idx = slot_idx;
    info->tile_w    = dx * 0.80f;
    info->tile_h    = dx * 0.80f;
    info->slot_x    = xs[0] + (float)col * dx;
    info->slot_y    = ys[0] + (float)row * dy;
    info->slot2_x   = xs[0] + (float)col2 * dx;
    info->slot2_y   = ys[0] + (float)row2 * dy;

    /* 按原版桌面图标左右对称留白反推 3D 手机真实可视玻璃宽高（实测约 510x906） */
    float est_w = xs[0] * 2.0f + (float)(cols - 1) * dx + info->tile_w;
    if (est_w < 360.0f || est_w > 900.0f) est_w = 510.0f;
    info->screen_w = est_w;
    info->screen_h = est_w * (16.0f / 9.0f);
}

/* ==================== 跨线程共享 UI 状态与事件队列 ==================== */
typedef struct PeoPhonePage {
    uint32_t revision;
    uint8_t  app_open;
    uint8_t  page;
    uint8_t  cursor;
    uint8_t  dirty;
    char title_buf[128];
    char sub_buf[160];
    char rows_buf[PHONE_APP_MAX_ROWS][192];
    char hint_buf[160];
    int  row_count;
} PeoPhonePage;

typedef struct PeoPhoneGfxObjs {
    void    *bound_movie;
    void    *bound_stage;
    void    *bound_iface;
    uint32_t drawn_revision;
    uint8_t  tile_attached;
    uint8_t  app_attached;
    int      valid;
    double   stage_w;
    double   stage_h;
    double   view_w;   /* 3D 手机真实可视玻璃宽度（由桌面图标网格实时校准，约 510） */
    double   view_h;   /* 3D 手机真实可视玻璃高度（约 906） */

    GfxVal root;
    GfxVal stage;

    /* 桌面圆形图标 1（VCPD 911）与图标 2（滴滴打人）及共用底部胶囊 */
    GfxVal tile_sprite;
    GfxVal tile_glow_shape, tile_glow_gfx;
    GfxVal tile_bg_shape,   tile_bg_gfx;
    GfxVal tile_label_tf;
    GfxVal tile2_glow_shape, tile2_glow_gfx;
    GfxVal tile2_bg_shape,   tile2_bg_gfx;
    GfxVal tile2_label_tf;
    GfxVal pill_bg_shape,   pill_bg_gfx;
    GfxVal pill_tf;

    /* 全屏 VCPD 手机应用页 */
    GfxVal app_sprite;
    GfxVal app_bg_shape,    app_bg_gfx;
    GfxVal app_hdr_shape,   app_hdr_gfx;
    GfxVal app_sel_shape,   app_sel_gfx;
    GfxVal app_title_tf;
    GfxVal app_sub_tf;
    GfxVal app_row_tf[PHONE_APP_MAX_ROWS];
    GfxVal app_hint_tf;
} PeoPhoneGfxObjs;

/* 脚本只写 g_ph；快照锁仅保护中间副本，调用引擎前必须释放。 */
static PeoPhonePage g_ph, g_display, g_render;
static PeoPhoneGfxObjs g_gfx;
static uint32_t g_gfx_lock, g_display_lock, g_pad_lock;
static uint32_t g_last_refresh_ms;

/* 控制位与代数一起发布。手柄只能用 CAS 改动同一代的图标焦点。 */
enum {
    UI_FOCUS_MASK = 3U,
    UI_OPEN = 4U,
    UI_PHONE = 8U,
    UI_NEXT = 16U,
    UI_FLAGS = UI_NEXT - 1U
};
static uint32_t g_ui;
static uint32_t g_evt_w, g_evt_r, g_events[PHONE_EVT_RING_SIZE];

/* 宽度上限由扫描器的 48 个图标、5 列决定，0 表示没有可用桌面。 */
typedef struct PhoneGrid {
    uint32_t ms;
    uint8_t count, cols, slot1;
    int8_t focus;
} PhoneGrid;
_Static_assert(sizeof(PhoneGrid) == sizeof(uint64_t), "atomic grid layout");
static uint64_t g_grid;

static PhoneGrid read_grid(void) {
    union { PhoneGrid grid; uint64_t bits; } v;
    v.bits = __atomic_load_n(&g_grid, __ATOMIC_ACQUIRE);
    return v.grid;
}

static void publish_grid(const HomeGridInfo *grid, uint32_t ms) {
    union { PhoneGrid grid; uint64_t bits; } v;
    v.grid.ms = ms;
    v.grid.count = (uint8_t)grid->tile_count;
    v.grid.cols = grid->home_visible ? (uint8_t)grid->cols : 0U;
    v.grid.slot1 = (uint8_t)grid->slot1_idx;
    v.grid.focus = (int8_t)grid->focus_idx;
    __atomic_store_n(&g_grid, v.bits, __ATOMIC_RELEASE);
}

static int grid_fresh(PhoneGrid grid, uint32_t now) {
    return grid.count && grid.cols && now - grid.ms < PHONE_FRESH_MS;
}

static int try_lock(uint32_t *lock) {
    return !__atomic_exchange_n(lock, 1U, __ATOMIC_ACQUIRE);
}

static void unlock(uint32_t *lock) {
    __atomic_store_n(lock, 0U, __ATOMIC_RELEASE);
}

static void set_focus(uint32_t state, unsigned focus) {
    uint32_t updated = (state & ~UI_FOCUS_MASK) | focus;
    (void)__atomic_compare_exchange_n(&g_ui, &state, updated, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
}

/* 只有手柄线程写入事件，脚本线程消费。状态切换后到达的旧事件靠代数丢弃。 */
static void phone_push_evt(uint32_t state, uint8_t evt) {
    uint32_t w = __atomic_load_n(&g_evt_w, __ATOMIC_RELAXED);
    if (w - __atomic_load_n(&g_evt_r, __ATOMIC_ACQUIRE) >= PHONE_EVT_RING_SIZE) return;
    g_events[w % PHONE_EVT_RING_SIZE] = (state & ~UI_FLAGS) | evt;
    __atomic_store_n(&g_evt_w, w + 1U, __ATOMIC_RELEASE);
}

static uint8_t phone_pop_evt(uint32_t state) {
    uint32_t r = __atomic_load_n(&g_evt_r, __ATOMIC_RELAXED);
    uint32_t end = __atomic_load_n(&g_evt_w, __ATOMIC_ACQUIRE);
    while (r != end) {
        uint32_t item = g_events[r % PHONE_EVT_RING_SIZE];
        __atomic_store_n(&g_evt_r, ++r, __ATOMIC_RELEASE);
        if (!((item ^ state) & ~UI_FLAGS)) return (uint8_t)(item & UI_FLAGS);
    }
    return PEO_UI_EVT_NONE;
}

/* 手柄线程私有状态。脚本无法直接清除此处的按住状态，故在代数切换时重置。 */
static int g_pad_primary_handle = -1;
static uint32_t g_pad_state, g_pad_prev_mask, g_pad_eat_held;
static int g_pad_eat_stick;
static uint32_t g_pad_last_ms;

#include "fpv_pad_input.h"
#include "duty_input.h"

static int str_contains(const char *hay, const char *needle) {
    if (!hay || !needle) return 0;
    size_t nlen = peo_strlen(needle);
    for (size_t i = 0; i < 160 && hay[i]; ++i) {
        size_t j = 0;
        while (j < nlen && i + j < 160 && hay[i + j] == needle[j]) j++;
        if (j == nlen) return 1;
    }
    return 0;
}

/* ==================== GFx 线程：单活跃槽 + 侵入式链表严格生命周期管理 ==================== */
static int gfx_detach(PeoPhoneGfxObjs *slot, GfxVal *sprite, uint8_t *attached) {
    if (!*attached) return 1;
    if (gfx_is_linked_obj(sprite)) {
        if (!slot->bound_iface || !gfx_is_linked_obj(&slot->root)) return 0;
        gfx_set_bool(slot->bound_iface, sprite, "visible", 0);
        if (!gfx_invoke(slot->bound_iface, &slot->root, "removeChild", sprite, 1)) return 0;
    } else if ((sprite->vtype & 0x40U) && sprite->p_next != UINT64_MAX) {
        return 0;
    }
    *attached = 0;
    return 1;
}

static int gfx_release_all_objects(PeoPhoneGfxObjs *slot) {
    /* 先从原 movie 的显示树移除两层，再逐一释放静态引用。
     * 中途失败保留绑定，下一次 GFx 回调重试，不能复用尚未摘链的地址。 */
    slot->valid = 0;
    int ok = gfx_detach(slot, &slot->app_sprite, &slot->app_attached);
    ok &= gfx_detach(slot, &slot->tile_sprite, &slot->tile_attached);
    if (!ok) return 0;
    ok &= gfx_val_release(&g_number_result);
    ok &= gfx_val_release(&slot->app_hint_tf);
    for (int i = 0; i < PHONE_APP_MAX_ROWS; ++i) {
        ok &= gfx_val_release(&slot->app_row_tf[i]);
    }
    ok &= gfx_val_release(&slot->app_sub_tf);
    ok &= gfx_val_release(&slot->app_title_tf);
    ok &= gfx_val_release(&slot->app_sel_gfx);
    ok &= gfx_val_release(&slot->app_sel_shape);
    ok &= gfx_val_release(&slot->app_hdr_gfx);
    ok &= gfx_val_release(&slot->app_hdr_shape);
    ok &= gfx_val_release(&slot->app_bg_gfx);
    ok &= gfx_val_release(&slot->app_bg_shape);
    ok &= gfx_val_release(&slot->app_sprite);

    ok &= gfx_val_release(&slot->pill_tf);
    ok &= gfx_val_release(&slot->pill_bg_gfx);
    ok &= gfx_val_release(&slot->pill_bg_shape);
    ok &= gfx_val_release(&slot->tile2_label_tf);
    ok &= gfx_val_release(&slot->tile2_bg_gfx);
    ok &= gfx_val_release(&slot->tile2_bg_shape);
    ok &= gfx_val_release(&slot->tile2_glow_gfx);
    ok &= gfx_val_release(&slot->tile2_glow_shape);
    ok &= gfx_val_release(&slot->tile_label_tf);
    ok &= gfx_val_release(&slot->tile_bg_gfx);
    ok &= gfx_val_release(&slot->tile_bg_shape);
    ok &= gfx_val_release(&slot->tile_glow_gfx);
    ok &= gfx_val_release(&slot->tile_glow_shape);
    ok &= gfx_val_release(&slot->tile_sprite);

    ok &= gfx_val_release(&slot->stage);
    ok &= gfx_val_release(&slot->root);

    if (!ok) return 0;
    slot->bound_movie    = NULL;
    slot->bound_stage    = NULL;
    slot->bound_iface    = NULL;
    slot->drawn_revision = 0U;
    return 1;
}

static PeoPhoneGfxObjs *gfx_ensure_slot(void *movie, void *stage_node, void *iface) {
    /* 若先前 movie 已被游戏销毁，Scaleform 析构会自动将 g_gfx.root 摘链（vtype 清零或 pNext=-1）；
     * 因此无需任何栈上临时 GfxVal，只需校验 bound_movie / bound_stage 及 g_gfx.root 仍在链表中存活！ */
    if (g_gfx.valid &&
        g_gfx.bound_movie == movie &&
        g_gfx.bound_iface == iface &&
        g_gfx.bound_stage == stage_node &&
        gfx_is_linked_obj(&g_gfx.root) &&
        gfx_is_linked_obj(&g_gfx.tile_sprite) &&
        gfx_is_linked_obj(&g_gfx.app_sprite)) {
        return &g_gfx;
    }

    PeoPhoneGfxObjs *slot = &g_gfx;
    /* 严禁直接 memset：先对所有仍挂在旧 movie 链表上的 GfxVal 执行原生 ObjectRelease 摘链 */
    if (!gfx_release_all_objects(slot) || phone_stopping(peo_ctrl())) return NULL;
    slot->bound_movie = movie;
    slot->bound_iface = iface;
    slot->bound_stage = stage_node;
    slot->stage_w     = 864.0;
    slot->stage_h     = 1536.0;
    slot->view_w      = 510.0;
    slot->view_h      = 906.0;

    if (!gfx_get_var(iface, &slot->root, "root") || !gfx_is_linked_obj(&slot->root)) {
        gfx_release_all_objects(slot);
        return NULL;
    }

    if (gfx_get_member(iface, &slot->root, "stage", &slot->stage) && gfx_is_obj(&slot->stage)) {
        double sw = 0.0, sh = 0.0;
        if (gfx_get_num(iface, &slot->stage, "stageWidth", &sw) && sw >= 300.0 && sw <= 2400.0) {
            slot->stage_w = sw;
        }
        if (gfx_get_num(iface, &slot->stage, "stageHeight", &sh) && sh >= 400.0 && sh <= 2600.0) {
            slot->stage_h = sh;
        }
    }

    /* 1. 创建桌面双圆形图标层（VCPD 911 + 滴滴打人，全部对象直接驻留静态全局 g_gfx） */
    if (!gfx_make_sprite(iface, &slot->root, &slot->tile_sprite)) goto fail;
    slot->tile_attached = 1;
    if (!gfx_make_shape(iface, &slot->tile_sprite, &slot->tile_glow_shape, &slot->tile_glow_gfx)) goto fail;
    if (!gfx_make_shape(iface, &slot->tile_sprite, &slot->tile_bg_shape, &slot->tile_bg_gfx)) goto fail;
    if (!gfx_make_textfield(iface, &slot->tile_sprite, &slot->tile_label_tf)) goto fail;
    if (!gfx_make_shape(iface, &slot->tile_sprite, &slot->tile2_glow_shape, &slot->tile2_glow_gfx)) goto fail;
    if (!gfx_make_shape(iface, &slot->tile_sprite, &slot->tile2_bg_shape, &slot->tile2_bg_gfx)) goto fail;
    if (!gfx_make_textfield(iface, &slot->tile_sprite, &slot->tile2_label_tf)) goto fail;
    if (!gfx_make_shape(iface, &slot->tile_sprite, &slot->pill_bg_shape, &slot->pill_bg_gfx)) goto fail;
    if (!gfx_make_textfield(iface, &slot->tile_sprite, &slot->pill_tf)) goto fail;
    gfx_set_bool(iface, &slot->tile_sprite, "visible", 0);

    /* 2. 创建全屏 VCPD 手机应用页层 */
    if (!gfx_make_sprite(iface, &slot->root, &slot->app_sprite)) goto fail;
    slot->app_attached = 1;
    if (!gfx_make_shape(iface, &slot->app_sprite, &slot->app_bg_shape, &slot->app_bg_gfx)) goto fail;
    if (!gfx_make_shape(iface, &slot->app_sprite, &slot->app_hdr_shape, &slot->app_hdr_gfx)) goto fail;
    if (!gfx_make_shape(iface, &slot->app_sprite, &slot->app_sel_shape, &slot->app_sel_gfx)) goto fail;
    if (!gfx_make_textfield(iface, &slot->app_sprite, &slot->app_title_tf)) goto fail;
    if (!gfx_make_textfield(iface, &slot->app_sprite, &slot->app_sub_tf)) goto fail;
    for (int i = 0; i < PHONE_APP_MAX_ROWS; ++i) {
        if (!gfx_make_textfield(iface, &slot->app_sprite, &slot->app_row_tf[i])) goto fail;
    }
    if (!gfx_make_textfield(iface, &slot->app_sprite, &slot->app_hint_tf)) goto fail;
    gfx_set_bool(iface, &slot->app_sprite, "visible", 0);

    if (phone_stopping(peo_ctrl())) goto fail;
    slot->valid = 1;
    return slot;

fail:
    gfx_release_all_objects(slot);
    return NULL;
}

static void gfx_render_frame(PeoPhoneGfxObjs *slot, void *iface, const HomeGridInfo *grid, uint32_t state) {
    if ((state & UI_OPEN) && try_lock(&g_display_lock)) {
        if (g_render.revision != g_display.revision) g_render = g_display;
        unlock(&g_display_lock);
    }
    if (grid->found && grid->screen_w >= 360.0f && grid->screen_w <= 900.0f) {
        slot->view_w = (double)grid->screen_w;
        slot->view_h = (double)grid->screen_h;
    }
    double sw = slot->view_w;
    double sh = slot->view_h;

    /* 1. 主桌面双圆形原生图标（图标1=警蓝 VCPD 911，图标2=黑红 滴滴打人） */
    int calling   = mod_interact_is_calling();
    int show_tile = (!calling && grid->found && grid->home_visible && !(state & UI_OPEN)) ? 1 : 0;
    gfx_set_bool(iface, &slot->tile_sprite, "visible", show_tile);
    if (show_tile) {
        double tw = grid->tile_w;
        if (tw < 60.0) tw = 82.0;
        if (tw > 180.0) tw = 120.0;

        /* 图标 1: VCPD 911 */
        double tx1 = grid->slot_x;
        double ty1 = grid->slot_y;
        if (tx1 < 8.0 || tx1 + tw > sw - 8.0) tx1 = sw * 0.30;
        if (ty1 < 40.0 || ty1 + tw > sh - 60.0) ty1 = sh * 0.62;

        int f1 = ((state & UI_FOCUS_MASK) == 1U) ? 1 : 0;
        double cx1 = tx1 + tw * 0.50;
        double cy1 = ty1 + tw * 0.50;
        double r1  = tw * (f1 ? 0.53 : 0.49);

        gfx_set_bool(iface, &slot->tile_glow_shape, "visible", 1);
        if (f1) {
            gfx_draw_circle(iface, &slot->tile_glow_gfx, 0xFFFFFFU, 0.92, cx1, cy1, r1 * 1.15, 1);
        } else {
            gfx_draw_circle(iface, &slot->tile_glow_gfx, 0x000000U, 0.28, cx1, cy1 + 2.5, r1 * 1.02, 1);
        }
        gfx_draw_circle(iface, &slot->tile_bg_gfx, f1 ? 0x2563EBU : 0x102E6EU, 0.98, cx1, cy1, r1, 1);
        gfx_draw_circle(iface, &slot->tile_bg_gfx, f1 ? 0x1D4ED8U : 0x163E8FU, 1.0,  cx1, cy1, r1 * 0.86, 0);

        char t_html[180];
        int fsz1 = (int)(tw * (f1 ? 0.27 : 0.24));
        if (fsz1 < 16) fsz1 = 16;
        peo_snprintf(t_html, sizeof(t_html),
                     "<p align='center'><font face='$font14' size='%d' color='#FFFFFF'><b>VCPD</b></font><br>"
                     "<font face='$font14' size='%d' color='#BFDBFE'>911</font></p>",
                     fsz1, (fsz1 * 2) / 3);
        gfx_set_tf_html(iface, &slot->tile_label_tf, cx1 - r1, cy1 - r1 * 0.54, r1 * 2.0, r1 * 1.28, t_html);

        /* 图标 2: 滴滴打人（紧接 VCPD 右侧或自动换行下一格） */
        double tx2 = grid->slot2_x;
        double ty2 = grid->slot2_y;
        if (tx2 < 8.0 || tx2 + tw > sw - 8.0) tx2 = tx1 + tw * 1.22;
        if (ty2 < 40.0 || ty2 + tw > sh - 60.0) ty2 = ty1;

        int f2 = ((state & UI_FOCUS_MASK) == 2U) ? 1 : 0;
        double cx2 = tx2 + tw * 0.50;
        double cy2 = ty2 + tw * 0.50;
        double r2  = tw * (f2 ? 0.53 : 0.49);

        gfx_set_bool(iface, &slot->tile2_glow_shape, "visible", 1);
        if (f2) {
            gfx_draw_circle(iface, &slot->tile2_glow_gfx, 0xFFFFFFU, 0.92, cx2, cy2, r2 * 1.15, 1);
        } else {
            gfx_draw_circle(iface, &slot->tile2_glow_gfx, 0x000000U, 0.28, cx2, cy2 + 2.5, r2 * 1.02, 1);
        }
        gfx_draw_circle(iface, &slot->tile2_bg_gfx, f2 ? 0xDC2626U : 0x7F1D1DU, 0.98, cx2, cy2, r2, 1);
        gfx_draw_circle(iface, &slot->tile2_bg_gfx, f2 ? 0xB91C1CU : 0x450A0AU, 1.0,  cx2, cy2, r2 * 0.86, 0);

        int fsz2 = (int)(tw * (f2 ? 0.25 : 0.22));
        if (fsz2 < 15) fsz2 = 15;
        peo_snprintf(t_html, sizeof(t_html),
                     "<p align='center'><font face='$font14' size='%d' color='#FFFFFF'><b>滴滴</b></font><br>"
                     "<font face='$font14' size='%d' color='#FECACA'><b>打人</b></font></p>",
                     fsz2, fsz2);
        gfx_set_tf_html(iface, &slot->tile2_label_tf, cx2 - r2, cy2 - r2 * 0.58, r2 * 2.0, r2 * 1.32, t_html);

        /* 聚焦任一自定义图标时，在底部居中显示两头半圆胶囊应用名 */
        int any_f = (f1 || f2) ? 1 : 0;
        gfx_set_bool(iface, &slot->pill_bg_shape, "visible", any_f);
        gfx_set_bool(iface, &slot->pill_tf, "visible", any_f);
        if (any_f) {
            double pw = sw * 0.48;
            double ph = 46.0;
            double px = (sw - pw) * 0.5;
            double py = sh * 0.83;
            uint32_t pill_rgb = f2 ? 0x2A0A0AU : 0x0B1930U;
            const char *pill_txt = f2
                ? "<p align='center'><font face='$font14' size='24' color='#FFFFFF'><b>滴滴打人</b></font></p>"
                : "<p align='center'><font face='$font14' size='24' color='#FFFFFF'><b>VCPD 911</b></font></p>";
            gfx_draw_rrect(iface, &slot->pill_bg_gfx, pill_rgb, 0.92, px, py, pw, ph, ph * 0.5);
            gfx_set_tf_html(iface, &slot->pill_tf, px, py + 8.0, pw, ph - 8.0, pill_txt);
        }
    }

    /* 2. 全屏 3D 手机应用页面绘制（蓝=VCPD/PEO，红黑=滴滴打人） */
    int show_app = (!calling && (state & UI_OPEN) && grid->found && grid->home_visible && g_render.app_open) ? 1 : 0;
    gfx_set_bool(iface, &slot->app_sprite, "visible", show_app);
    if (show_app && g_render.revision != slot->drawn_revision) {
        slot->drawn_revision = g_render.revision;

        int is_gang = g_render.page == 2U;
        uint32_t bg_rgb   = is_gang ? 0x16090BU : 0x081326U;
        uint32_t hdr_rgb  = is_gang ? 0x991B1BU : 0x1E40AFU;
        uint32_t sel_rgb  = is_gang ? 0xDC2626U : 0x2563EBU;
        const char *sub_c = is_gang ? "#FECACA" : "#BFDBFE";
        const char *hnt_c = is_gang ? "#FCA5A5" : "#93C5FD";

        double pad   = sw * 0.035;
        double pw    = sw - pad * 2.0;
        double py    = sh * 0.095;
        double ph    = sh * 0.875;
        double px    = pad;
        double hdrh  = ph * 0.140;
        double footh = ph * 0.072;
        double rowh  = (ph - hdrh - footh - 16.0) / (double)PHONE_APP_MAX_ROWS;
        double list_y = py + hdrh + 8.0;
        int    tf_sz = (int)(sw * 0.039);
        if (tf_sz < 15) tf_sz = 15;
        if (tf_sz > 22) tf_sz = 22;

        gfx_draw_rrect(iface, &slot->app_bg_gfx,  bg_rgb,  0.96, px, py, pw, ph,   22.0);
        gfx_draw_rrect(iface, &slot->app_hdr_gfx, hdr_rgb, 1.0,  px, py, pw, hdrh, 22.0);

        char html[320];
        peo_snprintf(html, sizeof(html),
                     "<p align='center'><font face='$font14' size='%d' color='#FFFFFF'><b>%s</b></font></p>",
                     tf_sz + 4, g_render.title_buf);
        gfx_set_tf_html(iface, &slot->app_title_tf, px + 8.0, py + hdrh * 0.12, pw - 16.0, hdrh * 0.50, html);

        peo_snprintf(html, sizeof(html),
                     "<p align='center'><font face='$font14' size='%d' color='%s'>%s</font></p>",
                     tf_sz - 4, sub_c, g_render.sub_buf);
        gfx_set_tf_html(iface, &slot->app_sub_tf, px + 8.0, py + hdrh * 0.58, pw - 16.0, hdrh * 0.38, html);

        int cur = (int)g_render.cursor;
        if (cur < 0) cur = 0;
        if (cur >= g_render.row_count && g_render.row_count > 0) cur = g_render.row_count - 1;
        gfx_draw_rrect(iface, &slot->app_sel_gfx, sel_rgb, 0.94,
                       px + 10.0, list_y + (double)cur * rowh, pw - 20.0, rowh - 5.0, 14.0);

        for (int i = 0; i < PHONE_APP_MAX_ROWS; ++i) {
            if (i < g_render.row_count) {
                const char *col = (i == cur) ? "#FFFFFF" : "#CBD5E1";
                const char *pre = (i == cur) ? "&gt; " : "  ";
                peo_snprintf(html, sizeof(html),
                             "<font face='$font14' size='%d' color='%s'>%s%s</font>",
                             tf_sz, col, pre, g_render.rows_buf[i]);
                gfx_set_tf_html(iface, &slot->app_row_tf[i],
                                px + 18.0, list_y + (double)i * rowh + rowh * 0.20,
                                pw - 36.0, rowh, html);
            } else {
                gfx_set_bool(iface, &slot->app_row_tf[i], "visible", 0);
            }
        }

        peo_snprintf(html, sizeof(html),
                     "<p align='center'><font face='$font14' size='%d' color='%s'>%s</font></p>",
                     tf_sz - 5, hnt_c, g_render.hint_buf);
        gfx_set_tf_html(iface, &slot->app_hint_tf, px + 8.0, py + ph - footh + 4.0, pw - 16.0, footh, html);
    }
}

__attribute__((visibility("default")))
void peo_on_gfx_acquire(void *movie_wrapper) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC || ctrl->version != PEO_CTRL_VERSION) return;
    if (__atomic_load_n(&ctrl->gfx_cleanup_done, __ATOMIC_ACQUIRE) || !try_lock(&g_gfx_lock)) return;
    uint32_t state = __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE);
    if (phone_stopping(ctrl)) goto done;
    if (!(state & UI_PHONE)) {
        if (g_gfx.bound_movie) gfx_release_all_objects(&g_gfx);
        goto done;
    }
    if (!is_valid_ptr((uint64_t)(uintptr_t)movie_wrapper)) goto done;

    void *movie = *(void *const *)((const uint8_t *)movie_wrapper + 0xC0ULL);
    if (!is_valid_ptr((uint64_t)(uintptr_t)movie)) goto done;

    void *def = *(void *const *)((const uint8_t *)movie + 0x48ULL);
    if (!is_valid_ptr((uint64_t)(uintptr_t)def)) goto done;

    const char *path = *(const char *const *)((const uint8_t *)def + 0x68ULL);
    if (!is_valid_ptr((uint64_t)(uintptr_t)path)) goto done;

    if (!str_contains(path, ",1379793,")) goto done;

    void *iface = *(void *const *)((const uint8_t *)movie + 0x18ULL);
    if (!is_valid_ptr((uint64_t)(uintptr_t)iface)) goto done;

    void *stage_node = *(void *const *)((const uint8_t *)movie + 0x58ULL);
    if (!is_valid_ptr((uint64_t)(uintptr_t)stage_node)) goto done;

    /* 先扫描图标网格，彻底忽略后台没有桌面网格的次级手机 movie 实例，杜绝闪烁与状态覆盖 */
    HomeGridInfo grid;
    scan_phone_home(movie, &grid);

    if (!grid.found && (!g_gfx.valid || movie != g_gfx.bound_movie || stage_node != g_gfx.bound_stage)) {
        goto done;
    }

    if (phone_stopping(ctrl) || ((state ^ __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE)) & ~UI_FLAGS)) goto done;
    PeoPhoneGfxObjs *slot = gfx_ensure_slot(movie, stage_node, iface);
    if (!slot) {
        __atomic_store_n(&g_grid, 0U, __ATOMIC_RELEASE);
        goto done;
    }
    if (phone_stopping(ctrl)) goto done;
    gfx_render_frame(slot, iface, &grid, state);
    publish_grid(&grid, peo_game_time_ms());
    if ((state ^ __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE)) & ~UI_FLAGS) {
        __atomic_store_n(&g_grid, 0U, __ATOMIC_RELEASE);
    }

done:
    /* 即使关手机后只收到其他 movie 的回调，也能在 GFx 线程完成清理。 */
    if (!phone_stopping(ctrl)) {
        unlock(&g_gfx_lock);
        /* 关闭信号可能恰好在检查与解锁之间到达，脚本当时拿不到锁。 */
        if (!phone_stopping(ctrl) || !try_lock(&g_gfx_lock)) return;
    }
    if (gfx_release_all_objects(&g_gfx)) {
        __atomic_store_n(&g_grid, 0U, __ATOMIC_RELEASE);
        __atomic_store_n(&ctrl->gfx_cleanup_done, 1U, __ATOMIC_RELEASE);
    }
    unlock(&g_gfx_lock);
}

/* 只接受相邻的可见格。slot1 已包含其他应用占位，不能再用原版图标数代替。 */
static unsigned adjacent_tile(PhoneGrid grid, uint32_t edge) {
    if (!grid.cols || grid.focus < 0 || grid.focus >= grid.count || grid.slot1 < grid.count) return 0U;
    int fi = grid.focus;
    if ((edge & PAD_BTN_RIGHT) && fi + 1 == grid.slot1 && grid.slot1 % grid.cols) return 1U;
    if (edge & PAD_BTN_DOWN) {
        int below = fi + grid.cols;
        if (below == grid.slot1) return 1U;
        if (below == grid.slot1 + 1) return 2U;
    }
    return 0U;
}

static void process_pad(int handle, uint8_t *raw, uint32_t state) {
    uint32_t cur;
    peo_memcpy(&cur, raw, sizeof(cur));
    uint32_t mask = cur & PAD_ALL_NAV_MASK;
    uint32_t stick = 0U;
    if (raw[4] < 48U) stick |= PAD_BTN_LEFT;
    else if (raw[4] > 208U) stick |= PAD_BTN_RIGHT;
    if (raw[5] < 48U) stick |= PAD_BTN_UP;
    else if (raw[5] > 208U) stick |= PAD_BTN_DOWN;
    mask |= stick;

    uint32_t generation = state & ~UI_FLAGS;
    uint32_t now = peo_game_time_ms();
    if (g_pad_primary_handle >= 0 &&
        (g_pad_state != generation || now - g_pad_last_ms >= PHONE_FRESH_MS))
        fpv_pad_lost();
    if (g_pad_state != generation || g_pad_primary_handle < 0 ||
        (handle != g_pad_primary_handle && now - g_pad_last_ms >= PHONE_FRESH_MS)) {
        __atomic_store_n(&g_duty_mask, 0U, __ATOMIC_RELEASE);
        g_pad_state = generation;
        g_pad_primary_handle = handle;
        g_pad_prev_mask = mask;
        g_pad_eat_held = 0U;
        g_pad_eat_stick = 0;
    }
    if (handle != g_pad_primary_handle) return;
    g_pad_last_ms = now;
    /* Publish physical buttons only. A stick can move the player while
     * the menu is open and must never start a hold or change selection. */
    duty_publish_sample(cur, now);
    PhoneGrid grid = read_grid();
    int on_phone = (state & UI_PHONE) && grid_fresh(grid, now);
    uint32_t edge = mask & ~g_pad_prev_mask;
    g_pad_prev_mask = mask;
    uint32_t eat = 0U;
    int zero_stick = 0;
    int calling = mod_interact_is_calling();
    uint64_t fpv = __atomic_load_n(&g_fpv_command, __ATOMIC_ACQUIRE);
    if (calling) {
        g_pad_eat_held &= cur & PAD_BTN_CROSS;
        eat = g_pad_eat_held;
        g_pad_eat_stick = 0;
    } else if (on_phone) {
        g_pad_eat_held &= mask;
        if (!stick) g_pad_eat_stick = 0;
        eat = g_pad_eat_held;
        zero_stick = g_pad_eat_stick;
        unsigned focus = state & UI_FOCUS_MASK;
        if (state & UI_OPEN) {
            eat = PAD_ALL_NAV_MASK;
            zero_stick = 1;
            uint8_t evt = PEO_UI_EVT_NONE;
            if (edge & PAD_BTN_CIRCLE) evt = PEO_UI_EVT_CANCEL;
            else if (edge & PAD_BTN_UP) evt = PEO_UI_EVT_UP;
            else if (edge & PAD_BTN_DOWN) evt = PEO_UI_EVT_DOWN;
            else if (edge & PAD_BTN_LEFT) evt = PEO_UI_EVT_LEFT;
            else if (edge & PAD_BTN_RIGHT) evt = PEO_UI_EVT_RIGHT;
            else if (edge & PAD_BTN_CROSS) evt = PEO_UI_EVT_ACCEPT;
            if (evt) phone_push_evt(state, evt);
        } else if (focus) {
            eat = PAD_ALL_NAV_MASK;
            zero_stick = 1;
            int wrap = (grid.slot1 + 1) % grid.cols == 0;
            if (edge & PAD_BTN_CROSS) {
                phone_push_evt(state, focus == 1 ? PEO_UI_EVT_OPEN : PEO_UI_EVT_GANG);
            } else if (focus == 1 && ((edge & PAD_BTN_RIGHT) || (wrap && (edge & PAD_BTN_DOWN)))) {
                set_focus(state, 2U);
            } else if (focus == 2 && (edge & PAD_BTN_LEFT)) {
                set_focus(state, 1U);
            } else if (edge & (PAD_BTN_CIRCLE | PAD_BTN_UP | PAD_BTN_LEFT)) {
                set_focus(state, 0U);
            }
        } else {
            unsigned next = adjacent_tile(grid, edge);
            if (next) {
                set_focus(state, next);
                eat |= edge & (PAD_BTN_RIGHT | PAD_BTN_DOWN);
                if (stick & eat) zero_stick = 1;
            }
        }
        g_pad_eat_held |= eat & mask;
        if (stick && zero_stick) g_pad_eat_stick = 1;
    } else {
        g_pad_eat_held &= cur;
        g_pad_eat_stick = 0;
        uint32_t quick = fpv_masks_shortcut(fpv, now) ? 0U :
                         vcpd_quick_pad(cur, edge, (cur & PAD_BTN_L2) || raw[8] > 128U, now);
        g_pad_eat_held |= quick & cur;
        eat = g_pad_eat_held;
    }
    if (phone_stopping(peo_ctrl()) || ((state ^ __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE)) & ~UI_FLAGS)) return;
    eat |= fpv_pad_capture(fpv, now, cur, raw, calling || on_phone || (state & UI_OPEN));
    if (!calling && !on_phone && !(state & UI_OPEN) && !(uint8_t)fpv && !fpv_quick_busy(now))
        eat |= duty_capture_mask(now);
    if (eat & cur) {
        cur &= ~eat;
        peo_memcpy(raw, &cur, sizeof(cur));
    }
    if (zero_stick) raw[4] = raw[5] = 0x80U;
}

__attribute__((visibility("default")))
int peo_on_pad_read_state(int handle, void *pad_data) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !ctrl->orig_pad_read_state) return -1;
    typedef int (*OrigPadFn)(int, void *);
    int rc = ((OrigPadFn)(uintptr_t)ctrl->orig_pad_read_state)(handle, pad_data);
    if (ctrl->magic != PEO_CTRL_MAGIC || ctrl->version != PEO_CTRL_VERSION ||
        phone_stopping(ctrl) || !try_lock(&g_pad_lock)) return rc;
    uint32_t state = __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE);
    if (rc != 0 || !pad_data) {
        if (handle == g_pad_primary_handle) {
            fpv_pad_lost();
            __atomic_store_n(&g_duty_sample, 0U, __ATOMIC_RELEASE);
            __atomic_store_n(&g_duty_mask, 0U, __ATOMIC_RELEASE);
            g_pad_primary_handle = -1;
        }
    } else if ((state & UI_PHONE) || __atomic_load_n(&g_panel_sampling, __ATOMIC_ACQUIRE) ||
               __atomic_load_n(&g_quick_input, __ATOMIC_ACQUIRE) ||
               (uint8_t)__atomic_load_n(&g_fpv_command, __ATOMIC_ACQUIRE)) {
        process_pad(handle, pad_data, state);
    }
    unlock(&g_pad_lock);
    return rc;
}

/* ==================== 脚本线程：页面内容构造与事件消费 ==================== */
static void format_reinforce_label(uint8_t val, char *buf, size_t cap, int zh) {
    if (val == 255U) {
        peo_strlcpy(buf, zh ? "无限" : "Unlimited", cap);
    } else if (val == 0U) {
        peo_strlcpy(buf, zh ? "不增援" : "None", cap);
    } else {
        peo_snprintf(buf, cap, zh ? "%u轮" : "%u", (unsigned)val);
    }
}

static void rebuild_page_text(const PeoFrameCtx *ctx, const PeoConfig *cfg) {
    int zh = peo_language_chinese();
    uint8_t stars = mod_callvcpd_get_selected_stars();
    uint8_t scan_ov = mod_callvcpd_get_scanner_override();
    const char *scan_s = (scan_ov == 1) ? (zh ? "强制开" : "On")
                       : (scan_ov == 2) ? (zh ? "强制关" : "Off")
                       : (zh ? "自动" : "Auto");
    const char *mode_s = cfg->vcpd_dispatch_mode ? (zh ? "蓝圈0星" : "Area search") : (zh ? "直接通缉" : "Player wanted");

    if (g_ph.page == 0) {
        uint16_t ci = mod_callvcpd_get_crime_index();
        const PeoCrimeEntry *ce = peo_crime_entry(ci);
        static const char *const category[] = {
            "Violence", "Theft", "Vehicles", "Weapons", "Public order", "Other"
        };
        char reinf_s[24];
        format_reinforce_label(cfg->vcpd_max_reinforce, reinf_s, sizeof(reinf_s), zh);

        peo_strlcpy(g_ph.title_buf, (zh ? "VCPD 911 警务调度" : "VCPD 911 Dispatch"), sizeof(g_ph.title_buf));
        peo_snprintf(g_ph.sub_buf, sizeof(g_ph.sub_buf),
                     (zh ? "蓝圈:%u  锚点:%u  大类:%s" : "Cases %u   Areas %u   %s"),
                     ctx->active_incidents, mod_callvcpd_active_anchor_count(), zh ? ce->cat_name : category[ce->cat_id]);

        peo_snprintf(g_ph.rows_buf[0], sizeof(g_ph.rows_buf[0]), (zh ? "报警星级:  [ %u 星 ]" : "Level  [ %u ]"), (unsigned)stars);
        peo_snprintf(g_ph.rows_buf[1], sizeof(g_ph.rows_buf[1]), (zh ? "罪(%u/120): %s" : "%u/120  %s"), (unsigned)(ci + 1U), vcpd_crime_name(ci, !zh));
        peo_snprintf(g_ph.rows_buf[2], sizeof(g_ph.rows_buf[2]), (zh ? "警察增援:  [ %s ]" : "Backup  [ %s ]"), reinf_s);
        peo_strlcpy(g_ph.rows_buf[3], (zh ? "上报警情 (普通报警)" : "Report incident"), sizeof(g_ph.rows_buf[3]));
        peo_strlcpy(g_ph.rows_buf[4], (zh ? "撤回本次报警与锚点" : "Withdraw report"), sizeof(g_ph.rows_buf[4]));
        peo_snprintf(g_ph.rows_buf[5], sizeof(g_ph.rows_buf[5]), (zh ? "报警模式:  [ %s ]" : "Response  [ %s ]"), mode_s);
        peo_snprintf(g_ph.rows_buf[6], sizeof(g_ph.rows_buf[6]), (zh ? "非玩家无线电: [ %s ]" : "Dispatch radio  [ %s ]"), scan_s);
        peo_strlcpy(g_ph.rows_buf[7], (zh ? "PEO 增强模块与开关  [进入]" : "PEO settings"), sizeof(g_ph.rows_buf[7]));
        g_ph.row_count = 8;
        const char *hint = cfg->vcpd_fake_call_enabled ? (zh ? "AI爽窥按住R1分析  叉键举报  方块键滴滴" : "WAiNK  Hold R1  × Report  □ Gang") : (zh ? "请先在模块开关开启AI爽窥举报" : "Enable WAiNK reports in settings");
        if (ctx->player_on_duty && cfg->vcpd_fake_call_enabled)
            hint = zh ? "执勤中  按住R1分析  叉键举报" : "On duty  Hold R1  × Report";
        if (g_ph.cursor == 1) hint = (zh ? "左右选罪名  叉键切换大类" : "←→ Crime   × Category");
        if (g_ph.cursor == 3) hint = (zh ? "叉键普通报警  圆圈键退出" : "× Call   ○ Exit");
        if (g_ph.cursor == 4) hint = (zh ? "叉键撤回报警  圆圈键退出" : "× Withdraw   ○ Exit");
        if (g_ph.cursor == 7) hint = (zh ? "向右或叉键进入  圆圈键退出" : "→ or × Open   ○ Exit");
        peo_strlcpy(g_ph.hint_buf, hint, sizeof(g_ph.hint_buf));
    } else if (g_ph.page == 1) {
        peo_strlcpy(g_ph.title_buf, (zh ? "PEO 模块总控" : "PEO settings"), sizeof(g_ph.title_buf));
        peo_snprintf(g_ph.sub_buf, sizeof(g_ph.sub_buf),
                     (zh ? "追捕:%u  逮捕:%u  补丁:%u/3" : "Chases %u   Arrests %u   Patches %u/3"),
                     mod_pursuit_active_count(), mod_arrest_active_count(),
                     (unsigned)peo_ctrl()->tel.arrest_patches_applied);

        peo_snprintf(g_ph.rows_buf[0], sizeof(g_ph.rows_buf[0]), (zh ? "AI爽窥举报: [ %s ]" : "WAiNK reports  [ %s ]"), cfg->vcpd_fake_call_enabled ? (zh ? "开" : "On") : (zh ? "关" : "Off"));
        peo_snprintf(g_ph.rows_buf[1], sizeof(g_ph.rows_buf[1]), (zh ? "路人目击报警:  [ %s ]" : "Witness reports  [ %s ]"), cfg->crime_enabled ? (zh ? "开" : "On") : (zh ? "关" : "Off"));
        peo_snprintf(g_ph.rows_buf[2], sizeof(g_ph.rows_buf[2]), (zh ? "警用AI接敌修复: [ %s ]" : "Police response  [ %s ]"), cfg->ai_enabled ? (zh ? "开" : "On") : (zh ? "关" : "Off"));
        peo_snprintf(g_ph.rows_buf[3], sizeof(g_ph.rows_buf[3]), (zh ? "据点警匪冲突:  [ %s ]" : "Hideout battles  [ %s ]"), cfg->ai_hideout_cop_conflict ? (zh ? "开" : "On") : (zh ? "关" : "Off"));
        peo_snprintf(g_ph.rows_buf[4], sizeof(g_ph.rows_buf[4]), (zh ? "逃犯追捕升星:  [ %s ]" : "Escalation  [ %s ]"), cfg->pursuit_enabled ? (zh ? "开" : "On") : (zh ? "关" : "Off"));
        peo_snprintf(g_ph.rows_buf[5], sizeof(g_ph.rows_buf[5]), (zh ? "非致命抓捕押送: [ %s ]" : "Arrests  [ %s ]"), cfg->arrest_enabled ? (zh ? "开" : "On") : (zh ? "关" : "Off"));
        peo_snprintf(g_ph.rows_buf[6], sizeof(g_ph.rows_buf[6]), (zh ? "任务自动暂停:  [ %s ]" : "Mission pause  [ %s ]"), cfg->mission_guard_enabled ? (zh ? "开" : "On") : (zh ? "关" : "Off"));
        g_ph.row_count = 7;
        peo_strlcpy(g_ph.hint_buf,
                    (zh ? "上下选  左右或叉键切换  圆圈键返回" : "↑↓ Select   ←→ Toggle   ○ Back"), sizeof(g_ph.hint_buf));
    } else {
        static const char *const k_veh_names[4] = { "帮派默认", "面包车", "摩托车", "黑帮车" };
        int wt = peo_gang_weapon_tier(cfg->gang_weapon_tier);
        uint8_t vs = (cfg->gang_vehicle_style <= 3U) ? cfg->gang_vehicle_style : 0U;

        int active = mod_gang_hit_order_id() != 0;
        int current = active ? mod_gang_hit_faction() : 0;
        peo_snprintf(g_ph.title_buf, sizeof(g_ph.title_buf), "滴滴打人  %s",
                     current ? peo_gang_faction_name(current) : "帮派支援");
        int phase = mod_gang_hit_order_phase();
        if (active)
            peo_snprintf(g_ph.sub_buf, sizeof(g_ph.sub_buf), "%s  第%u波  %u人",
                         peo_gang_phase_name(phase), mod_gang_hit_current_wave(), mod_gang_hit_active_members());
        else if (!cfg->gang_enabled)
            peo_strlcpy(g_ph.sub_buf, "帮派支援已关闭", sizeof(g_ph.sub_buf));
        else if (phase == PEO_GANG_PHASE_DONE)
            peo_strlcpy(g_ph.sub_buf, peo_gang_phase_name(phase), sizeof(g_ph.sub_buf));
        else
            peo_strlcpy(g_ph.sub_buf, "长按方向键上开AI爽窥  按住R1分析", sizeof(g_ph.sub_buf));

        peo_snprintf(g_ph.rows_buf[0], sizeof(g_ph.rows_buf[0]), "滴滴打人开关:  [ %s ]", cfg->gang_enabled ? "开" : "关");
        peo_snprintf(g_ph.rows_buf[1], sizeof(g_ph.rows_buf[1]), "每波帮派人数:  [ %u 人 ]", (unsigned)cfg->gang_wave_size);
        peo_snprintf(g_ph.rows_buf[2], sizeof(g_ph.rows_buf[2]), "最多增援轮数:  [ %u 轮 ]", (unsigned)cfg->gang_max_reinforce);
        peo_snprintf(g_ph.rows_buf[3], sizeof(g_ph.rows_buf[3]), "队伍预设:  [ %s ]", peo_gang_weapon_name(wt));
        peo_snprintf(g_ph.rows_buf[4], sizeof(g_ph.rows_buf[4]), "选择帮派:  [ %s ]",
                     peo_gang_faction_name(cfg->gang_faction));
        peo_snprintf(g_ph.rows_buf[5], sizeof(g_ph.rows_buf[5]), "车辆偏好:  [ %s ]",
                     !vs && cfg->gang_air_support ? "默认+空中火力" : k_veh_names[vs]);
        peo_snprintf(g_ph.rows_buf[6], sizeof(g_ph.rows_buf[6]), "占点范围:  [ %u 米 ]",
                     (unsigned)cfg->gang_hold_radius);
        peo_strlcpy(g_ph.rows_buf[7],
                    phase == PEO_GANG_PHASE_HOLDING ? "下达占点撤退命令" :
                    (active && (phase == PEO_GANG_PHASE_LEAVING || phase == PEO_GANG_PHASE_RESOLVED || phase == PEO_GANG_PHASE_SUPPORT))
                        ? "立即清场撤回帮派" : "撤回全部帮派与车辆",
                    sizeof(g_ph.rows_buf[7]));
        g_ph.row_count = 8;
        if (g_ph.cursor == 4) {
            peo_strlcpy(g_ph.hint_buf, peo_gang_faction_description(cfg->gang_faction), sizeof(g_ph.hint_buf));
            if (wt == PEO_GANG_TEAM_FACTION && !active && cfg->gang_enabled)
                peo_strlcpy(g_ph.sub_buf, peo_gang_team_loadout(wt, cfg->gang_faction)->description,
                            sizeof(g_ph.sub_buf));
        } else if (g_ph.cursor == 5) {
            peo_strlcpy(g_ph.hint_buf, vs ? "手选车型仅出动地面队伍" :
                        cfg->gang_air_support ? "仅限加迪亚兄弟或黑蛾帮，注意误伤" : "随帮派选车，按左启用空中火力（实验）",
                        sizeof(g_ph.hint_buf));
        } else if (g_ph.cursor == 1 || g_ph.cursor == 3 || (g_ph.cursor == 6 && !active && cfg->gang_enabled)) {
            unsigned size = cfg->gang_wave_size;
            int faction = peo_gang_faction_id(cfg->gang_faction);
            const char *weapons = peo_gang_team_loadout(wt, faction)->description;
            const char *warning = peo_gang_team_has_launcher(wt, faction, size) ? " 注意误伤" : "";
            if (wt == PEO_GANG_TEAM_FACTION && !faction)
                peo_snprintf(g_ph.hint_buf, sizeof(g_ph.hint_buf), "%s%s", weapons,
                             size >= 2 ? "  黑蛾帮有榴弹，注意误伤" : "  单人无榴弹");
            else if (wt == PEO_GANG_TEAM_RANDOM)
                peo_snprintf(g_ph.hint_buf, sizeof(g_ph.hint_buf), "%s  6选%u", weapons, size);
            else if (wt == PEO_GANG_TEAM_STREET)
                peo_snprintf(g_ph.hint_buf, sizeof(g_ph.hint_buf), "%s  每波%u人", weapons, size);
            else if (size == 1)
                peo_snprintf(g_ph.hint_buf, sizeof(g_ph.hint_buf), "%s  单人仅配%s%s",
                             weapons, peo_gang_team_member_name(wt, faction, 0), warning);
            else
                peo_snprintf(g_ph.hint_buf, sizeof(g_ph.hint_buf), "%s  取前%u件%s", weapons, size, warning);
        } else {
            const char *hint = "上下选  左右或叉键调整  圆圈键退出";
            if (g_ph.cursor == 7) hint = "叉键撤回全部  圆圈键退出";
            if (g_ph.cursor == 6) hint = "左右或叉键调整占点范围(5-30m)  AI爽窥方块键下单";
            peo_strlcpy(g_ph.hint_buf, hint, sizeof(g_ph.hint_buf));
        }
    }
    if (g_ph.cursor >= g_ph.row_count) g_ph.cursor = (uint8_t)(g_ph.row_count - 1);
    g_ph.dirty = 1;
}

static void reset_input(uint32_t modes) {
    uint32_t old = __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE);
    uint32_t next = ((old & ~UI_FLAGS) + UI_NEXT) | modes;
    __atomic_store_n(&g_ui, next, __ATOMIC_RELEASE);
    __atomic_store_n(&g_evt_r, __atomic_load_n(&g_evt_w, __ATOMIC_ACQUIRE), __ATOMIC_RELEASE);
    __atomic_store_n(&g_grid, 0U, __ATOMIC_RELEASE);
    g_ph.app_open = g_ph.page = g_ph.cursor = g_ph.dirty = 0;
    g_last_refresh_ms = 0U;
}

/* Do not sample a stale player reference during the short ticks after
 * suspension. Only a successful script snapshot re-enables input. */
void mod_phone_ui_suspend(void) {
    __atomic_store_n(&g_panel_sampling, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&g_duty_sample, 0U, __ATOMIC_RELEASE);
    duty_input_reset("suspended");
    fpv_pad_disable();
    vcpd_quick_suspend();
    reset_input(0U);
    PeoControlPage *ctrl = peo_ctrl();
    if (ctrl) ctrl->tel.phone_gfx_ready = ctrl->tel.phone_app_open = 0;
}

void mod_phone_ui_init(void) {
    peo_memset(&g_quick, 0, sizeof(g_quick));
    mod_phone_ui_suspend();
}

void mod_phone_ui_shutdown(void) {
    __atomic_store_n(&g_stopping, 1U, __ATOMIC_RELEASE);
    mod_phone_ui_suspend();
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || !try_lock(&g_gfx_lock)) return;
    /* 无对象时脚本线程可以确认；有绑定时只能由 GFx 线程完成摘链。 */
    if (!g_gfx.bound_movie) __atomic_store_n(&ctrl->gfx_cleanup_done, 1U, __ATOMIC_RELEASE);
    unlock(&g_gfx_lock);
}

static void handle_app_event(uint8_t ev, const PeoFrameCtx *ctx, PeoConfig *cfg) {
    if (ev == PEO_UI_EVT_OPEN || ev == PEO_UI_EVT_GANG) {
        if (g_ph.app_open) return;
        g_ph.app_open = 1;
        g_ph.page = ev == PEO_UI_EVT_GANG ? 2U : 0U;
        g_ph.cursor = 0;
        rebuild_page_text(ctx, cfg);
        peo_logf("[PhoneUI] 打开 3D 手机应用 page=%u", (unsigned)g_ph.page);
        return;
    }
    if (!g_ph.app_open) return;

    if (ev == PEO_UI_EVT_CANCEL) {
        if (g_ph.page == 1) {
            g_ph.page   = 0;
            g_ph.cursor = 7;
            rebuild_page_text(ctx, cfg);
        } else {
            g_ph.app_open = 0;
            g_ph.dirty    = 1;
            peo_logf("[PhoneUI] 已退出 3D 手机应用 (page=%u)", (unsigned)g_ph.page);
        }
        return;
    }

    if (g_ph.row_count <= 0) rebuild_page_text(ctx, cfg);

    if (ev == PEO_UI_EVT_UP) {
        g_ph.cursor = (g_ph.cursor == 0) ? (uint8_t)(g_ph.row_count - 1) : (uint8_t)(g_ph.cursor - 1);
        rebuild_page_text(ctx, cfg);
        return;
    }
    if (ev == PEO_UI_EVT_DOWN) {
        g_ph.cursor = (uint8_t)((g_ph.cursor + 1) % g_ph.row_count);
        rebuild_page_text(ctx, cfg);
        return;
    }

    int left   = (ev == PEO_UI_EVT_LEFT);
    int right  = (ev == PEO_UI_EVT_RIGHT);
    int accept = (ev == PEO_UI_EVT_ACCEPT);

    if (g_ph.page == 0) {
        switch (g_ph.cursor) {
            case 0: {
                uint8_t st = mod_callvcpd_get_selected_stars();
                if (left) st = (st > 1) ? (uint8_t)(st - 1) : 5;
                else if (right || accept) st = (st < 5) ? (uint8_t)(st + 1) : 1;
                mod_callvcpd_set_selected_stars(st);
                break;
            }
            case 1: {
                uint16_t ci = mod_callvcpd_get_crime_index();
                if (left) ci = (ci == 0U) ? (uint16_t)(PEO_CRIME_CATALOG_COUNT - 1U) : (uint16_t)(ci - 1U);
                else if (right) ci = (uint16_t)((ci + 1U) % PEO_CRIME_CATALOG_COUNT);
                else if (accept) ci = peo_crime_next_category(ci);
                mod_callvcpd_set_crime_index(ci);
                break;
            }
            case 2: {
                uint8_t mr = cfg->vcpd_max_reinforce;
                if (left) {
                    if (mr == 255U) mr = 10U;
                    else if (mr == 0U) mr = 255U;
                    else mr--;
                } else if (right || accept) {
                    if (mr == 255U) mr = 0U;
                    else if (mr >= 10U) mr = 255U;
                    else mr++;
                }
                cfg->vcpd_max_reinforce = mr;
                break;
            }
            case 3:
                if (accept) {
                    if (mod_interact_begin_vcpd_call(ctx, mod_callvcpd_get_selected_stars(),
                                                     mod_callvcpd_get_crime_index(), cfg->vcpd_dispatch_mode)) {
                        mod_interact_app_handset(ctx);
                        g_ph.app_open = 0;
                        g_ph.dirty = 1;
                        return;
                    }
                }
                break;
            case 4:
                if (accept) {
                    mod_interact_cancel_pending(ctx, 0);
                    mod_callvcpd_cancel_all(ctx);
                }
                break;
            case 5:
                if (left || right || accept) {
                    cfg->vcpd_dispatch_mode = (uint8_t)!cfg->vcpd_dispatch_mode;
                }
                break;
            case 6:
                if (left || right || accept) {
                    uint8_t override = mod_callvcpd_get_scanner_override();
                    mod_callvcpd_set_scanner_override((uint8_t)((override + (left ? 2U : 1U)) % 3U));
                }
                break;
            case 7:
                if (accept || right) {
                    g_ph.page   = 1;
                    g_ph.cursor = 0;
                }
                break;
            default:
                break;
        }
        rebuild_page_text(ctx, cfg);
        return;
    }

    if (g_ph.page == 1) {
        switch (g_ph.cursor) {
            case 0: if (left || right || accept) cfg->vcpd_fake_call_enabled = (uint8_t)!cfg->vcpd_fake_call_enabled; break;
            case 1: if (left || right || accept) cfg->crime_enabled = (uint8_t)!cfg->crime_enabled; break;
            case 2: if (left || right || accept) cfg->ai_enabled = (uint8_t)!cfg->ai_enabled; break;
            case 3: if (left || right || accept) cfg->ai_hideout_cop_conflict = (uint8_t)!cfg->ai_hideout_cop_conflict; break;
            case 4: if (left || right || accept) cfg->pursuit_enabled = (uint8_t)!cfg->pursuit_enabled; break;
            case 5:
                if (left || right || accept) {
                    if (!cfg->arrest_enabled && cfg->arrest_nonlethal_force &&
                        !__atomic_load_n(&peo_ctrl()->threat_hooks_ready, __ATOMIC_ACQUIRE)) {
                        peo_hud_show_text("逮捕模块: 非致命模式未就绪，暂时无法开启");
                    } else {
                        cfg->arrest_enabled = (uint8_t)!cfg->arrest_enabled;
                        if (!cfg->arrest_enabled) mod_arrest_invalidate_snapshot();
                    }
                }
                break;
            case 6: if (left || right || accept) cfg->mission_guard_enabled = (uint8_t)!cfg->mission_guard_enabled; break;
            default:
                break;
        }
        rebuild_page_text(ctx, cfg);
        return;
    }

    /* page == 2: 滴滴打人 独立应用 */
    switch (g_ph.cursor) {
        case 0:
            if (left || right || accept) cfg->gang_enabled = (uint8_t)!cfg->gang_enabled;
            break;
        case 1: {
            uint8_t ws = cfg->gang_wave_size;
            if (left) ws = (ws > 1U) ? (uint8_t)(ws - 1U) : 12U;
            else if (right || accept) ws = (ws < 12U) ? (uint8_t)(ws + 1U) : 1U;
            cfg->gang_wave_size = ws;
            break;
        }
        case 2: {
            uint8_t mr = cfg->gang_max_reinforce;
            if (left) mr = (mr > 0U) ? (uint8_t)(mr - 1U) : 10U;
            else if (right || accept) mr = (mr < 10U) ? (uint8_t)(mr + 1U) : 0U;
            cfg->gang_max_reinforce = mr;
            break;
        }
        case 3: {
            int wt = peo_gang_weapon_tier(cfg->gang_weapon_tier);
            if (left) wt = wt > 0 ? wt - 1 : PEO_GANG_WEAPON_MAX;
            else if (right || accept) wt = wt < PEO_GANG_WEAPON_MAX ? wt + 1 : 0;
            cfg->gang_weapon_tier = (uint8_t)wt;
            break;
        }
        case 4: {
            int faction = peo_gang_faction_id(cfg->gang_faction);
            if (left) faction = faction ? faction - 1 : PEO_GANG_FACTION_MAX;
            else if (right || accept) faction = faction < PEO_GANG_FACTION_MAX ? faction + 1 : 0;
            cfg->gang_faction = (uint8_t)faction;
            break;
        }
        case 5: {
            /* Standalone has eight rows. The fifth choice combines default
             * ground vehicles with the same opt-in used by FruitBasket. */
            uint8_t vs = cfg->gang_vehicle_style;
            if (!vs && cfg->gang_air_support) vs = 4U;
            if (left) vs = vs ? (uint8_t)(vs - 1U) : 4U;
            else if (right || accept) vs = (uint8_t)((vs + 1U) % 5U);
            else break;
            cfg->gang_air_support = vs == 4U;
            cfg->gang_vehicle_style = vs == 4U ? 0U : vs;
            break;
        }
        case 6:
            if (left || right || accept) {
                uint8_t r = cfg->gang_hold_radius;
                if (left) r = (r % 5U == 0U) ? (r > 5U ? (uint8_t)(r - 5U) : 30U) : (uint8_t)((r / 5U) * 5U);
                else {
                    r = (uint8_t)(((r / 5U) + 1U) * 5U);
                    if (r > 30U) r = 5U;
                }
                if (r < 5U) r = 5U;
                if (r > 30U) r = 30U;
                cfg->gang_hold_radius = r;
            }
            break;
        case 7:
            if (accept) {
                if (mod_interact_gang_order_id()) mod_interact_cancel_pending(ctx, 1);
                else mod_gang_hit_cancel_all(ctx);
            }
            break;
        default:
            break;
    }
    rebuild_page_text(ctx, cfg);
}

static void publish_page(void) {
    if (!g_ph.dirty || !try_lock(&g_display_lock)) return;
    if (++g_ph.revision == 0U) g_ph.revision = 1U;
    g_ph.dirty = 0;
    g_display = g_ph;
    unlock(&g_display_lock);
    if (g_ph.app_open) {
        uint32_t state = __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE);
        __atomic_store_n(&g_ui, (state & ~UI_FOCUS_MASK) | UI_OPEN, __ATOMIC_RELEASE);
    } else {
        __atomic_fetch_and(&g_ui, ~(UI_OPEN | UI_FOCUS_MASK), __ATOMIC_ACQ_REL);
    }
}

void mod_phone_ui_panel_frame(const PeoFrameCtx *ctx, uint32_t now_ms) {
    if (!__atomic_load_n(&g_panel_sampling, __ATOMIC_ACQUIRE)) return;
    PeoControlPage *ctrl = peo_ctrl();
    if (phone_stopping(ctrl) || !ctx || !ctx->player_valid || ctx->mission_suspended) {
        duty_input_reset("suspended");
        return;
    }
    duty_input_tick(ctx, now_ms, !ctrl->cfg.vcpd_enabled ? "disabled" :
                    (g_ph.app_open || ctrl->tel.phone_gfx_ready) ? "phone" : NULL);
}

void mod_phone_ui_script_tick(const PeoFrameCtx *ctx) {
    PeoControlPage *ctrl = peo_ctrl();
    if (phone_stopping(ctrl) || !ctx || !ctx->player_valid || ctx->mission_suspended ||
        peo_ent_is_dead(ctx->player_ref)) {
        mod_phone_ui_suspend();
        return;
    }
    PeoConfig *cfg = &ctrl->cfg;
    /* FruitBasket 自行管理网格和页面。拍照按键按当前取景阶段处理。 */
    uint32_t modes = cfg->vcpd_enabled && cfg->vcpd_phone_app_enabled &&
                     !cfg->fruitbasket_enabled ? UI_PHONE : 0U;
    uint32_t state = __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE);
    if ((state ^ modes) & UI_PHONE) {
        reset_input(modes);
        state = __atomic_load_n(&g_ui, __ATOMIC_ACQUIRE);
    }
    PhoneGrid grid = read_grid();
    int fresh = (modes & UI_PHONE) && grid_fresh(grid, peo_game_time_ms());
    /* A camera using native input already owns L2 / left. Keep the
     * optional dispatch shortcut asleep until a held trigger is up. */
    int camera_input = ctrl->camera_native_input &&
                       (g_native_fpv.mode == 2 || g_native_fpv.mode == 3 ||
                        (g_native_fpv.buttons.drain & (1U << 4)));
    vcpd_quick_tick(ctx, ctrl, fresh || g_ph.app_open || camera_input ||
                   duty_input.open || duty_input.panel || duty_input.held);
    __atomic_store_n(&g_panel_sampling, !!cfg->vcpd_enabled, __ATOMIC_RELEASE);
    duty_input_tick(ctx, ctx->now_ms, !cfg->vcpd_enabled ? "disabled" :
                    (fresh || g_ph.app_open) ? "phone" : camera_input ? "camera" : NULL);
    ctrl->tel.phone_gfx_ready = (uint8_t)fresh;
    if (!fresh || mod_interact_is_calling()) {
        if (g_ph.app_open || (state & (UI_FOCUS_MASK | UI_OPEN)) ||
            __atomic_load_n(&g_evt_r, __ATOMIC_RELAXED) != __atomic_load_n(&g_evt_w, __ATOMIC_ACQUIRE)) {
            reset_input(modes);
        }
        ctrl->tel.phone_app_open = 0;
        return;
    }

    for (int i = 0; i < PHONE_EVT_RING_SIZE; ++i) {
        uint8_t ev = phone_pop_evt(state);
        if (!ev || phone_stopping(ctrl)) break;
        handle_app_event(ev, ctx, cfg);
        if (!g_ph.app_open) break;
    }
    if (g_ph.app_open && ctx->now_ms - g_last_refresh_ms >= 800U) {
        g_last_refresh_ms = ctx->now_ms;
        rebuild_page_text(ctx, cfg);
    }
    publish_page();
    ctrl->tel.phone_app_open = g_ph.app_open;
}
