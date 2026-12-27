#include "../ui/fixture.h"
#include "crime_catalog.h"

enum { HOME, SETTINGS, CHECK_TEST, DUTY };

static void home_rows(void) {
    assert(!strcmp(screen->texts[TXT_STARS], "持械冲突(★★)"));
    assert(!strcmp(screen->texts[TXT_STATS], "当前: 持械冲突(★★)"));
    state[PH_ANCHORS] = 2;
    desktop_advance(250);
    assert(!strcmp(screen->texts[TXT_STATS], "持械冲突(★★) · 活动:2"));
    state[PH_ANCHORS] = 0;
    change(EV_STARS | PHONE_EV_LEFT, PH_STARS, 1);
    assert(!strcmp(screen->texts[TXT_STARS], "斗殴(★)"));
    change(EV_STARS | PHONE_EV_LEFT, PH_STARS, 5);
    assert(!strcmp(screen->texts[TXT_STARS], "恐怖袭击(★★★★★)"));
    change(EV_STARS | PHONE_EV_LEFT, PH_STARS, 4);
    assert(!strcmp(screen->texts[TXT_STARS], "暴乱(★★★★)"));
    change(EV_STARS | PHONE_EV_LEFT, PH_STARS, 3);
    assert(!strcmp(screen->texts[TXT_STARS], "枪击(★★★)"));
    change(EV_STARS, PH_STARS, 4);
    change(EV_STARS, PH_STARS, 5);
    change(EV_STARS, PH_STARS, 1);
    desktop_event(EV_STARS);
    ack(PEO_REJECTED);
    assert(strstr(screen->texts[TXT_STATUS], "拒绝"));
    assert(!strcmp(screen->texts[TXT_STARS], "斗殴(★)"));
    assert(!strcmp(screen->texts[TXT_RADIO], "监听调度电台: 自动"));
    change(EV_RADIO | PHONE_EV_LEFT, PH_SCANNER, 2);
    assert(!strcmp(screen->texts[TXT_RADIO], "监听调度电台: 关"));
    change(EV_RADIO, PH_SCANNER, 0);
    change(EV_RADIO, PH_SCANNER, 1);
    assert(!strcmp(screen->texts[TXT_RADIO], "监听调度电台: 开"));

    /* Events delivered late from Settings must not act on the home page. */
    enter(EV_CRIME | PHONE_EV_LEFT, HOME);
    enter(EV_CATEGORY, HOME);
    enter(EV_WAVES, HOME);
    enter(EV_MODE, HOME);
    enter(EV_RANDOM_MODE, HOME);
    enter(EV_GUARD, HOME);
    enter(EV_TEST_ARREST, HOME);
}

static void direct_actions(void) {
    int before = sent;
    desktop_event(EV_CALL);
    assert(sent == before + 1 && result == PEO_PENDING && field == PH_CALL && !value);
    enter(EV_CALL, HOME);
    enter(EV_CANCEL, HOME); /* even the opposite action waits for the pending reply */
    state[PH_CALLING] = 1;
    ack(PEO_ACCEPTED);
    assert(!strcmp(screen->texts[TXT_STATS], "通话中"));
    state[PH_CALLING] = 0;
    desktop_advance(0);
    assert(!strcmp(screen->texts[TXT_STATS], "当前: 斗殴(★)"));
    enter(EV_CALL, HOME);   /* same action within 650 ms */
    change(EV_CANCEL, PH_CANCEL, 0); /* different action after only 250 ms */
    assert(!strcmp(screen->texts[TXT_STATS], "已处理撤回请求"));
    desktop_advance(399);
    enter(EV_CANCEL, HOME);
    desktop_advance(2);
    change(EV_CANCEL, PH_CANCEL, 0);
    assert(screen->page == HOME);

    desktop_advance(700);
    state[PH_SUSPENDED] = 1;
    enter(EV_CALL, HOME);
    enter(EV_RADIO, HOME);
    change(EV_CANCEL, PH_CANCEL, 0);
    state[PH_SUSPENDED] = 0;
    state[PH_CALLING] = 1;
    enter(EV_CALL, HOME);
    state[PH_CALLING] = 0;
    state[PH_VCPD_ENABLED] = 0;
    enter(EV_CALL, HOME);
    state[PH_VCPD_ENABLED] = 1;
    desktop_advance(700);
    desktop_event(EV_CALL);
    ack(PEO_TIMEOUT);
    assert(screen->page == HOME && strstr(screen->texts[TXT_STATUS], "超时"));
    desktop_advance(700);
}

static void settings_rows(void) {
    enter(EV_OPTIONS, SETTINGS);
    enter(EV_OPTIONS, SETTINGS);
    enter(EV_BACK, HOME);
    enter(PHONE_EV_TAB_R1, SETTINGS);
    enter(PHONE_EV_TAB_R1, SETTINGS);
    enter(PHONE_EV_TAB_L1, HOME);
    enter(EV_SETTINGS, SETTINGS);
    enter(EV_STARS | PHONE_EV_LEFT, SETTINGS);
    enter(EV_RADIO, SETTINGS);
    enter(EV_RANDOM_MODE, SETTINGS);
    enter(EV_CALL, SETTINGS);
    enter(EV_CANCEL, SETTINGS);
    change(EV_CRIME | PHONE_EV_LEFT, PH_CRIME, 0);
    for (int i = 1; i <= 120; ++i) {
        change(EV_CRIME, PH_CRIME, i % 120);
        assert(!strcmp(screen->texts[TXT_CRIME], peo_crime_entry(i % 120)->cn_name));
    }
    for (int cat = 1; cat <= 6; ++cat)
        change(EV_CATEGORY, PH_CRIME, g_peo_crime_cat_starts[cat % 6]);
    change(EV_WAVES | PHONE_EV_LEFT, PH_REINFORCE, 255);
    assert(!strcmp(screen->texts[TXT_WAVES], "不限"));
    change(EV_WAVES | PHONE_EV_LEFT, PH_REINFORCE, 10);
    change(EV_WAVES, PH_REINFORCE, 255);
    change(EV_WAVES, PH_REINFORCE, 0);
    change(EV_MODE, PH_DISPATCH, 0);
    enter(EV_TEST_ARREST, SETTINGS);
    enter(EV_TEST_PURSUIT, SETTINGS);
    change(EV_FAKE, PH_FAKE, 1);
    assert(screen->ints[0] == 1);
    enter(PHONE_EV_TAB_L1, HOME);
    enter(PHONE_EV_TAB_R1, SETTINGS);
    assert(screen->ints[0] == 1);
    change(EV_REPORT, PH_REPORT, 1);
    change(EV_AI, PH_AI, 1);
    change(EV_HIDEOUT, PH_HIDEOUT, 1);
    change(EV_PURSUIT, PH_PURSUIT, 1);
    change(EV_ARREST, PH_ARREST, 1);
    change(EV_GUARD, PH_GUARD, 1);
    assert(screen->ints[INT_ARREST] && screen->ints[INT_HIDEOUT]);
    action(EV_TEST_ARREST, CHECK_TEST, PH_TEST_ARREST);
    action(EV_TEST_PURSUIT, CHECK_TEST, PH_TEST_PURSUIT);
    enter(EV_BACK, HOME);
}

static void stale_tests(void) {
    int before = sent;
    enter(EV_SETTINGS, SETTINGS);
    enter(EV_TEST_ARREST, CHECK_TEST);
    enter(EV_CALL, CHECK_TEST);
    enter(EV_MODE, CHECK_TEST);
    enter(EV_OPTIONS, CHECK_TEST);
    enter(PHONE_EV_TAB_L1, CHECK_TEST);
    enter(PHONE_EV_TAB_R1, CHECK_TEST);
    enter(EV_ABORT, SETTINGS);
    enter(EV_TEST_ARREST, CHECK_TEST);
    desktop_advance(15001);
    desktop_advance(0);
    assert(screen->page == SETTINGS);
    enter(EV_TEST_PURSUIT, CHECK_TEST);
    session++;
    desktop_advance(500);
    desktop_advance(0);
    assert(screen->page == SETTINGS);
    enter(EV_TEST_ARREST, CHECK_TEST);
    desktop_event(PHONE_EV_PAGE(SETTINGS));
    desktop_advance(500);
    desktop_event(EV_APPLY);
    desktop_advance(0);
    if (screen->page == HOME) enter(EV_SETTINGS, SETTINGS);
    enter(EV_TEST_PURSUIT, CHECK_TEST);
    desktop_phone(1, 0, 0);
    desktop_advance(500);
    desktop_event(EV_APPLY);
    desktop_event(EV_CALL);
    desktop_phone(1, 0, 1);
    enter(EV_APPLY, HOME);
    assert(sent == before);
}

static void duty_change(int event, int command, int expected) {
    int before = sent;
    desktop_event(event);
    assert(sent == before + 1 && field == command && value == expected);
    desktop_event(event);
    assert(sent == before + 1);
    if (command == PH_DUTY_SET) {
        state[PH_DUTY_ACTIVE] = expected & 1;
        state[PH_DUTY_KEY] = expected + 1;
    }
    if (command == PH_DUTY_FOCUS) state[PH_DUTY_SELECTED] = expected;
    if (command == PH_DUTY_LEAVE) state[PH_DUTY_SELECTED] = 0;
    if (command == PH_DUTY_BACKUP) state[PH_DUTY_AT(0, DUTY_SUPPORT)] = DUTY_REQUESTED;
    ack(PEO_ACCEPTED);
}

static void random_crime_rows(void) {
    assert(!peo_phone_valid(PH_RANDOM_STATUS, PEO_RANDOM_WAIT));
    assert(!peo_phone_valid(PH_RANDOM_MODE, PEO_RANDOM_MELEE + 1));
    assert(strstr(screen->texts[TXT_RADIO], "关闭"));
    assert(strstr(screen->texts[TXT_STATS], "离岗"));

    /* A blocked shift does not block the independent world preference. */
    state[PH_DUTY_REASON] = DUTY_WANTED;
    change(EV_RANDOM_MODE, PH_RANDOM_MODE, PEO_RANDOM_OBSERVE);
    assert(strstr(screen->texts[TXT_RADIO], "只观察"));
    state[PH_RANDOM_STATUS] = PEO_RANDOM_SCAN;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_STATS], "寻找"));
    change(EV_RANDOM_MODE, PH_RANDOM_MODE, PEO_RANDOM_MELEE);
    assert(strstr(screen->texts[TXT_RADIO], "徒手袭击"));
    static const char *const states[] = {
        "离岗", "等待", "寻找", "确认", "尝试", "已观察到袭击"
    };
    for (int i = PEO_RANDOM_WAIT; i <= PEO_RANDOM_WITNESSED; ++i) {
        state[PH_RANDOM_STATUS] = i;
        desktop_advance(300);
        assert(strstr(screen->texts[TXT_STATS], states[i]));
    }
    state[PH_ENGLISH] = 1;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_RADIO], "Unarmed assault"));
    assert(!strcmp(screen->texts[TXT_STATS], "Attack observed"));
    state[PH_ENGLISH] = 0;
    state[PH_RANDOM_STATUS] = PEO_RANDOM_DISABLED;
    change(EV_RANDOM_MODE, PH_RANDOM_MODE, PEO_RANDOM_OFF);
    change(EV_RANDOM_MODE | PHONE_EV_LEFT, PH_RANDOM_MODE, PEO_RANDOM_MELEE);
    desktop_event(EV_RANDOM_MODE);
    ack(PEO_REJECTED);
    assert(strstr(screen->texts[TXT_STATUS], "拒绝") && strstr(screen->texts[TXT_RADIO], "徒手袭击"));

    /* A changed preference, new session or a stale hidden row must not
     * enable an attack mode that the player did not see. */
    state[PH_RANDOM_MODE] = PEO_RANDOM_OBSERVE;
    enter(EV_RANDOM_MODE, DUTY);
    assert(strstr(screen->texts[TXT_RADIO], "只观察"));
    session++;
    enter(EV_RANDOM_MODE, DUTY);
    state[PH_SUSPENDED] = 1;
    enter(EV_RANDOM_MODE, DUTY);
    state[PH_SUSPENDED] = 0;
    uint64_t previous_session = session;
    session = 0;
    enter(EV_RANDOM_MODE, DUTY);
    assert(!strcmp(screen->texts[TXT_RADIO], "—"));
    session = previous_session + 1;
    desktop_advance(300);
    change(EV_RANDOM_MODE | PHONE_EV_LEFT, PH_RANDOM_MODE, PEO_RANDOM_OFF);
    assert(!state[PH_DUTY_ACTIVE]);
}

static void duty_rows(void) {
    enter(EV_DUTY_SET, HOME);
    enter(EV_DUTY, DUTY);
    enter(EV_CALL, DUTY);
    enter(EV_CANCEL, DUTY);
    enter(EV_OPTIONS, DUTY);
    enter(PHONE_EV_TAB_L1, DUTY);
    enter(PHONE_EV_TAB_R1, DUTY);
    random_crime_rows();
    for (int reason = DUTY_UNAVAILABLE; reason <= DUTY_PLAYER_CASE; ++reason) {
        state[PH_DUTY_REASON] = reason;
        enter(EV_DUTY_SET, DUTY);
        assert(!strcmp(screen->texts[TXT_STATUS], screen->texts[TXT_WAVES]));
    }
    state[PH_DUTY_REASON] = DUTY_OK;
    state[PH_DUTY_KEY] = 3;
    enter(EV_DUTY_FOCUS, DUTY);
    duty_change(EV_DUTY_SET, PH_DUTY_SET, 3);
    assert(strstr(screen->texts[TXT_STARS], "下班") && strstr(screen->texts[TXT_CRIME], "暂无警情"));
    enter(EV_DUTY_BROWSE, DUTY);
    enter(EV_DUTY_FOCUS, DUTY);
    state[PH_DUTY_COUNT] = PEO_DUTY_MAX;
    for (int i = 0; i < PEO_DUTY_MAX; ++i) {
        state[PH_DUTY_AT(i, DUTY_TOKEN)] = 100 + i;
        state[PH_DUTY_AT(i, DUTY_STARS)] = 3;
        state[PH_DUTY_AT(i, DUTY_KIND)] = 3;
        state[PH_DUTY_AT(i, DUTY_STATE)] = DUTY_VISIBLE;
        state[PH_DUTY_AT(i, DUTY_BEARING)] = 1;
        state[PH_DUTY_AT(i, DUTY_METERS)] = 148;
    }
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_GUARD], "1 / 8"));
    assert(strstr(screen->texts[TXT_CRIME], "枪击  ★★★"));
    assert(strstr(screen->texts[TXT_WAVES], "目击中 · 东北  148 米"));
    enter(EV_DUTY_BROWSE | PHONE_EV_LEFT, DUTY);
    assert(strstr(screen->texts[TXT_GUARD], "8 / 8"));
    enter(EV_DUTY_BACKUP, DUTY);
    enter(EV_DUTY_LEAVE, DUTY);
    duty_change(EV_DUTY_FOCUS, PH_DUTY_FOCUS, 107);
    assert(strstr(screen->texts[TXT_CRIME], "主案"));
    change(EV_RANDOM_MODE, PH_RANDOM_MODE, PEO_RANDOM_OBSERVE);
    assert(state[PH_DUTY_SELECTED] == 107 && strstr(screen->texts[TXT_CRIME], "主案"));
    enter(EV_DUTY_FOCUS, DUTY);
    enter(EV_DUTY_BROWSE, DUTY);
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_PENDING;
    enter(EV_DUTY_FOCUS, DUTY);
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_CUSTODY;
    enter(EV_DUTY_FOCUS, DUTY);
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_SEARCH;
    duty_change(EV_DUTY_FOCUS, PH_DUTY_FOCUS, 100);
    enter(EV_DUTY_BACKUP, DUTY);
    assert(strstr(screen->texts[TXT_WAVES], "最后目击"));
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_VISIBLE;
    duty_change(EV_DUTY_BACKUP, PH_DUTY_BACKUP, 100);
    assert(strstr(screen->texts[TXT_MODE], "已请求支援"));
    state[PH_DUTY_AT(0, DUTY_SUPPORT)] = DUTY_ARRIVED;
    state[PH_ENGLISH] = 1;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_MODE], "on scene") && strstr(screen->texts[TXT_CRIME], "Primary"));
    assert(strstr(screen->texts[TXT_WAVES], "In sight · NE  148 m"));
    state[PH_ENGLISH] = 0;
    duty_change(EV_DUTY_LEAVE, PH_DUTY_LEAVE, 100);

    /* Reordering follows the token. Replacing the case or its entire
     * session must require an explicit browse instead of silent retarget. */
    state[PH_DUTY_AT(0, DUTY_TOKEN)] = 101;
    state[PH_DUTY_AT(1, DUTY_TOKEN)] = 100;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_GUARD], "2 / 8"));
    duty_change(EV_DUTY_FOCUS, PH_DUTY_FOCUS, 100);
    state[PH_DUTY_AT(1, DUTY_TOKEN)] = 555;
    state[PH_DUTY_SELECTED] = 0;
    enter(EV_DUTY_FOCUS, DUTY);
    enter(EV_DUTY_FOCUS, DUTY);
    assert(strstr(screen->texts[TXT_CRIME], "警情已变化"));
    enter(EV_DUTY_BROWSE, DUTY);
    session++;
    enter(EV_DUTY_FOCUS, DUTY);
    enter(EV_DUTY_FOCUS, DUTY);
    enter(EV_DUTY_BROWSE, DUTY);
    desktop_event(EV_DUTY_FOCUS);
    ack(PEO_REJECTED);
    assert(strstr(screen->texts[TXT_STATUS], "拒绝") && !strstr(screen->texts[TXT_CRIME], "主案"));
    duty_change(EV_DUTY_SET, PH_DUTY_SET, 4);
    enter(EV_DUTY_BACK, HOME);
    assert(strstr(screen->texts[TXT_STARS], "斗殴") && strstr(screen->texts[TXT_RADIO], "调度电台"));
    desktop_advance(3000);
    assert(strstr(screen->texts[TXT_STATS], "当前"));
    enter(EV_RANDOM_MODE, HOME);
    enter(EV_DUTY_FOCUS, HOME);
    enter(EV_DUTY_BACKUP, HOME);
}

int main(void) {
    start(PH_APP_VCPD);
    state[PH_ENGLISH] = 1;
    desktop_advance(50);
    assert(!strcmp(screen->texts[TXT_STATUS], "Connected"));
    assert(strstr(screen->texts[TXT_CRIME], "Attempted murder") && strstr(screen->texts[TXT_STARS], "Armed"));
    assert(strstr(screen->texts[TXT_RADIO], "Auto") && screen->ints[0] == 2);
    assert(screen->ints[INT_REPORT] == 2 && screen->ints[INT_AI] == 2);
    state[PH_FAKE] = 1;
    desktop_advance(50);
    assert(screen->ints[0] == 3);
    state[PH_ENGLISH] = state[PH_FAKE] = 0;
    desktop_advance(50);
    assert(screen->ints[0] == 0);
    home_rows();
    direct_actions();
    settings_rows();
    stale_tests();
    duty_rows();
    desktop_stop();
    puts("PASS VCPD settings, R1/L1, 120 crimes, duty, random crime, case selection, backup and stale guards");
    return 0;
}
