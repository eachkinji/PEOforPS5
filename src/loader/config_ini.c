/*
 * /data/peo/peo.ini 轻量解析实现（同时兼容 config/peo.ini 完整键名与简写键名）
 */
#include "config_ini.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define strcasecmp _stricmp
#else
#include <strings.h>
#endif
#include <errno.h>
#include <stddef.h>
#include <ctype.h>

static char *trim(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t n = strlen(s);
    while (n > 0 && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
    return s;
}

enum FieldKind { U8, U16, U32, F32 };
typedef struct Field {
    const char *section, *name;
    size_t offset;
    enum FieldKind kind;
    int min, max;
} Field;

#define FIELD(sec, key, member, kind, min, max) {sec, key, offsetof(PeoConfig, member), kind, min, max}
static const Field fields[] = {
    FIELD("PoliceAiFix", "fix_npc_melee_player", ai_melee_player, U8, 0, 1),
    FIELD("PoliceAiFix", "melee_ignore_when_player_wanted", ai_melee_ignore_wanted, U8, 0, 1),
    FIELD("PoliceAiFix", "melee_react_radius", ai_melee_react_radius, F32, 0, 500),
    FIELD("PoliceAiFix", "melee_witness_on_foot_only", ai_melee_foot_only, U8, 0, 1),
    FIELD("PoliceAiFix", "reissue_cooldown_ms", ai_reissue_ms, U32, 250, 60000),
    FIELD("NpcCrimeReport", "attach_description", crime_attach_description, U8, 0, 1),
    FIELD("NpcCrimeReport", "one_blue_circle_at_a_time", crime_one_circle, U8, 0, 1),
    FIELD("NpcCrimeReport", "skip_if_cop_within", crime_skip_cop_radius, F32, 0, 200),
    FIELD("callVCPD", "ui_mode", vcpd_ui_mode, U8, 1, 3),
    FIELD("callVCPD", "startup_delay_ms", vcpd_startup_delay_ms, U32, 0, 60000),
    FIELD("callVCPD", "close_block_grace_ms", vcpd_close_block_grace_ms, U32, 0, 5000),
    FIELD("callVCPD", "block_controls", vcpd_block_controls, U8, 0, 1),
    FIELD("PursuitDispatch", "manual_dispatch_enabled", pursuit_manual_dispatch, U8, 0, 1),
    FIELD("PursuitDispatch", "test_spawn_stars", pursuit_test_stars, U8, 1, 5),
    FIELD("PursuitDispatch", "test_spawn_snap_road", pursuit_test_snap_road, U8, 0, 1),
    FIELD("PursuitDispatch", "test_spawn_distance", pursuit_test_distance, F32, 6, 60),
    FIELD("callVCPD", "scanner_radio_mode", vcpd_scanner_mode, U8, 0, 2),
    FIELD("NpcCrimeReport", "report_armed_combat", crime_report_armed, U8, 0, 1),
    FIELD("NpcCrimeReport", "stars_carjack", crime_stars_carjack, U8, 1, 5),
    FIELD("NpcCrimeReport", "witness_require_los", crime_require_los, U8, 0, 1),
    FIELD("NpcCrimeReport", "max_tracked_criminals", crime_max_tracked, U8, 1, 24),
    FIELD("NpcCrimeReport", "allow_report_when_player_wanted", crime_when_wanted, U8, 0, 1),
    FIELD("NpcCrimeReport", "notify_mode", crime_notify, U8, 0, 1),
    FIELD("NpcCrimeReport", "notify_show_detail", crime_notify_detail, U8, 0, 1),
    FIELD("NpcCrimeReport", "fallback_delay_ms", crime_fallback_ms, U32, 0, 18000),
    FIELD("NpcCrimeReport", "report_cooldown_ms", crime_retry_ms, U32, 0, 3600000),
    FIELD("NpcCrimeReport", "notify_cooldown_ms", crime_notify_cd_ms, U32, 0, 3600000),
    FIELD("NpcCrimeReport", "melee_max_target_dist", crime_melee_range, F32, 1, 50),
    FIELD("PursuitDispatch", "star_1_to_2_sec", pursuit_step12_sec, U32, 0, 3600),
    FIELD("PursuitDispatch", "star_2_to_3_sec", pursuit_step23_sec, U32, 0, 3600),
    FIELD("PursuitDispatch", "star_3_to_4_sec", pursuit_step34_sec, U32, 0, 3600),
    FIELD("PursuitDispatch", "star_4_to_5_sec", pursuit_step45_sec, U32, 0, 3600),
    FIELD("PursuitDispatch", "max_dispatch_requests", pursuit_max_requests, U32, 0, 1000),
    FIELD("PursuitDispatch", "escape_reissue_ms", pursuit_escape_reissue_ms, U32, 0, 10000),
    FIELD("PursuitDispatch", "escape_speed", pursuit_escape_speed, F32, 0, 200),
    FIELD("PursuitDispatch", "dispatch_initial", pursuit_dispatch_initial, U8, 0, 1),
    FIELD("PursuitDispatch", "dispatch_on_tier", pursuit_dispatch_tier, U8, 0, 1),
    FIELD("PursuitDispatch", "freeroam_idle_cop_recruit", pursuit_idle_recruit, U8, 0, 1),
    FIELD("PursuitDispatch", "freeroam_stale_order_reassign", pursuit_stale_reassign, U8, 0, 1),
    FIELD("PursuitDispatch", "patrol_quota_boost_enabled", pursuit_quota_boost, U8, 0, 1),
    FIELD("PursuitDispatch", "patrol_quota_1star", pursuit_quota1, U8, 0, 32),
    FIELD("PursuitDispatch", "patrol_quota_2star", pursuit_quota2, U8, 0, 32),
    FIELD("PursuitDispatch", "patrol_quota_3star", pursuit_quota3, U8, 0, 32),
    FIELD("PursuitDispatch", "patrol_quota_4star", pursuit_quota4, U8, 0, 32),
    FIELD("PursuitDispatch", "patrol_quota_5star", pursuit_quota5, U8, 0, 32),
    FIELD("ArrestNPC", "unblock_suspect_for_grapple", arrest_unblock_grapple, U8, 0, 1),
    FIELD("ArrestNPC", "native_arrest_hand_to_escort", arrest_native_escort, U8, 0, 1),
    FIELD("ArrestNPC", "native_arrest_pair_wait_ms", arrest_pair_wait_ms, U32, 250, 20000),
    FIELD("ArrestNPC", "native_arrest_anim_cap_ms", arrest_anim_cap_ms, U32, 500, 30000),
    FIELD("ArrestNPC", "native_arrest_start_dist", arrest_start_dist, F32, 1, 3),
    FIELD("ArrestNPC", "depart_drive_speed", arrest_depart_speed, F32, 1, 60),
    FIELD("ArrestNPC", "backup_spawn_distance", arrest_backup_spawn_distance, F32, 10, 300),
    FIELD("ArrestNPC", "backup_drive_speed", arrest_backup_drive_speed, F32, 1, 60),
    FIELD("Global", "mission_guard_enabled", mission_guard_enabled, U8, 0, 1),
    FIELD("Global", "mission_resume_delay_ms", mission_resume_delay_ms, U32, 0, 86400000),
    FIELD("Global", "debug_log", debug_log, U8, 0, 1),
    FIELD("callVCPD", "enabled", vcpd_enabled, U8, 0, 1),
    FIELD("callVCPD", "phone_app_enabled", vcpd_phone_app_enabled, U8, 0, 1),
    FIELD("callVCPD", "fruitbasket_enabled", fruitbasket_enabled, U8, 0, 1),
    FIELD("callVCPD", "initial_level", vcpd_initial_level, U8, 1, 5),
    FIELD("callVCPD", "dispatch_mode", vcpd_dispatch_mode, U8, 0, 1),
    FIELD("callVCPD", "blue_circle_scanner_audio", vcpd_scanner_audio, U8, 0, 1),
    FIELD("callVCPD", "fake_call_enabled", vcpd_fake_call_enabled, U8, 0, 1),
    FIELD("callVCPD", "max_reinforce_waves", vcpd_max_reinforce, U8, 0, 10),
    FIELD("callVCPD", "crime_index", vcpd_crime_index, U16, 0, 119),
    FIELD("callVCPD", "gamepad_shortcuts", vcpd_gamepad_shortcuts, U8, 0, 1),
    FIELD("callVCPD", "anchor_z_offset", vcpd_anchor_z_offset, F32, -100, -1),
    FIELD("GangHit", "enabled", gang_enabled, U8, 0, 1),
    FIELD("GangHit", "wave_size", gang_wave_size, U8, 1, 12),
    FIELD("GangHit", "max_reinforce_waves", gang_max_reinforce, U8, 0, 10),
    FIELD("GangHit", "hold_radius", gang_hold_radius, U8, 5, 30),
    FIELD("GangHit", "weapon_tier", gang_weapon_tier, U8, 0, 9),
    FIELD("GangHit", "vehicle_style", gang_vehicle_style, U8, 0, 3),
    FIELD("GangHit", "faction", gang_faction, U8, 0, 8),
    FIELD("GangHit", "air_support", gang_air_support, U8, 0, 1),
    FIELD("NpcCrimeReport", "enabled", crime_enabled, U8, 0, 1),
    FIELD("NpcCrimeReport", "enable_fallback_report", crime_fallback_report, U8, 0, 1),
    FIELD("NpcCrimeReport", "report_shooting", crime_report_shooting, U8, 0, 1),
    FIELD("NpcCrimeReport", "report_melee", crime_report_melee, U8, 0, 1),
    FIELD("NpcCrimeReport", "report_carjack", crime_report_carjack, U8, 0, 1),
    FIELD("NpcCrimeReport", "report_hit_and_run", crime_report_hit_and_run, U8, 0, 1),
    FIELD("NpcCrimeReport", "report_gang_members", crime_report_gang_members, U8, 0, 1),
    FIELD("NpcCrimeReport", "group_radius", crime_group_radius, F32, 0, 100),
    FIELD("NpcCrimeReport", "player_cordon_shield", law_player_cordon_shield, U8, 0, 1),
    FIELD("NpcCrimeReport", "post_circle_cooldown_ms", crime_post_circle_cd_ms, U32, 0, 86400000),
    FIELD("NpcCrimeReport", "post_circle_cd_ms", crime_post_circle_cd_ms, U32, 0, 86400000),
    FIELD("NpcCrimeReport", "stars_shooting", crime_stars_shooting, U8, 1, 5),
    FIELD("NpcCrimeReport", "stars_melee", crime_stars_melee, U8, 1, 5),
    FIELD("NpcCrimeReport", "wanted_map_blip_enabled", crime_wanted_blip_enabled, U8, 0, 1),
    FIELD("NpcCrimeReport", "wanted_blip_enabled", crime_wanted_blip_enabled, U8, 0, 1),
    FIELD("NpcCrimeReport", "wanted_map_blip_radius", crime_blip_radius, F32, 0, 1000),
    FIELD("NpcCrimeReport", "wanted_map_blip_live", crime_blip_live, U8, 0, 1),
    FIELD("NpcCrimeReport", "blip_radius", crime_blip_radius, F32, 0, 1000),
    FIELD("NpcCrimeReport", "wanted_map_blip_flash_ms", crime_blip_flash_ms, U32, 1, 86400000),
    FIELD("NpcCrimeReport", "blip_flash_ms", crime_blip_flash_ms, U32, 1, 86400000),
    FIELD("NpcCrimeReport", "wanted_map_blip_lost_grace_ms", crime_blip_lost_grace_ms, U32, 0, 86400000),
    FIELD("NpcCrimeReport", "blip_lost_grace_ms", crime_blip_lost_grace_ms, U32, 0, 86400000),
    FIELD("NpcCrimeReport", "cop_spot_assist", crime_cop_spot_assist, U8, 0, 1),
    FIELD("NpcCrimeReport", "cop_spot_radius", crime_cop_spot_radius, F32, 0, 1000),
    FIELD("NpcCrimeReport", "witness_radius", crime_witness_radius, F32, 0, 1000),
    FIELD("NpcCrimeReport", "gun_witness_radius", crime_gun_witness_radius, F32, 0, 1000),
    FIELD("NpcCrimeReport", "melee_confirm_ms", crime_melee_confirm_ms, U32, 0, 86400000),
    FIELD("NpcCrimeReport", "tick_ms", crime_tick_ms, U32, 1, 86400000),
    FIELD("PoliceAiFix", "enabled", ai_enabled, U8, 0, 1),
    FIELD("PoliceAiFix", "fix_blue_circle_shooters", ai_fix_blue_shooters, U8, 0, 1),
    FIELD("PoliceAiFix", "fix_blue_shooters", ai_fix_blue_shooters, U8, 0, 1),
    FIELD("PoliceAiFix", "only_in_blue_circle", ai_only_in_blue_circle, U8, 0, 1),
    FIELD("PoliceAiFix", "cop_witness_npc_crimes", ai_fix_cop_direct_witness, U8, 0, 1),
    FIELD("PoliceAiFix", "fix_cop_direct_witness", ai_fix_cop_direct_witness, U8, 0, 1),
    FIELD("PoliceAiFix", "cop_attack_npc_create_blue_circle", ai_cop_attack_create_bc, U8, 0, 1),
    FIELD("PoliceAiFix", "cop_attack_create_bc", ai_cop_attack_create_bc, U8, 0, 1),
    FIELD("PoliceAiFix", "combat_mode", ai_combat_mode, U8, 0, 1),
    FIELD("PoliceAiFix", "override_combat_info", ai_override_combat_info, U8, 0, 1),
    FIELD("PoliceAiFix", "cop_attack_melee_stars", ai_cop_attack_melee_stars, U8, 1, 5),
    FIELD("PoliceAiFix", "cop_attack_gun_stars", ai_cop_attack_gun_stars, U8, 1, 5),
    FIELD("PoliceAiFix", "max_engaged_cops", ai_max_engaged_cops, U8, 0, 16),
    FIELD("PoliceAiFix", "hideout_cop_conflict", ai_hideout_cop_conflict, U8, 0, 1),
    FIELD("PoliceAiFix", "react_radius", ai_react_radius, F32, 0, 1000),
    FIELD("PoliceAiFix", "disengage_radius", ai_disengage_radius, F32, 0, 1000),
    FIELD("PoliceAiFix", "melee_witness_radius", ai_melee_witness_radius, F32, 0, 1000),
    FIELD("PoliceAiFix", "cop_gun_witness_radius", ai_gun_witness_radius, F32, 0, 1000),
    FIELD("PoliceAiFix", "gun_witness_radius", ai_gun_witness_radius, F32, 0, 1000),
    FIELD("PoliceAiFix", "threat_memory_ms", ai_threat_memory_ms, U32, 0, 86400000),
    FIELD("PursuitDispatch", "enabled", pursuit_enabled, U8, 0, 1),
    FIELD("PursuitDispatch", "response_mode", pursuit_response_mode, U8, 0, 4),
    FIELD("PursuitDispatch", "last_seen_search", law_last_seen_search, U8, 0, 1),
    FIELD("PursuitDispatch", "dynamic_backup", law_dynamic_backup, U8, 0, 1),
    FIELD("PursuitDispatch", "require_fleeing", pursuit_require_fleeing, U8, 0, 1),
    FIELD("PursuitDispatch", "min_stars", pursuit_min_stars, U8, 1, 5),
    FIELD("PursuitDispatch", "escape_task_enabled", pursuit_escape_task, U8, 0, 1),
    FIELD("PursuitDispatch", "tick_ms", pursuit_tick_ms, U32, 1, 86400000),
    FIELD("PursuitDispatch", "star3_after_ms", pursuit_star3_ms, U32, 1, 86400000),
    FIELD("PursuitDispatch", "star3_ms", pursuit_star3_ms, U32, 1, 86400000),
    FIELD("PursuitDispatch", "star4_after_ms", pursuit_star4_ms, U32, 1, 86400000),
    FIELD("PursuitDispatch", "star4_ms", pursuit_star4_ms, U32, 1, 86400000),
    FIELD("PursuitDispatch", "star5_after_ms", pursuit_star5_ms, U32, 1, 86400000),
    FIELD("PursuitDispatch", "star5_ms", pursuit_star5_ms, U32, 1, 86400000),
    FIELD("PursuitDispatch", "dispatch_interval_min_sec", pursuit_disp_min_sec, U32, 1, 3600),
    FIELD("PursuitDispatch", "dispatch_interval_max_sec", pursuit_disp_max_sec, U32, 1, 3600),
    FIELD("PursuitDispatch", "flee_speed_min", pursuit_flee_speed_min, F32, 0, 300),
    FIELD("ArrestNPC", "enabled", arrest_enabled, U8, 0, 1),
    FIELD("ArrestNPC", "max_concurrent_arrests", arrest_max_concurrent, U8, 1, 4),
    FIELD("ArrestNPC", "max_concurrent", arrest_max_concurrent, U8, 1, 4),
    FIELD("ArrestNPC", "ignore_when_player_wanted", arrest_ignore_when_wanted, U8, 0, 1),
    FIELD("ArrestNPC", "patch_arrest_is_local_player", arrest_patch_is_local, U8, 0, 1),
    FIELD("ArrestNPC", "patch_is_local", arrest_patch_is_local, U8, 0, 1),
    FIELD("ArrestNPC", "native_nonlethal_force", arrest_nonlethal_force, U8, 0, 1),
    FIELD("ArrestNPC", "nonlethal_force", arrest_nonlethal_force, U8, 0, 1),
    FIELD("ArrestNPC", "call_backup_vehicle", arrest_call_backup_veh, U8, 0, 1),
    FIELD("ArrestNPC", "cop_detect_radius", arrest_cop_detect_radius, F32, 0, 1000),
    FIELD("ArrestNPC", "search_cruiser_radius", arrest_search_cruiser_r, F32, 0, 1000),
    FIELD("ArrestNPC", "native_nonlethal_radius", arrest_nonlethal_radius, F32, 0, 1000),
    FIELD("ArrestNPC", "nonlethal_radius", arrest_nonlethal_radius, F32, 0, 1000),
    FIELD("ArrestNPC", "standoff_confirm_ms", arrest_standoff_ms, U32, 0, 86400000),
    FIELD("ArrestNPC", "standoff_ms", arrest_standoff_ms, U32, 0, 86400000),
    FIELD("ArrestNPC", "arrest_timeout_ms", arrest_timeout_ms, U32, 500, 3600000),
    FIELD("RandomCrime", "mode", ambient_mode, U8, 0, 2),
    FIELD("RandomCrime", "min_quiet_sec", ambient_min_sec, U32, 15, 3600),
    FIELD("RandomCrime", "max_quiet_sec", ambient_max_sec, U32, 15, 3600),
};
#undef FIELD

static int read_uint(const char *v, unsigned long *result) {
    if (!isdigit((unsigned char)*v)) return 0;
    char *end;
    errno = 0;
    unsigned long n = strtoul(v, &end, v[0] == '0' && (v[1] == 'x' || v[1] == 'X') ? 16 : 10);
    if (errno || *end || n > UINT32_MAX) return 0;
    *result = n;
    return 1;
}

static int apply_number(PeoConfig *cfg, const PeoConfig *defaults, const Field *f, const char *v) {
    unsigned char *dst = (unsigned char *)cfg + f->offset;
    const unsigned char *def = (const unsigned char *)defaults + f->offset;
    if (f->kind == F32) {
        char *end;
        errno = 0;
        float x = strtof(v, &end);
        if (end == v || *end || errno || !(x >= f->min && x <= f->max)) {
            memcpy(dst, def, sizeof(x));
            return 0;
        }
        memcpy(dst, &x, sizeof(x));
        return 1;
    }
    unsigned long n;
    if (!read_uint(v, &n) || n < (unsigned)f->min ||
        (n > (unsigned)f->max && !(f->offset == offsetof(PeoConfig, vcpd_max_reinforce) && n == 255))) {
        memcpy(dst, def, f->kind == U8 ? 1U : f->kind == U16 ? 2U : 4U);
        return 0;
    }
    if (f->kind == U8) *dst = (uint8_t)n;
    else if (f->kind == U16) { uint16_t u = (uint16_t)n; memcpy(dst, &u, sizeof(u)); }
    else { uint32_t u = (uint32_t)n; memcpy(dst, &u, sizeof(u)); }
    return 1;
}

static int host_option(PeoHostSettings *host, const char *k, const char *v) {
    unsigned long n;
    if (!strcasecmp(k, "web_ui_enabled")) {
        host->web_enabled = 0;
        if (!read_uint(v, &n) || n > 1) return 0;
        host->web_enabled = (uint8_t)n;
    } else if (!strcasecmp(k, "web_ui_port")) {
        host->web_port = 6191;
        if (!read_uint(v, &n) || n < 1024 || n > 65535) return 0;
        host->web_port = (uint16_t)n;
    } else if (!strcasecmp(k, "web_ui_bind")) {
        if (!*v || strlen(v) >= sizeof(host->web_ui_bind) || strspn(v, "0123456789.") != strlen(v)) {
            host->web_ui_bind[0] = 0;
            return 0;
        }
        strcpy(host->web_ui_bind, v);
    } else if (!strcasecmp(k, "web_ui_token")) {
        host->web_ui_token[0] = 0;
        if (!*v) return 1;
        if (strlen(v) < 16 || strlen(v) >= sizeof(host->web_ui_token) ||
            strspn(v, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") != strlen(v)) return 0;
        strcpy(host->web_ui_token, v);
    } else return -1;
    return 1;
}

static void write_default_ini(const char *path) {
    FILE *f = fopen(path, "w");
    if (!f) return;
    fputs(
        "; PEO PS5 自动生成的默认配置\n"
        "[Global]\n"
        "mission_guard_enabled=1\n"
        "mission_resume_delay_ms=2000\n"
        "debug_log=1\n"
        "web_ui_enabled=0\n"
        "web_ui_port=6191\n"
        "web_ui_bind=127.0.0.1\n"
        "web_ui_token=\n\n"
        "[callVCPD]\n"
        "ui_mode=1\n"
        "startup_delay_ms=0\n"
        "close_block_grace_ms=220\n"
        "block_controls=1\n"
        "scanner_radio_mode=0\n"
        "enabled=1\n"
        "phone_app_enabled=1\n"
        "fruitbasket_enabled=1\n"
        "initial_level=2\n"
        "dispatch_mode=1\n"
        "blue_circle_scanner_audio=1\n"
        "fake_call_enabled=1\n"
        "max_reinforce_waves=255\n"
        "crime_index=1\n"
        "gamepad_shortcuts=0\n"
        "anchor_z_offset=-8.0\n\n"
        "[GangHit]\n"
        "enabled=1\n"
        "wave_size=3\n"
        "max_reinforce_waves=5\n"
        "hold_radius=20\n"
        "; 队伍预设 0=街头 1=轻装 2=巷战 3=突击 4=火力支援 5=远程支援\n"
        "; 6=重装（第 2 人配榴弹） 7=爆破（第 1 人配火箭） 8=随机混编（不含爆炸物）\n"
        "; 9=帮派默认武装，抽中黑蛾帮时第 2 人配榴弹，武装按接单时的帮派确定\n"
        "weapon_tier=9\n"
        "; 0=帮派默认 1=面包车 2=摩托 3=黑帮轿车/SUV\n"
        "vehicle_style=0\n"
        "; 0=随机 1=终章摩托帮 2=翠鸟帮 3=PTT 4=San4San 5=M7 6=寇特联帮 7=加迪亚兄弟 8=黑蛾帮\n"
        "faction=0\n"
        "; 加迪亚兄弟和黑蛾帮可选直升机火力支援（实验），仅限帮派默认车辆。0=关，1=允许机舱枪手开火\n"
        "air_support=0\n\n"
        "[NpcCrimeReport]\n"
        "attach_description=1\n"
        "one_blue_circle_at_a_time=0\n"
        "skip_if_cop_within=7.0\n"
        "report_armed_combat=0\n"
        "stars_carjack=2\n"
        "; Check interior and height. Distant bystanders must face non-gunshot events.\n"
        "witness_require_los=1\n"
        "max_tracked_criminals=8\n"
        "allow_report_when_player_wanted=1\n"
        "notify_mode=1\n"
        "notify_show_detail=0\n"
        "fallback_delay_ms=4000\n"
        "report_cooldown_ms=30000\n"
        "notify_cooldown_ms=5000\n"
        "melee_max_target_dist=6.0\n"
        "enabled=1\n"
        "; 1=开启 PEO 路人报警，0=关闭路人报警，保留警员直接目击。\n"
        "; 同一目击者连续安全 4 秒后报警，不强制打电话，不受其他案件阻挡。\n"
        "enable_fallback_report=1\n"
        "report_shooting=1\n"
        "report_melee=1\n"
        "report_carjack=1\n"
        "report_hit_and_run=1\n"
        "; Apply normal crime recognition to gang members across all orders.\n"
        "report_gang_members=1\n"
        "; Confirmed crew in the same active order only, metres. 0 disables.\n"
        "group_radius=40.0\n"
        "player_cordon_shield=0\n"
        "; 其他警务流程的冷却时间（毫秒），不限制路人报警或警员直接目击。\n"
        "post_circle_cooldown_ms=15000\n"
        "stars_shooting=3\n"
        "stars_melee=1\n"
        "wanted_map_blip_enabled=1\n"
        "wanted_map_blip_radius=22.5\n"
        "wanted_map_blip_live=0\n"
        "wanted_map_blip_flash_ms=350\n"
        "wanted_map_blip_lost_grace_ms=1500\n"
        "cop_spot_assist=1\n"
        "cop_spot_radius=25.0\n"
        "witness_radius=45.0\n"
        "gun_witness_radius=70.0\n"
        "melee_confirm_ms=800\n"
        "tick_ms=100\n\n"
        "[PoliceAiFix]\n"
        "fix_npc_melee_player=1\n"
        "melee_ignore_when_player_wanted=1\n"
        "melee_react_radius=30.0\n"
        "melee_witness_on_foot_only=0\n"
        "reissue_cooldown_ms=1200\n"
        "enabled=1\n"
        "fix_blue_circle_shooters=1\n"
        "only_in_blue_circle=1\n"
        "; Includes a firearm visible on foot within 35 m, using cop_attack_gun_stars.\n"
        "fix_cop_direct_witness=1\n"
        "cop_attack_npc_create_blue_circle=1\n"
        "combat_mode=0\n"
        "override_combat_info=1\n"
        "cop_attack_melee_stars=1\n"
        "cop_attack_gun_stars=3\n"
        "max_engaged_cops=16\n"
        "; Allow witnessed hostile hideout members to fight back. Does not file a case.\n"
        "hideout_cop_conflict=1\n"
        "react_radius=85.0\n"
        "disengage_radius=130.0\n"
        "melee_witness_radius=25.0\n"
        "cop_gun_witness_radius=55.0\n"
        "threat_memory_ms=15000\n\n"
        "[PursuitDispatch]\n"
        "; 0 legacy, 1 native, 2 initial, 3 last sight, 4 guarded assistance\n"
        "response_mode=4\n"
        "manual_dispatch_enabled=0\n"
        "test_spawn_stars=3\n"
        "test_spawn_snap_road=1\n"
        "test_spawn_distance=16.0\n"
        "star_1_to_2_sec=45\n"
        "star_2_to_3_sec=100\n"
        "star_3_to_4_sec=120\n"
        "star_4_to_5_sec=150\n"
        "max_dispatch_requests=0\n"
        "escape_reissue_ms=0\n"
        "escape_speed=0.0\n"
        "dispatch_initial=1\n"
        "dispatch_on_tier=1\n"
        "freeroam_idle_cop_recruit=1\n"
        "freeroam_stale_order_reassign=1\n"
        "patrol_quota_boost_enabled=1\n"
        "patrol_quota_1star=4\n"
        "patrol_quota_2star=6\n"
        "patrol_quota_3star=8\n"
        "patrol_quota_4star=10\n"
        "patrol_quota_5star=12\n"
        "enabled=1\n"
        "last_seen_search=1\n"
        "dynamic_backup=1\n"
        "require_fleeing=1\n"
        "min_stars=1\n"
        "escape_task_enabled=1\n"
        "tick_ms=250\n"
        "star3_after_ms=60000\n"
        "star4_after_ms=180000\n"
        "star5_after_ms=300000\n"
        "dispatch_interval_min_sec=5\n"
        "dispatch_interval_max_sec=30\n"
        "flee_speed_min=1.5\n\n"
        "[ArrestNPC]\n"
        "unblock_suspect_for_grapple=1\n"
        "native_arrest_hand_to_escort=1\n"
        "native_arrest_pair_wait_ms=2200\n"
        "native_arrest_anim_cap_ms=6000\n"
        "native_arrest_start_dist=1.55\n"
        "depart_drive_speed=14.0\n"
        "backup_spawn_distance=65.0\n"
        "backup_drive_speed=15.0\n"
        "enabled=1\n"
        "max_concurrent_arrests=2\n"
        "ignore_when_player_wanted=1\n"
        "patch_arrest_is_local_player=1\n"
        "native_nonlethal_force=1\n"
        "call_backup_vehicle=1\n"
        "cop_detect_radius=3.5\n"
        "search_cruiser_radius=55.0\n"
        "native_nonlethal_radius=80.0\n"
        "standoff_confirm_ms=2500\n"
        "arrest_timeout_ms=14000\n\n"
        "[RandomCrime]\n"
        "mode=0\n"
        "min_quiet_sec=45\n"
        "max_quiet_sec=90\n",
        f);
    fclose(f);
}

int peo_load_ini(const char *path, PeoConfig *cfg, PeoHostSettings *host) {
    if (!path || !cfg) return 0;
    PeoConfig defaults;
    peo_config_set_defaults(&defaults);
    *cfg = defaults;
    PeoHostSettings settings = {.web_port = 6191, .web_ui_bind = "127.0.0.1"};
    if (host) *host = settings;
    FILE *f = fopen(path, "r");
    if (!f) {
        if (errno == ENOENT) write_default_ini(path);
        return 0;
    }

    char sec[64] = "", line[512];
    unsigned line_no = 0;
    int has_steps = 0, old_times = 0, phone_setting = 0, has_v8_settings = 0;
    int stock_file = 0, current_file = 0;
    while (fgets(line, sizeof(line), f)) {
        ++line_no;
        if (!strchr(line, '\n') && !feof(f)) {
            int ch;
            while ((ch = fgetc(f)) != '\n' && ch != EOF) {}
            if (*trim(line) == '[') sec[0] = 0;
            fprintf(stderr, "[ini] line %u too long\n", line_no);
            continue;
        }
        if (line_no == 1 && (strstr(line, "; PEO PS5 自动生成的默认配置") ||
                             strstr(line, "; PEO PS5 统一配置文件"))) stock_file = 1;
        char *comment = strpbrk(line, "#;");
        if (comment) *comment = 0;
        char *s = trim(line);
        if (line_no == 1 && !strncmp(s, "\xef\xbb\xbf", 3)) s = trim(s + 3);
        if (!*s) continue;
        if (*s == '[') {
            char *end = strchr(s, ']');
            sec[0] = 0;
            if (!end || *trim(end + 1)) continue;
            *end = 0;
            s = trim(s + 1);
            if (!strcasecmp(s, "general")) s = "Global";
            if (strlen(s) < sizeof(sec)) strcpy(sec, s);
            if (!strcasecmp(sec, "RandomCrime")) current_file = 1;
            continue;
        }
        char *eq = strchr(s, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(s), *v = trim(eq + 1);
        if (!strcasecmp(sec, "NpcCrimeReport")) {
            if (!strcasecmp(k, "use_native_witness")) continue;
            if (!strcasecmp(k, "one_blue_circle")) k = "one_blue_circle_at_a_time";
        }
        if (!strcasecmp(sec, "callVCPD") && !strcasecmp(k, "scanner_radio_mode") && !strcmp(v, "-1"))
            v = "2"; /* FrostFlash's OFF value */
        int ok = !strcasecmp(sec, "Global") ? host_option(&settings, k, v) : -1;
        if (ok < 0) {
            for (size_t i = 0; i < sizeof(fields)/sizeof(fields[0]); ++i) {
                const Field *field = &fields[i];
                if (strcasecmp(sec, field->section) || strcasecmp(k, field->name)) continue;
                ok = apply_number(cfg, &defaults, field, v);
                if (ok && field->offset == offsetof(PeoConfig, fruitbasket_enabled)) phone_setting = 1;
                if (ok && field->offset >= offsetof(PeoConfig, vcpd_scanner_mode) &&
                    field->offset < offsetof(PeoConfig, ambient_mode) &&
                    field->offset != offsetof(PeoConfig, crime_blip_live) &&
                    field->offset != offsetof(PeoConfig, crime_one_circle) &&
                    field->offset != offsetof(PeoConfig, crime_skip_cop_radius)) has_v8_settings = 1;
                if (ok && field->offset >= offsetof(PeoConfig, pursuit_step12_sec) &&
                    field->offset <= offsetof(PeoConfig, pursuit_step45_sec)) has_steps = 1;
                if (ok && field->offset >= offsetof(PeoConfig, pursuit_star3_ms) &&
                    field->offset <= offsetof(PeoConfig, pursuit_star5_ms)) old_times = 1;
                break;
            }
        }
        if (ok <= 0) fprintf(stderr, "[ini] %s [%s] %s (line %u)\n",
                             ok ? "unknown" : "invalid", sec, k, line_no);
    }
    int failed = ferror(f);
    fclose(f);
    if (failed) { *cfg = defaults; return 0; }
    if (settings.web_enabled && (!settings.web_ui_token[0] || !settings.web_ui_bind[0])) {
        fprintf(stderr, "[ini] web_ui_token or web_ui_bind missing, web disabled\n");
        settings.web_enabled = 0;
    }
    /* Older PS5 templates shipped an ignored one_blue_circle_at_a_time=1.
     * Only migrate a legacy combined phone + pursuit file, never an explicit
     * v8 configuration or a standalone NpcCrimeReport section. */
    if (phone_setting && old_times && !has_v8_settings) {
        cfg->crime_one_circle = 0;
        /* Only upgrade the old template's three-wave default. */
        if (cfg->vcpd_max_reinforce == 3) cfg->vcpd_max_reinforce = defaults.vcpd_max_reinforce;
    }
    /* 完整旧模板的十轮是旧默认值。保留自定义文件、单段配置、0..9 和新版手动设定。 */
    if (stock_file && phone_setting && old_times && has_steps && !current_file &&
        cfg->vcpd_max_reinforce == 10) cfg->vcpd_max_reinforce = defaults.vcpd_max_reinforce;
    if (host) *host = settings;
    if (cfg->ambient_min_sec > cfg->ambient_max_sec) {
        fprintf(stderr, "[ini] min_quiet_sec must not exceed max_quiet_sec\n");
        cfg->ambient_min_sec = defaults.ambient_min_sec;
        cfg->ambient_max_sec = defaults.ambient_max_sec;
    }
    if (cfg->pursuit_star3_ms >= cfg->pursuit_star4_ms || cfg->pursuit_star4_ms >= cfg->pursuit_star5_ms) {
        fprintf(stderr, "[ini] star3_after_ms < star4_after_ms < star5_after_ms required\n");
        cfg->pursuit_star3_ms = defaults.pursuit_star3_ms;
        cfg->pursuit_star4_ms = defaults.pursuit_star4_ms;
        cfg->pursuit_star5_ms = defaults.pursuit_star5_ms;
    }
    /* Older auto-generated files contain the old defaults even on an untouched
     * console. Migrate those to steps, but honor explicit custom timings. */
    cfg->pursuit_legacy_timing = (uint8_t)(old_times && !has_steps &&
        (cfg->pursuit_star3_ms != defaults.pursuit_star3_ms ||
         cfg->pursuit_star4_ms != defaults.pursuit_star4_ms ||
         cfg->pursuit_star5_ms != defaults.pursuit_star5_ms));
    if (cfg->pursuit_disp_min_sec > cfg->pursuit_disp_max_sec) {
        fprintf(stderr, "[ini] dispatch_interval_min_sec > dispatch_interval_max_sec\n");
        cfg->pursuit_disp_min_sec = defaults.pursuit_disp_min_sec;
        cfg->pursuit_disp_max_sec = defaults.pursuit_disp_max_sec;
    }
    if (cfg->arrest_standoff_ms >= cfg->arrest_timeout_ms) {
        fprintf(stderr, "[ini] standoff_confirm_ms >= arrest_timeout_ms\n");
        cfg->arrest_standoff_ms = defaults.arrest_standoff_ms;
        cfg->arrest_timeout_ms = defaults.arrest_timeout_ms;
    }
    if (cfg->ai_disengage_radius < cfg->ai_react_radius) {
        fprintf(stderr, "[ini] disengage_radius < react_radius\n");
        cfg->ai_disengage_radius = defaults.ai_disengage_radius;
        cfg->ai_react_radius = defaults.ai_react_radius;
    }
    return 1;
}
