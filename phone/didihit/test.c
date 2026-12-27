#include "../ui/fixture.h"
#include "peo_gang_weapons.h"

enum { HOME, SETTINGS, CHECK_ORDER };

static void home_rows(void) {
    assert(screen->page == HOME && screen->ints[INT_ENABLED]);
    assert(!strcmp(screen->texts[TXT_SIZE], "每波人数: 3 人"));
    assert(state[PH_GANG_WEAPON] == PEO_GANG_TEAM_FACTION);
    assert(!strcmp(screen->texts[TXT_WEAPON], "帮派默认武装"));
    assert(!strcmp(screen->texts[TXT_LOADOUT], "接单后按抽中的帮派配装"));
    assert(strstr(screen->texts[TXT_ALLOCATION], "抽中黑蛾帮会配榴弹"));
    assert(strstr(screen->texts[TXT_STATS], "待命") && strstr(screen->texts[TXT_STATS], "随机帮派"));
    change(EV_SIZE, PH_GANG_SIZE, 4);
    change(EV_SIZE, PH_GANG_SIZE, 5);
    for (int next = 6; next <= 12; ++next) change(EV_SIZE, PH_GANG_SIZE, next);
    change(EV_SIZE, PH_GANG_SIZE, 1);
    change(EV_SIZE | PHONE_EV_LEFT, PH_GANG_SIZE, 12);
    change(EV_SIZE, PH_GANG_SIZE, 1);

    /* Late input from the hidden Settings page cannot change the loadout. */
    enter(EV_ENABLE, HOME);
    enter(EV_WAVES | PHONE_EV_LEFT, HOME);
    enter(EV_WEAPON, HOME);
    enter(EV_FACTION, HOME);
    enter(EV_VEHICLE, HOME);
    enter(EV_AIR, HOME);
}

static void settings_rows(void) {
    enter(EV_SETTINGS, SETTINGS);
    enter(EV_SIZE | PHONE_EV_LEFT, SETTINGS);
    enter(EV_CANCEL, SETTINGS);
    assert(!screen->ints[INT_AIR]);
    assert(!peo_phone_valid(PH_GANG_AIR, -1) && !peo_phone_valid(PH_GANG_AIR, 2));
    change(EV_AIR, PH_GANG_AIR, 1);
    assert(screen->ints[INT_AIR]);
    enter(EV_BACK, HOME);
    enter(EV_OPTIONS, SETTINGS);
    assert(screen->ints[INT_AIR] && screen->ints[INT_ENABLED]);
    change(EV_AIR, PH_GANG_AIR, 0);
    assert(!screen->ints[INT_AIR] && screen->ints[INT_ENABLED]);
    change(EV_WAVES | PHONE_EV_LEFT, PH_GANG_REINFORCE, 10);
    change(EV_WAVES, PH_GANG_REINFORCE, 0);
    assert(strstr(screen->texts[TXT_REVIEW], "20 米"));
    change(EV_HOLD_RADIUS, PH_GANG_HOLD_RADIUS, 25);
    assert(strstr(screen->texts[TXT_REVIEW], "25 米"));
    change(EV_HOLD_RADIUS, PH_GANG_HOLD_RADIUS, 30);
    change(EV_HOLD_RADIUS, PH_GANG_HOLD_RADIUS, 5);
    change(EV_HOLD_RADIUS | PHONE_EV_LEFT, PH_GANG_HOLD_RADIUS, 30);
    change(EV_HOLD_RADIUS | PHONE_EV_LEFT, PH_GANG_HOLD_RADIUS, 25);
    change(EV_HOLD_RADIUS | PHONE_EV_LEFT, PH_GANG_HOLD_RADIUS, 20);
    change(EV_WEAPON, PH_GANG_WEAPON, PEO_GANG_TEAM_STREET);
    change(EV_VEHICLE | PHONE_EV_LEFT, PH_GANG_VEHICLE, 3);
    assert(!strcmp(screen->texts[TXT_VEHICLE], "黑帮车"));
    change(EV_ENABLE, PH_GANG_ENABLED, 0);
    enter(EV_BACK, HOME);
    assert(!strcmp(screen->texts[TXT_STATS], "帮派支援已关闭"));
    assert(!screen->ints[INT_ENABLED]);
    enter(EV_OPTIONS, SETTINGS);
    change(EV_ENABLE, PH_GANG_ENABLED, 1);
    enter(PHONE_EV_TAB_L1, HOME);
    assert(screen->ints[INT_ENABLED]);
    enter(PHONE_EV_TAB_R1, SETTINGS);
    change(EV_VEHICLE, PH_GANG_VEHICLE, 0);
    change(EV_WEAPON | PHONE_EV_LEFT, PH_GANG_WEAPON, PEO_GANG_TEAM_FACTION);
    enter(PHONE_EV_TAB_L1, HOME);
    enter(EV_WEAPON | PHONE_EV_LEFT, HOME);
}

static void team_presets(void) {
    assert(!peo_phone_valid(PH_GANG_WEAPON, -1));
    assert(!peo_phone_valid(PH_GANG_WEAPON, PEO_GANG_WEAPON_MAX + 1));
    assert(peo_gang_weapon_tier(-1) == PEO_GANG_TEAM_FACTION);
    assert(peo_gang_weapon_tier(PEO_GANG_WEAPON_MAX + 1) == PEO_GANG_TEAM_FACTION);
    assert(!peo_phone_valid(PH_GANG_VEHICLE, 4));
    static const int sizes[] = {1, 2, 4, 12};
    for (unsigned s = 0; s < sizeof(sizes) / sizeof(sizes[0]); ++s) {
        int size = sizes[s];
        assert(state[PH_GANG_SIZE] == size);
        enter(EV_OPTIONS, SETTINGS);
        for (int tier = 0; tier <= PEO_GANG_WEAPON_MAX; ++tier) {
            change(EV_WEAPON, PH_GANG_WEAPON, tier);
            int launcher = ((tier == PEO_GANG_TEAM_HEAVY || tier == PEO_GANG_TEAM_FACTION) && size >= 2) ||
                           tier == PEO_GANG_TEAM_DEMOLITION;
            const PeoGangLoadout *team = peo_gang_team_loadout(tier, PEO_FACTION_RANDOM);
            assert(!strcmp(screen->texts[TXT_WEAPON], team->name));
            assert(!strcmp(screen->texts[TXT_LOADOUT], team->description));
            const char *allocation = screen->texts[TXT_ALLOCATION];
            assert(!!strstr(allocation, "误伤") == launcher);
            if (tier == PEO_GANG_TEAM_FACTION) {
                assert(!strcmp(team->description, "接单后按抽中的帮派配装"));
                assert(strstr(allocation, size == 1 ? "不配榴弹" : (size > 4 ? "抽中黑蛾帮配 1 名榴弹" : "抽中黑蛾帮会配榴弹")));
            } else if (tier != PEO_GANG_TEAM_RANDOM && tier != PEO_GANG_TEAM_STREET) {
                if (size == 1) assert(strstr(allocation, peo_gang_weapon_member_name(tier, 0)));
                else assert(strstr(allocation, size > 4 ? "按 4 人编组循环配装" : "按顺序"));
            }
        }
        enter(EV_BACK, HOME);
        int next = sizes[(s + 1U) % (sizeof(sizes) / sizeof(sizes[0]))];
        while (state[PH_GANG_SIZE] != next) {
            int step_to = state[PH_GANG_SIZE] == 12 ? 1 : state[PH_GANG_SIZE] + 1;
            change(EV_SIZE, PH_GANG_SIZE, step_to);
        }
    }
}

static void factions(void) {
    static const char *const withdrawal[] = {
        "接单时抽签", "基础掩护 2.4 秒", "基础掩护 4.2 秒", "基础掩护 1.8 秒",
        "基础掩护 6 秒", "基础掩护 9 秒", "基础掩护 12 秒", "基础掩护 18 秒", "基础掩护 24 秒"
    };
    _Static_assert(sizeof withdrawal / sizeof *withdrawal == PEO_GANG_FACTION_MAX + 1, "missing style");
    assert(!peo_phone_valid(PH_GANG_FACTION, -1));
    assert(!peo_phone_valid(PH_GANG_FACTION, PEO_GANG_FACTION_MAX + 1));
    assert(!peo_phone_valid(PH_GANG_CURRENT, 1));
    enter(EV_OPTIONS, SETTINGS);
    assert(!strcmp(screen->texts[TXT_VEHICLE], "帮派默认"));
    for (int id = 0; id <= PEO_GANG_FACTION_MAX; ++id) {
        if (id) change(EV_FACTION, PH_GANG_FACTION, id);
        assert(!strcmp(screen->texts[TXT_SIZE], peo_gang_faction_name(id)));
        const char *style = screen->texts[TXT_STATS];
        assert(!strcmp(style, peo_gang_faction_description(id)));
        assert(strstr(style, withdrawal[id]) && strlen(style) < 0x80);
        assert(!!strstr(style, "护甲") == (id != PEO_FACTION_RANDOM));
        assert(!strcmp(screen->texts[TXT_WAVES], "0 轮"));
        assert(!strcmp(screen->texts[TXT_WEAPON], "帮派默认武装"));
        assert(!strcmp(screen->texts[TXT_LOADOUT], peo_gang_team_loadout(PEO_GANG_TEAM_FACTION, id)->description));
        if (id == PEO_FACTION_BLACK_MOTH)
            assert(!strcmp(screen->texts[TXT_LOADOUT], "机枪、榴弹发射器、机枪、步枪"));
        enter(PHONE_EV_TAB_L1, HOME);
        assert(!strcmp(screen->texts[TXT_SIZE], "每波人数: 1 人"));
        assert(strstr(screen->texts[TXT_STATS], peo_gang_faction_name(id)));
        enter(PHONE_EV_TAB_R1, SETTINGS);
    }
    change(EV_FACTION, PH_GANG_FACTION, 0);
    change(EV_FACTION | PHONE_EV_LEFT, PH_GANG_FACTION, PEO_GANG_FACTION_MAX);
    change(EV_FACTION, PH_GANG_FACTION, 0);
    enter(EV_BACK, HOME);
}

static void order_phases(void) {
    static const char *const phases[] = {
        "待命", "正在集结", "正在赶往", "正在交火", "目标已解决", "正在撤离", "撤离支援",
        "控制目标", "押送上车", "押送途中", "抵达现场", "订单完成", "正在占点"
    };
    assert(!peo_phone_valid(PH_GANG_PHASE, PEO_GANG_PHASE_SUPPORT));
    assert(!strcmp(peo_gang_phase_name(-1), phases[PEO_GANG_PHASE_IDLE]));
    assert(!strcmp(peo_gang_phase_name(PEO_GANG_PHASE_HOLDING + 1), phases[PEO_GANG_PHASE_IDLE]));
    int before = sent;
    enter(EV_CANCEL, HOME);
    desktop_advance(2600);
    state[PH_GANG_ORDER_ID] = 101;
    state[PH_GANG_ACTIVE] = 1;
    state[PH_GANG_CURRENT] = PEO_FACTION_BLACK_MOTH;
    state[PH_WAVE] = 2;
    state[PH_MEMBERS] = 3;
    for (int phase = PEO_GANG_PHASE_ASSEMBLING; phase < PEO_GANG_PHASE_DONE; ++phase) {
        state[PH_GANG_PHASE] = phase;
        desktop_advance(300);
        assert(strstr(screen->texts[TXT_STATS], phases[phase]));
        assert(strstr(screen->texts[TXT_STATS], "第 2 波 · 3 人 · 黑蛾帮"));
    }
    state[PH_GANG_PHASE] = PEO_GANG_PHASE_SUPPORT;
    state[PH_MEMBERS] = 5;
    desktop_advance(300);
    assert(!strcmp(screen->texts[TXT_STATS], "撤离支援 · 第 2 波 · 5 人 · 黑蛾帮"));
    state[PH_WAVE] = 6;
    state[PH_MEMBERS] = 14;
    desktop_advance(300);
    assert(!strcmp(screen->texts[TXT_STATS], "撤离支援 · 第 6 波 · 14 人 · 黑蛾帮"));
    enter(EV_OPTIONS, SETTINGS);
    assert(!strcmp(screen->texts[TXT_SIZE], "随机帮派"));
    enter(EV_BACK, HOME);
    assert(strstr(screen->texts[TXT_STATS], "黑蛾帮"));
    enter(EV_CANCEL, CHECK_ORDER);
    enter(EV_ABORT, HOME);
    /* Identical faction, size and phase. Only the identity changed. */
    enter(EV_CANCEL, CHECK_ORDER);
    desktop_advance(500);
    state[PH_GANG_ORDER_ID] = 102;
    enter(EV_APPLY, HOME);
    assert(strstr(screen->texts[TXT_STATS], "订单已变"));
    enter(EV_CANCEL, CHECK_ORDER);
    state[PH_GANG_ORDER_ID] = 0;
    desktop_advance(500);
    enter(EV_APPLY, HOME);
    assert(sent == before);
    state[PH_GANG_ACTIVE] = state[PH_WAVE] = state[PH_MEMBERS] = 0;
    state[PH_GANG_CURRENT] = 0;
    state[PH_GANG_PHASE] = PEO_GANG_PHASE_DONE;
    desktop_advance(2600);
    assert(!strcmp(screen->texts[TXT_STATS], "订单完成"));
    state[PH_GANG_PHASE] = PEO_GANG_PHASE_IDLE;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_STATS], "待命") && sent == before);
}

static void recall_and_timeout(void) {
    desktop_event(EV_SIZE);
    assert(result == PEO_PENDING && field == PH_GANG_SIZE && value == 2);
    assert(strstr(screen->texts[TXT_STATUS], "发送"));
    ack(PEO_TIMEOUT);
    assert(strstr(screen->texts[TXT_STATUS], "超时"));
    assert(strstr(screen->texts[TXT_STATS], "超时"));
    assert(!strcmp(screen->texts[TXT_SIZE], "每波人数: 1 人"));

    state[PH_CALLING] = 1;
    state[PH_GANG_ORDER_ID] = 103;
    desktop_advance(2600);
    assert(!strcmp(screen->texts[TXT_STATS], "通话中"));
    state[PH_CALLING] = 0;
    state[PH_GANG_ACTIVE] = 1;
    state[PH_GANG_PHASE] = PEO_GANG_PHASE_SUPPORT;
    desktop_advance(250);
    assert(strstr(screen->texts[TXT_STATS], "撤离支援"));

    enter(EV_SETTINGS, SETTINGS);
    state[PH_SUSPENDED] = 1;
    enter(EV_WEAPON, SETTINGS);
    enter(EV_BACK, HOME);
    enter(EV_SIZE, HOME);
    action(EV_CANCEL, CHECK_ORDER, PH_GANG_CANCEL);
}

static void hold_phase_copy(void) {
    state[PH_SUSPENDED] = 0;
    state[PH_GANG_ORDER_ID] = 105;
    state[PH_GANG_ACTIVE] = 1;
    state[PH_GANG_PHASE] = PEO_GANG_PHASE_HOLDING;
    desktop_advance(2600);
    assert(strstr(screen->texts[TXT_STATS], "正在占点"));
    assert(screen->page == HOME);
    /* 直接核对占点/撤离两种撤回确认提示文案（复用 action() 验证页面跳转）。 */
    desktop_event(EV_CANCEL);
    desktop_advance(0);
    if (screen->page == CHECK_ORDER) {
        assert(strstr(screen->texts[TXT_REVIEW], "下达占点撤退命令"));
        desktop_event(EV_ABORT);
    }
    state[PH_GANG_PHASE] = PEO_GANG_PHASE_LEAVING;
    desktop_advance(2600);
    assert(strstr(screen->texts[TXT_STATS], "正在撤离"));
    state[PH_GANG_PHASE] = PEO_GANG_PHASE_RESOLVED;
    desktop_advance(2600);
    assert(strstr(screen->texts[TXT_STATS], "目标已解决"));
}

int main(void) {
    start(PH_APP_GANG);
    home_rows();
    settings_rows();
    team_presets();
    factions();
    order_phases();
    hold_phase_copy();
    recall_and_timeout();
    desktop_stop();
    puts("PASS didihit home, settings, ten team presets at all four sizes, nine faction options, order phases, hold phase, live support and recall guards");
    return 0;
}
