#include "phone_install.h"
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

enum { MANIFEST, ICON, PROGRAM, PARTS, PATH_CAP = 512 };
typedef struct {
    const char *name;
    PeoAsset asset;
    char path[PATH_CAP], temp[PATH_CAP];
    int exists, match, staged;
} Part;

/* Reject links and special files. Distinguish an absent file from an I/O error. */
static int check_path(const char *path, int directory) {
#ifdef _WIN32
    DWORD attrs = GetFileAttributesA(path);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        DWORD err = GetLastError();
        return (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) ? 0 : -1;
    }
    if (attrs & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE)) return -1;
    return !!(attrs & FILE_ATTRIBUTE_DIRECTORY) == directory ? 1 : -1;
#else
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT ? 0 : -1;
    return (directory ? S_ISDIR(st.st_mode) : S_ISREG(st.st_mode)) ? 1 : -1;
#endif
}

static int ensure_dir(const char *path) {
    int state = check_path(path, 1);
    if (state) return state == 1;
#ifdef _WIN32
    if (_mkdir(path) && errno != EEXIST) return 0;
#else
    if (mkdir(path, 0777) && errno != EEXIST) return 0;
#endif
    return check_path(path, 1) == 1;
}

static int same_bytes(const char *path, PeoAsset asset) {
    FILE *file = fopen(path, "rb");
    unsigned char buf[4096];
    if (!file) return -1;
    size_t offset = 0;
    while (offset < asset.len) {
        size_t n = asset.len - offset;
        if (n > sizeof(buf)) n = sizeof(buf);
        if (fread(buf, 1, n, file) != n || memcmp(buf, asset.data + offset, n)) break;
        offset += n;
    }
    int match = offset == asset.len && fgetc(file) == EOF;
    int failed = ferror(file);
    if (fclose(file) || failed) return -1;
    return match;
}

static const char *skip_space(const char *p) {
    return p + strspn(p, " \t\r\n");
}

typedef struct {
    char slug[64], author[64], version[40];
    int conflict;
} Identity;

static const char *string_end(const char *p) {
    if (*p++ != '"') return NULL;
    while (*p != '"') {
        if ((unsigned char)*p < 0x20) return NULL;
        if (*p++ != '\\') continue;
        if (!*p) return NULL;
        if (*p == 'u') {
            ++p;
            for (int j = 0; j < 4; ++j)
                if (!*p || !strchr("0123456789abcdefABCDEF", *p++)) return NULL;
        } else if (!strchr("\"\\/bfnrt", *p++)) return NULL;
    }
    return p + 1;
}

/* PEO SDK manifests contain objects, arrays and strings. Treat other schemas
 * conservatively. Only plain, unique fields at the root identify an app. */
static const char *read_value(const char *p, int depth, Identity *id) {
    if (depth > 12) return NULL;
    if (*p == '"') return string_end(p);
    if (*p != '[' && *p != '{') return NULL;
    char end = *p++ == '[' ? ']' : '}';
    p = skip_space(p);
    if (*p == end) return p + 1;
    for (;;) {
        char *field = NULL;
        size_t cap = 0;
        if (end == '}') {
            const char *key = p;
            p = string_end(p);
            if (!p) return NULL;
            if (!depth) {
                if (memchr(key, '\\', (size_t)(p - key))) id->conflict = 1;
                if (!strncmp(key, "\"slug\"", 6)) { field = id->slug; cap = sizeof(id->slug); }
                if (!strncmp(key, "\"author\"", 8)) { field = id->author; cap = sizeof(id->author); }
                if (!strncmp(key, "\"version\"", 9)) { field = id->version; cap = sizeof(id->version); }
            }
            p = skip_space(p);
            if (*p++ != ':') return NULL;
            p = skip_space(p);
        }
        const char *value = p;
        p = read_value(p, depth + 1, id);
        if (!p) return NULL;
        if (field) {
            size_t n = (size_t)(p - value) - 2;
            if (*field || *value != '"' || !n || n >= cap || memchr(value + 1, '\\', n))
                id->conflict = 1;
            else
                memcpy(field, value + 1, n);
        }
        p = skip_space(p);
        if (*p == end) return p + 1;
        if (*p++ != ',') return NULL;
        p = skip_space(p);
    }
}

static int version_parts(const char *s, unsigned v[3]) {
    for (int i = 0; i < 3; ++i) {
        if (*s < '0' || *s > '9') return 0;
        unsigned n = 0;
        do {
            if (n > 99999999U) return 0;
            n = 10 * n + (unsigned)(*s++ - '0');
        } while (*s >= '0' && *s <= '9');
        v[i] = n;
        if (i < 2 && *s++ != '.') return 0;
    }
    return !*s;
}

static PeoInstallResult check_owner(const Part parts[PARTS], const PeoPhonePackage *app) {
    if (!parts[MANIFEST].exists && !parts[ICON].exists && !parts[PROGRAM].exists)
        return PEO_INSTALL_NEW;
    PeoInstallResult damaged = parts[PROGRAM].match ? PEO_INSTALL_UPDATED : PEO_INSTALL_CONFLICT;
    if (!parts[MANIFEST].exists) return damaged;
    char json[8192];
    FILE *f = fopen(parts[MANIFEST].path, "rb");
    if (!f) return PEO_INSTALL_ERROR;
    size_t n = fread(json, 1, sizeof(json), f);
    int failed = ferror(f);
    if (fclose(f) || failed) return PEO_INSTALL_ERROR;
    if (n == sizeof(json) || memchr(json, 0, n)) return PEO_INSTALL_CONFLICT;
    json[n] = 0;
    Identity id = {0};
    const char *start = skip_space(json);
    const char *end = *start == '{' ? read_value(start, 0, &id) : NULL;
    if (id.conflict || (*id.slug && strcmp(id.slug, app->slug)) ||
        (*id.author && strcmp(id.author, "eachkinji"))) return PEO_INSTALL_CONFLICT;
    if (!end || *skip_space(end) || !*id.slug || !*id.author || !*id.version) return damaged;
    unsigned installed[3], bundled[3];
    if (!version_parts(id.version, installed) || !version_parts(app->version, bundled))
        return PEO_INSTALL_CONFLICT;
    for (int i = 0; i < 3; ++i) {
        if (installed[i] > bundled[i]) return PEO_INSTALL_NEWER;
        if (installed[i] < bundled[i]) break;
    }
    return PEO_INSTALL_UPDATED;
}

static int stage(Part *part) {
#ifdef _WIN32
    unsigned pid = GetCurrentProcessId();
#else
    unsigned pid = (unsigned)getpid();
#endif
    int n = snprintf(part->temp, PATH_CAP, "%s.peo.%u.tmp", part->path, pid);
    if (n < 0 || n >= PATH_CAP) return 0;
#ifdef _WIN32
    int fd = _open(part->temp, _O_CREAT | _O_EXCL | _O_BINARY | _O_WRONLY, _S_IREAD | _S_IWRITE);
    if (fd < 0) return 0;
    FILE *f = _fdopen(fd, "wb");
    if (!f) _close(fd);
#else
    int fd = open(part->temp, O_CREAT | O_EXCL | O_WRONLY, 0644);
    if (fd < 0) return 0;
    FILE *f = fdopen(fd, "wb");
    if (!f) close(fd);
#endif
    part->staged = 1;
    if (!f) return 0;
    int ok = fwrite(part->asset.data, 1, part->asset.len, f) == part->asset.len;
    if (ok && fflush(f)) ok = 0;
#ifdef _WIN32
    if (ok && _commit(fd)) ok = 0;
#else
    if (ok && fsync(fd)) ok = 0;
#endif
    if (fclose(f)) return 0;
    return ok && same_bytes(part->temp, part->asset) == 1;
}

PeoInstallResult peo_install_phone_app(const char *root, const PeoPhonePackage *app) {
    if (!root || !*root || !app || !app->slug || !app->version ||
        (strcmp(app->slug, "vcpd911") && strcmp(app->slug, "didihit") &&
         strcmp(app->slug, "peofpv") && strcmp(app->slug, "peobodycam") &&
         strcmp(app->slug, "peoradio")))
        return PEO_INSTALL_ERROR;
    Part parts[PARTS] = {
        { .name = "app.json", .asset = app->manifest },
        { .name = "icon.bc7", .asset = app->icon },
        { .name = "app.elf",  .asset = app->program }
    };
    char apps[PATH_CAP], dir[PATH_CAP];
    int n = snprintf(apps, sizeof(apps), "%s/apps", root);
    if (n < 0 || n >= PATH_CAP) return PEO_INSTALL_ERROR;
    n = snprintf(dir, sizeof(dir), "%s/%s", apps, app->slug);
    if (n < 0 || n >= PATH_CAP || !ensure_dir(root) || !ensure_dir(apps) || !ensure_dir(dir))
        return PEO_INSTALL_ERROR;
    int changed = 0;
    for (int i = 0; i < PARTS; ++i) {
        Part *p = &parts[i];
        n = snprintf(p->path, PATH_CAP, "%s/%s", dir, p->name);
        if (n < 0 || n >= PATH_CAP || !p->asset.data || !p->asset.len)
            return PEO_INSTALL_ERROR;
        p->exists = check_path(p->path, 0);
        if (p->exists < 0) return PEO_INSTALL_ERROR;
        p->match = p->exists ? same_bytes(p->path, p->asset) : 0;
        if (p->match < 0) return PEO_INSTALL_ERROR;
        if (!p->match) ++changed;
    }
    if (!changed) return PEO_INSTALL_CURRENT;
    PeoInstallResult status = check_owner(parts, app);
    if (status != PEO_INSTALL_NEW && status != PEO_INSTALL_UPDATED) return status;

    /* Stage and read back all changed parts before publishing anything.
     * FruitBasket discovers app.elf, so publish it last. Retry any interrupted
     * metadata updates on the next launch without touching user-owned files. */
    for (int i = 0; i < PARTS; ++i)
        if (!parts[i].match && !stage(&parts[i])) goto fail;
    for (int i = 0; i < PARTS; ++i) {
        Part *p = &parts[i];
        if (!p->staged) continue;
#ifdef _WIN32
        if (!MoveFileExA(p->temp, p->path, MOVEFILE_REPLACE_EXISTING)) goto fail;
#else
        if (rename(p->temp, p->path)) goto fail;
#endif
        p->staged = 0;
    }
    return status;
fail:
    for (int i = 0; i < PARTS; ++i)
        if (parts[i].staged) remove(parts[i].temp);
    return PEO_INSTALL_ERROR;
}
