/*
 * /data/peo/peo.ini 配置解析与默认文件生成
 */
#pragma once
#include <stdint.h>
#include "peo_ipc.h"

typedef struct PeoHostSettings {
    uint8_t  web_enabled;
    uint16_t web_port;
    char web_ui_token[65];
    char web_ui_bind[16];
} PeoHostSettings;

/* 加载 INI 文件（不存在时自动写入默认配置），填充 PeoConfig 与宿主设置 */
int peo_load_ini(const char *path, PeoConfig *cfg, PeoHostSettings *host);
