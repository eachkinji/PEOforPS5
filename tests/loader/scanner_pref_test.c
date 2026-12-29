/* Real preference files in a private build directory, with synthetic resident telemetry. */
#include <assert.h>
#include <string.h>
#include "scanner_pref.h"
#include "script_sample.h"
#ifdef _WIN32
#include <direct.h>
#define make_dir(p) _mkdir(p)
#define remove_dir(p) _rmdir(p)
#define current_pid() ((unsigned)GetCurrentProcessId())
#else
#define make_dir(p) mkdir(p, 0700)
#define remove_dir(p) rmdir(p)
#define current_pid() ((unsigned)getpid())
#endif

static char path[160], temp[192];

static void put(const char *name, const char *data, size_t size) {
    FILE *f = fopen(name, "wb");
    assert(f && fwrite(data, 1, size, f) == size && !fclose(f));
}

static void expect(const char *name, const char *data) {
    char actual[64];
    FILE *f = fopen(name, "rb");
    assert(f && fread(actual, 1, sizeof(actual), f) == strlen(data));
    assert(!memcmp(actual, data, strlen(data)) && !ferror(f) && !fclose(f));
}

static PeoScannerPref start(int ini_mode, int audio, int effective, int rebase) {
    PeoConfig cfg;
    peo_config_set_defaults(&cfg);
    cfg.vcpd_scanner_mode = (uint8_t)ini_mode;
    cfg.vcpd_scanner_audio = (uint8_t)audio;
    PeoScannerPref p = peo_scanner_pref_load(path, &cfg);
    assert(cfg.vcpd_scanner_mode == effective && p.observed == effective);
    assert(p.ini_mode == ini_mode && p.ini_audio == audio && p.rebase == rebase);
    return p;
}

static void test_restart(void) {
    PeoScannerPref p = start(0, 1, 0, 0);
    PeoTelemetry tel = {.resident_alive = 1, .tick_count = 1};
    assert(!peo_scanner_pref_update(path, &p, &tel) && !fopen(path, "rb"));
    for (int mode = 1; mode <= 3; ++mode) {
        tel.scanner_override = (uint8_t)(mode % 3);
        ++tel.tick_count;
        assert(peo_scanner_pref_update(path, &p, &tel) == 1);
        p = start(0, 1, mode % 3, 0);
        ++tel.tick_count;
        assert(!peo_scanner_pref_update(path, &p, &tel));
    }
    expect(path, "PES1010\n");
    tel.scanner_override = 2;
    assert(peo_scanner_pref_update(path, &p, &tel) == 1);
    p = start(0, 1, 2, 0);
    tel.scanner_override = 0;
    tel.tick_count = 0;
    assert(!peo_scanner_pref_update(path, &p, &tel));
    tel.tick_count = 1;
    tel.resident_alive = 0;
    assert(!peo_scanner_pref_update(path, &p, &tel));
    tel.resident_alive = 2;
    assert(!peo_scanner_pref_update(path, &p, &tel));
    tel.resident_alive = 1;
    tel.scanner_override = 3;
    assert(!peo_scanner_pref_update(path, &p, &tel));
    expect(path, "PES1012\n");
    /* The manually edited INI wins, even if later changed back to its original value. */
    p = start(1, 1, 1, 1);
    tel.scanner_override = 1;
    tel.tick_count = 0;
    assert(!peo_scanner_pref_update(path, &p, &tel));
    expect(path, "PES1012\n");
    tel.tick_count = 5;
    assert(peo_scanner_pref_update(path, &p, &tel) == 1);
    assert(!peo_scanner_pref_update(path, &p, &tel));
    expect(path, "PES1111\n");
    start(1, 1, 1, 0);
    start(0, 1, 0, 1);
    start(1, 0, 1, 1);
    puts("PASS scanner modes survive restarts, ignore startup telemetry and yield to manual INI edits");
}

static void test_invalid_files(void) {
    const char *bad[] = {"", "PES1012", "PES1012\r", "PES1012\nX", "PES2012\n",
                         "PES1013\n", "PES101/\n", "PES1312\n", "PES1022\n"};
    for (size_t i = 0; i < sizeof(bad) / sizeof(*bad); ++i) {
        put(path, bad[i], strlen(bad[i]));
        start(0, 1, 0, 0);
        expect(path, bad[i]);
    }
    put(path, "PES1012\n", 9); /* Reject trailing NUL as well. */
    start(0, 1, 0, 0);
    puts("PASS scanner rejects incomplete, oversized and malformed preference files");
}

static void test_write_failure(void) {
    put(path, "PES1012\n", 8);
    PeoScannerPref p = start(0, 1, 2, 0);
    PeoTelemetry tel = {.resident_alive = 1, .tick_count = 1, .scanner_override = 1};
    put(temp, "busy", 4);
    assert(peo_scanner_pref_update(path, &p, &tel) == -1);
    expect(path, "PES1012\n");
    expect(temp, "busy");
    assert(!remove(temp));
    ++tel.tick_count;
    assert(!peo_scanner_pref_update(path, &p, &tel));
    expect(path, "PES1012\n");
    tel.scanner_override = 0;
    assert(peo_scanner_pref_update(path, &p, &tel) == 1);
    expect(path, "PES1010\n");
    assert(!remove(path));
    assert(!make_dir(path)); /* Fail after staging, when publishing the new record. */
    tel.scanner_override = 1;
    assert(peo_scanner_pref_update(path, &p, &tel) == -1);
    assert(!fopen(temp, "rb") && !remove_dir(path));
    puts("PASS scanner write failure preserves previous record and avoids repeated writes");
}

/* Mirror pump_telemetry's bounded read, not a direct pointer to the resident page. */
static void sample_prefix(PeoScriptSample *s, const PeoTelemetry *remote) {
    PeoTelemetry local = {0};
    memcpy(&local, remote, PEO_SCRIPT_SAMPLE_BYTES);
    assert(local.last_status_msg[0] == 0);
    peo_sample_script(s, &local);
}

static void test_script_sample(void) {
    _Static_assert(PEO_STAGE_INTERCEPT == 22 && PEO_STAGE_WITNESS_PICK == 23,
                   "preserve stage numbers from older logs");
    _Static_assert(offsetof(PeoTelemetry, sample_actor) == 60 &&
                   offsetof(PeoTelemetry, sample_other) == 64 && PEO_SCRIPT_SAMPLE_BYTES == 68,
                   "v11 script sample prefix");
    assert(!strcmp(peo_stage_name(PEO_STAGE_CONTACTS), "contacts"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_TRAFFIC), "traffic"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS), "witness"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_SCAN), "witness_scan"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_CHECK), "witness_check"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_CASE), "witness_case"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_INTERCEPT), "intercept"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_REPORT), "report"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_PICK), "witness_pick"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_SPACE), "witness_space"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_COP_LOS), "cop_los"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_FACING), "witness_facing"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_LOS), "witness_los"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_SAFE), "witness_safe"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_OFFICER_REPORT), "officer_report"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_DAMAGE), "witness_damage"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_WITNESS_NEARBY), "witness_nearby"));
    PeoScriptSample s = {0};
    PeoTelemetry t = {.resident_alive=1, .tick_count=96, .game_time_ms=5020, .script_stage=PEO_STAGE_MAP,
                      .witness_slot_low=0x19, .sample_actor=0xABCD0019U, .sample_other=0x12340032U,
                      .last_status_msg="outside sample"};
    sample_prefix(&s, &t);
    sample_prefix(&s, &t);
    assert(s.observations == 2 && s.tick == 96 && s.game_ms == 5020 && !strcmp(peo_stage_name(s.stage), "map"));
    assert(!s.actor && !s.other);
    t.script_stage = PEO_STAGE_PURSUIT;
    sample_prefix(&s, &t);
    assert(s.observations == 1 && !strcmp(peo_stage_name(s.stage), "pursuit"));
    t.tick_count++;
    sample_prefix(&s, &t);
    assert(s.observations == 1 && s.tick == 97);
    for (unsigned stage = PEO_STAGE_WITNESS; stage < PEO_STAGE_COUNT; ++stage) {
        t.script_stage = (uint8_t)stage;
        sample_prefix(&s, &t);
        sample_prefix(&s, &t);
        assert(s.stage == stage && s.observations == 2);
        if (stage == PEO_STAGE_INTERCEPT || stage == PEO_STAGE_FPV || stage == PEO_STAGE_BODYCAM || stage == PEO_STAGE_DUTY) assert(!s.actor && !s.other);
        else assert(s.actor == 0xABCD0019U && s.other == 0x12340032U);
    }
    assert(!strcmp(peo_stage_name(PEO_STAGE_FPV), "fpv"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_BODYCAM), "bodycam"));
    assert(!strcmp(peo_stage_name(PEO_STAGE_DUTY), "duty"));
    t.script_stage = PEO_STAGE_WITNESS_FACING;
    sample_prefix(&s, &t);
    t.sample_actor ^= 0x10000U;
    sample_prefix(&s, &t);
    assert(s.observations == 1 && s.actor == 0xABCC0019U);
    sample_prefix(&s, &t);
    assert(s.observations == 2);
    t.sample_other ^= 0x10000U;
    sample_prefix(&s, &t);
    assert(s.observations == 1 && s.other == 0x12350032U);
    uint8_t last_valid_stage = t.script_stage;
    t.script_stage = 255;
    sample_prefix(&s, &t);
    sample_prefix(&s, &(PeoTelemetry){0});
    assert(s.stage == last_valid_stage && s.tick == 97 && s.observations == 1);
    assert(s.actor == 0xABCC0019U && s.other == 0x12350032U);
    t.script_stage = PEO_STAGE_IDLE;
    sample_prefix(&s, &t);
    assert(!s.actor && !s.other);
    puts("PASS script progress samples retain the last valid module when the game exits");
}

int main(void) {
    test_script_sample();
    char dir[120];
    snprintf(dir, sizeof(dir), "build/scanner-pref-%u", current_pid());
    assert(!make_dir(dir));
    snprintf(path, sizeof(path), "%s/scanner.pref", dir);
    snprintf(temp, sizeof(temp), "%s.%u.tmp", path, current_pid());
    test_restart();
    test_invalid_files();
    test_write_failure();
    assert(!remove_dir(dir));
    return 0;
}
