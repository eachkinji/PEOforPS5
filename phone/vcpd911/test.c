#include "../ui/fixture.h"
#include "crime_catalog.h"
#include "peo_evidence.h"

enum { HOME, SETTINGS, END_SHIFT, DUTY, CASES, UNIT, REPORT, CHECKS, CALLOUTS, HISTORY, EQUIP, SHIFT_SETUP };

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
    enter(EV_CALLOUT_SWITCH, HOME);
    enter(EV_GUARD, HOME);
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
    enter(EV_CALLOUT_SWITCH, SETTINGS);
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
    enter(EV_BACK, HOME);
}

static void stale_shift_end(void) {
    int before = sent;
    enter(EV_DUTY_SET, END_SHIFT);
    enter(EV_CALL, END_SHIFT);
    enter(EV_MODE, END_SHIFT);
    enter(PHONE_EV_TAB_L1, END_SHIFT);
    enter(PHONE_EV_TAB_R1, END_SHIFT);
    enter(EV_APPLY, END_SHIFT); /* double press */
    enter(EV_ABORT, DUTY);
    enter(EV_DUTY_SET, END_SHIFT);
    desktop_advance(15001);
    desktop_advance(0);
    assert(screen->page == DUTY);
    enter(EV_DUTY_SET, END_SHIFT);
    session++;
    desktop_advance(500);
    desktop_advance(0);
    assert(screen->page == DUTY);
    enter(EV_DUTY_SET, END_SHIFT);
    desktop_event(PHONE_EV_PAGE(DUTY));
    desktop_advance(500);
    enter(EV_APPLY, DUTY);
    enter(EV_DUTY_SET, END_SHIFT);
    desktop_phone(1, 0, 0);
    desktop_advance(500);
    desktop_event(EV_APPLY);
    desktop_event(EV_CALL);
    desktop_phone(1, 0, 1);
    enter(EV_APPLY, HOME);
    assert(sent == before);
    enter(EV_DUTY, DUTY);
}

static void duty_change(int event, int command, int expected) {
    int before = sent;
    if (command == PH_DUTY_SET && !(expected & 1)) {
        enter(EV_DUTY_SET, END_SHIFT);
        assert(strstr(screen->texts[TXT_GUARD], "下班"));
        desktop_advance(400);
        event = EV_APPLY;
    }
    desktop_event(event);
    assert(sent == before + 1 && field == command && value == expected);
    desktop_event(event);
    assert(sent == before + 1);
    if (command == PH_DUTY_SET || command == PH_DUTY_SWAT) {
        state[PH_DUTY_ACTIVE] = expected & 1;
        state[PH_DUTY_KEY] = expected + 1;
        state[PH_DUTY_ROLE] = !(expected & 1) ? DUTY_ROLE_OFF :
                              command == PH_DUTY_SWAT ? DUTY_ROLE_SWAT : DUTY_ROLE_PATROL;
    }
    if (command == PH_DUTY_PIN) state[PH_DUTY_PINNED] ^= 1;
    if (command == PH_DUTY_FOCUS) state[PH_DUTY_SELECTED] = expected;
    if (command == PH_DUTY_LEAVE) state[PH_DUTY_SELECTED] = state[PH_DUTY_EVENT_ACTIVE] = 0;
    if (command == PH_DUTY_BACKUP) state[PH_DUTY_AT(0, DUTY_SUPPORT)] = DUTY_REQUESTED;
    if (command == PH_DUTY_ACCEPT || command == PH_DUTY_DECLINE) {
        if (command == PH_DUTY_ACCEPT)
            state[state[PH_DUTY_EVENT] ? PH_DUTY_EVENT_ACTIVE : PH_DUTY_SELECTED] = expected;
        state[PH_DUTY_OFFER] = state[PH_DUTY_SECONDS] = 0;
    }
    ack(PEO_ACCEPTED);
}

static void callout_rows(void) {
    assert(!peo_phone_valid(PH_RETIRED_MODE, 1));
    assert(!peo_phone_valid(PH_RETIRED_ARREST, 0) && !peo_phone_valid(PH_RETIRED_PURSUIT, 0));
    assert(!peo_phone_valid(PH_CALLOUT_MASK, 16) && !peo_phone_valid(PH_CALLOUT_STAGE, 1));
    state[PH_CALLOUT_MASK] = 15;
    state[PH_DUTY_REASON] = DUTY_WANTED;
    enter(EV_DUTY_CALLOUTS, CALLOUTS);
    for (int i = 1; i < CO_COUNT; ++i) {
        assert(!strcmp(screen->texts[TXT_CRIME], peo_callouts[i].name[0]));
        if (i == CO_BAG_SNATCH || i == CO_DEALING)
            assert(strstr(screen->texts[TXT_WAVES], "黄圈嫌疑人") && strstr(screen->texts[TXT_WAVES], "查证"));
        if (i == CO_ACCIDENT) assert(strstr(screen->texts[TXT_WAVES], "自动结束"));
        enter(EV_CALLOUT_BROWSE, CALLOUTS);
    }
    enter(EV_CALLOUT_BROWSE | PHONE_EV_LEFT, CALLOUTS);
    state[PH_ENGLISH] = 1;
    desktop_advance(300);
    assert(!strcmp(screen->texts[TXT_CRIME], peo_callouts[CO_COUNT - 1].name[1]));
    state[PH_ENGLISH] = 0;
    change(EV_CALLOUT_VEHICLE, PH_CALLOUT_MASK, 14);
    change(EV_CALLOUT_FOOT, PH_CALLOUT_MASK, 12);
    change(EV_CALLOUT_CRASH, PH_CALLOUT_MASK, 8);
    change(EV_CALLOUT_SHOOTOUT, PH_CALLOUT_MASK, 0);
    assert(strstr(screen->texts[TXT_STATS], "开启全部"));
    change(EV_CALLOUT_SWITCH, PH_CALLOUT_MASK, 15);
    desktop_event(EV_CALLOUT_SWITCH);
    ack(PEO_REJECTED);
    assert(strstr(screen->texts[TXT_STATUS], "拒绝") && strstr(screen->texts[TXT_STATS], "关闭全部"));
    state[PH_CALLOUT_MASK] = 7;
    enter(EV_CALLOUT_SWITCH, CALLOUTS);
    assert(strstr(screen->texts[TXT_RADIO], "已关闭"));
    session++;
    enter(EV_CALLOUT_SWITCH, CALLOUTS);
    state[PH_SUSPENDED] = 1;
    enter(EV_CALLOUT_SWITCH, CALLOUTS);
    state[PH_SUSPENDED] = 0;
    uint64_t previous_session = session;
    session = 0;
    enter(EV_CALLOUT_SWITCH, CALLOUTS);
    assert(!strcmp(screen->texts[TXT_RADIO], "—"));
    session = previous_session + 1;
    desktop_advance(300);
    change(EV_CALLOUT_SWITCH, PH_CALLOUT_MASK, 0);
    change(EV_CALLOUT_SWITCH, PH_CALLOUT_MASK, 15);
    enter(EV_CALLOUT_BACK, DUTY);
    assert(!state[PH_DUTY_ACTIVE]);
}

static void choose_uniform(void) {
    assert(!peo_phone_valid(PH_DUTY_AGENCY, 3) && !peo_phone_valid(PH_DUTY_UNIFORM, -1));
    assert(!peo_phone_valid(PH_DUTY_DRESS, 1));
    enter(EV_DUTY_SETUP, SHIFT_SETUP);
    assert(strstr(screen->texts[TXT_REVIEW], "特警") && strstr(screen->texts[TXT_MODE], "VCPD"));
    assert(strstr(screen->texts[TXT_GUARD], "标准巡逻") && strstr(screen->texts[TXT_RADIO], "摩巡"));
    /* Delayed events from the sign-in page must not start a shift here. */
    enter(EV_DUTY_SET, SHIFT_SETUP);
    enter(EV_DUTY_ROLE, SHIFT_SETUP);
    change(EV_DUTY_UNIFORM, PH_DUTY_UNIFORM, 1);
    assert(strstr(screen->texts[TXT_GUARD], "摩巡"));
    change(EV_DUTY_AGENCY | PHONE_EV_LEFT, PH_DUTY_AGENCY, 2);
    assert(strstr(screen->texts[TXT_GUARD], "水警") && strstr(screen->texts[TXT_MODE], "KCSO"));
    change(EV_DUTY_AGENCY | PHONE_EV_LEFT, PH_DUTY_AGENCY, 1);
    assert(strstr(screen->texts[TXT_GUARD], "水警") && strstr(screen->texts[TXT_MODE], "LCSO"));
    change(EV_DUTY_AGENCY, PH_DUTY_AGENCY, 2);
    change(EV_DUTY_UNIFORM, PH_DUTY_UNIFORM, 2);
    assert(strstr(screen->texts[TXT_GUARD], "保留原装"));
    change(EV_DUTY_UNIFORM, PH_DUTY_UNIFORM, 0);
    change(EV_DUTY_UNIFORM | PHONE_EV_LEFT, PH_DUTY_UNIFORM, 2);
    state[PH_ENGLISH] = 1;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_CRIME], "Kelly County") && strstr(screen->texts[TXT_GUARD], "Keep own"));
    assert(strstr(screen->texts[TXT_RADIO], "marine") && strstr(screen->texts[TXT_REVIEW], "SWAT"));
    state[PH_DUTY_AGENCY] = 0;
    enter(EV_DUTY_UNIFORM, SHIFT_SETUP);
    assert(strstr(screen->texts[TXT_STATUS], "changed"));
    state[PH_DUTY_KEY] = 9;
    enter(EV_DUTY_AGENCY, SHIFT_SETUP);
    state[PH_DUTY_KEY] = 3;
    state[PH_ENGLISH] = 0;
    desktop_advance(300);
    desktop_event(EV_DUTY_AGENCY);
    ack(PEO_REJECTED);
    assert(strstr(screen->texts[TXT_MODE], "VCPD"));
    change(EV_DUTY_UNIFORM | PHONE_EV_LEFT, PH_DUTY_UNIFORM, 1);
    enter(EV_SETUP_BACK, DUTY);
    enter(EV_DUTY_UNIFORM, DUTY);
    assert(strstr(screen->texts[TXT_GUARD], "特警") && strstr(screen->texts[TXT_REVIEW], "摩巡"));
    state[PH_DUTY_UNIFORM] = 0;
    enter(EV_DUTY_SET, DUTY);
    for (int dress = 4; dress <= 5; ++dress) {
        state[PH_DUTY_DRESS] = dress;
        desktop_advance(300);
        enter(EV_DUTY_SET, DUTY);
        assert(strstr(screen->texts[TXT_STARS], dress == 4 ? "正在恢复" : "待重试"));
    }
    state[PH_DUTY_DRESS] = 0;
    desktop_advance(300);
}

static void check_dress_status(void) {
    enter(EV_DUTY_SETUP, SHIFT_SETUP);
    enter(EV_DUTY_AGENCY, SHIFT_SETUP);
    enter(EV_DUTY_UNIFORM, SHIFT_SETUP);
    assert(!strstr(screen->texts[TXT_MODE], "‹") && strstr(screen->texts[TXT_STATUS], "结束执勤"));
    const char *const dress[] = {"保留原装", "正在换装", "已换装", "换装失败"};
    for (int i = 0; i < 4; i++) {
        state[PH_DUTY_DRESS] = i;
        desktop_advance(300);
        assert(strstr(screen->texts[TXT_WAVES], dress[i]));
    }
    enter(EV_SETUP_BACK, DUTY);
    assert(strstr(screen->texts[TXT_STARS], "换装失败"));
    state[PH_DUTY_DRESS] = 0;
    desktop_advance(300);
}

static void check_shift_menu(void) {
    state[PH_DUTY_KEY] = 3;
    state[PH_DUTY_POST] = 6;
    state[PH_DUTY_POST_M] = 72;
    state[PH_DUTY_POST_DIR] = 2;
    desktop_advance(300);
    for (int reason = DUTY_UNAVAILABLE; reason <= DUTY_SUSPENDED; ++reason) {
        state[PH_DUTY_REASON] = reason;
        enter(EV_DUTY_SET, DUTY);
        assert(!strcmp(screen->texts[TXT_STATUS], screen->texts[TXT_WAVES]));
    }
    assert(strstr(screen->texts[TXT_MODE], "东 72 米"));
    assert(strstr(screen->texts[TXT_CRIME], "罪城"));
    state[PH_DUTY_POST] = 7;
    enter(EV_DUTY_PIN, DUTY); /* nearest station changed since drawing */
    duty_change(EV_DUTY_PIN, PH_DUTY_PIN, 3);
    assert(strstr(screen->texts[TXT_MODE], "取消标记"));
    duty_change(EV_DUTY_PIN, PH_DUTY_PIN, 3);
    enter(EV_DUTY_UNIT, UNIT);
    enter(EV_DUTY_GARAGE, UNIT);
    enter(EV_DUTY_PARTNER, UNIT);
    enter(EV_DUTY_EQUIP, UNIT);
    enter(EV_DUTY_BUY, UNIT);
    enter(EV_UNIT_BACK, DUTY);
    enter(EV_DUTY_ROLE | PHONE_EV_LEFT, DUTY);
    assert(strstr(screen->texts[TXT_GUARD], "特警"));
    state[PH_DUTY_REASON] = DUTY_OK;
    state[PH_DUTY_POST_M] = 8;
    desktop_advance(300);
    choose_uniform();
    duty_change(EV_DUTY_SET, PH_DUTY_SWAT, 3);
    check_dress_status();
    enter(EV_DUTY_UNIT, UNIT);
    enter(EV_DUTY_EQUIP, EQUIP);
    assert(!strcmp(screen->texts[TXT_CRIME], "Duke 556") && strstr(screen->texts[TXT_MODE], "下班后保留"));
    enter(EV_EQUIP_BACK, UNIT);
    state[PH_DUTY_PAY] = 499;
    enter(EV_DUTY_BUY, UNIT);
    assert(strstr(screen->texts[TXT_STATUS], "余额不足"));
    state[PH_DUTY_PAY] = 500;
    enter(EV_DUTY_BUY, EQUIP);
    assert(strstr(screen->texts[TXT_CRIME], "PD-90") && strstr(screen->texts[TXT_RADIO], "$500"));
    enter(EV_EQUIP_BACK, UNIT);
    enter(EV_EQUIP_APPLY, UNIT);
    enter(EV_UNIT_BACK, DUTY);
    enter(EV_DUTY_ROLE, DUTY);
    assert(!strcmp(screen->texts[TXT_GUARD], "特警"));
    duty_change(EV_DUTY_SET, PH_DUTY_SET, 4);
    enter(EV_DUTY_ROLE, DUTY);
    assert(strstr(screen->texts[TXT_GUARD], "巡警"));
    duty_change(EV_DUTY_SET, PH_DUTY_SET, 5);
    assert(strstr(screen->texts[TXT_STARS], "下班") && strstr(screen->texts[TXT_CRIME], "暂无警情"));
}

static void check_patrol(void) {
    enter(EV_DUTY_ACCEPT, DUTY);
    state[PH_DUTY_EVENT] = 2;
    state[PH_DUTY_OFFER] = 80;
    state[PH_DUTY_SECONDS] = 18;
    state[PH_DUTY_EVENT_DIR] = 7;
    state[PH_DUTY_EVENT_M] = 134;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_REVIEW], "18 秒") && strstr(screen->texts[TXT_CRIME], "徒步"));
    assert(strstr(screen->texts[TXT_WAVES], "西北  134 米"));
    state[PH_DUTY_SECONDS] = 0;
    enter(EV_DUTY_ACCEPT, DUTY);
    enter(EV_DUTY_DECLINE, DUTY);
    state[PH_DUTY_SECONDS] = 20;
    desktop_advance(300);
    state[PH_DUTY_OFFER]++;
    enter(EV_DUTY_ACCEPT, DUTY);
    duty_change(EV_DUTY_DECLINE, PH_DUTY_DECLINE, 81);
    state[PH_DUTY_OFFER] = 82;
    state[PH_DUTY_EVENT] = 3;
    state[PH_DUTY_SECONDS] = 15;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_CRIME], "停稳 15 秒"));
    duty_change(EV_DUTY_ACCEPT, PH_DUTY_ACCEPT, 82);
    enter(EV_DUTY_CASES, CASES);
    assert(strstr(screen->texts[TXT_MODE], "巡逻"));
    enter(EV_DUTY_BROWSE, CASES);
    enter(EV_DUTY_FOCUS, CASES);
    enter(EV_DUTY_CUFF, CASES);
    state[PH_DUTY_COUNT] = 1;
    state[PH_DUTY_AT(0, DUTY_TOKEN)] = 84;
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_VISIBLE;
    enter(EV_DUTY_BROWSE, CASES);
    assert(strstr(screen->texts[TXT_GUARD], "2 / 2"));
    enter(EV_DUTY_LEAVE, CASES);
    enter(EV_DUTY_BROWSE, CASES);
    state[PH_DUTY_EVENT_ACTIVE]++;
    enter(EV_DUTY_LEAVE, CASES);
    duty_change(EV_DUTY_LEAVE, PH_DUTY_LEAVE, 83);
    state[PH_DUTY_COUNT] = 0;
    enter(EV_CASES_BACK, DUTY);
    state[PH_DUTY_EVENT] = 4;
    state[PH_DUTY_OFFER] = 85;
    state[PH_DUTY_SECONDS] = 14;
    state[PH_CALLOUT_ID] = CO_PATROL_AMBUSH;
    state[PH_CALLOUT_STAGE] = 2;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_CRIME], "巡逻队遭伏击"));
    duty_change(EV_DUTY_ACCEPT, PH_DUTY_ACCEPT, 85);
    state[PH_CALLOUT_STAGE] = 4;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_STATS], "现场安全后自动结束"));
    enter(EV_DUTY_CASES, CASES);
    assert(strstr(screen->texts[TXT_RADIO], "交火已停"));
    duty_change(EV_DUTY_LEAVE, PH_DUTY_LEAVE, 85);
    state[PH_CALLOUT_ID] = state[PH_CALLOUT_STAGE] = state[PH_DUTY_EVENT] = 0;
    enter(EV_CASES_BACK, DUTY);
}

static void check_unit_report(void) {
    enter(EV_DUTY_UNIT, UNIT);
    assert(strstr(screen->texts[TXT_STARS], "K17") && strstr(screen->texts[TXT_STARS], "Duke 556"));
    assert(strstr(screen->texts[TXT_CRIME], "身份未确认"));
    state[PH_DUTY_IDENTITY] = 1;
    state[PH_DUTY_PAY] = 750;
    desktop_advance(250);
    assert(strstr(screen->texts[TXT_CRIME], "便衣执勤") && strstr(screen->texts[TXT_STATS], "$300"));
    state[PH_DUTY_IDENTITY] = 2;
    desktop_advance(250);
    assert(strstr(screen->texts[TXT_CRIME], "警员模型"));
    state[PH_DUTY_IDENTITY] = 3;
    desktop_advance(250);
    assert(strstr(screen->texts[TXT_CRIME], "原生识别为警员"));
    enter(EV_DUTY_BUY, EQUIP);
    assert(strstr(screen->texts[TXT_CRIME], "KVGA-12") && strstr(screen->texts[TXT_WAVES], "$750"));
    assert(strstr(screen->texts[TXT_RADIO], "确认购买  $300"));
    enter(EV_EQUIP_APPLY, EQUIP);
    state[PH_DUTY_PAY] = 450;
    desktop_advance(400);
    enter(EV_EQUIP_APPLY, UNIT); /* do not debit against a stale quote */
    enter(EV_DUTY_BUY, EQUIP);
    desktop_advance(400);
    duty_change(EV_EQUIP_APPLY, PH_DUTY_BUY, 6);
    assert(state[PH_DUTY_PAY] == 450); /* the receipt, never the phone, charges the account */
    state[PH_DUTY_POST_M] = 31;
    enter(EV_DUTY_EQUIP, UNIT);
    state[PH_DUTY_POST_M] = 30;
    enter(EV_DUTY_EQUIP, EQUIP);
    assert(!strcmp(screen->texts[TXT_CRIME], "K17") && strstr(screen->texts[TXT_REVIEW], "每班限领一次"));
    enter(EV_EQUIP_APPLY, EQUIP); /* debounce */
    desktop_advance(400);
    enter(EV_APPLY, EQUIP); /* delayed End shift action */
    state[PH_DUTY_POST_M] = 31;
    enter(EV_EQUIP_APPLY, UNIT);
    state[PH_DUTY_POST_M] = 8;
    enter(EV_DUTY_EQUIP, EQUIP);
    state[PH_DUTY_KEY] = 16;
    desktop_advance(400);
    enter(EV_EQUIP_APPLY, UNIT);
    state[PH_DUTY_KEY] = 6;
    desktop_advance(300);
    enter(EV_DUTY_EQUIP, EQUIP);
    desktop_advance(15100);
    enter(EV_EQUIP_APPLY, UNIT);
    enter(EV_DUTY_EQUIP, EQUIP);
    desktop_advance(400);
    duty_change(EV_EQUIP_APPLY, PH_DUTY_EQUIP, 6);
    assert(screen->page == UNIT && state[PH_DUTY_ACTIVE]);
    enter(EV_DUTY_SET, UNIT);
    enter(EV_CALLOUT_SWITCH, UNIT);
    enter(EV_DUTY_ACCEPT, UNIT);
    state[PH_DUTY_CAR] = DUTY_UNIT_READY;
    enter(EV_DUTY_GARAGE, UNIT); /* second press must see the changed state */
    assert(strstr(screen->texts[TXT_MODE], "已就绪"));
    duty_change(EV_DUTY_GARAGE, PH_DUTY_GARAGE, 6);
    state[PH_DUTY_CAR] = DUTY_UNIT_RETURNING;
    enter(EV_DUTY_GARAGE, UNIT);
    enter(EV_DUTY_GARAGE, UNIT);
    duty_change(EV_DUTY_PARTNER, PH_DUTY_PARTNER, 6);
    state[PH_DUTY_BUDDY] = DUTY_UNIT_PENDING;
    desktop_advance(250);
    assert(strstr(screen->texts[TXT_GUARD], "取消"));
    duty_change(EV_DUTY_PARTNER, PH_DUTY_PARTNER, 6);
    enter(EV_UNIT_BACK, DUTY);
    enter(EV_DUTY_PARTNER, DUTY);
    state[PH_DUTY_RANK] = 5;
    state[PH_DUTY_SUSPEND] = 62;
    state[PH_DUTY_REP] = 74;
    state[PH_DUTY_XP] = 1824;
    state[PH_DUTY_TAKEN] = 23;
    state[PH_DUTY_BOOKED] = 5;
    state[PH_DUTY_RESOLVED] = 17;
    state[PH_DUTY_PAY] = 160;
    state[PH_ENGLISH] = 1;
    enter(EV_DUTY_REPORT, REPORT);
    assert(strstr(screen->texts[TXT_CRIME], "Senior Officer · 5 / 9") && strstr(screen->texts[TXT_WAVES], "1824 XP"));
    assert(strstr(screen->texts[TXT_WAVES], "74 / 100") && !strcmp(screen->texts[TXT_MODE], "$160"));
    assert(!strcmp(screen->texts[TXT_STARS], "23") && !strcmp(screen->texts[TXT_GUARD], "5"));
    assert(!strcmp(screen->texts[TXT_RADIO], "17") && strstr(screen->texts[TXT_STATS], "62 s"));
    enter(EV_DUTY_SET, REPORT);
    enter(EV_DUTY_BACK, REPORT);
    state[PH_ENGLISH] = state[PH_DUTY_SUSPEND] = 0;
    state[PH_DUTY_RANK] = 9;
    desktop_advance(300);
    assert(!strcmp(screen->texts[TXT_CRIME], "警监 · 9 / 9"));
    enter(EV_DUTY_HISTORY, HISTORY);
    assert(strstr(screen->texts[TXT_CRIME], "暂无记录"));
    state[PH_DUTY_HISTORY_COUNT] = PEO_DUTY_HISTORY_MAX;
    state[PH_DUTY_LOG(0, DUTY_LOG_KIND)] = DUTY_CALLOUT_BASE + CO_DUI;
    state[PH_DUTY_LOG(0, DUTY_LOG_OUTCOME)] = 1;
    state[PH_DUTY_LOG(0, DUTY_LOG_XP)] = 80;
    state[PH_DUTY_LOG(0, DUTY_LOG_VERDICT)] = 2;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_CRIME], "疑似酒驾") && strstr(screen->texts[TXT_STATS], "部分撤销"));
    assert(strstr(screen->texts[TXT_WAVES], "+80 XP"));
    enter(EV_LOG_BROWSE | PHONE_EV_LEFT, HISTORY);
    assert(strstr(screen->texts[TXT_GUARD], "6 / 6"));
    enter(EV_DUTY_SET, HISTORY);
    enter(EV_LOG_BACK, REPORT);
    enter(EV_REPORT_BACK, DUTY);
}

static void check_field(void) {
    state[PH_DUTY_OFFER] = 103;
    state[PH_DUTY_SECONDS] = 9;
    state[PH_DUTY_EVENT] = 0;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_CRIME], "枪击"));
    state[PH_DUTY_AT(3, DUTY_TOKEN)]++;
    enter(EV_DUTY_ACCEPT, DUTY); /* row vanished before dispatch refreshed */
    state[PH_DUTY_AT(3, DUTY_TOKEN)]--;
    desktop_advance(300);
    duty_change(EV_DUTY_ACCEPT, PH_DUTY_ACCEPT, 103);
    enter(EV_DUTY_CASES, CASES);
    assert(strstr(screen->texts[TXT_GUARD], "4 / 8"));
    enter(EV_DUTY_BROWSE, CASES);
    enter(EV_DUTY_CHECKS, CASES); /* currently browsing a different case */
    enter(EV_DUTY_BROWSE | PHONE_EV_LEFT, CASES);
    enter(EV_DUTY_SET, CASES);
    enter(EV_CALLOUT_SWITCH, CASES);
    enter(EV_DUTY_ACCEPT, CASES);
    state[PH_DUTY_AT(3, DUTY_STATE)] = DUTY_SEARCH;
    enter(EV_DUTY_STOP, CASES);
    state[PH_DUTY_AT(3, DUTY_STATE)] = DUTY_VISIBLE;
    duty_change(EV_DUTY_STOP, PH_DUTY_STOP, 103);
    state[PH_DUTY_FIELD] = DUTY_F_STOPPED;
    enter(EV_DUTY_CHECKS, CHECKS);
    enter(EV_DUTY_STOP, CHECKS);
    enter(EV_DUTY_BROWSE, CHECKS);
    enter(EV_DUTY_LICENSE, CHECKS); /* not a driver */
    duty_change(EV_DUTY_PLATE, PH_DUTY_PLATE, 103);
    state[PH_DUTY_TESTS] = DE_DRIVER;
    enter(EV_DUTY_ID, CHECKS); /* flags changed before the tap */
    duty_change(EV_DUTY_ID, PH_DUTY_ID, 103);
    duty_change(EV_DUTY_LICENSE, PH_DUTY_LICENSE, 103);
    duty_change(EV_DUTY_PLATE, PH_DUTY_PLATE, 103);
    duty_change(EV_DUTY_DRUG, PH_DUTY_DRUG, 103);
    duty_change(EV_DUTY_BREATH, PH_DUTY_BREATH, 103);
    duty_change(EV_DUTY_SEARCH, PH_DUTY_SEARCH, 103);
    enter(EV_DUTY_TICKET, CHECKS);
    enter(EV_DUTY_WARN, CHECKS);
    state[PH_DUTY_TESTS] |= DE_ID | DE_PLATE | DE_CITABLE;
    state[PH_DUTY_FACTS] = state[PH_DUTY_EVIDENCE] = state[PH_DUTY_CHARGES] = DE_TRAFFIC;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_GUARD], "已核实 · 违章") && strstr(screen->texts[TXT_RADIO], "指控 · 违章"));
    assert(strstr(screen->texts[TXT_WAVES], "车牌") && strstr(screen->texts[TXT_MODE], "违章"));
    duty_change(EV_DUTY_WARN, PH_DUTY_WARN, 103);
    duty_change(EV_DUTY_TICKET, PH_DUTY_TICKET, 103);
    state[PH_DUTY_TESTS] = DE_TICKETED | DE_UNRESOLVED;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_STATS], "放行将被驳回"));
    state[PH_DUTY_TESTS] |= DE_ARRESTABLE;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_STATS], "已有刑事证据"));
    state[PH_DUTY_TESTS] = DE_TICKETED;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_STATS], "已开罚单"));
    duty_change(EV_DUTY_RELEASE, PH_DUTY_RELEASE, 103);
    state[PH_DUTY_FACTS] = state[PH_DUTY_TESTS] = state[PH_DUTY_EVIDENCE] = state[PH_DUTY_CHARGES] = 0;
    enter(EV_CHECKS_BACK, CASES);
    duty_change(EV_DUTY_SURRENDER, PH_DUTY_SURRENDER, 103);
    state[PH_DUTY_FIELD] = DUTY_F_HANDS_UP;
    desktop_advance(250);
    assert(strstr(screen->texts[TXT_STATS], "上铐"));
    duty_change(EV_DUTY_CUFF, PH_DUTY_CUFF, 103);
    state[PH_DUTY_FIELD] = DUTY_F_CUFFED;
    state[PH_DUTY_AT(3, DUTY_STATE)] = DUTY_CUSTODY;
    desktop_advance(250);
    enter(EV_CASES_BACK, DUTY);
    enter(EV_DUTY_SET, END_SHIFT);
    assert(screen->ints[INT_ARREST] == 1 && strstr(screen->texts[TXT_GUARD], "解除控制"));
    desktop_advance(400);
    state[PH_DUTY_FIELD] = DUTY_F_FOLLOW;
    enter(EV_DUTY_RELIEVE, DUTY);
    enter(EV_DUTY_SET, END_SHIFT);
    desktop_advance(400);
    desktop_event(EV_DUTY_RELIEVE);
    assert(field == PH_DUTY_RELIEVE && value == 103);
    ack(PEO_REJECTED);
    assert(screen->page == DUTY && state[PH_DUTY_ACTIVE]);
    state[PH_DUTY_FIELD] = DUTY_F_CUFFED;
    enter(EV_DUTY_CASES, CASES);
    duty_change(EV_DUTY_ESCORT, PH_DUTY_ESCORT, 103);
    state[PH_DUTY_FIELD] = DUTY_F_IN_CAR;
    desktop_advance(250);
    duty_change(EV_DUTY_HANDOVER, PH_DUTY_HANDOVER, 103);
    state[PH_DUTY_FIELD] = DUTY_F_IDLE;
    state[PH_DUTY_AT(3, DUTY_STATE)] = DUTY_VISIBLE;
    state[PH_DUTY_SELECTED] = 0;
    enter(EV_DUTY_HANDOVER, CASES);
    enter(EV_CASES_BACK, DUTY);
}

static void duty_rows(void) {
    enter(EV_DUTY_SET, HOME);
    enter(EV_DUTY, DUTY);
    enter(EV_CALL, DUTY);
    enter(EV_CANCEL, DUTY);
    enter(EV_OPTIONS, DUTY);
    enter(PHONE_EV_TAB_L1, DUTY);
    enter(PHONE_EV_TAB_R1, DUTY);
    callout_rows();
    check_shift_menu();
    stale_shift_end();
    duty_change(EV_DUTY_INSPECT, PH_DUTY_INSPECT, 6);
    check_patrol();
    check_unit_report();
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
    check_field();
    enter(EV_DUTY_CASES, CASES);
    assert(strstr(screen->texts[TXT_GUARD], "1 / 8"));
    assert(strstr(screen->texts[TXT_CRIME], "枪击  ★★★"));
    assert(strstr(screen->texts[TXT_WAVES], "目击中 · 东北  148 米"));
    enter(EV_DUTY_BROWSE | PHONE_EV_LEFT, CASES);
    assert(strstr(screen->texts[TXT_GUARD], "8 / 8"));
    enter(EV_DUTY_BACKUP, CASES);
    enter(EV_DUTY_LEAVE, CASES);
    duty_change(EV_DUTY_FOCUS, PH_DUTY_FOCUS, 107);
    assert(strstr(screen->texts[TXT_CRIME], "主案"));
    enter(EV_CASES_BACK, DUTY);
    enter(EV_DUTY_CALLOUTS, CALLOUTS);
    change(EV_CALLOUT_FOOT, PH_CALLOUT_MASK, 13);
    enter(EV_CALLOUT_BACK, DUTY);
    enter(EV_DUTY_CASES, CASES);
    assert(state[PH_DUTY_SELECTED] == 107 && strstr(screen->texts[TXT_CRIME], "主案"));
    enter(EV_DUTY_FOCUS, CASES);
    enter(EV_DUTY_BROWSE, CASES);
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_PENDING;
    enter(EV_DUTY_FOCUS, CASES);
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_CUSTODY;
    enter(EV_DUTY_FOCUS, CASES);
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_INQUIRY;
    state[PH_DUTY_AT(0, DUTY_KIND)] = DUTY_CALLOUT_BASE + CO_STOLEN;
    state[PH_DUTY_AT(0, DUTY_STARS)] = 0;
    desktop_advance(300);
    assert(strstr(screen->texts[TXT_CRIME], "疑似失窃") && !strstr(screen->texts[TXT_CRIME], "★"));
    duty_change(EV_DUTY_FOCUS, PH_DUTY_FOCUS, 100);
    enter(EV_DUTY_BACKUP, CASES);
    duty_change(EV_DUTY_STOP, PH_DUTY_STOP, 100);
    duty_change(EV_DUTY_LEAVE, PH_DUTY_LEAVE, 100);
    state[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_SEARCH;
    state[PH_DUTY_AT(0, DUTY_KIND)] = 3;
    state[PH_DUTY_AT(0, DUTY_STARS)] = 3;
    state[PH_DUTY_AGE] = 31;
    duty_change(EV_DUTY_FOCUS, PH_DUTY_FOCUS, 100);
    enter(EV_DUTY_BACKUP, CASES);
    assert(strstr(screen->texts[TXT_WAVES], "最后目击") && strstr(screen->texts[TXT_RADIO], "31 秒"));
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
    enter(EV_DUTY_FOCUS, CASES);
    enter(EV_DUTY_FOCUS, CASES);
    assert(strstr(screen->texts[TXT_CRIME], "警情已变化"));
    enter(EV_DUTY_BROWSE, CASES);
    session++;
    enter(EV_DUTY_FOCUS, CASES);
    enter(EV_DUTY_FOCUS, CASES);
    enter(EV_DUTY_BROWSE, CASES);
    desktop_event(EV_DUTY_FOCUS);
    ack(PEO_REJECTED);
    assert(strstr(screen->texts[TXT_STATUS], "拒绝") && !strstr(screen->texts[TXT_CRIME], "主案"));
    enter(EV_CASES_BACK, DUTY);
    duty_change(EV_DUTY_SET, PH_DUTY_SET, 6);
    enter(EV_DUTY_BACK, HOME);
    assert(strstr(screen->texts[TXT_STARS], "斗殴") && strstr(screen->texts[TXT_RADIO], "调度电台"));
    desktop_advance(3000);
    assert(strstr(screen->texts[TXT_STATS], "当前"));
    enter(EV_CALLOUT_SWITCH, HOME);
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
    assert(screen->ints[INT_ARREST] == 2 && screen->ints[INT_HIDEOUT] == 2 && screen->ints[INT_PURSUIT] == 2);
    state[PH_FAKE] = 1;
    desktop_advance(50);
    assert(screen->ints[0] == 3);
    state[PH_ENGLISH] = state[PH_FAKE] = 0;
    desktop_advance(50);
    assert(screen->ints[0] == 0);
    home_rows();
    direct_actions();
    settings_rows();
    duty_rows();
    desktop_stop();
    puts("PASS VCPD settings, 120 crimes, patrol/SWAT, agency, uniform, dispatch, field commands, unit, report and stale guards");
    return 0;
}
