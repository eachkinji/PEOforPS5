/*
 * 驻留模块 ET_DYN ELF 装载、DT_RELR/DT_RELA 重定位与导出入口解析
 */
#pragma once
#include <stdint.h>
#include <stddef.h>

typedef struct PeoLoadedImage {
    uint8_t *image;          /* 宿主侧平铺且已重定位的镜像缓冲，调用方需 free() */
    uint32_t image_size;     /* 页对齐后的映射总字节数 */
    uint64_t entry_va;       /* 目标进程内 peo_on_script_tick 绝对地址 */
    uint64_t gfx_va;         /* 目标进程内 peo_on_gfx_acquire 绝对地址（0 表示未找到） */
    uint64_t pad_va;         /* 目标进程内 peo_on_pad_read_state 绝对地址（0 表示未找到） */
    uint64_t inc_threat_va;  /* 目标进程内 peo_on_raise_threat_state 绝对地址（0 表示未找到） */
    uint64_t c4a_threat_va;  /* 目标进程内 peo_on_c4a_raise_threat 绝对地址（0 表示未找到） */
    uint64_t ctrl_va_off;    /* 镜像内 peo_ctrl_page_va 符号偏移（用于写入动态控制页地址） */
} PeoLoadedImage;

/*
 * 校验本项目的独立 ELF64 ET_DYN 镜像，预计算 16KB 页对齐后的总字节数。
 * 不支持外部依赖及非相对重定位。结构或内容异常时返回 0。
 */
uint32_t peo_relr_calc_image_size(const uint8_t *elf_data, size_t elf_size);

/*
 * 解析内嵌 ELF 镜像，平铺所有 PT_LOAD 段、执行重定位至 target_base，
 * 并从 .dynsym 解析各导出回调入口与控制页指针偏移。
 * 成功返回 0。失败返回 -1，传入的 out（非 NULL 时）清零。
 */
int peo_relr_load_elf(const uint8_t *elf_data, size_t elf_size,
                      uint64_t target_base, PeoLoadedImage *out);
