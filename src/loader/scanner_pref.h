/* 仅由宿主主循环读写。保留 INI 原值，用户手改电台设置时优先采用新设置。 */
#pragma once
#include "peo_ipc.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

typedef struct PeoScannerPref {
    uint8_t ini_mode, ini_audio, observed, rebase;
} PeoScannerPref;

/* 固定 8 字节。版本标签、INI 模式、自动播报开关、手机选择、换行。 */
typedef struct PeoScannerRecord {
    char tag[4], mode, audio, choice, end;
} PeoScannerRecord;
_Static_assert(sizeof(PeoScannerRecord) == 8, "scanner preference record");

static inline PeoScannerPref peo_scanner_pref_load(const char *path, PeoConfig *cfg) {
    if (cfg->vcpd_scanner_mode > 2) cfg->vcpd_scanner_mode = 0;
    PeoScannerPref p = {cfg->vcpd_scanner_mode, !!cfg->vcpd_scanner_audio, cfg->vcpd_scanner_mode, 0};
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES ||
        (attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_DEVICE | FILE_ATTRIBUTE_REPARSE_POINT)))
        return p;
#else
    struct stat st;
    if (lstat(path, &st) || !S_ISREG(st.st_mode)) return p;
#endif
    FILE *f = fopen(path, "rb");
    if (!f) return p;
    PeoScannerRecord record;
    int exact = fread(&record, 1, sizeof(record), f) == sizeof(record) && fgetc(f) == EOF && !ferror(f);
    if (fclose(f) || !exact || memcmp(record.tag, "PES1", 4) || record.end != '\n' ||
        record.mode < '0' || record.mode > '2' || record.audio < '0' || record.audio > '1' ||
        record.choice < '0' || record.choice > '2') return p;
    if (record.mode != '0' + p.ini_mode || record.audio != '0' + p.ini_audio) {
        /* 驻留端上线后再确认一次，避免下次改回原 INI 时旧选择重新生效。 */
        p.rebase = 1;
    } else {
        cfg->vcpd_scanner_mode = p.observed = (uint8_t)(record.choice - '0');
    }
    return p;
}

static inline int peo_scanner_pref_write(const char *path, const PeoScannerPref *p) {
    const PeoScannerRecord record = {"PES1", (char)('0' + p->ini_mode), (char)('0' + p->ini_audio),
                                     (char)('0' + p->observed), '\n'};
    char temp[256];
#ifdef _WIN32
    unsigned pid = (unsigned)GetCurrentProcessId();
#else
    unsigned pid = (unsigned)getpid();
#endif
    int n = snprintf(temp, sizeof(temp), "%s.%u.tmp", path, pid);
    if (n < 0 || (size_t)n >= sizeof(temp)) return 0;
    /* 独占创建同目录临时文件。只有完成整条记录并同步后才能替换原文件。 */
#ifdef _WIN32
    int fd = _open(temp, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    if (fd < 0) return 0;
    int ok = _write(fd, &record, sizeof(record)) == (int)sizeof(record) && !_commit(fd);
    if (_close(fd)) ok = 0;
    if (ok && MoveFileExA(temp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
#else
    int fd = open(temp, O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) return 0;
    int ok = write(fd, &record, sizeof(record)) == (ssize_t)sizeof(record) && !fsync(fd);
    if (close(fd)) ok = 0;
    if (ok && !rename(temp, path)) return 1;
#endif
    remove(temp);
    return 0;
}

/* 0 无变化，1 已保存，-1 保存失败。失败也记下观测值，等下一次切换才再写。 */
static inline int peo_scanner_pref_update(const char *path, PeoScannerPref *p, const PeoTelemetry *tel) {
    if (tel->resident_alive != 1 || !tel->tick_count || tel->scanner_override > 2 ||
        (!p->rebase && p->observed == tel->scanner_override)) return 0;
    p->observed = tel->scanner_override;
    p->rebase = 0;
    return peo_scanner_pref_write(path, p) ? 1 : -1;
}
