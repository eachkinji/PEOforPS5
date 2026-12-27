/* Exercise the real file installer on inert bytes in a private build directory. */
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
#define test_chdir _chdir
#define test_getpid _getpid
#define test_mkdir(path) _mkdir(path)
#define test_rmdir _rmdir
#else
#include <unistd.h>
#define test_chdir chdir
#define test_getpid getpid
#define test_mkdir(path) mkdir(path, 0700)
#define test_rmdir rmdir
#endif

static int writes, fail_write;
static size_t test_fwrite(const void *data, size_t size, size_t count, FILE *file) {
    if (++writes == fail_write) {
        errno = ENOSPC;
        return 0;
    }
    return fwrite(data, size, count, file);
}

#define fwrite test_fwrite
#include "phone_install.c"
#undef fwrite

#define ROOT "fruitbasket"
#define APPS ROOT "/apps"
#define COP APPS "/vcpd911"
#define GANG APPS "/didihit"
#define FPV APPS "/peofpv"
#define BODYCAM APPS "/peobodycam"
#define BYTES(s) { (const unsigned char *)(s), sizeof(s) - 1 }
#define JSON(slug, version, author) "{\n \"slug\": \"" slug "\", \"version\": \"" version \
                                    "\",\n \"author\": \"" author "\"\n}"

static const PeoPhonePackage police = {
    "vcpd911", "1.5.21", BYTES(JSON("vcpd911", "1.5.21", "eachkinji")),
    BYTES("\0blue"), BYTES("dispatch\0v21")
};
static const PeoPhonePackage gang = {
    "didihit", "1.5.21", BYTES(JSON("didihit", "1.5.21", "eachkinji")),
    BYTES("\0orange"), BYTES("vehicle\0v21")
};
static const PeoPhonePackage previous = {
    "vcpd911", "1.5.20", BYTES(JSON("vcpd911", "1.5.20", "eachkinji")),
    BYTES("old-icon"), BYTES("dispatch\0v20")
};
static const PeoPhonePackage fpv = {
    "peofpv", "1.34.0", BYTES(JSON("peofpv", "1.34.0", "eachkinji")),
    BYTES("drone"), BYTES("fpv\0v34")
};
static const PeoPhonePackage bodycam = {
    "peobodycam", "1.34.0", BYTES(JSON("peobodycam", "1.34.0", "eachkinji")),
    BYTES("camera"), BYTES("bodycam\0v34")
};

static void put_fixture(const char *path, PeoAsset asset) {
    FILE *file = fopen(path, "wb");
    assert(file && fwrite(asset.data, 1, asset.len, file) == asset.len);
    assert(!fclose(file));
}

static void expect_file(const char *path, PeoAsset asset) {
    FILE *file = fopen(path, "rb");
    assert(file);
    for (size_t i = 0; i < asset.len; ++i) assert(fgetc(file) == asset.data[i]);
    assert(fgetc(file) == EOF && !ferror(file));
    assert(!fclose(file));
}

#define EXPECT_APP(dir, app) do { \
    expect_file(dir "/app.json", (app).manifest); \
    expect_file(dir "/icon.bc7", (app).icon); \
    expect_file(dir "/app.elf", (app).program); \
} while (0)

static void test_upgrade(void) {
    assert(peo_install_phone_app(ROOT, &previous) == PEO_INSTALL_NEW);
    EXPECT_APP(COP, previous);
    assert(peo_install_phone_app(ROOT, &gang) == PEO_INSTALL_NEW);
    EXPECT_APP(GANG, gang);
    put_fixture(COP "/disabled", (PeoAsset)BYTES(""));
    put_fixture(COP "/install.log", (PeoAsset)BYTES("history"));
    put_fixture(COP "/settings", (PeoAsset)BYTES("custom"));

    /* Simulate a full volume after one complete staging write. */
    fail_write = writes + 2;
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_ERROR);
    assert(writes >= fail_write);
    fail_write = 0;
    EXPECT_APP(COP, previous);
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_UPDATED);
    EXPECT_APP(COP, police);
    EXPECT_APP(GANG, gang);
    writes = 0;
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_CURRENT);
    assert(peo_install_phone_app(ROOT, &gang) == PEO_INSTALL_CURRENT);
    assert(writes == 0);
}

static void test_repairs(void) {
    assert(!remove(COP "/icon.bc7"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_UPDATED);
    EXPECT_APP(COP, police);
    put_fixture(COP "/icon.bc7", (PeoAsset)BYTES("\0blue!"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_UPDATED);
    EXPECT_APP(COP, police);
    put_fixture(COP "/app.elf", (PeoAsset)BYTES("dispatch\0bad"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_UPDATED);
    EXPECT_APP(COP, police);
    assert(!remove(COP "/app.elf"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_UPDATED);
    EXPECT_APP(COP, police);
    assert(!remove(COP "/app.json"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_UPDATED);
    put_fixture(COP "/app.json", (PeoAsset)BYTES("{"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_UPDATED);
    EXPECT_APP(COP, police);
    assert(!remove(COP "/icon.bc7"));
    assert(!test_mkdir(COP "/icon.bc7"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_ERROR);
    assert(!test_rmdir(COP "/icon.bc7"));
    expect_file(COP "/app.elf", police.program);
    expect_file(COP "/app.json", police.manifest);
    put_fixture(COP "/icon.bc7", police.icon);
}

static void test_ownership(void) {
    static const PeoAsset newer = BYTES(
        "{\"dependencies\":[" JSON("didihit", "1.0.0", "other") "],"
        "\"notes\":\"ignore \\\"author\\\": \\\"other\\\" and }\","
        "\"slug\":\"vcpd911\",\"version\":\"1.10.0\",\"author\":\"eachkinji\"}");
    static const PeoAsset unknown[] = {
        BYTES(JSON("vcpd911", "1.5.20", "someone-else")),
        BYTES(JSON("didihit", "1.5.20", "eachkinji")),
        BYTES("{\"dependencies\":[" JSON("vcpd911", "1.5.20", "eachkinji") "]}"),
        BYTES("{\"slug\":\"vcpd911\",\"version\":\"1.5.20\","
              "\"metadata\":{\"author\":\"eachkinji\"}}"),
        BYTES("{\"slug\":\"vcpd911\",\"version\":\"1.5.20\","
              "\"author\":\"eachkinji\",\"author\":\"other\"}"),
        BYTES("{\"slug\":\"didihit\",\"slug\":\"vcpd911\","
              "\"version\":\"1.5.20\",\"author\":\"eachkinji\"}"),
        BYTES("{\"slug\":\"vcpd911\",\"author\":\"eachkinji\","
              "\"version\":\"1.5.20\",\"version\":\"2.0.0\"}"),
        BYTES("{\"slug\":\"vcpd911\" \"author\":\"eachkinji\",\"version\":\"1.5.20\"}"),
        BYTES("{\"slug\":\"vcpd911\",\"author\":\"eachkinji\",\"version\":\"1.5.20\",}"),
        BYTES("{\"slug\":\"vcpd911\",\"author\":\"eachkinji\",\"version\":\"1.5.20\","
              "\"\\u0073lug\":\"other\"}"),
        BYTES("{\"slug\":\"vcpd911\",\"author\":\"eachkinji\",\"version\":\"1.5.20\","
              "\"requires\":[{\"name\":\"broken\"}}}"),
        BYTES("{")
    };
    put_fixture(COP "/app.elf", (PeoAsset)BYTES("other-program"));
    put_fixture(COP "/app.json", newer);
    writes = 0;
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_NEWER);
    expect_file(COP "/app.json", newer);
    for (size_t i = 0; i < sizeof(unknown) / sizeof(*unknown); ++i) {
        put_fixture(COP "/app.json", unknown[i]);
        assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_CONFLICT);
        expect_file(COP "/app.json", unknown[i]);
    }
    assert(!remove(COP "/app.json"));
    assert(peo_install_phone_app(ROOT, &police) == PEO_INSTALL_CONFLICT);
    expect_file(COP "/app.elf", (PeoAsset)BYTES("other-program"));
    assert(writes == 0);
    put_fixture(COP "/app.json", police.manifest);

    PeoPhonePackage invalid = police;
    invalid.slug = "../other";
    assert(peo_install_phone_app(ROOT, &invalid) == PEO_INSTALL_ERROR);
    invalid.slug = "other";
    assert(peo_install_phone_app(ROOT, &invalid) == PEO_INSTALL_ERROR);
    assert(writes == 0);
}

#define REMOVE_APP(dir) do { \
    assert(!remove(dir "/app.json")); \
    assert(!remove(dir "/icon.bc7")); \
    assert(!remove(dir "/app.elf")); \
    assert(!test_rmdir(dir)); \
} while (0)

static void test_camera_apps(void) {
    /* An upgrade from the original two apps only needs two new installs. */
    assert(peo_install_phone_app(ROOT, &fpv) == PEO_INSTALL_NEW);
    assert(peo_install_phone_app(ROOT, &bodycam) == PEO_INSTALL_NEW);
    EXPECT_APP(FPV, fpv);
    EXPECT_APP(BODYCAM, bodycam);
    put_fixture(FPV "/disabled", (PeoAsset)BYTES(""));
    put_fixture(BODYCAM "/settings", (PeoAsset)BYTES("saved"));
    writes = 0;
    assert(peo_install_phone_app(ROOT, &fpv) == PEO_INSTALL_CURRENT);
    assert(peo_install_phone_app(ROOT, &bodycam) == PEO_INSTALL_CURRENT);
    assert(writes == 0);

    /* A conflict or a newer version in one app must not block the other. */
    const PeoAsset newer = BYTES(JSON("peofpv", "1.35.0", "eachkinji"));
    const PeoAsset foreign = BYTES(JSON("peobodycam", "1.0.0", "other"));
    const PeoAsset unknown = BYTES("other-program");
    put_fixture(FPV "/app.json", newer);
    put_fixture(BODYCAM "/app.json", foreign);
    put_fixture(BODYCAM "/app.elf", unknown);
    assert(peo_install_phone_app(ROOT, &fpv) == PEO_INSTALL_NEWER);
    assert(peo_install_phone_app(ROOT, &bodycam) == PEO_INSTALL_CONFLICT);
    assert(!writes);
    expect_file(FPV "/app.json", newer);
    expect_file(BODYCAM "/app.json", foreign);
    expect_file(BODYCAM "/app.elf", unknown);

    put_fixture(FPV "/app.json", fpv.manifest);
    assert(!remove(FPV "/icon.bc7"));
    assert(peo_install_phone_app(ROOT, &fpv) == PEO_INSTALL_UPDATED);
    EXPECT_APP(FPV, fpv);
    expect_file(FPV "/disabled", (PeoAsset)BYTES(""));
    expect_file(BODYCAM "/app.elf", unknown);
    put_fixture(BODYCAM "/app.json", (PeoAsset)BYTES(JSON("peobodycam", "1.33.9", "eachkinji")));
    assert(peo_install_phone_app(ROOT, &bodycam) == PEO_INSTALL_UPDATED);
    EXPECT_APP(BODYCAM, bodycam);
    expect_file(BODYCAM "/settings", (PeoAsset)BYTES("saved"));

    /* Removing one app in FruitBasket leaves the others independent. */
    assert(!remove(BODYCAM "/settings"));
    REMOVE_APP(BODYCAM);
    assert(peo_install_phone_app(ROOT, &fpv) == PEO_INSTALL_CURRENT);
    assert(peo_install_phone_app(ROOT, &bodycam) == PEO_INSTALL_NEW);
    EXPECT_APP(BODYCAM, bodycam);
    EXPECT_APP(COP, police);
    EXPECT_APP(GANG, gang);
    assert(!remove(FPV "/disabled"));
    REMOVE_APP(FPV);
    REMOVE_APP(BODYCAM);
    puts("PASS independent FPV and bodycam provisioning, repair, conflict, per-app disabled and settings");
}

int main(void) {
    char dir[80];
    int n = snprintf(dir, sizeof(dir), "build/test-phone-install-%lu", (unsigned long)test_getpid());
    assert(n > 0 && (size_t)n < sizeof(dir));
    assert(!test_mkdir(dir) && !test_chdir(dir));
    test_upgrade();
    test_camera_apps();
    test_repairs();
    test_ownership();
    EXPECT_APP(GANG, gang);
    expect_file(COP "/disabled", (PeoAsset)BYTES(""));
    expect_file(COP "/install.log", (PeoAsset)BYTES("history"));
    expect_file(COP "/settings", (PeoAsset)BYTES("custom"));
    assert(!remove(COP "/disabled") && !remove(COP "/install.log") && !remove(COP "/settings"));
    REMOVE_APP(COP);
    REMOVE_APP(GANG);
    assert(!test_rmdir(APPS) && !test_rmdir(ROOT));
    assert(!test_chdir("../..") && !test_rmdir(dir));
    puts("PASS phone bundle initial install, no-op, upgrade, repair, write failure, ownership and downgrade protection");
    return 0;
}
