/*
 * 驻留模块极简运行时（无 libc 依赖，运行于 GTA VI 进程 0x9300400000）
 */
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "ps5_offsets.h"
#include "peo_ipc.h"

/* 基础内存与字符串工具 */
void   *peo_memset(void *dst, int val, size_t n);
void   *peo_memcpy(void *dst, const void *src, size_t n);
void   *peo_memmove(void *dst, const void *src, size_t n);
int     peo_memcmp(const void *a, const void *b, size_t n);
size_t  peo_strlen(const char *s);
size_t  peo_strlcpy(char *dst, const char *src, size_t cap);
int     peo_vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap);
int     peo_snprintf(char *buf, size_t cap, const char *fmt, ...);

/* 极简数学与伪随机 */
float    peo_fabsf(float x);
float    peo_sqrtf(float x);
uint32_t peo_joaat(const char *str);
void     peo_rand_seed(uint32_t entropy);
uint32_t peo_rand_u32(void);
uint32_t peo_rand_range(uint32_t min_v, uint32_t max_v);

static inline void peo_sincosf_rad(float rad, float *out_sin, float *out_cos) {
    const float k_pi = 3.14159265f;
    const float k_two_pi = 6.28318530f;
    const float k_half_pi = 1.57079632f;
    while (rad > k_pi) rad -= k_two_pi;
    while (rad < -k_pi) rad += k_two_pi;
    float sign_c = 1.0f;
    if (rad > k_half_pi) {
        rad = k_pi - rad;
        sign_c = -1.0f;
    } else if (rad < -k_half_pi) {
        rad = -k_pi - rad;
        sign_c = -1.0f;
    }
    float x2 = rad * rad;
    float s = rad * (1.0f - x2 * (0.16666667f - x2 * (0.00833333f - x2 * 0.00019841f)));
    float c = (1.0f - x2 * (0.5f - x2 * (0.04166667f - x2 * 0.00138889f))) * sign_c;
    if (out_sin) *out_sin = s;
    if (out_cos) *out_cos = c;
}

static inline void peo_sincosf_deg(float deg, float *out_sin, float *out_cos) {
    while (deg > 180.0f) deg -= 360.0f;
    while (deg < -180.0f) deg += 360.0f;
    peo_sincosf_rad(deg * 0.0174532925f, out_sin, out_cos);
}

/* 位级浮点转换 */
static inline uint32_t peo_f2u(float f) {
    union { float f; uint32_t u; } v;
    v.f = f;
    return v.u;
}
static inline float peo_u2f(uint32_t u) {
    union { float f; uint32_t u; } v;
    v.u = u;
    return v.f;
}

/* 共享控制页（由宿主注入器在重定位镜像内回填实际分配地址）与环形日志 */
extern uint64_t peo_ctrl_page_va __attribute__((visibility("protected")));

#if defined(__x86_64__) && defined(__GNUC__)
__attribute__((target("no-sse,no-sse2")))
#endif
static inline PeoControlPage *peo_ctrl(void) {
    return (PeoControlPage *)(uintptr_t)peo_ctrl_page_va;
}

void peo_logf(const char *fmt, ...);
void peo_set_status(const char *fmt, ...);

/* ==================== RAGE 9 PS5 原生数据类型与调用器 ==================== */
typedef struct PeoEntityRef {
    uint64_t lo;
    uint64_t hi;
} PeoEntityRef;

typedef struct PeoVec3 {
    float x;
    float y;
    float z;
} PeoVec3;

static inline int peo_ref_valid(PeoEntityRef r) {
    return (r.lo != 0ULL || r.hi != 0ULL) ? 1 : 0;
}

static inline int peo_ref_equal(PeoEntityRef a, PeoEntityRef b) {
    return (a.lo == b.lo && a.hi == b.hi) ? 1 : 0;
}

static inline uint64_t peo_pack_xy(float x, float y) {
    return ((uint64_t)peo_f2u(y) << 32) | (uint64_t)peo_f2u(x);
}

static inline uint64_t peo_pack_z(float z) {
    return (uint64_t)peo_f2u(z);
}

static inline float peo_dist_sq(PeoVec3 a, PeoVec3 b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

static inline float peo_dist(PeoVec3 a, PeoVec3 b) {
    return peo_sqrtf(peo_dist_sq(a, b));
}

/*
 * PS5 RAGE 9 scrNativeCallContext 实测布局（从 eboot.bin 反汇编核验）：
 *   +0x00: uint64_t *args_ptr  (输入参数槽数组指针)
 *   +0x08: uint64_t *ret_ptr   (返回值缓冲指针，至少 16 字节)
 *   +0x10: int32_t   arg_count (必须 >= 0)
 *   +0x14..+0x47: 全 0
 */
typedef struct ScrNativeCallContextPS5 {
    uint64_t *args_ptr;
    uint64_t *ret_ptr;
    int32_t   arg_count;
    int32_t   _pad;
    uint64_t  _zero[6];
} ScrNativeCallContextPS5;

void         peo_native_raw(uint32_t handler_rva, uint64_t *args, int32_t arg_count, uint64_t ret_out[4]);
void         peo_nat_void(uint32_t rva, uint64_t *args, int32_t n);
int32_t      peo_nat_i32(uint32_t rva, uint64_t *args, int32_t n);
uint32_t     peo_nat_u32(uint32_t rva, uint64_t *args, int32_t n);
uint64_t     peo_nat_u64(uint32_t rva, uint64_t *args, int32_t n);
int          peo_nat_bool(uint32_t rva, uint64_t *args, int32_t n);
float        peo_nat_f32(uint32_t rva, uint64_t *args, int32_t n);
PeoEntityRef peo_nat_ref(uint32_t rva, uint64_t *args, int32_t n);
PeoVec3      peo_nat_vec3(uint32_t rva, uint64_t *args, int32_t n);
