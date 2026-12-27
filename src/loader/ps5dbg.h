/*
 * ps5debug-NG 本地调试器客户端与安全代码补丁/回滚封装
 * 协议命令字与 0x80000000 成功状态码均经 LeonidaLoader_v0.6.elf 反汇编实测对齐。
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

#define PS5DBG_PORT             744
#define PS5DBG_MAGIC            0xFFAABBCCU
#define PS5DBG_STATUS_OK        0x80000000U

#define PS5DBG_CMD_PLATFORM     0xBD000502U
#define PS5DBG_CMD_PROC_READ    0xBDAA0002U
#define PS5DBG_CMD_PROC_WRITE   0xBDAA0003U
#define PS5DBG_CMD_PROC_MAPS    0xBDAA0004U
#define PS5DBG_CMD_PROC_PROTECT 0xBDAA0008U
#define PS5DBG_CMD_PROC_FREE    0xBDAA000CU
#define PS5DBG_CMD_ALLOC_HINT   0xBDAA000EU

#define PS5DBG_MAX_PATCH_LOG    16

typedef struct Ps5PatchEntry {
    uint64_t aligned_addr;
    uint32_t span;
    uint8_t  original[24];
    uint8_t  installed[24];
} Ps5PatchEntry;

typedef struct Ps5DbgClient {
    int           sock;
    int           broken;
    int32_t       pid;
    int           patch_count;
    Ps5PatchEntry patches[PS5DBG_MAX_PATCH_LOG];
} Ps5DbgClient;

void     ps5dbg_init(Ps5DbgClient *c);
int      ps5dbg_connect(Ps5DbgClient *c);
void     ps5dbg_close(Ps5DbgClient *c);
int      ps5dbg_platform(Ps5DbgClient *c, uint16_t *out_plat);
int      ps5dbg_read(Ps5DbgClient *c, uint64_t addr, void *buf, uint32_t len);
int      ps5dbg_write(Ps5DbgClient *c, uint64_t addr, const void *buf, uint32_t len);
uint64_t ps5dbg_alloc_hint(Ps5DbgClient *c, uint64_t hint, uint32_t len);
int      ps5dbg_protect(Ps5DbgClient *c, uint64_t addr, uint32_t len, uint32_t prot);
int      ps5dbg_free(Ps5DbgClient *c, uint64_t addr, uint32_t len);

/*
 * 安全代码补丁：按 8 字节对齐读出原指令，校验 expected_orig，写入 new_bytes，
 * 回读验证，仅记录本实例实际尝试写入的完整范围。
 * 返回值：0=成功，1=已是目标补丁，2=原字节不匹配（拒绝写入），-1=通信错误。
 */
int      ps5dbg_code_patch(Ps5DbgClient *c, uint64_t va,
                           const uint8_t *expected_orig,
                           const uint8_t *new_bytes,
                           uint32_t len);

/* 只恢复与本实例记录完全一致的范围。失败返回 -1，保留未确认项。 */
int      ps5dbg_rollback_patches(Ps5DbgClient *c);

/* 查找目标游戏 eboot.bin 进程 PID（返回 <=0 表示未运行） */
int32_t  ps5_find_game_pid(void);
/* 1 存活，0 已退出，-1 查询失败 */
int      ps5_pid_alive(int32_t pid);
