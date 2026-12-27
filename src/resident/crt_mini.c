/*
 * 驻留模块极简运行时实现（无 libc，兼容 clang -ffreestanding + ld.lld --no-undefined）
 */
#include "crt_mini.h"

/* 动态共享控制页地址：默认 PEO_CTRL_PAGE_VA，由宿主注入器按系统实际分配结果回填 */
__attribute__((visibility("protected"))) uint64_t peo_ctrl_page_va = PEO_CTRL_PAGE_VA;

void *peo_memset(void *dst, int val, size_t n) {
    uint8_t *p = (uint8_t *)dst;
    uint8_t v = (uint8_t)val;
    for (size_t i = 0; i < n; ++i) p[i] = v;
    return dst;
}

void *peo_memcpy(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (size_t i = 0; i < n; ++i) d[i] = s[i];
    return dst;
}

void *peo_memmove(void *dst, const void *src, size_t n) {
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    if (d == s || n == 0) return dst;
    if (d < s) {
        for (size_t i = 0; i < n; ++i) d[i] = s[i];
    } else {
        for (size_t i = n; i > 0; --i) d[i - 1] = s[i - 1];
    }
    return dst;
}

int peo_memcmp(const void *a, const void *b, size_t n) {
    const uint8_t *pa = (const uint8_t *)a;
    const uint8_t *pb = (const uint8_t *)b;
    for (size_t i = 0; i < n; ++i) {
        if (pa[i] != pb[i]) return (int)pa[i] - (int)pb[i];
    }
    return 0;
}

/* 供编译器隐式生成的标准内存符号兜底 */
void *memset(void *dst, int val, size_t n) { return peo_memset(dst, val, n); }
void *memcpy(void *dst, const void *src, size_t n) { return peo_memcpy(dst, src, n); }
void *memmove(void *dst, const void *src, size_t n) { return peo_memmove(dst, src, n); }
int   memcmp(const void *a, const void *b, size_t n) { return peo_memcmp(a, b, n); }

size_t peo_strlen(const char *s) {
    if (!s) return 0;
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}

size_t peo_strlcpy(char *dst, const char *src, size_t cap) {
    size_t slen = peo_strlen(src);
    if (cap == 0) return slen;
    size_t copy = (slen >= cap) ? (cap - 1) : slen;
    for (size_t i = 0; i < copy; ++i) dst[i] = src[i];
    dst[copy] = '\0';
    return slen;
}

static void fmt_putc(char *buf, size_t cap, size_t *pos, char ch) {
    if (*pos + 1 < cap) buf[*pos] = ch;
    (*pos)++;
}

static void fmt_puts(char *buf, size_t cap, size_t *pos, const char *s) {
    if (!s) s = "(null)";
    while (*s) fmt_putc(buf, cap, pos, *s++);
}

static void fmt_uint(char *buf, size_t cap, size_t *pos, uint64_t v, unsigned base, int upper, int min_w, char pad) {
    char tmp[32];
    int n = 0;
    const char *digits = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (v == 0) {
        tmp[n++] = '0';
    } else {
        while (v > 0 && n < 31) {
            tmp[n++] = digits[v % base];
            v /= base;
        }
    }
    while (n < min_w) {
        fmt_putc(buf, cap, pos, pad);
        min_w--;
    }
    while (n > 0) fmt_putc(buf, cap, pos, tmp[--n]);
}

int peo_vsnprintf(char *buf, size_t cap, const char *fmt, va_list ap) {
    size_t pos = 0;
    if (!buf || cap == 0 || !fmt) return 0;

    for (const char *p = fmt; *p; ++p) {
        if (*p != '%') {
            fmt_putc(buf, cap, &pos, *p);
            continue;
        }
        ++p;
        if (*p == '%') {
            fmt_putc(buf, cap, &pos, '%');
            continue;
        }
        char pad = ' ';
        if (*p == '0') { pad = '0'; ++p; }
        int width = 0;
        while (*p >= '0' && *p <= '9') {
            width = width * 10 + (*p - '0');
            ++p;
        }
        int prec = -1;
        if (*p == '.') {
            ++p;
            prec = 0;
            while (*p >= '0' && *p <= '9') {
                prec = prec * 10 + (*p - '0');
                ++p;
            }
        }
        int is_long = 0;
        while (*p == 'l') { is_long++; ++p; }

        switch (*p) {
            case 's':
                fmt_puts(buf, cap, &pos, va_arg(ap, const char *));
                break;
            case 'd':
            case 'i': {
                int64_t v = (is_long >= 2) ? va_arg(ap, long long)
                          : (is_long == 1) ? va_arg(ap, long)
                                           : va_arg(ap, int);
                if (v < 0) {
                    fmt_putc(buf, cap, &pos, '-');
                    fmt_uint(buf, cap, &pos, (uint64_t)(-(v + 1)) + 1ULL, 10, 0, width > 0 ? width - 1 : 0, pad);
                } else {
                    fmt_uint(buf, cap, &pos, (uint64_t)v, 10, 0, width, pad);
                }
                break;
            }
            case 'u': {
                uint64_t v = (is_long >= 2) ? va_arg(ap, unsigned long long)
                           : (is_long == 1) ? va_arg(ap, unsigned long)
                                            : va_arg(ap, unsigned int);
                fmt_uint(buf, cap, &pos, v, 10, 0, width, pad);
                break;
            }
            case 'x':
            case 'X': {
                uint64_t v = (is_long >= 2) ? va_arg(ap, unsigned long long)
                           : (is_long == 1) ? va_arg(ap, unsigned long)
                                            : va_arg(ap, unsigned int);
                fmt_uint(buf, cap, &pos, v, 16, (*p == 'X'), width, pad);
                break;
            }
            case 'p': {
                uint64_t v = (uint64_t)(uintptr_t)va_arg(ap, void *);
                fmt_puts(buf, cap, &pos, "0x");
                fmt_uint(buf, cap, &pos, v, 16, 0, 0, '0');
                break;
            }
            case 'f': {
                double dv = va_arg(ap, double);
                if (!__builtin_isfinite(dv)) {
                    fmt_puts(buf, cap, &pos, dv != dv ? "nan" : (dv < 0.0 ? "-inf" : "inf"));
                    break;
                }
                if (dv < 0.0) {
                    fmt_putc(buf, cap, &pos, '-');
                    dv = -dv;
                }
                if (dv > 1e14) dv = 1e14;
                int digits = (prec >= 0 && prec <= 4) ? prec : 1;
                uint64_t scale = 1;
                for (int k = 0; k < digits; ++k) scale *= 10;
                uint64_t total = (uint64_t)(dv * (double)scale + 0.5);
                fmt_uint(buf, cap, &pos, total / scale, 10, 0, 0, '0');
                if (digits > 0) {
                    fmt_putc(buf, cap, &pos, '.');
                    fmt_uint(buf, cap, &pos, total % scale, 10, 0, digits, '0');
                }
                break;
            }
            default:
                fmt_putc(buf, cap, &pos, *p);
                break;
        }
    }
    if (pos < cap) buf[pos] = '\0';
    else buf[cap - 1] = '\0';
    return (int)pos;
}

int peo_snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = peo_vsnprintf(buf, cap, fmt, ap);
    va_end(ap);
    return r;
}

float peo_fabsf(float x) {
    return x < 0.0f ? -x : x;
}

float peo_sqrtf(float x) {
    if (x <= 0.0f) return 0.0f;
    float res;
    __asm__ volatile("sqrtss %1, %0" : "=x"(res) : "x"(x));
    return res;
}

uint32_t peo_joaat(const char *str) {
    uint32_t h = 0;
    if (!str) return 0;
    while (*str) {
        uint8_t c = (uint8_t)*str++;
        if (c >= 'A' && c <= 'Z') c = (uint8_t)(c + ('a' - 'A'));
        h += c;
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}

static uint32_t g_rng_state = 0x2468ACE1U;

void peo_rand_seed(uint32_t entropy) {
    uint32_t x = g_rng_state ^ (entropy * 0x9E3779B9U + 0x7F4A7C15U);
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x ? x : 0xA5A55A5AU;
}

uint32_t peo_rand_u32(void) {
    uint32_t x = g_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng_state = x ? x : 0xA5A55A5AU;
    return g_rng_state;
}

uint32_t peo_rand_range(uint32_t min_v, uint32_t max_v) {
    if (max_v <= min_v) return min_v;
    return min_v + (peo_rand_u32() % (max_v - min_v + 1U));
}

void peo_logf(const char *fmt, ...) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC || !ctrl->cfg.debug_log) return;

    char line[256];
    va_list ap;
    va_start(ap, fmt);
    int n = peo_vsnprintf(line, sizeof(line) - 2, fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if ((size_t)n > sizeof(line) - 2) n = (int)(sizeof(line) - 2);
    if (line[n - 1] != '\n') line[n++] = '\n';

    /* GFx 与脚本线程都可能记录日志，争用时丢弃这一行，避免阻塞游戏。 */
    static uint32_t writing;
    if (__atomic_exchange_n(&writing, 1U, __ATOMIC_ACQUIRE)) return;
    uint32_t wp = ctrl->log_write_pos;
    for (int i = 0; i < n; ++i) {
        ctrl->log_ring[wp % PEO_LOG_RING_SIZE] = line[i];
        wp++;
    }
    __asm__ volatile("" ::: "memory");
    ctrl->log_write_pos = wp;
    __atomic_store_n(&writing, 0U, __ATOMIC_RELEASE);
}

void peo_set_status(const char *fmt, ...) {
    PeoControlPage *ctrl = peo_ctrl();
    if (!ctrl || ctrl->magic != PEO_CTRL_MAGIC) return;
    va_list ap;
    va_start(ap, fmt);
    peo_vsnprintf(ctrl->tel.last_status_msg, sizeof(ctrl->tel.last_status_msg), fmt, ap);
    va_end(ap);
}

void peo_native_raw(uint32_t handler_rva, uint64_t *args, int32_t arg_count, uint64_t ret_out[4]) {
    uint64_t safe_args[24];
    uint64_t local_ret[4] = {0, 0, 0, 0};
    if (!handler_rva || arg_count < 0 || arg_count > 24 || (arg_count && !args)) {
        if (ret_out) peo_memset(ret_out, 0, sizeof(local_ret));
        return;
    }

    /* 始终提供 24 槽全零填充缓冲区，防止引擎 Handler 多读可选尾部参数槽时越界读栈垃圾 */
    peo_memset(safe_args, 0, sizeof(safe_args));
    for (int32_t i = 0; i < arg_count; ++i) safe_args[i] = args[i];

    ScrNativeCallContextPS5 ctx;
    peo_memset(&ctx, 0, sizeof(ctx));
    ctx.args_ptr  = safe_args;
    ctx.ret_ptr   = ret_out ? ret_out : local_ret;
    ctx.arg_count = arg_count;

    typedef void (*NativeHandlerFn)(ScrNativeCallContextPS5 *);
    NativeHandlerFn fn = (NativeHandlerFn)(uintptr_t)PS5_VA(handler_rva);
    fn(&ctx);
}

void peo_nat_void(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4];
    peo_native_raw(rva, args, n, ret);
}

int32_t peo_nat_i32(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4] = {0};
    peo_native_raw(rva, args, n, ret);
    return (int32_t)(ret[0] & 0xFFFFFFFFULL);
}

uint32_t peo_nat_u32(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4] = {0};
    peo_native_raw(rva, args, n, ret);
    return (uint32_t)(ret[0] & 0xFFFFFFFFULL);
}

uint64_t peo_nat_u64(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4] = {0};
    peo_native_raw(rva, args, n, ret);
    return ret[0];
}

int peo_nat_bool(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4] = {0};
    peo_native_raw(rva, args, n, ret);
    return (ret[0] & 0xFFFFFFFFULL) != 0ULL ? 1 : 0;
}

float peo_nat_f32(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4] = {0};
    peo_native_raw(rva, args, n, ret);
    return peo_u2f((uint32_t)(ret[0] & 0xFFFFFFFFULL));
}

PeoEntityRef peo_nat_ref(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4] = {0};
    peo_native_raw(rva, args, n, ret);
    PeoEntityRef r;
    r.lo = ret[0];
    r.hi = ret[1];
    return r;
}

PeoVec3 peo_nat_vec3(uint32_t rva, uint64_t *args, int32_t n) {
    uint64_t ret[4] = {0};
    peo_native_raw(rva, args, n, ret);
    /* 经反汇编 GET_ENTITY_COORDS (0x06B5D39F) 实测：vmovups xmm0 -> [ret_ptr]
     * 即 ret[0] 低32位=x、高32位=y，ret[1] 低32位=z */
    PeoVec3 v;
    v.x = peo_u2f((uint32_t)(ret[0] & 0xFFFFFFFFULL));
    v.y = peo_u2f((uint32_t)(ret[0] >> 32));
    v.z = peo_u2f((uint32_t)(ret[1] & 0xFFFFFFFFULL));
    return v;
}
