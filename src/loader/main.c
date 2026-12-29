/*
 * PEO 1.5 PS5 宿主注入器入口（通过 WebKit Autoloader / pldmgr 加载）
 *
 * 运行职责：
 *   1. 单实例加锁与加载 /data/peo/peo.ini
 *   2. 等待 GTA VI (PPSA38500 01.002.001) eboot.bin 并连接本地 ps5debug-NG (127.0.0.1:744)
 *   3. 校验 ENTITY::DOES_ENTITY_EXIST Hook 原始 5 字节，分配隔离内存页 (0x9300000000 / 0x9300400000 / 0x20000)
 *   4. 重定位并写入内嵌驻留模块，按配置打上 3 处 CTaskArrestPed 原生补丁，安装 13 字节无死锁跳板
 *   5. 启动 HTTP 遥控面板并持续将驻留环形日志刷盘至 /data/peo/resident.log，退出时自动回滚全部修改
 */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <pthread.h>
#include <sys/stat.h>

#include "ps5_offsets.h"
#include "peo_ipc.h"
#include "peo_resident_embed.h"
#include "ps5dbg.h"
#include "relr.h"
#include "config_ini.h"
#include "web_ui.h"
#include "phone_files.h"
#include "../radio/radio_service.h"
#include "phone_input.h"
#include "phone_bundle.h"
#include "hud_packs.h"
#include "rollback.h"
#include "scanner_pref.h"
#include "script_sample.h"

#define PEO_DATA_DIR       "/data/peo"
#define PEO_ASSET_DIR      PEO_DATA_DIR "/assets"
#define PEO_INI_PATH       "/data/peo/peo.ini"
#define PEO_LOCK_PATH      "/data/peo/loader.lock"
#define PEO_LOADER_LOG     "/data/peo/loader.log"
#define PEO_RESIDENT_LOG   "/data/peo/resident.log"
#define PEO_SCANNER_PREF   PEO_DATA_DIR "/scanner.pref"

static volatile int g_stop_req = 0;
static FILE        *g_log_fp   = NULL;

/* PS5 系统左上角原生通知请求结构（经 LeonidaLoader v0.6 固件 13.60 实测：总长 0xC30，文本起始偏移 0x2D） */
typedef struct {
    char pad0[0x2D];
    char message[0xC30 - 0x2D];
} Ps5NotifyRequest;

extern int sceKernelSendNotificationRequest(int device, void *req, size_t size, int blocking);

static void on_signal(int sig) {
    (void)sig;
    __atomic_store_n(&g_stop_req, 1, __ATOMIC_RELEASE);
}

static void host_logf(const char *fmt, ...) {
    char buf[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    fprintf(stdout, "[PEO_PS5] %s\n", buf);
    fflush(stdout);
    if (g_log_fp) {
        fprintf(g_log_fp, "%s\n", buf);
        fflush(g_log_fp);
    }
}

static void ps5_notifyf(const char *fmt, ...) {
    Ps5NotifyRequest req;
    memset(&req, 0, sizeof(req));
    char body[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof(body), fmt, ap);
    va_end(ap);

    snprintf(req.message, sizeof(req.message), "PEO %s · %s", PEO_VERSION_STR, body);
    sceKernelSendNotificationRequest(0, &req, sizeof(req), 0);
    host_logf("[系统通知] %s", body);
}

/* 手机应用的处理结果随 ELF 启动通知一起显示，逐项详情只写日志。 */
static const char *prepare_phone_apps(void) {
    int errors = 0, updated = 0;
    for (size_t i = 0; i < sizeof(peo_apps) / sizeof(peo_apps[0]); ++i) {
        const PeoPhonePackage *app = &peo_apps[i];
        PeoInstallResult result = peo_install_phone_app("/data/fruitbasket", app);
        const char *message;
        switch (result) {
        case PEO_INSTALL_NEW: message = "已安装"; break;
        case PEO_INSTALL_UPDATED: message = "已更新或修复"; ++updated; break;
        case PEO_INSTALL_CURRENT: message = "文件一致，跳过写入"; break;
        case PEO_INSTALL_NEWER: message = "已保留较新版本"; break;
        case PEO_INSTALL_CONFLICT: message = "无法确认同名应用归属，已跳过"; ++errors; break;
        default: message = "安装失败，请检查目录权限和可用空间"; ++errors; break;
        }
        host_logf("[FruitBasket] %s (内置 %s) %s", app->slug, app->version, message);
    }
    if (errors) return "，手机应用安装异常，请查看 loader.log";
    if (updated) return "，请重启仍在运行的旧版手机应用";
    return "";
}

static int acquire_single_instance_lock(void) {
    mkdir(PEO_DATA_DIR, 0777);
    int fd = open(PEO_LOCK_PATH, O_CREAT | O_RDWR, 0666);
    if (fd < 0) return -1;
    struct flock fl;
    memset(&fl, 0, sizeof(fl));
    fl.l_type   = F_WRLCK;
    fl.l_whence = SEEK_SET;
    if (fcntl(fd, F_SETLK, &fl) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int fits_rel32(uint64_t from_next, uint64_t to_va, int32_t *out_rel) {
    int64_t diff = (int64_t)to_va - (int64_t)from_next;
    if (diff < -2147483648LL || diff > 2147483647LL) return 0;
    *out_rel = (int32_t)diff;
    return 1;
}

static void make_call_rel32(uint32_t site_rva, uint32_t target_rva, uint8_t out[5]) {
    int32_t rel = (int32_t)((int64_t)target_rva - ((int64_t)site_rva + 5LL));
    out[0] = 0xE8U;
    memcpy(out + 1, &rel, 4);
}

static int install_threat_hook(Ps5DbgClient *dbg, uint64_t hook_va, const uint8_t orig6[6],
                               uint64_t tramp_slot_va, uint64_t target_fn_va, const char *label) {
    if (!target_fn_va) return 0;
    int32_t jmp_rel = 0, back_rel = 0;
    if (!fits_rel32(hook_va + 5ULL, tramp_slot_va, &jmp_rel) ||
        !fits_rel32(tramp_slot_va + 0x29ULL, hook_va + 6ULL, &back_rel)) {
        host_logf("警告：%s 跳板 rel32 越界，跳过", label);
        return 0;
    }

    uint8_t tbuf[0x50];
    memset(tbuf, 0x90, sizeof(tbuf));
    /* 保存 7 个易失整型寄存器使 rsp 保持 16 字节对齐，调用 int fn(void* obj, int new_state) 修正 esi */
    static const uint8_t prologue[11] = {
        0x57, 0x52, 0x51, 0x41, 0x50, 0x41, 0x51, 0x41, 0x52, 0x41, 0x53
    };
    static const uint8_t call_slot[8] = {
        0xFF, 0x15, 0x2F, 0x00, 0x00, 0x00, /* call qword ptr [rip + 0x2F] -> +0x40 */
        0x89, 0xC6                          /* mov esi, eax */
    };
    static const uint8_t epilogue[11] = {
        0x41, 0x5B, 0x41, 0x5A, 0x41, 0x59, 0x41, 0x58, 0x59, 0x5A, 0x5F
    };
    memcpy(tbuf + 0x00, prologue, sizeof(prologue));
    memcpy(tbuf + 0x0B, call_slot, sizeof(call_slot));
    memcpy(tbuf + 0x13, epilogue, sizeof(epilogue));
    memcpy(tbuf + 0x1E, orig6, 6);
    tbuf[0x24] = 0xE9U;
    memcpy(tbuf + 0x25, &back_rel, 4);
    memcpy(tbuf + 0x40, &target_fn_va, 8);

    if (ps5dbg_write(dbg, tramp_slot_va, tbuf, sizeof(tbuf)) != 0) {
        host_logf("警告：写入 %s 跳板页失败", label);
        return 0;
    }

    uint8_t patch6[6];
    patch6[0] = 0xE9U;
    memcpy(patch6 + 1, &jmp_rel, 4);
    patch6[5] = 0x90U;
    int rc = ps5dbg_code_patch(dbg, hook_va, orig6, patch6, 6);
    if (rc == 0) {
        host_logf("%s 非致命威胁钩子注入成功: 0x%llx -> 0x%llx -> 0x%llx",
                  label, (unsigned long long)hook_va,
                  (unsigned long long)tramp_slot_va, (unsigned long long)target_fn_va);
        return 1;
    }
    host_logf("警告：%s 钩子跳过/失败 (rc=%d)", label, rc);
    return 0;
}

static uint8_t apply_arrest_patches(Ps5DbgClient *dbg) {
    static const uint32_t sites[3] = {
        PS5_RVA_ARREST_PATCH_1,
        PS5_RVA_ARREST_PATCH_2,
        PS5_RVA_ARREST_PATCH_3
    };
    uint8_t ok = 0;
    for (int i = 0; i < 3; ++i) {
        uint8_t orig[5], patched[5];
        make_call_rel32(sites[i], PS5_RVA_FN_IS_LOCAL_PLAYER, orig);
        make_call_rel32(sites[i], PS5_RVA_FN_HAS_C4A, patched);
        int rc = ps5dbg_code_patch(dbg, PS5_VA(sites[i]), orig, patched, 5);
        if (rc == 0) {
            ok++;
            host_logf("CTaskArrestPed 补丁 #%d (RVA 0x%08X) 成功 (rc=%d)", i + 1, sites[i], rc);
        } else {
            host_logf("CTaskArrestPed 补丁 #%d (RVA 0x%08X) 跳过/失败 (rc=%d)", i + 1, sites[i], rc);
        }
    }
    return ok;
}

/* 复用原有每秒一次的电台遥测轮询，保留最近的有效脚本进度。 */
static void pump_telemetry(Ps5DbgClient *dbg, uint64_t ctrl_va, pthread_mutex_t *lock,
                           PeoScannerPref *pref, PeoScriptSample *sample) {
    PeoTelemetry tel = {0};
    pthread_mutex_lock(lock);
    int ok = !dbg->broken && ps5dbg_read(dbg, ctrl_va + offsetof(PeoControlPage, tel), &tel,
                                        PEO_SCRIPT_SAMPLE_BYTES) == 0;
    pthread_mutex_unlock(lock);
    if (!ok) return;
    peo_sample_script(sample, &tel);
    int saved = peo_scanner_pref_update(PEO_SCANNER_PREF, pref, &tel);
    if (saved) host_logf("[Scanner] 模式=%u %s", (unsigned)pref->observed,
                         saved > 0 ? "已保存" : "保存失败，本次游戏内仍生效");
}

/* 将驻留模块的环形日志缓冲持续刷盘到 /data/peo/resident.log */
static void pump_resident_log(Ps5DbgClient *dbg, uint64_t ctrl_va, pthread_mutex_t *lock, FILE *res_fp, uint32_t *host_read_pos) {
    if (!res_fp || !ctrl_va) return;
    uint32_t wp = 0;
    pthread_mutex_lock(lock);
    int rc = ps5dbg_read(dbg, ctrl_va + offsetof(PeoControlPage, log_write_pos), &wp, 4);
    pthread_mutex_unlock(lock);
    if (rc != 0 || wp == *host_read_pos) return;

    uint32_t avail = wp - *host_read_pos;
    if (avail > PEO_LOG_RING_SIZE) {
        *host_read_pos = wp - PEO_LOG_RING_SIZE;
        avail = PEO_LOG_RING_SIZE;
    }

    char tmp[1024];
    while (avail > 0) {
        uint32_t off   = (*host_read_pos) % PEO_LOG_RING_SIZE;
        uint32_t chunk = avail;
        if (chunk > sizeof(tmp)) chunk = (uint32_t)sizeof(tmp);
        if (off + chunk > PEO_LOG_RING_SIZE) chunk = PEO_LOG_RING_SIZE - off;

        pthread_mutex_lock(lock);
        rc = ps5dbg_read(dbg, ctrl_va + offsetof(PeoControlPage, log_ring) + off, tmp, chunk);
        pthread_mutex_unlock(lock);
        if (rc != 0) break;

        /* 过滤目标退出瞬间读取到的异常全零字节，仅写入有效文本 */
        size_t clean_len = 0;
        for (uint32_t k = 0; k < chunk; ++k) {
            if (tmp[k] != '\0') tmp[clean_len++] = tmp[k];
        }
        if (clean_len > 0) {
            fwrite(tmp, 1, clean_len, res_fp);
            fflush(res_fp);
        }
        *host_read_pos += chunk;
        avail -= chunk;
    }

    pthread_mutex_lock(lock);
    ps5dbg_write(dbg, ctrl_va + offsetof(PeoControlPage, log_read_pos), host_read_pos, 4);
    pthread_mutex_unlock(lock);
}

static int is_valid_user_va(uint64_t va) {
    return (va >= 0x10000ULL && va < 0x800000000000ULL && (va & 0xFFFULL) == 0ULL) ? 1 : 0;
}

static int ranges_overlap(uint64_t a, uint64_t a_len, uint64_t b, uint64_t b_len) {
    return (a < b + b_len && b < a + a_len) ? 1 : 0;
}

static void wait_cleanup_frame(void) {
    usleep(50000);
}

int main(void) {
    signal(SIGINT,  on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);

    int lock_fd = acquire_single_instance_lock();
    if (lock_fd < 0) {
        ps5_notifyf("无法取得实例锁，请检查重复启动或目录权限");
        fprintf(stderr, "[PEO_PS5] 实例锁不可用，取消启动\n");
        return 1;
    }

    g_log_fp = fopen(PEO_LOADER_LOG, "w");
    host_logf("=== PEO %s PS5 (PPSA38500 01.002.001) 启动 ===", PEO_VERSION_STR);
    PeoPackReport packs = peo_packs_install(PEO_ASSET_DIR);
    host_logf("[HUD] 资源包安装或修复 %u，复用 %u，失败 %u", packs.installed,
              packs.unchanged, packs.failed);

    PeoConfig cfg;
    PeoHostSettings host_cfg;
    peo_load_ini(PEO_INI_PATH, &cfg, &host_cfg);
    PeoScannerPref scanner_pref = peo_scanner_pref_load(PEO_SCANNER_PREF, &cfg);
    host_logf("[Scanner] INI=%u 启动模式=%u", (unsigned)scanner_pref.ini_mode,
              (unsigned)cfg.vcpd_scanner_mode);
    const int phone_apps = cfg.vcpd_phone_app_enabled && cfg.fruitbasket_enabled;
    const int draw_phone = cfg.vcpd_phone_app_enabled && !phone_apps;
    host_logf("配置加载完成: web=%u:%u arrest_patch=%u mission_guard=%u",
              host_cfg.web_enabled, host_cfg.web_port,
              cfg.arrest_patch_is_local, cfg.mission_guard_enabled);
    const char *phone_note = phone_apps ? prepare_phone_apps() : "";

    /* 1. 等待游戏进程 eboot.bin 启动 */
    int32_t pid = ps5_find_game_pid();
    ps5_notifyf("ELF 已加载%s%s", pid > 0 ? "" : "，等待 GTA VI 启动", phone_note);
    if (pid <= 0) {
        host_logf("等待 GTA VI (eboot.bin) 启动...");
        while (!__atomic_load_n(&g_stop_req, __ATOMIC_ACQUIRE)) {
            pid = ps5_find_game_pid();
            if (pid > 0) break;
            sleep(1);
        }
    }
    if (__atomic_load_n(&g_stop_req, __ATOMIC_ACQUIRE) || pid <= 0) {
        host_logf("收到停止信号，退出");
        if (g_log_fp) { fclose(g_log_fp); g_log_fp = NULL; }
        close(lock_fd);
        return 0;
    }
    host_logf("发现目标进程 eboot.bin PID=%d", pid);

    /* 2. 连接本地 ps5debug-NG (127.0.0.1:744) */
    Ps5DbgClient dbg;
    ps5dbg_init(&dbg);
    dbg.pid = pid;
    int dbg_warned = 0;
    while (!__atomic_load_n(&g_stop_req, __ATOMIC_ACQUIRE)) {
        if (ps5dbg_connect(&dbg) == 0) {
            uint16_t plat = 0;
            if (ps5dbg_platform(&dbg, &plat) == 0) {
                host_logf("已连接 ps5debug-NG (127.0.0.1:%d, platform=0x%04X)", PS5DBG_PORT, plat);
                break;
            }
        }
        host_logf("等待 ps5debug-NG (127.0.0.1:744) 就绪...");
        if (!dbg_warned) {
            dbg_warned = 1;
            ps5_notifyf("等待 ps5debug-NG (端口744) 就绪，请确认已加载");
        }
        sleep(2);
    }
    if (__atomic_load_n(&g_stop_req, __ATOMIC_ACQUIRE) || dbg.sock < 0) {
        ps5dbg_close(&dbg);
        if (g_log_fp) { fclose(g_log_fp); g_log_fp = NULL; }
        close(lock_fd);
        return 1;
    }

    /* 3. 校验脚本 Hook 位置原始 5 字节（若游戏刚拉起则最多等待 15 秒待代码段就绪） */
    const uint8_t expected_hook[5] = {
        PS5_SCRIPT_HOOK_ORIG_B0, PS5_SCRIPT_HOOK_ORIG_B1,
        PS5_SCRIPT_HOOK_ORIG_B2, PS5_SCRIPT_HOOK_ORIG_B3, PS5_SCRIPT_HOOK_ORIG_B4
    };
    uint8_t probe[5] = {0};
    int probe_ok = 0;
    for (int retry = 0; retry < 15 && !__atomic_load_n(&g_stop_req, __ATOMIC_ACQUIRE); ++retry) {
        if (ps5dbg_read(&dbg, PS5_VA_SCRIPT_HOOK_SITE, probe, 5) == 0 &&
            memcmp(probe, expected_hook, 5) == 0) {
            probe_ok = 1;
            break;
        }
        sleep(1);
    }
    if (ps5_find_game_pid() != pid || ps5_pid_alive(pid) != 1) {
        host_logf("目标进程已变化或无法确认，取消初始化");
        ps5dbg_close(&dbg);
        if (g_log_fp) fclose(g_log_fp);
        close(lock_fd);
        return 1;
    }
    if (!probe_ok) {
        ps5_notifyf("注入失败：游戏版本字节不匹配 (仅支持 01.002.001)");
        host_logf("错误：0x%llx 处字节 (%02X %02X %02X %02X %02X) 与 01.002.001 不匹配，拒绝注入！",
                  (unsigned long long)PS5_VA_SCRIPT_HOOK_SITE,
                  probe[0], probe[1], probe[2], probe[3], probe[4]);
        ps5dbg_close(&dbg);
        if (g_log_fp) { fclose(g_log_fp); g_log_fp = NULL; }
        close(lock_fd);
        return 1;
    }

    /* 4. 预计算内嵌驻留模块页对齐尺寸，随后在目标进程动态申请三块隔离虚拟内存 */
    PeoLoadedImage img;
    memset(&img, 0, sizeof(img));
    uint32_t res_size = peo_relr_calc_image_size(g_peo_resident_elf, g_peo_resident_elf_size);
    if (res_size == 0) {
        ps5_notifyf("注入失败：内嵌驻留模块头解析失败");
        host_logf("错误：计算驻留 ELF 映射大小失败");
        ps5dbg_close(&dbg);
        if (g_log_fp) { fclose(g_log_fp); g_log_fp = NULL; }
        close(lock_fd);
        return 1;
    }

    /* 5. 动态接收内核返回的任意合法虚拟地址，不再写死必须等于 0x9300000000 / 0x9300400000 */
    int exit_code = 1;
    const char *failure = "运行异常";
    int published = 0, script_installed = 0;
    uint64_t ctrl_va  = 0;
    uint64_t res_va   = 0;
    uint64_t tramp_va = 0;

    static const uint64_t ctrl_hints[] = {
        PEO_CTRL_PAGE_VA, 0x9400000000ULL, 0x9500000000ULL, 0x9600000000ULL, 0ULL
    };
    for (size_t i = 0; i < sizeof(ctrl_hints) / sizeof(ctrl_hints[0]); ++i) {
        uint64_t got = ps5dbg_alloc_hint(&dbg, ctrl_hints[i], PEO_CTRL_PAGE_SIZE);
        if (is_valid_user_va(got) && ps5dbg_protect(&dbg, got, PEO_CTRL_PAGE_SIZE, 7) == 0) {
            ctrl_va = got;
            break;
        }
        if (got) ps5dbg_free(&dbg, got, PEO_CTRL_PAGE_SIZE);
    }
    if (!ctrl_va) {
        failure = "控制页内存申请失败";
        host_logf("错误：申请控制页失败（全部候选地址不可用）");
        goto cleanup;
    }
    host_logf("控制页分配成功: ctrl=0x%llx (size=0x%X)",
              (unsigned long long)ctrl_va, PEO_CTRL_PAGE_SIZE);

    const uint64_t res_hints[] = {
        PEO_RESIDENT_BASE_VA, ctrl_va + 0x00400000ULL, 0x9400400000ULL, 0x9500400000ULL, 0ULL
    };
    for (size_t i = 0; i < sizeof(res_hints) / sizeof(res_hints[0]); ++i) {
        uint64_t got = ps5dbg_alloc_hint(&dbg, res_hints[i], res_size);
        if (is_valid_user_va(got) &&
            !ranges_overlap(got, res_size, ctrl_va, PEO_CTRL_PAGE_SIZE) &&
            ps5dbg_protect(&dbg, got, res_size, 7) == 0) {
            res_va = got;
            break;
        }
        if (got) ps5dbg_free(&dbg, got, res_size);
    }
    if (!res_va) {
        failure = "驻留页内存申请失败";
        host_logf("错误：申请驻留页失败（size=0x%X）", res_size);
        goto cleanup;
    }

    /* 5b. 按系统实际分配到的 res_va 执行 RELR/RELA 重定位，并将实际 ctrl_va 写入驻留镜像 */
    if (peo_relr_load_elf(g_peo_resident_elf, g_peo_resident_elf_size, res_va, &img) != 0 ||
        img.image_size != res_size || img.ctrl_va_off == 0ULL) {
        failure = "驻留模块重定位失败";
        host_logf("错误：解析或 RELR 重定位驻留 ELF 失败 (res_va=0x%llx ctrl_off=0x%llx)",
                  (unsigned long long)res_va, (unsigned long long)img.ctrl_va_off);
        goto cleanup;
    }
    memcpy(img.image + img.ctrl_va_off, &ctrl_va, sizeof(ctrl_va));
    host_logf("驻留 ELF 动态重定位完成: base=0x%llx size=0x%X ctrl=0x%llx(off=0x%llx) entry=0x%llx gfx=0x%llx pad=0x%llx thr=(0x%llx,0x%llx)",
              (unsigned long long)res_va, img.image_size,
              (unsigned long long)ctrl_va, (unsigned long long)img.ctrl_va_off,
              (unsigned long long)img.entry_va, (unsigned long long)img.gfx_va,
              (unsigned long long)img.pad_va,
              (unsigned long long)img.inc_threat_va, (unsigned long long)img.c4a_threat_va);

    /* 5c. 申请低地址跳板页（自动多候选重试，确保 Script 与 GFx 双跳板均在 rel32 范围内） */
    static const uint64_t tramp_hints[] = {
        PEO_TRAMPOLINE_HINT_VA, 0x00030000ULL, 0x00040000ULL,
        0x00080000ULL, 0x00100000ULL, 0x00200000ULL
    };
    int32_t hook_rel32 = 0, lock_rel32 = 0;
    for (size_t i = 0; i < sizeof(tramp_hints) / sizeof(tramp_hints[0]); ++i) {
        uint64_t got = ps5dbg_alloc_hint(&dbg, tramp_hints[i], PEO_TRAMPOLINE_PAGE_SIZE);
        int32_t hr = 0, lr = 0;
        if (is_valid_user_va(got) &&
            ps5dbg_protect(&dbg, got, PEO_TRAMPOLINE_PAGE_SIZE, 7) == 0 &&
            fits_rel32(PS5_VA_SCRIPT_HOOK_SITE + 5ULL, got, &hr) &&
            fits_rel32(got + 13ULL, PS5_VA(PS5_RVA_NATIVE_LOCK_FN), &lr)) {
            tramp_va   = got;
            hook_rel32 = hr;
            lock_rel32 = lr;
            break;
        }
        if (got) ps5dbg_free(&dbg, got, PEO_TRAMPOLINE_PAGE_SIZE);
    }
    if (!tramp_va) {
        failure = "跳板页申请失败";
        host_logf("错误：申请低地址跳板页失败或超出 rel32 范围");
        goto cleanup;
    }

    /* 6. 写入驻留镜像与初始化控制页 */
    if (ps5dbg_write(&dbg, res_va, img.image, img.image_size) != 0) {
        failure = "驻留镜像写入失败";
        host_logf("错误：写入驻留镜像失败");
        goto cleanup;
    }

    /* 6b. 读取原始 scePadReadState GOT 函数指针，预先写入控制页供链式转发 */
    uint64_t orig_pad_fn = 0ULL;
    if (cfg.vcpd_phone_app_enabled && img.pad_va != 0ULL) {
        if (ps5dbg_read(&dbg, PS5_VA_PAD_READ_STATE_GOT, &orig_pad_fn, 8) != 0 ||
            orig_pad_fn < 0x10000ULL || orig_pad_fn >= 0x800000000000ULL) {
            host_logf("警告：读取 scePadReadState GOT (0x%llx) 失败 (got=0x%llx)",
                      (unsigned long long)PS5_VA_PAD_READ_STATE_GOT, (unsigned long long)orig_pad_fn);
            orig_pad_fn = 0ULL;
        }
    }

    PeoControlPage *init_ctrl = (PeoControlPage *)calloc(1, sizeof(PeoControlPage));
    if (!init_ctrl) goto cleanup;
    init_ctrl->magic               = PEO_CTRL_MAGIC;
    init_ctrl->version             = PEO_CTRL_VERSION;
    init_ctrl->resident_base       = res_va;
    init_ctrl->resident_entry      = img.entry_va;
    init_ctrl->gfx_entry           = img.gfx_va;
    init_ctrl->pad_entry           = img.pad_va;
    init_ctrl->orig_pad_read_state = orig_pad_fn;
    init_ctrl->inc_threat_entry    = img.inc_threat_va;
    init_ctrl->c4a_threat_entry    = img.c4a_threat_va;
    init_ctrl->trampoline_va       = tramp_va;
    init_ctrl->cfg                 = cfg;
    peo_phone_load_career(&init_ctrl->career);
    init_ctrl->gfx_cleanup_done    = !draw_phone;

    /* 7. 按配置打上 CTaskArrestPed 三处原生逮捕补丁 */
    if (cfg.arrest_enabled && cfg.arrest_patch_is_local) {
        init_ctrl->tel.arrest_patches_applied = apply_arrest_patches(&dbg);
        if (init_ctrl->tel.arrest_patches_applied != 3) {
            host_logf("逮捕补丁组不完整，取消启动");
            free(init_ctrl);
            goto cleanup;
        }
    }

    int ctrl_w = ps5dbg_write(&dbg, ctrl_va, init_ctrl, (uint32_t)sizeof(PeoControlPage));
    free(init_ctrl);
    if (ctrl_w != 0) {
        failure = "控制页写入失败";
        host_logf("错误：写入控制页失败");
        goto cleanup;
    }

    /* 8. 写入 13 字节无死锁跳板（在调用 0x401050 加锁前执行驻留回调） */
    uint8_t tramp_buf[0x50];
    memset(tramp_buf, 0x90, sizeof(tramp_buf));
    tramp_buf[0x00] = 0x57; /* push rdi */
    tramp_buf[0x01] = 0xFF; /* call qword ptr [rip + 0x39] -> +0x40 */
    tramp_buf[0x02] = 0x15;
    tramp_buf[0x03] = 0x39;
    tramp_buf[0x04] = 0x00;
    tramp_buf[0x05] = 0x00;
    tramp_buf[0x06] = 0x00;
    tramp_buf[0x07] = 0x5F; /* pop rdi */
    tramp_buf[0x08] = 0xE9; /* jmp 0x401050 */
    memcpy(tramp_buf + 0x09, &lock_rel32, 4);
    memcpy(tramp_buf + 0x40, &img.entry_va, 8);

    if (ps5dbg_write(&dbg, tramp_va, tramp_buf, sizeof(tramp_buf)) != 0) {
        failure = "跳板页写入失败";
        host_logf("错误：写入跳板页失败");
        goto cleanup;
    }

    /* 9. 挂接 ENTITY::DOES_ENTITY_EXIST 内的 call 0x1050 */
    uint8_t hook_bytes[5];
    hook_bytes[0] = 0xE8U;
    memcpy(hook_bytes + 1, &hook_rel32, 4);
    published = 1; /* 即使写入后断线，也不能排除已有回调持有地址 */
    int hrc = ps5dbg_code_patch(&dbg, PS5_VA_SCRIPT_HOOK_SITE, expected_hook, hook_bytes, 5);
    if (hrc != 0) {
        failure = "脚本钩子挂接失败";
        host_logf("错误：挂接 Script Hook 0x%llx 失败 (rc=%d)",
                  (unsigned long long)PS5_VA_SCRIPT_HOOK_SITE, hrc);
        goto cleanup;
    }
    script_installed = 1;
    host_logf("脚本钩子注入完成: Hook=0x%llx -> Tramp=0x%llx -> Entry=0x%llx",
              (unsigned long long)PS5_VA_SCRIPT_HOOK_SITE,
              (unsigned long long)tramp_va,
              (unsigned long long)img.entry_va);

    /* 9b. 按配置安装游戏内 3D 手机 Scaleform GFx 跳板（不碰 0x0A6CAFF0 虚表槽） */
    int gfx_hook_ok = 0;
    if (draw_phone && img.gfx_va != 0ULL) {
        uint64_t gfx_tramp = tramp_va + 0x100ULL;
        int32_t  gfx_jmp_rel = 0, gfx_back_rel = 0;
        const uint8_t expected_gfx[6] = {
            PS5_GFX_ACQ_ORIG_B0, PS5_GFX_ACQ_ORIG_B1, PS5_GFX_ACQ_ORIG_B2,
            PS5_GFX_ACQ_ORIG_B3, PS5_GFX_ACQ_ORIG_B4, PS5_GFX_ACQ_ORIG_B5
        };
        if (fits_rel32(PS5_VA_GFX_ON_ACQUIRE + 5ULL, gfx_tramp, &gfx_jmp_rel) &&
            fits_rel32(gfx_tramp + 0x2BULL, PS5_VA_GFX_ON_ACQUIRE + 6ULL, &gfx_back_rel)) {
            uint8_t gbuf[0x50];
            memset(gbuf, 0x90, sizeof(gbuf));
            /* +0x00: push rdi; call +0x20 (orig_stub); pop rdi; jmp qword ptr [rip + 0x33] (+0x40) */
            gbuf[0x00] = 0x57;
            gbuf[0x01] = 0xE8;
            gbuf[0x02] = 0x1A; gbuf[0x03] = 0x00; gbuf[0x04] = 0x00; gbuf[0x05] = 0x00;
            gbuf[0x06] = 0x5F;
            gbuf[0x07] = 0xFF; gbuf[0x08] = 0x25;
            gbuf[0x09] = 0x33; gbuf[0x0A] = 0x00; gbuf[0x0B] = 0x00; gbuf[0x0C] = 0x00;
            /* +0x20: 被搬迁的原厂 6 字节 + jmp 0x01B53B36 */
            memcpy(gbuf + 0x20, expected_gfx, 6);
            gbuf[0x26] = 0xE9;
            memcpy(gbuf + 0x27, &gfx_back_rel, 4);
            /* +0x40: peo_on_gfx_acquire 绝对地址 */
            memcpy(gbuf + 0x40, &img.gfx_va, 8);

            if (ps5dbg_write(&dbg, gfx_tramp, gbuf, sizeof(gbuf)) == 0) {
                uint8_t gfx_patch[6];
                gfx_patch[0] = 0xE9;
                memcpy(gfx_patch + 1, &gfx_jmp_rel, 4);
                gfx_patch[5] = 0x90;
                int grc = ps5dbg_code_patch(&dbg, PS5_VA_GFX_ON_ACQUIRE, expected_gfx, gfx_patch, 6);
                if (grc == 0) {
                    gfx_hook_ok = 1;
                    host_logf("3D 手机 Scaleform 钩子注入成功: 0x%llx -> 0x%llx -> 0x%llx",
                              (unsigned long long)PS5_VA_GFX_ON_ACQUIRE,
                              (unsigned long long)gfx_tramp,
                              (unsigned long long)img.gfx_va);
                } else {
                    host_logf("警告：3D 手机 GFx 钩子跳过/失败 (rc=%d)", grc);
                }
            }
        }
    }

    /* 9c. 挂接 scePadReadState GOT 指针槽（实现 3D 手机十字键/摇杆原生级聚焦与防穿透） */
    PeoPadMode pad_mode = PEO_PAD_UNAVAILABLE;
    if ((gfx_hook_ok || phone_apps) && orig_pad_fn != 0ULL && img.pad_va != 0ULL) {
        uint8_t orig_pad_b[8], new_pad_b[8];
        memcpy(orig_pad_b, &orig_pad_fn, 8);
        memcpy(new_pad_b,  &img.pad_va,  8);
        int prc = ps5dbg_code_patch(&dbg, PS5_VA_PAD_READ_STATE_GOT, orig_pad_b, new_pad_b, 8);
        pad_mode = peo_pad_mode(phone_apps, prc);
        if (pad_mode == PEO_PAD_CALLBACK) {
            host_logf("3D 手机手柄拦截钩子注入成功: GOT=0x%llx orig=0x%llx -> 0x%llx",
                      (unsigned long long)PS5_VA_PAD_READ_STATE_GOT,
                      (unsigned long long)orig_pad_fn,
                      (unsigned long long)img.pad_va);
        } else if (pad_mode == PEO_PAD_NATIVE) {
            host_logf("FruitBasket: 手柄入口已变化 (rc=2)，未写入，拍照和手机镜头使用游戏原生按键");
        } else {
            host_logf("警告：scePadReadState GOT 挂接失败 (rc=%d)", prc);
        }
    }

    /* 9d. 安装 1 星非致命威胁升级双钩子（CIncident + C4A::RaiseThreatState），从源头阻止无枪 1 星被射杀 */
    int threat_hooks_ok = 0;
    if (cfg.arrest_enabled && cfg.arrest_nonlethal_force) {
        const uint8_t inc_orig6[6] = {
            PS5_THREAT_INC_ORIG_B0, PS5_THREAT_INC_ORIG_B1, PS5_THREAT_INC_ORIG_B2,
            PS5_THREAT_INC_ORIG_B3, PS5_THREAT_INC_ORIG_B4, PS5_THREAT_INC_ORIG_B5
        };
        const uint8_t c4a_orig6[6] = {
            PS5_THREAT_C4A_ORIG_B0, PS5_THREAT_C4A_ORIG_B1, PS5_THREAT_C4A_ORIG_B2,
            PS5_THREAT_C4A_ORIG_B3, PS5_THREAT_C4A_ORIG_B4, PS5_THREAT_C4A_ORIG_B5
        };
        threat_hooks_ok += install_threat_hook(&dbg, PS5_VA_RAISE_THREAT_HOOK, inc_orig6,
                                               tramp_va + 0x200ULL, img.inc_threat_va,
                                               "CIncident::RaiseThreatState");
        threat_hooks_ok += install_threat_hook(&dbg, PS5_VA_C4A_THREAT_HOOK, c4a_orig6,
                                               tramp_va + 0x300ULL, img.c4a_threat_va,
                                               "C4A::RaiseThreatState");
        host_logf("非致命威胁双钩子状态: %d/2 已激活", threat_hooks_ok);
    }

    /* 确认所有启用的入口均可用后才允许脚本进入业务。 */
    if ((draw_phone && !gfx_hook_ok) ||
        (cfg.vcpd_phone_app_enabled && pad_mode == PEO_PAD_UNAVAILABLE) ||
        (cfg.arrest_enabled && cfg.arrest_nonlethal_force && threat_hooks_ok != 2)) {
        host_logf("启用的回调组不完整，停止初始化");
        failure = "启动失败，可能存在插件冲突";
        goto cleanup;
    }
    uint32_t native_input = (pad_mode == PEO_PAD_NATIVE);
    if (ps5dbg_write(&dbg, ctrl_va + offsetof(PeoControlPage, camera_native_input),
                     &native_input, sizeof(native_input)) != 0) goto cleanup;
    uint32_t ready = (threat_hooks_ok == 2);
    if (ps5dbg_write(&dbg, ctrl_va + offsetof(PeoControlPage, threat_hooks_ready),
                     &ready, sizeof(ready)) != 0) goto cleanup;
    ready = 1;
    if (__atomic_load_n(&g_stop_req, __ATOMIC_ACQUIRE) ||
        ps5dbg_write(&dbg, ctrl_va + offsetof(PeoControlPage, startup_complete),
                     &ready, sizeof(ready)) != 0) goto cleanup;

    host_logf("PEO 已启动，手机模式=%s", phone_apps ? "FruitBasket" : draw_phone ? "独立" : "关闭");

    /* 10. 启动网页控制台线程并进入日志刷盘/存活守护循环 */
    pthread_mutex_t dbg_lock;
    if (pthread_mutex_init(&dbg_lock, NULL) != 0) goto cleanup;

    pthread_t web_tid;
    int web_started = 0;
    PeoWebContext web_ctx;
    memset(&web_ctx, 0, sizeof(web_ctx));
    web_ctx.dbg       = &dbg;
    web_ctx.dbg_lock  = &dbg_lock;
    web_ctx.token     = host_cfg.web_ui_token;
    web_ctx.bind_ip   = host_cfg.web_ui_bind;
    web_ctx.stop_flag = &g_stop_req;
    web_ctx.ctrl_va   = ctrl_va;
    web_ctx.port      = host_cfg.web_port;

    static PeoPackReader pack_reader;
    static PeoHudUpdate display;
    uint32_t last_caption = 0, last_sheet_part = 0;
    if (phone_apps) {
        peo_phone_files_init();
        RadioSession radio = {&dbg, &dbg_lock, &g_stop_req};
        if (!radio_service_start(radio)) host_logf("[Radio] 字幕服务未启动，其他应用照常运行");
        host_logf("已启用 FruitBasket 本机通信，关闭独立版手机绘制");
    }

    if (host_cfg.web_enabled) {
        if (peo_web_start(&web_ctx, &web_tid) == 0) {
            web_started = 1;
            host_logf("网页遥控面板启动请求 %s 端口 %u", host_cfg.web_ui_bind, host_cfg.web_port);
        } else {
            host_logf("警告：网页遥控面板启动失败");
        }
    }

    FILE *res_log_fp = fopen(PEO_RESIDENT_LOG, "w");
    if (res_log_fp) {
        fprintf(res_log_fp, "=== PEO %s PPSA38500 PID=%d ===\n", PEO_VERSION_STR, pid);
        fflush(res_log_fp);
    } else {
        host_logf("警告：无法创建本次 resident.log，旧文件不属于本次游戏");
    }
    uint32_t host_read_pos = 0;
    PeoScriptSample sample = {0};
    unsigned scanner_ticks = 0;
    exit_code = 0;

    while (!__atomic_load_n(&g_stop_req, __ATOMIC_ACQUIRE)) {
        int alive = ps5_pid_alive(pid);
        if (alive < 0) {
            exit_code = 1;
            host_logf("无法确认目标进程状态，停止通信");
            break;
        }
        if (!alive) {
            host_logf("目标游戏进程 PID=%d 已退出", pid);
            break;
        }
        pump_resident_log(&dbg, ctrl_va, &dbg_lock, res_log_fp, &host_read_pos);
        if (phone_apps)
            peo_phone_files_poll(peo_phone_submit, peo_phone_snapshot, &web_ctx);
        int caption = phone_apps && radio_service_poll(&web_ctx.radio, last_caption, &display.captions);
        uint32_t ticket = peo_hud_request(&web_ctx);
        display.asset.begin = 0;
        if (ticket && ticket != last_sheet_part) {
            int source = peo_pack_reply(&pack_reader, PEO_ASSET_DIR, ticket, &display.asset);
            if (source == 2) host_logf("[HUD] 第 %u 页使用内置备份", peo_asset_page(ticket));
        }
        if ((caption || display.asset.begin) && peo_hud_publish(&web_ctx, &display)) {
            last_caption = display.captions.serial;
            if (display.asset.begin) last_sheet_part = ticket;
        }
        if (++scanner_ticks >= 20) {
            scanner_ticks = 0;
            pump_telemetry(&dbg, ctrl_va, &dbg_lock, &scanner_pref, &sample);
        }
        pthread_mutex_lock(&dbg_lock);
        int broken = dbg.broken;
        pthread_mutex_unlock(&dbg_lock);
        if (broken) { exit_code = 1; break; }
        usleep(50000);
    }

    /* 11. 优雅卸载与完整回滚 */
    host_logf("开始执行安全卸载与代码回滚...");
    __atomic_store_n(&g_stop_req, 1, __ATOMIC_RELEASE);
    if (phone_apps) {
        radio_service_stop();
        peo_phone_files_stop();
    }
    if (web_started) {
        peo_web_stop();
        pthread_join(web_tid, NULL);
    }

    if (!dbg.broken && ps5_pid_alive(pid) == 1) {
        pump_resident_log(&dbg, ctrl_va, &dbg_lock, res_log_fp, &host_read_pos);
        pump_telemetry(&dbg, ctrl_va, &dbg_lock, &scanner_pref, &sample);
    }
    if (cfg.debug_log && sample.observations)
        host_logf("[Script] last_sample stage=%s tick=%u t=%u samples=%u actor=0x%X other=0x%X",
                  peo_stage_name(sample.stage), sample.tick, sample.game_ms, sample.observations,
                  (unsigned)sample.actor, (unsigned)sample.other);
    if (res_log_fp) fclose(res_log_fp);
    pthread_mutex_destroy(&dbg_lock);

cleanup:
    {
        int alive = ps5_pid_alive(pid);
        if (alive == 0) {
            host_logf("游戏已退出，进程资源由系统回收");
        } else if (alive < 0 || ps5_find_game_pid() != pid || dbg.broken) {
            host_logf("进程身份或连接无法确认，停止写入。请重启游戏");
            exit_code = 1;
        } else {
            int clean = !script_installed || peo_request_cleanup(&dbg, ctrl_va, res_va, wait_cleanup_frame);
            if (!clean) {
                host_logf("未收到脚本和 GFx 双确认，保留回调供延迟清理。请重启游戏");
                exit_code = 1;
            } else if (ps5_pid_alive(pid) != 1 || ps5_find_game_pid() != pid ||
                       ps5dbg_rollback_patches(&dbg) != 0) {
                host_logf("恢复未确认，剩余 %d 处。不会覆盖第三方改动，请重启游戏", dbg.patch_count);
                exit_code = 1;
            } else if (published) {
                /* 即使回调计数为 0，其他插件仍可能缓存转发指针，无法证明安全释放。 */
                host_logf("已核验本实例入口恢复，保留已发布的映射至游戏退出。重新加载前请重启游戏");
                if (!exit_code) ps5_notifyf("PEO 已停止，重新加载前请重启游戏");
            } else {
                if (tramp_va && ps5dbg_free(&dbg, tramp_va, PEO_TRAMPOLINE_PAGE_SIZE)) exit_code = 1;
                if (res_va && ps5dbg_free(&dbg, res_va, res_size)) exit_code = 1;
                if (ctrl_va && ps5dbg_free(&dbg, ctrl_va, PEO_CTRL_PAGE_SIZE)) exit_code = 1;
            }
        }
    }
    if (exit_code) ps5_notifyf("%s，请查看 loader.log 并重启游戏", failure);
    free(img.image);
    ps5dbg_close(&dbg);
    host_logf("=== PEO 宿主退出，状态 %d ===", exit_code);
    if (g_log_fp) fclose(g_log_fp);
    close(lock_fd);
    return exit_code;
}
