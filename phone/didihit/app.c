#include "../ui/presentation.h"
#include "peo_gang_weapons.h"
#include <string.h>

enum { HOME, SETTINGS, CHECK_ORDER };
static const char *const vehicles[] = {"帮派默认", "面包车", "摩托车", "黑帮车"};

static void draw_loadout(int tier, int faction, int size) {
    char text[128];
    const PeoGangLoadout *team = peo_gang_team_loadout(tier, faction);
    const char *warning = peo_gang_team_has_launcher(tier, faction, size) ? "注意误伤。" : "";
    phone_text(TXT_WEAPON, team->name);
    phone_text(TXT_LOADOUT, team->description);
    if (tier == PEO_GANG_TEAM_FACTION && faction == PEO_FACTION_RANDOM) {
        if (size == 1) snprintf(text, sizeof text, "每波 1 人，不配榴弹。");
        else if (size > 4) snprintf(text, sizeof text, "每波 %d 人，按 4 人编组循环配装，抽中黑蛾帮配 1 名榴弹。注意误伤。", size);
        else snprintf(text, sizeof text, "每波 %d 人，抽中黑蛾帮会配榴弹，注意误伤。", size);
    } else if (tier == PEO_GANG_TEAM_RANDOM)
        snprintf(text, sizeof text, size > 6 ? "每波 %d 人，六种枪械轮换随机配发。" : "每波 %d 人，从六种枪械中随机选 %d 种。", size, size);
    else if (tier == PEO_GANG_TEAM_STREET)
        snprintf(text, sizeof text, "每波 %d 人，每人一件近战武器。", size);
    else if (size == 1)
        snprintf(text, sizeof text, "每波 1 人，只配发%s。%s", peo_gang_team_member_name(tier, faction, 0), warning);
    else if (size > 4)
        snprintf(text, sizeof text, "每波 %d 人，按 4 人编组循环配装。%s", size, warning);
    else
        snprintf(text, sizeof text, "每波 %d 人，按顺序配发前 %d 件。%s", size, size, warning);
    phone_text(TXT_ALLOCATION, text);
}

/* FruitBasket offers nine text slots to a non-card app. Only the home and
 * settings pages share these slots. Never reuse TXT_REVIEW during an order. */
static void draw_page_labels(const char *feedback) {
    char text[128];
    int selected = get(PH_GANG_FACTION);
    if (page == SETTINGS) {
        phone_text(TXT_SIZE, peo_gang_faction_name(selected));
        phone_text(TXT_STATS, peo_gang_faction_description(selected));
        snprintf(text, sizeof text, "%d 轮", get(PH_GANG_REINFORCE));
        phone_text(TXT_WAVES, text);
        snprintf(text, sizeof text, "%d 米", get(PH_GANG_HOLD_RADIUS));
        phone_text(TXT_REVIEW, text);
        return;
    }
    int active = get(PH_GANG_ACTIVE);
    int phase = get(PH_GANG_PHASE);
    int current = get(PH_GANG_CURRENT);
    if (active) {
        if (current)
            snprintf(text, sizeof text, "%s · 第 %d 波 · %d 人 · %s",
                     peo_gang_phase_name(phase), get(PH_WAVE), get(PH_MEMBERS),
                     peo_gang_faction_name(current));
        else
            snprintf(text, sizeof text, "%s · 第 %d 波 · %d 人",
                     peo_gang_phase_name(phase), get(PH_WAVE), get(PH_MEMBERS));
    } else if (!get(PH_GANG_ENABLED))
        snprintf(text, sizeof text, "帮派支援已关闭");
    else if (phase == PEO_GANG_PHASE_DONE)
        snprintf(text, sizeof text, "%s", peo_gang_phase_name(phase));
    else
        snprintf(text, sizeof text, "待命 · %s · 增援 %d 轮",
                 peo_gang_faction_name(selected), get(PH_GANG_REINFORCE));
    phone_text(TXT_STATS, !strcmp(feedback, "已连接") ? text : feedback);
    snprintf(text, sizeof text, "每波人数: %d 人", get(PH_GANG_SIZE));
    phone_text(TXT_SIZE, text);
}

static void draw(void) {
    int online = peo_client_online();
    if (online && awaiting_reply && peo_client_result() == PEO_ACCEPTED &&
        sent_field >= PH_GANG_ENABLED && sent_field <= PH_GANG_HOLD_RADIUS)
        awaiting_reply = 0;
    const char *feedback = status();
    phone_text(TXT_STATUS, feedback);
    phone_int(INT_ENABLED, online && get(PH_GANG_ENABLED));
    phone_int(INT_AIR, online && get(PH_GANG_AIR));
    if (!online) {
        phone_text(TXT_STATS, page == SETTINGS ? " " : feedback);
        phone_text(TXT_SIZE, page == SETTINGS ? "—" : "每波人数: —");
        phone_text(TXT_WAVES, "—");
        if (page == SETTINGS) phone_text(TXT_REVIEW, "—");
        phone_text(TXT_WEAPON, "—");
        phone_text(TXT_LOADOUT, "—");
        phone_text(TXT_ALLOCATION, " ");
        phone_text(TXT_VEHICLE, "—");
        return;
    }
    draw_page_labels(feedback);
    draw_loadout(peo_gang_weapon_tier(get(PH_GANG_WEAPON)), get(PH_GANG_FACTION), get(PH_GANG_SIZE));
    phone_text(TXT_VEHICLE, vehicles[get(PH_GANG_VEHICLE)]);
}

static void settings(int key, int delta) {
    switch (key) {
        case EV_ENABLE: submit(PH_GANG_ENABLED, !get(PH_GANG_ENABLED)); break;
        case EV_WAVES: step(PH_GANG_REINFORCE, delta, 0, 10); break;
        case EV_HOLD_RADIUS: {
            int cur = get(PH_GANG_HOLD_RADIUS);
            int next;
            if (delta > 0) {
                next = ((cur / 5) + 1) * 5;
                if (next > 30) next = 5;
            } else {
                next = (cur % 5 == 0) ? (cur - 5) : ((cur / 5) * 5);
                if (next < 5) next = 30;
            }
            submit(PH_GANG_HOLD_RADIUS, next);
            break;
        }
        case EV_WEAPON: step(PH_GANG_WEAPON, delta, 0, PEO_GANG_WEAPON_MAX); break;
        case EV_FACTION: step(PH_GANG_FACTION, delta, 0, PEO_GANG_FACTION_MAX); break;
        case EV_VEHICLE: step(PH_GANG_VEHICLE, delta, 0, 3); break;
        case EV_AIR: submit(PH_GANG_AIR, !get(PH_GANG_AIR)); break;
        case EV_BACK: phone_page(HOME); break;
    }
}

static void home(int key, int delta) {
    switch (key) {
        case EV_SETTINGS:
        case EV_OPTIONS: phone_page(SETTINGS); break;
        case EV_SIZE: step(PH_GANG_SIZE, delta, 1, 12); break;
        case EV_CANCEL: {
            int ph = get(PH_GANG_PHASE);
            if (ph == PEO_GANG_PHASE_HOLDING)
                ask(PH_GANG_CANCEL, CHECK_ORDER, "下达占点撤退命令~n~帮派将解除死守并撤离区域，~n~撤离中再次确认将立即清场。");
            else if (get(PH_GANG_ACTIVE) &&
                     (ph == PEO_GANG_PHASE_LEAVING || ph == PEO_GANG_PHASE_RESOLVED || ph == PEO_GANG_PHASE_SUPPORT))
                ask(PH_GANG_CANCEL, CHECK_ORDER, "立即清场撤回~n~将直接移除正在撤离的~n~帮派成员和车辆。");
            else
                ask(PH_GANG_CANCEL, CHECK_ORDER, "撤回当前订单~n~将结束本次呼叫，~n~撤回本单的成员和车辆。");
            break;
        }
    }
}

void app_init(void) { peo_client_init(PH_APP_GANG); draw(); }
void app_tick(double now) { (void)now; if (update_client()) draw(); }
void app_event(int ev) {
    if (input(ev)) {
        int key = ev & ~PHONE_EV_LEFT;
        int delta = PHONE_EV_IS_LEFT(ev) ? -1 : 1;
        if (ev == PHONE_EV_TAB_R1 && page == HOME) phone_page(SETTINGS);
        else if (ev == PHONE_EV_TAB_L1 && page == SETTINGS) phone_page(HOME);
        else if (page == HOME) home(key, delta);
        else if (page == SETTINGS) settings(key, delta);
    }
    draw();
}
