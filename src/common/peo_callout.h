/* Stable IDs for the bilingual dispatch board, field checks and scene controller.
 * Scenario taxonomy and station research: Leonida Dispatch FR.3.41, see docs/THIRD_PARTY.md. */
#pragma once
#include <stdint.h>

enum PeoCalloutId {
    CO_NONE,
    CO_TRAFFIC = 1,
    CO_RECKLESS = 2,
    CO_STOLEN = 3,
    CO_DUI = 4,
    CO_HITRUN = 5,
    CO_SUSPENDED = 6,
    CO_EXPIRED = 7,
    CO_FUGITIVE = 8,
    CO_PURSUIT = 9,
    CO_PURSUIT_JOIN = 10,
    CO_ROBBERY = 11,
    CO_SHOOTER = 12,
    CO_ROADRAGE = 13,
    CO_RACING = 14,
    CO_DRIVEOFF = 15,
    CO_ACCIDENT = 16,
    CO_GETAWAY = 17,
    CO_ROAD_HAZARD = 18,
    CO_BAG_SNATCH = 19,
    CO_GANG_CROSSFIRE = 20,
    CO_PARKING_AMBUSH = 21,
    CO_GANG_RECKONING = 22,
    CO_GAS_EXCHANGE = 23,
    CO_SHOP_HOLD_UP = 24,
    CO_WORKSHOP_CLASH = 25,
    CO_BAR_EXCHANGE = 26,
    CO_BANK_ALERT = 27,
    CO_STREET_CLASH = 28,
    CO_WRONGWAY = 29,
    CO_OFFICERDOWN = 30,
    CO_PATROL_AMBUSH = 31,
    CO_SWAT_ASSIST = 32,
    CO_SHOPLIFT = 33,
    CO_DRUNK = 34,
    CO_DISTURBANCE = 35,
    CO_SUSPICIOUS = 36,
    CO_WEAPON = 37,
    CO_DEALING = 38,
    CO_TRESPASS = 39,
    CO_COUNT
};
enum PeoCalloutFamily { CO_VEHICLE, CO_FOOT, CO_CRASH, CO_SHOOTOUT };
enum PeoCalloutPlace { CO_AT_GAS=1, CO_AT_SHOP=2, CO_AT_BANK=4, CO_AT_BAR=8, CO_AT_AUTO=16, CO_AT_GYM=32 };
typedef struct {
    uint8_t family, weight, night, risk, team_a, team_b, place;
    const char *name[2];
} PeoCalloutDef;

static const PeoCalloutDef peo_callouts[CO_COUNT] = {
    [CO_NONE] = {0,0,0,0,0,0,0,{"主动盘查", "Field interview"}},
    [CO_TRAFFIC] = {CO_VEHICLE, 60, 60, 0, 0, 0, 0, {"交通违章", "Traffic violation"}},
    [CO_RECKLESS] = {CO_VEHICLE, 40, 40, 0, 0, 0, 0, {"鲁莽驾驶", "Reckless driver"}},
    [CO_STOLEN] = {CO_VEHICLE, 40, 60, 0, 0, 0, 0, {"疑似失窃车辆", "Stolen vehicle report"}},
    [CO_DUI] = {CO_VEHICLE, 20, 120, 0, 0, 0, 0, {"疑似酒驾", "Possible DUI"}},
    [CO_HITRUN] = {CO_VEHICLE, 30, 30, 0, 0, 0, 0, {"肇事逃逸", "Hit and run"}},
    [CO_SUSPENDED] = {CO_VEHICLE, 30, 30, 0, 0, 0, 0, {"驾照吊销核查", "Suspended license"}},
    [CO_EXPIRED] = {CO_VEHICLE, 30, 30, 0, 0, 0, 0, {"车辆登记过期", "Expired registration"}},
    [CO_FUGITIVE] = {CO_VEHICLE, 24, 24, 0, 0, 0, 0, {"在逃人员", "Fugitive sighting"}},
    [CO_PURSUIT] = {CO_VEHICLE, 36, 36, 0, 0, 0, 0, {"车辆追逐", "Vehicle pursuit"}},
    [CO_PURSUIT_JOIN] = {CO_VEHICLE, 48, 48, 1, 0, 0, 0, {"追车增援", "Pursuit backup"}},
    [CO_ROBBERY] = {CO_VEHICLE, 20, 30, 1, 0, 0, 0, {"持械抢劫逃犯", "Armed robbery suspect"}},
    [CO_SHOOTER] = {CO_VEHICLE, 14, 18, 1, 0, 0, 0, {"车内枪手", "Mobile gunman"}},
    [CO_ROADRAGE] = {CO_VEHICLE, 24, 24, 0, 0, 0, 0, {"路怒冲突", "Road rage"}},
    [CO_RACING] = {CO_VEHICLE, 14, 75, 0, 0, 0, 0, {"街头飙车", "Street race"}},
    [CO_DRIVEOFF] = {CO_VEHICLE, 26, 26, 0, 0, 0, CO_AT_GAS, {"加油未付款", "Fuel theft"}},
    [CO_ACCIDENT] = {CO_CRASH, 32, 32, 0, 0, 0, 0, {"双车事故", "Two-car collision"}},
    [CO_GETAWAY] = {CO_VEHICLE, 23, 41, 0, 0, 0, CO_AT_BANK | CO_AT_SHOP, {"接应逃犯车辆", "Getaway car"}},
    [CO_ROAD_HAZARD] = {CO_CRASH, 20, 20, 0, 0, 0, CO_AT_GAS | CO_AT_SHOP | CO_AT_AUTO, {"路口连环事故", "Junction pileup"}},
    [CO_BAG_SNATCH] = {CO_FOOT, 42, 38, 0, 0, 0, CO_AT_SHOP | CO_AT_BANK | CO_AT_GYM, {"街头抢包", "Bag snatch"}},
    [CO_GANG_CROSSFIRE] = {CO_SHOOTOUT, 31, 53, 1, 2, 2, CO_AT_BAR | CO_AT_AUTO, {"帮派交火", "Gang crossfire"}},
    [CO_PARKING_AMBUSH] = {CO_SHOOTOUT, 27, 27, 1, 3, 0, CO_AT_SHOP | CO_AT_AUTO | CO_AT_GAS, {"停车场伏击", "Parking ambush"}},
    [CO_GANG_RECKONING] = {CO_SHOOTOUT, 23, 37, 1, 3, 2, CO_AT_BAR | CO_AT_BANK | CO_AT_AUTO, {"帮派寻仇", "Gang retaliation"}},
    [CO_GAS_EXCHANGE] = {CO_SHOOTOUT, 27, 27, 1, 3, 3, CO_AT_GAS, {"加油站火并", "Gas station shootout"}},
    [CO_SHOP_HOLD_UP] = {CO_SHOOTOUT, 27, 27, 1, 4, 0, CO_AT_SHOP, {"商店持枪劫案", "Armed store raid"}},
    [CO_WORKSHOP_CLASH] = {CO_SHOOTOUT, 23, 32, 1, 4, 4, CO_AT_AUTO, {"修车厂冲突", "Garage firefight"}},
    [CO_BAR_EXCHANGE] = {CO_SHOOTOUT, 24, 38, 1, 3, 2, CO_AT_BAR, {"酒吧门口交火", "Bar shootout"}},
    [CO_BANK_ALERT] = {CO_SHOOTOUT, 24, 24, 1, 5, 0, CO_AT_BANK, {"银行武装警报", "Bank alarm"}},
    [CO_STREET_CLASH] = {CO_SHOOTOUT, 31, 31, 1, 4, 3, CO_AT_SHOP | CO_AT_BAR | CO_AT_AUTO | CO_AT_GAS, {"街区枪战", "Street firefight"}},
    [CO_WRONGWAY] = {CO_VEHICLE, 22, 44, 0, 0, 0, 0, {"逆行车辆", "Wrong-way driver"}},
    [CO_OFFICERDOWN] = {CO_SHOOTOUT, 22, 22, 1, 5, 0, 0, {"警员遇险", "Officer in danger"}},
    [CO_PATROL_AMBUSH] = {CO_SHOOTOUT, 27, 27, 1, 5, 0, CO_AT_AUTO | CO_AT_GAS | CO_AT_SHOP | CO_AT_BAR, {"巡逻队遭伏击", "Patrol ambush"}},
    [CO_SWAT_ASSIST] = {CO_SHOOTOUT, 25, 25, 1, 6, 0, CO_AT_BANK | CO_AT_AUTO | CO_AT_SHOP | CO_AT_BAR, {"特警紧急增援", "Tactical backup"}},
    [CO_SHOPLIFT] = {CO_FOOT, 60, 24, 0, 0, 0, CO_AT_SHOP, {"商店盗窃", "Shoplifting"}},
    [CO_DRUNK] = {CO_FOOT, 12, 75, 0, 0, 0, CO_AT_BAR, {"公共场所醉酒", "Public intoxication"}},
    [CO_DISTURBANCE] = {CO_FOOT, 38, 50, 0, 0, 0, CO_AT_BAR | CO_AT_SHOP | CO_AT_GAS, {"街头斗殴", "Street fight"}},
    [CO_SUSPICIOUS] = {CO_FOOT, 24, 36, 0, 0, 0, CO_AT_BANK | CO_AT_SHOP | CO_AT_GAS | CO_AT_AUTO, {"可疑人员", "Suspicious person"}},
    [CO_WEAPON] = {CO_FOOT, 18, 27, 1, 0, 0, CO_AT_BAR | CO_AT_SHOP | CO_AT_GAS, {"持械人员", "Armed person"}},
    [CO_DEALING] = {CO_FOOT, 10, 40, 0, 0, 0, CO_AT_BANK | CO_AT_SHOP | CO_AT_GAS | CO_AT_BAR, {"疑似毒品交易", "Suspected dealing"}},
    [CO_TRESPASS] = {CO_FOOT, 20, 20, 0, 0, 0, CO_AT_AUTO | CO_AT_SHOP | CO_AT_BANK, {"非法闯入", "Trespassing"}}
};
_Static_assert(CO_COUNT == 40, "Keep the dispatch catalogue and wire IDs in sync");
