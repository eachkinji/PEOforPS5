#include <assert.h>
#include "config_ini.c"

_Static_assert(PEO_CTRL_VERSION == 23 && offsetof(PeoConfig, vcpd_scanner_mode) == 172 && offsetof(PeoConfig, vcpd_anchor_z_offset) == 12 &&
               offsetof(PeoConfig, crime_stars_shooting) == 28 && offsetof(PeoConfig, crime_post_circle_cd_ms) == 36 &&
               offsetof(PeoConfig, pursuit_response_mode) == 27 &&
               offsetof(PeoConfig, crime_group_radius) == 60 &&
               offsetof(PeoConfig, crime_blip_radius) == 64 &&
               offsetof(PeoConfig, ai_react_radius) == 84 && offsetof(PeoConfig, arrest_cop_detect_radius) == 144 &&
               offsetof(PeoConfig, crime_fallback_report) == 166 && offsetof(PeoConfig, mission_resume_delay_ms) == 168,
               "v17 must retain the original 172-byte configuration prefix");

static void check_reference_config(const char *path) {
    PeoConfig cfg;
    for (int i = 0; i < 3; ++i) {
        FILE *out = fopen(path, "w");
        assert(out);
        fputs("[callVCPD]\nscanner_radio_mode=-1\nui_mode=3\nstartup_delay_ms=520\n"
              "[NpcCrimeReport]\none_blue_circle_at_a_time=1\nskip_if_cop_within=0\n"
              "[PursuitDispatch]\npatrol_quota_1star=0\nescape_speed=200\n", out);
        fputs(i ? "star3_after_ms=72000\n" : "star3_after_ms=60000\n", out);
        if (i == 2) fputs("star_1_to_2_sec=0\nstar_4_to_5_sec=3600\n", out);
        fclose(out);
        assert(peo_load_ini(path, &cfg, NULL));
        assert(cfg.vcpd_scanner_mode == 2 && cfg.vcpd_ui_mode == 3 && cfg.vcpd_startup_delay_ms == 520);
        assert(cfg.crime_one_circle && !cfg.crime_skip_cop_radius);
        assert(!cfg.pursuit_quota1 && cfg.pursuit_escape_speed == 200.f);
        assert(cfg.pursuit_legacy_timing == (i == 1));
        assert(cfg.pursuit_step12_sec == (i == 2 ? 0 : 45));
        assert(cfg.pursuit_step45_sec == (i == 2 ? 3600 : 150));
    }
    /* The retired single-case default in a legacy configuration
     * must not silently suppress the next witness after an upgrade. */
    for (int modern = 0; modern <= 1; ++modern) {
        FILE *out = fopen(path, "w");
        assert(out);
        fputs("; PEO 1.5 PS5\n[callVCPD]\nfruitbasket_enabled=1\nblue_circle_scanner_audio=0\nmax_reinforce_waves=3\n"
              "[NpcCrimeReport]\none_blue_circle_at_a_time=1\nskip_if_cop_within=7.0\n"
              "[PursuitDispatch]\nstar3_after_ms=60000\nstar4_after_ms=180000\nstar5_after_ms=300000\n",out);
        if (modern) fputs("star_1_to_2_sec=45\n",out);
        fclose(out);
        assert(peo_load_ini(path, &cfg, NULL));
        assert(cfg.crime_one_circle == modern && !cfg.pursuit_legacy_timing && !cfg.vcpd_scanner_audio);
        assert(cfg.vcpd_max_reinforce == (modern ? 3 : 255));
    }
    for (int limit = 0; limit <= 10; ++limit) {
        FILE *out = fopen(path, "w");
        assert(out);
        fprintf(out, "[callVCPD]\nfruitbasket_enabled=1\nmax_reinforce_waves=%d\n"
                     "[PursuitDispatch]\nstar3_after_ms=60000\n", limit);
        fclose(out);
        assert(peo_load_ini(path, &cfg, NULL));
        assert(cfg.vcpd_max_reinforce == (limit == 3 ? 255 : limit));
    }
    for (int mode = 0; mode < 5; ++mode) {
        FILE *out = fopen(path, "w");
        assert(out);
        if (mode != 3) fputs("; PEO PS5 自动生成的默认配置\n", out);
        fprintf(out, "[callVCPD]\nfruitbasket_enabled=1\nmax_reinforce_waves=%d\n"
                     "[PursuitDispatch]\nstar3_after_ms=60000\nstar_1_to_2_sec=45\n",
                     mode == 1 ? 0 : mode == 2 ? 6 : 10);
        if (mode == 4) fputs("[RandomCrime]\n", out);
        fclose(out);
        assert(peo_load_ini(path, &cfg, NULL));
        assert(cfg.vcpd_max_reinforce == (mode == 0 ? 255 : mode == 1 ? 0 : mode == 2 ? 6 : 10));
        assert(!cfg.pursuit_max_requests && cfg.gang_max_reinforce == 5);
    }
    puts("PASS unlimited police default, legacy stock migration, explicit limits and independent gang budget");
}

static void check_crime_config(const char *path) {
    check_reference_config(path);
    PeoConfig cfg, expected;
    peo_config_set_defaults(&expected);
    assert(expected.crime_report_carjack == 1 && expected.crime_report_hit_and_run == 1 &&
           expected.crime_report_gang_members == 1 && expected.crime_fallback_report == 1);
    FILE *out = fopen(path, "w");
    assert(out);
    fputs("[NpcCrimeReport]\nenable_fallback_report=0\n", out);
    fclose(out);
    assert(peo_load_ini(path, &cfg, NULL) && !cfg.crime_fallback_report && cfg.crime_enabled &&
           cfg.ai_fix_cop_direct_witness && cfg.crime_wanted_blip_enabled && !cfg.crime_blip_live);
    out = fopen(path, "w");
    assert(out);
    fputs("[NpcCrimeReport]\nwanted_map_blip_live=1\n", out);
    fclose(out);
    assert(peo_load_ini(path, &cfg, NULL) && cfg.crime_blip_live && cfg.crime_wanted_blip_enabled);
    _Static_assert(offsetof(PeoConfig, crime_blip_live) + 2 == offsetof(PeoConfig, callout_min_sec),
                   "preserve the old config prefix up to the new timers");
    /* Native witness remains retired. The PC single-case option is opt-in. */
    for (int legacy = 0; legacy <= 1; ++legacy) {
        for (int enabled = 0; enabled <= 1; ++enabled) {
            out = fopen(path, "w");
            assert(out);
            fprintf(out, "[NpcCrimeReport]\nenable_fallback_report=%d\nuse_native_witness=%d\n"
                         "one_blue_circle_at_a_time=%d\none_blue_circle=%d\n"
                         "skip_if_cop_within=25.0\npost_circle_cooldown_ms=4321\n",
                    enabled, legacy, legacy, legacy);
            fclose(out);
            PeoConfig compatible = expected;
            compatible.crime_fallback_report = (uint8_t)enabled;
            compatible.crime_post_circle_cd_ms = 4321;
            compatible.crime_one_circle = (uint8_t)legacy;
            compatible.crime_skip_cop_radius = 25.f;
            assert(peo_load_ini(path, &cfg, NULL) && !memcmp(&cfg, &compatible, sizeof(cfg)));
        }
    }
    const struct { const char *keys; uint8_t carjack, hit_and_run, gang; } cases[] = {
        {"report_melee=1\n", 1, 1, 1},
        {"report_carjack=0\n", 0, 1, 1},
        {"report_hit_and_run=0\n", 1, 0, 1},
        {"report_gang_members=0\n", 1, 1, 0},
        {"report_carjack=0\nreport_hit_and_run=0\nreport_gang_members=0\n", 0, 0, 0},
        {"report_carjack=0\nreport_hit_and_run=0\nreport_gang_members=0\n"
         "report_carjack=2\nreport_hit_and_run=-1\nreport_gang_members=bad\n", 1, 1, 1},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        FILE *f = fopen(path, "w");
        assert(f);
        fprintf(f, "[NpcCrimeReport]\n%s", cases[i].keys);
        fclose(f);
        expected.crime_report_carjack = cases[i].carjack;
        expected.crime_report_hit_and_run = cases[i].hit_and_run;
        expected.crime_report_gang_members = cases[i].gang;
        assert(peo_load_ini(path, &cfg, NULL) && !memcmp(&cfg, &expected, sizeof(cfg)));
    }
}

static void check_dispatch_config(const char *path) {
    PeoConfig cfg, expected;
    peo_config_set_defaults(&expected);
    assert(expected.law_last_seen_search == 1 && expected.law_dynamic_backup == 1);
    const struct { const char *keys; uint8_t search, backup; } cases[] = {
        {"", 1, 1},
        {"last_seen_search=0\ndynamic_backup=0\n", 0, 0},
        {"last_seen_search=0\ndynamic_backup=1\n", 0, 1},
        {"last_seen_search=1\ndynamic_backup=0\n", 1, 0},
        {"last_seen_search=0\ndynamic_backup=0\nlast_seen_search=2\n", 1, 0},
        {"last_seen_search=0\ndynamic_backup=0\ndynamic_backup=-1\n", 0, 1},
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        FILE *f = fopen(path, "w");
        assert(f);
        fprintf(f, "[PursuitDispatch]\n%s", cases[i].keys);
        fclose(f);
        expected.law_last_seen_search = cases[i].search;
        expected.law_dynamic_backup = cases[i].backup;
        assert(peo_load_ini(path, &cfg, NULL) && !memcmp(&cfg, &expected, sizeof(cfg)));
    }
}

static void check_gang_config(const char *path) {
    PeoConfig cfg, expected;
    peo_config_set_defaults(&expected);
    assert(expected.gang_faction == PEO_FACTION_RANDOM && !expected.gang_air_support);
    /* Existing installations have only the original GangHit keys. */
    const char *legacy = "[GangHit]\nwave_size=4\nmax_reinforce_waves=5\nweapon_tier=7\nvehicle_style=3\n";
    expected.gang_wave_size = 4;
    expected.gang_max_reinforce = 5;
    expected.gang_weapon_tier = 7;
    expected.gang_vehicle_style = 3;
    FILE *f = fopen(path, "w");
    assert(f);
    fputs(legacy, f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, NULL) && !memcmp(&cfg, &expected, sizeof(cfg)));

    for (int faction = 0; faction <= PEO_GANG_FACTION_MAX; ++faction) {
        for (int air = 0; air <= 1; ++air) {
            f = fopen(path, "w");
            assert(f);
            fprintf(f, "%sfaction=%d\nair_support=%d\n", legacy, faction, air);
            fclose(f);
            expected.gang_faction = (uint8_t)faction;
            expected.gang_air_support = (uint8_t)air;
            assert(peo_load_ini(path, &cfg, NULL) && !memcmp(&cfg, &expected, sizeof(cfg)));
        }
    }
    /* Reject bad values independently, including after a previous valid key. */
    f = fopen(path, "w");
    assert(f);
    fputs("[GangHit]\nfaction=8\nair_support=1\nfaction=9\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, NULL) && !cfg.gang_faction && cfg.gang_air_support == 1);
    f = fopen(path, "w");
    assert(f);
    fputs("[GangHit]\nfaction=8\nair_support=1\nair_support=2\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, NULL) && cfg.gang_faction == 8 && !cfg.gang_air_support);
    f = fopen(path, "w");
    assert(f);
    fputs("[GangHit]\nfaction=-1\nair_support=-1\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, NULL) && !cfg.gang_faction && !cfg.gang_air_support);
}

int main(void) {
    PeoConfig cfg, def;
    PeoHostSettings host;
    peo_config_set_defaults(&def);
    assert(def.gang_weapon_tier == PEO_GANG_TEAM_FACTION);
    assert(peo_load_ini("config/peo.ini", &cfg, &host) == 1);
    assert(!memcmp(&cfg, &def, sizeof(cfg)) && !host.web_enabled);
    assert(cfg.vcpd_phone_app_enabled && cfg.fruitbasket_enabled);
    assert(!strcmp(host.web_ui_bind, "127.0.0.1") && !host.web_ui_token[0]);
    const char *path = "build/test-loader-config.ini";
    assert(cfg.pursuit_response_mode == PEO_RESPONSE_ASSISTED && cfg.crime_group_radius == 40.f);
    for (int mode = 0; mode <= 5; ++mode) {
        FILE *profile = fopen(path, "w");
        assert(profile);
        fprintf(profile, "[PursuitDispatch]\nresponse_mode=%d\n[NpcCrimeReport]\ngroup_radius=%d\n",
                mode, mode * 25);
        fclose(profile);
        assert(peo_load_ini(path, &cfg, &host));
        assert(cfg.pursuit_response_mode == (mode <= 4 ? mode : 4));
        assert(cfg.crime_group_radius == (mode <= 4 ? mode * 25.f : 40.f));
    }
    FILE *f = fopen(path, "w");
    assert(f);
    assert(cfg.callout_mask == 15 && cfg.callout_min_sec == 75 && cfg.callout_max_sec == 150);
    fputs("[Callouts]\nmin_quiet_sec=20\nmax_quiet_sec=50\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host) && cfg.callout_min_sec == 20 && cfg.callout_max_sec == 50);
    f = fopen(path, "w");
    assert(f);
    fputs("[Callouts]\nfamilies=2\nmin_quiet_sec=15\nmax_quiet_sec=3600\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host) && cfg.callout_mask == 2 &&
           cfg.callout_min_sec == 15 && cfg.callout_max_sec == 3600);
    f = fopen(path, "w");
    assert(f);
    fputs("[Callouts]\nfamilies=16\nmin_quiet_sec=60\nmax_quiet_sec=30\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host) && !memcmp(&cfg, &def, sizeof(cfg)));
    f = fopen(path, "w");
    assert(f);
    fputs("\xef\xbb\xbf[general]\nmission_resume_delay_ms=-1\nweb_ui_token=short\nweb_ui_enabled=1\n"
          "[PursuitDispatch]\nmin_stars=abc\nstar3_ms=200000\nstar4_ms=500\nstar5_ms=1000\n"
          "dispatch_interval_min_sec=80\nflee_speed_min=NaN\nescape_task_enabled=0\n"
          "[ArrestNPC]\nmax_concurrent=5\nstandoff_ms=15000\ncop_detect_radius=inf\n"
          "[callVCPD]\ninitial_level=3junk\ncrime_index=119\nmax_reinforce_waves=254\n"
          "[GangHit]\nwave_size=4\nmax_reinforce_waves=255\nweapon_tier=1.5\n"
          "[PoliceAiFix]\nmax_engaged_cops=17\n[broken\nmax_engaged_cops=2\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host));
    assert(!host.web_enabled);
    def.vcpd_crime_index = 119;
    def.gang_wave_size = 4;
    def.pursuit_escape_task = 0;
    assert(!memcmp(&cfg, &def, sizeof(cfg)));
    f = fopen(path, "w");
    assert(f);
    fputs("[Global]\nweb_ui_token=abcdefghijk_12345-6789\nweb_ui_enabled=1\n"
          "[callVCPD]\nfruitbasket_enabled=1\nmax_reinforce_waves=255\n[GangHit]\nmax_reinforce_waves=5\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host));
    assert(host.web_enabled && cfg.fruitbasket_enabled && cfg.vcpd_max_reinforce == 255 && cfg.gang_max_reinforce == 5);
    assert(!remove(path));
    assert(!peo_load_ini(path, &cfg, &host));
    assert(cfg.fruitbasket_enabled && cfg.vcpd_phone_app_enabled);
    assert(peo_load_ini(path, &cfg, &host) && cfg.fruitbasket_enabled);
    assert(cfg.gang_faction == PEO_FACTION_RANDOM && !cfg.gang_air_support);
    f = fopen(path, "r");
    assert(f);
    char line[512];
    int faction_key = 0, air_key = 0, weapon_key = 0;
    int carjack_key = 0, hit_and_run_key = 0, gang_report_key = 0, fallback_key = 0;
    while (fgets(line, sizeof(line), f)) {
        if (!strcmp(line, "weapon_tier=9\n")) ++weapon_key;
        if (!strcmp(line, "faction=0\n")) ++faction_key;
        if (!strcmp(line, "air_support=0\n")) ++air_key;
        if (!strcmp(line, "report_carjack=1\n")) ++carjack_key;
        if (!strcmp(line, "report_hit_and_run=1\n")) ++hit_and_run_key;
        if (!strcmp(line, "report_gang_members=1\n")) ++gang_report_key;
        if (!strcmp(line, "enable_fallback_report=1\n")) ++fallback_key;
        assert(!strstr(line, "use_native_witness=") && !strstr(line, "one_blue_circle="));
    }
    fclose(f);
    assert(faction_key == 1 && air_key == 1 && weapon_key == 1);
    assert(carjack_key == 1 && hit_and_run_key == 1 && gang_report_key == 1 && fallback_key == 1);
    f = fopen(path, "w");
    assert(f);
    fputs("[callVCPD]\nfruitbasket_enabled=0\ninitial_level=4\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host) && !cfg.fruitbasket_enabled && cfg.vcpd_initial_level == 4);
    for (int tier = -1; tier <= PEO_GANG_WEAPON_MAX + 1; ++tier) {
        f = fopen(path, "w");
        assert(f);
        fprintf(f, "[GangHit]\nweapon_tier=%d\nvehicle_style=4\n", tier);
        fclose(f);
        assert(peo_load_ini(path, &cfg, &host));
        assert(cfg.gang_weapon_tier == peo_gang_weapon_tier(tier));
        if (tier >= 0 && tier <= 9) assert(cfg.gang_weapon_tier == tier);
        else assert(cfg.gang_weapon_tier == PEO_GANG_TEAM_FACTION);
        assert(cfg.gang_vehicle_style == 0);
    }
    check_gang_config(path);
    /* 新边界：wave_size 1..12, max_reinforce_waves 0..10, hold_radius 5..30, player_cordon_shield 0..1 */
    f = fopen(path, "w");
    assert(f);
    fputs("[GangHit]\nwave_size=12\nmax_reinforce_waves=10\nhold_radius=30\n"
          "[NpcCrimeReport]\nplayer_cordon_shield=0\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host));
    assert(cfg.gang_wave_size == 12 && cfg.gang_max_reinforce == 10 &&
           cfg.gang_hold_radius == 30 && cfg.law_player_cordon_shield == 0);
    f = fopen(path, "w");
    assert(f);
    fputs("[GangHit]\nwave_size=13\nmax_reinforce_waves=11\nhold_radius=4\n"
          "[NpcCrimeReport]\nplayer_cordon_shield=2\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host));
    assert(cfg.gang_wave_size == 3 && cfg.gang_max_reinforce == 5 &&
           cfg.gang_hold_radius == 20 && cfg.law_player_cordon_shield == 0);
    check_crime_config(path);
    check_dispatch_config(path);
    /* Verify new roadblock_enabled and duty_wanted_music options. */
    assert(def.pursuit_roadblock_enabled == 1 && def.duty_wanted_music == 1);
    f = fopen(path, "w");
    assert(f);
    fputs("[PursuitDispatch]\nroadblock_enabled=0\n[callVCPD]\nduty_wanted_music=0\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host) && !cfg.pursuit_roadblock_enabled && !cfg.duty_wanted_music);
    f = fopen(path, "w");
    assert(f);
    fputs("[PursuitDispatch]\nroadblock_enabled=2\n[callVCPD]\nduty_wanted_music=-1\n", f);
    fclose(f);
    assert(peo_load_ini(path, &cfg, &host) && cfg.pursuit_roadblock_enabled == 1 && cfg.duty_wanted_music == 1);
    assert(!remove(path));
    puts("PASS INI defaults, aliases, ranges, recovery, legacy GangHit, faction, air support, crime, dispatch, roadblock & duty music options");
}
