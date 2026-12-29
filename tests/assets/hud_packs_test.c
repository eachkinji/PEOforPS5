/* Exercise resource installation using only a test-owned directory. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#include <process.h>
#define make_dir(path) _mkdir(path)
#define remove_dir(path) _rmdir(path)
#define test_pid() ((unsigned)_getpid())
#else
#include <unistd.h>
#define make_dir(path) mkdir(path, 0700)
#define remove_dir(path) rmdir(path)
#define test_pid() ((unsigned)getpid())
#endif
#include "hud_packs.h"

static uint8_t data[PEO_ASSET_MASK_BYTES + 1], backup[PEO_ASSET_MASK_BYTES];

static void check_report(PeoPackReport r, unsigned installed, unsigned kept, unsigned failed) {
    assert(r.installed == installed && r.unchanged == kept && r.failed == failed);
}

int main(void) {
    char root[96], dir[112], missing[112], path[5][144];
    for (unsigned i = 0; ; ++i) {
        assert(i < 64);
        snprintf(root, sizeof(root), "build/test-hud-packs-%u-%u", test_pid(), i);
        if (!make_dir(root)) break;
        assert(errno == EEXIST);
    }
    snprintf(dir, sizeof(dir), "%s/assets", root);
    snprintf(missing, sizeof(missing), "%s/empty", root);
    const char *names[] = {"hud.pack", "bodycam.pack", "badges.pack", "duty_font.pack", "radio_font.pack"};
    const long sizes[] = {65664, 65664, 4*65664, 5*98304, 25*98304};
    check_report(peo_packs_install(dir), 5, 0, 0);
    for (unsigned i = 0; i < 5; ++i) {
        snprintf(path[i], sizeof(path[i]), "%s/%s", dir, names[i]);
        FILE *f = fopen(path[i], "rb");
        assert(f && !fseek(f, 0, SEEK_END) && ftell(f) == sizes[i] && !fclose(f));
    }
    check_report(peo_packs_install(dir), 0, 5, 0);
    for (unsigned i = 0; i < PEO_ASSET_COUNT; ++i) {
        size_t n = peo_asset_size(i);
        assert(n == (i < PEO_ASSET_DUTY ? 65664u : 98304u));
        data[n] = 0x7e;
        assert(peo_pack_read(dir, i, data, n) == 1 && data[n] == 0x7e);
        assert(peo_pack_read(missing, i, backup, n) == 2 && !memcmp(data, backup, n));
        if (i < PEO_ASSET_DUTY) assert(!memcmp(data, "DDS ", 4));
        assert(!peo_pack_read(dir, i, data, n-1));
    }
    assert(!peo_pack_read(dir, PEO_ASSET_COUNT, data, sizeof(data)));
    assert(!peo_pack_read(dir, ~0U, data, sizeof(data)));
    assert(!peo_pack_read(dir, 0, NULL, sizeof(data)));
    assert(!peo_pack_read(NULL, 0, data, sizeof(data)));

    /* Equal length but obsolete contents in only one badge page. */
    assert(peo_pack_read(dir, PEO_ASSET_BADGE+2, backup, sizeof(backup)) == 1);
    FILE *f = fopen(path[2], "r+b");
    assert(f && !fseek(f, 2L*PEO_ASSET_DDS_BYTES + 7L, SEEK_SET));
    assert(fputc(backup[7] ^ 1, f) != EOF && !fclose(f));
    assert(peo_pack_read(dir, PEO_ASSET_BADGE+2, data, sizeof(data)) == 2);
    assert(!memcmp(backup, data, PEO_ASSET_DDS_BYTES));
    assert(peo_pack_read(dir, PEO_ASSET_BADGE+1, data, sizeof(data)) == 1);
    check_report(peo_packs_install(dir), 1, 4, 0);
    assert(peo_pack_read(dir, PEO_ASSET_BADGE+2, data, sizeof(data)) == 1);

    /* Missing file, truncated data, and an otherwise valid file with a tail. */
    assert(!remove(path[1]));
    f = fopen(path[3], "wb");
    assert(f && fputc(1, f) != EOF && !fclose(f));
    f = fopen(path[4], "ab");
    assert(f && fputc(1, f) != EOF && !fclose(f));
    assert(peo_pack_read(dir, PEO_ASSET_CAMERA, data, sizeof(data)) == 2);
    assert(peo_pack_read(dir, PEO_ASSET_DUTY, data, sizeof(data)) == 2);
    assert(peo_pack_read(dir, PEO_ASSET_RADIO, data, sizeof(data)) == 2);
    check_report(peo_packs_install(dir), 3, 2, 0);
    check_report(peo_packs_install(dir), 0, 5, 0);

    /* A directory at a pack path must survive a failed install. */
    assert(!remove(path[0]) && !make_dir(path[0]));
    check_report(peo_packs_install(dir), 0, 4, 1);
    assert(peo_pack_read(dir, PEO_ASSET_HUD, data, sizeof(data)) == 2);
    assert(!remove_dir(path[0]));
    check_report(peo_packs_install(path[1]), 0, 0, 5);
    for (unsigned i = 1; i < 5; ++i) assert(!remove(path[i]));
    assert(!remove_dir(dir) && !remove_dir(root));
    puts("PASS 5 HUD packs, 36 pages, unchanged, repair, conflict, fallback and bounds");
    return 0;
}
