#include "hud_packs.h"
#include "../resident/hud_atlas_dds.h"
#include "../resident/bodycam_overlay_dds.h"
#include "../resident/bodycam_badges.h"
#include "../resident/duty_font_dds.h"
#include "../resident/hud_radio_font.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

typedef struct {
    const char *name;
    unsigned first;
    const uint8_t *data;
    size_t bytes;
} HudPack;

/* The packs are raw fixed-size pages. Only this host translation unit
 * needs the actual pixels. The bundled bytes also identify the release. */
#define PACK(name, first, image) {name, first, (const uint8_t *)&(image), sizeof(image)}
static const HudPack packs[] = {
    PACK("hud.pack", PEO_ASSET_HUD, g_peo_hud_atlas_dds),
    PACK("bodycam.pack", PEO_ASSET_CAMERA, g_peo_bodycam_overlay_dds),
    PACK("badges.pack", PEO_ASSET_BADGE, g_peo_badges_dds),
    PACK("duty_font.pack", PEO_ASSET_DUTY, duty_alpha),
    PACK("radio_font.pack", PEO_ASSET_RADIO, radio_alpha)
};
#undef PACK
enum { PACKS = sizeof(packs)/sizeof(packs[0]), PATH_CAP = 512 };
_Static_assert(sizeof(g_peo_hud_atlas_dds) == PEO_ASSET_DDS_BYTES &&
               sizeof(g_peo_bodycam_overlay_dds) == PEO_ASSET_DDS_BYTES &&
               sizeof(g_peo_badges_dds) == (PEO_ASSET_DUTY-PEO_ASSET_BADGE)*PEO_ASSET_DDS_BYTES &&
               sizeof(duty_alpha) == (PEO_ASSET_RADIO-PEO_ASSET_DUTY)*PEO_ASSET_MASK_BYTES &&
               sizeof(radio_alpha) == (PEO_ASSET_COUNT-PEO_ASSET_RADIO)*PEO_ASSET_MASK_BYTES,
               "HUD packs must match the page manifest");

/* 1 expected regular file/directory, 0 missing, -1 wrong type or I/O error. */
static int path_state(const char *path, int directory) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    if (attr == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND ? 0 : -1;
    }
    if (attr & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) return -1;
    return !!(attr & FILE_ATTRIBUTE_DIRECTORY) == directory ? 1 : -1;
#else
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return (directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)) ? 1 : -1;
#endif
}

static int ensure_directory(const char *dir) {
    if (!dir || !*dir) return 0;
    int exists = path_state(dir, 1);
    if (exists) return exists == 1;
#ifdef _WIN32
    if (_mkdir(dir) && errno != EEXIST) return 0;
#else
    if (mkdir(dir, 0755) && errno != EEXIST) return 0;
#endif
    return path_state(dir, 1) == 1;
}

static int pack_path(char *path, const char *dir, const HudPack *pack) {
    int n = snprintf(path, PATH_CAP, "%s/%s", dir, pack->name);
    return n > 0 && n < PATH_CAP;
}

/* Compare actual bytes, including EOF. An unreadable pack is left alone. */
static int same_pack(const char *path, const HudPack *pack) {
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    uint8_t block[4096];
    size_t pos = 0;
    while (pos < pack->bytes) {
        size_t size = pack->bytes - pos;
        if (size > sizeof(block)) size = sizeof(block);
        if (fread(block, 1, size, f) != size || memcmp(block, pack->data + pos, size)) break;
        pos += size;
    }
    int equal = pos == pack->bytes && fgetc(f) == EOF;
    int failed = ferror(f);
    return fclose(f) || failed ? -1 : equal;
}

static int replace_pack(const char *path, const HudPack *pack) {
    char tmp[PATH_CAP];
#ifdef _WIN32
    unsigned pid = GetCurrentProcessId();
#else
    unsigned pid = (unsigned)getpid();
#endif
    /* Skip leftovers from interrupted releases without claiming their files. */
    int fd = -1;
    for (unsigned i = 0; i < 8 && fd < 0; ++i) {
        int n = snprintf(tmp, sizeof(tmp), "%s.%u.%u.tmp", path, pid, i);
        if (n < 0 || n >= PATH_CAP) return 0;
#ifdef _WIN32
        fd = _open(tmp, _O_CREAT | _O_EXCL | _O_BINARY | _O_WRONLY, _S_IREAD | _S_IWRITE);
#else
        fd = open(tmp, O_CREAT | O_EXCL | O_WRONLY, 0644);
#endif
        if (fd < 0 && errno != EEXIST) return 0;
    }
    if (fd < 0) return 0;
#ifdef _WIN32
    int ok = _write(fd, pack->data, (unsigned)pack->bytes) == (int)pack->bytes && !_commit(fd);
    if (_close(fd)) ok = 0;
    if (ok && same_pack(tmp, pack) == 1 && MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) return 1;
#else
    int ok = write(fd, pack->data, pack->bytes) == (ssize_t)pack->bytes && !fsync(fd);
    if (close(fd)) ok = 0;
    if (ok && same_pack(tmp, pack) == 1 && !rename(tmp, path)) return 1;
#endif
    remove(tmp);
    return 0;
}

PeoPackReport peo_packs_install(const char *dir) {
    if (!ensure_directory(dir)) return (PeoPackReport){ .failed = PACKS };
    PeoPackReport report = {0};
    for (unsigned i = 0; i < PACKS; ++i) {
        const HudPack *pack = &packs[i];
        char path[PATH_CAP];
        int state = pack_path(path, dir, pack) ? path_state(path, 0) : -1;
        if (state == 1) state = same_pack(path, pack);
        if (state == 1) ++report.unchanged;
        else if (state == 0 && replace_pack(path, pack)) ++report.installed;
        else ++report.failed;
    }
    return report;
}

int peo_pack_read(const char *dir, unsigned page, uint8_t *out, size_t capacity) {
    size_t size = peo_asset_size(page);
    if (!dir || !*dir || !out || !size || capacity < size) return 0;
    const HudPack *pack = &packs[PACKS - 1];
    while (pack > packs && page < pack->first) --pack;
    size_t offset = (page - pack->first) * size;
    if (offset + size > pack->bytes) return 0;
    const uint8_t *expected = pack->data + offset;
    char path[PATH_CAP];
    if (pack_path(path, dir, pack) && path_state(dir, 1) == 1 && path_state(path, 0) == 1) {
        FILE *f = fopen(path, "rb");
        if (f) {
            int ok = !fseek(f, 0, SEEK_END) && ftell(f) == (long)pack->bytes &&
                     !fseek(f, (long)offset, SEEK_SET) && fread(out, 1, size, f) == size &&
                     !memcmp(out, expected, size);
            if (!fclose(f) && ok) return 1;
        }
    }
    memcpy(out, expected, size);
    return 2;
}

int peo_pack_reply(PeoPackReader *reader, const char *dir, uint32_t ticket, PeoHudChunk *out) {
    unsigned count = peo_asset_part_size(ticket);
    if (!reader || !dir || !out || !count) return 0;
    uint32_t first = ticket & ~3U;
    int result = 1;
    if (reader->first != first) {
        result = peo_pack_read(dir, peo_asset_page(ticket), reader->data, sizeof(reader->data));
        if (!result) return 0;
        reader->first = first;
    }
    out->begin = ticket;
    memcpy(out->words, reader->data + (ticket & 3U) * count, count);
    if (count < sizeof(out->words))
        memset((uint8_t *)out->words + count, 0, sizeof(out->words) - count);
    out->end = ticket;
    return result;
}
