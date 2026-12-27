/*
 * ps5debug-NG 客户端协议与进程查找实现
 */
#include "ps5dbg.h"
#include "rollback.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/select.h>
#include <sys/time.h>
#include <sys/sysctl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <arpa/inet.h>

typedef struct __attribute__((packed)) DbgHeader {
    uint32_t magic;
    uint32_t cmd;
    uint32_t datalen;
} DbgHeader;

typedef struct __attribute__((packed)) DbgMemReq {
    int32_t  pid;
    uint64_t addr;
    uint32_t len;
} DbgMemReq;

typedef struct __attribute__((packed)) DbgProtReq {
    int32_t  pid;
    uint64_t addr;
    uint32_t len;
    uint32_t prot;
} DbgProtReq;

static int send_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return -1;
        }
        p   += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}

static int recv_all(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    while (len > 0) {
        ssize_t n = recv(fd, p, len, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            return -1;
        }
        p   += (size_t)n;
        len -= (size_t)n;
    }
    return 0;
}

static int recv_status(Ps5DbgClient *c) {
    uint32_t st = 0;
    if (recv_all(c->sock, &st, 4) != 0) {
        c->broken = 1;
        return -1;
    }
    return (st == PS5DBG_STATUS_OK) ? 0 : -1;
}

void ps5dbg_init(Ps5DbgClient *c) {
    memset(c, 0, sizeof(*c));
    c->sock = -1;
}

void ps5dbg_close(Ps5DbgClient *c) {
    if (c->sock >= 0) {
        close(c->sock);
        c->sock = -1;
    }
}

int ps5dbg_connect(Ps5DbgClient *c) {
    ps5dbg_close(c);
    c->broken = 0;

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;

    struct timeval tv;
    tv.tv_sec  = 5;
    tv.tv_usec = 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family      = AF_INET;
    sin.sin_port        = htons(PS5DBG_PORT);
    sin.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* 127.0.0.1 */

    if (connect(fd, (struct sockaddr *)&sin, sizeof(sin)) != 0) {
        close(fd);
        return -1;
    }
    c->sock = fd;
    return 0;
}

int ps5dbg_platform(Ps5DbgClient *c, uint16_t *out_plat) {
    if (c->sock < 0) return -1;
    DbgHeader hdr = { PS5DBG_MAGIC, PS5DBG_CMD_PLATFORM, 0 };
    if (send_all(c->sock, &hdr, sizeof(hdr)) != 0) { c->broken = 1; return -1; }
    uint16_t plat = 0;
    if (recv_all(c->sock, &plat, 2) != 0) { c->broken = 1; return -1; }
    if (out_plat) *out_plat = plat;
    return 0;
}

int ps5dbg_read(Ps5DbgClient *c, uint64_t addr, void *buf, uint32_t len) {
    if (c->broken || c->sock < 0 || c->pid <= 0) return -1;
    DbgHeader hdr = { PS5DBG_MAGIC, PS5DBG_CMD_PROC_READ, (uint32_t)sizeof(DbgMemReq) };
    DbgMemReq req = { c->pid, addr, len };
    if (send_all(c->sock, &hdr, sizeof(hdr)) != 0 ||
        send_all(c->sock, &req, sizeof(req)) != 0) {
        c->broken = 1;
        return -1;
    }
    if (recv_status(c) != 0) return -1;
    if (len > 0 && recv_all(c->sock, buf, len) != 0) {
        c->broken = 1;
        return -1;
    }
    return 0;
}

int ps5dbg_write(Ps5DbgClient *c, uint64_t addr, const void *buf, uint32_t len) {
    if (c->broken || c->sock < 0 || c->pid <= 0) return -1;
    DbgHeader hdr = { PS5DBG_MAGIC, PS5DBG_CMD_PROC_WRITE, (uint32_t)sizeof(DbgMemReq) };
    DbgMemReq req = { c->pid, addr, len };
    if (send_all(c->sock, &hdr, sizeof(hdr)) != 0 ||
        send_all(c->sock, &req, sizeof(req)) != 0) {
        c->broken = 1;
        return -1;
    }
    /* 经 LeonidaLoader dbg_write (0xc650) 实测：发完头与请求后先收首段状态码 */
    if (recv_status(c) != 0) return -1;
    if (len > 0 && send_all(c->sock, buf, len) != 0) {
        c->broken = 1;
        return -1;
    }
    /* 发完数据后再收尾段确认状态码 */
    return recv_status(c);
}

uint64_t ps5dbg_alloc_hint(Ps5DbgClient *c, uint64_t hint, uint32_t len) {
    if (c->broken || c->sock < 0 || c->pid <= 0) return 0;
    DbgHeader hdr = { PS5DBG_MAGIC, PS5DBG_CMD_ALLOC_HINT, (uint32_t)sizeof(DbgMemReq) };
    DbgMemReq req = { c->pid, hint, len };
    if (send_all(c->sock, &hdr, sizeof(hdr)) != 0 ||
        send_all(c->sock, &req, sizeof(req)) != 0) {
        c->broken = 1;
        return 0;
    }
    int ok = (recv_status(c) == 0);
    if (!ok) {
        if (c->broken) return 0;
        /* 标准 ps5debug-NG 失败仅发 4 字节 CMD_ERROR；短等 20ms 排空旧版可能附带的 8 字节尾包，避免阻塞误判断线 */
        if (c->sock >= 0 && c->sock < FD_SETSIZE) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(c->sock, &rfds);
            struct timeval tv = { 0, 20000 };
            if (select(c->sock + 1, &rfds, NULL, NULL, &tv) > 0) {
                uint64_t drain = 0;
                if (recv_all(c->sock, &drain, sizeof(drain)) != 0) c->broken = 1;
            }
        }
        return 0;
    }
    uint64_t out_addr = 0;
    if (recv_all(c->sock, &out_addr, 8) != 0) {
        c->broken = 1;
        return 0;
    }
    return out_addr;
}

int ps5dbg_protect(Ps5DbgClient *c, uint64_t addr, uint32_t len, uint32_t prot) {
    if (c->broken || c->sock < 0 || c->pid <= 0) return -1;
    DbgHeader  hdr = { PS5DBG_MAGIC, PS5DBG_CMD_PROC_PROTECT, (uint32_t)sizeof(DbgProtReq) };
    DbgProtReq req = { c->pid, addr, len, prot };
    if (send_all(c->sock, &hdr, sizeof(hdr)) != 0 ||
        send_all(c->sock, &req, sizeof(req)) != 0) {
        c->broken = 1;
        return -1;
    }
    return recv_status(c);
}

int ps5dbg_free(Ps5DbgClient *c, uint64_t addr, uint32_t len) {
    if (c->sock < 0 || c->pid <= 0 || !addr) return -1;
    DbgHeader hdr = { PS5DBG_MAGIC, PS5DBG_CMD_PROC_FREE, (uint32_t)sizeof(DbgMemReq) };
    DbgMemReq req = { c->pid, addr, len };
    if (send_all(c->sock, &hdr, sizeof(hdr)) != 0 ||
        send_all(c->sock, &req, sizeof(req)) != 0) {
        c->broken = 1;
        return -1;
    }
    return recv_status(c);
}

int ps5dbg_code_patch(Ps5DbgClient *c, uint64_t va,
                      const uint8_t *expected_orig,
                      const uint8_t *new_bytes,
                      uint32_t len) {
    if (!c || c->broken || !expected_orig || !new_bytes || len == 0 || len > 16) return -1;

    uint64_t aligned = va & ~7ULL;
    uint32_t off     = (uint32_t)(va & 7ULL);
    uint32_t span    = (off + len + 7U) & ~7U;
    if (span > 24U) return -1;

    uint8_t cur[24];
    if (ps5dbg_read(c, aligned, cur, span) != 0) return -1;

    if (memcmp(cur + off, new_bytes, len) == 0) {
        return 1; /* 目标补丁已存在 */
    }
    if (expected_orig && memcmp(cur + off, expected_orig, len) != 0) {
        return 2; /* 原始指令字节不匹配，拒绝盲写 */
    }

    if (c->patch_count < 0 || c->patch_count >= PS5DBG_MAX_PATCH_LOG) return -1;
    /* 网络中断可能发生在写入成功、收到确认之前，提前登记，退出时再比对。 */
    Ps5PatchEntry *e = &c->patches[c->patch_count++];
    e->aligned_addr = aligned;
    e->span = span;
    memcpy(e->original, cur, span);
    memcpy(e->installed, cur, span);
    memcpy(e->installed + off, new_bytes, len);

    if (ps5dbg_write(c, aligned, e->installed, span) != 0) return -1;

    uint8_t verify[24];
    if (ps5dbg_read(c, aligned, verify, span) != 0) return -1;
    if (memcmp(verify, e->installed, span) != 0) return -1;
    return 0;
}

int ps5dbg_rollback_patches(Ps5DbgClient *c) {
    if (!c || c->broken) return -1;
    return peo_restore_owned(c);
}

/*
 * 通过 FreeBSD/PS5 sysctl({CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0}) 枚举进程，
 * 按 kinfo_proc 固定偏移（ki_structsize=+0x00, ki_pid=+0x48, ki_comm=+0x1BF）定位 eboot.bin。
 */
int32_t ps5_find_game_pid(void) {
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PROC, 0 };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0 || sz < 0x440) return -1;

    sz += sz / 4;
    uint8_t *buf = (uint8_t *)malloc(sz);
    if (!buf) return -1;

    int32_t found_pid = -1;
    if (sysctl(mib, 4, buf, &sz, NULL, 0) == 0 && sz >= 0x440) {
        size_t off = 0;
        while (off + 0x440 <= sz) {
            int32_t ksz = 0;
            memcpy(&ksz, buf + off, 4);
            if (ksz < 0x440 || off + (size_t)ksz > sz) break;

            int32_t pid = 0;
            memcpy(&pid, buf + off + 0x48, 4);
            const char *comm = (const char *)(buf + off + 0x1BF);
            if (pid > 0 && strncmp(comm, "eboot.bin", 10) == 0) {
                found_pid = pid;
                break;
            }
            off += (size_t)ksz;
        }
    }
    free(buf);
    return found_pid;
}

int ps5_pid_alive(int32_t pid) {
    if (pid <= 0) return 0;
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, pid };
    size_t sz = 0;
    if (sysctl(mib, 4, NULL, &sz, NULL, 0) != 0) return errno == ESRCH ? 0 : -1;
    return sz == 0 ? 0 : sz >= 0x440 ? 1 : -1;
}
