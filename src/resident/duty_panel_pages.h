/* Script-thread menu. A row is both the label the player sees and the exact
 * command they may issue. Confirmation never resolves a fresh actor by index. */
#pragma once
#include "peo_duty_account.h"
#include "peo_evidence.h"
#include "duty_panel_status.h"

enum DpPage {
    DP_CLOSED, DP_HOME, DP_CASES, DP_FIELD, DP_CHECKS, DP_EVIDENCE, DP_UNIT,
    DP_RADIO, DP_MESSAGES, DP_BACKUP, DP_SETTINGS, DP_TYPES, DP_GUIDE, DP_REPORT,
    DP_HELP, DP_CONFIRM, DP_MDT, DP_INSTRUMENT, DP_PAGE_COUNT
};
enum DpOp {
    DP_INFO, DP_PAGE, DP_COMMAND, DP_AIR, DP_AID, DP_ROLE, DP_HUD, DP_CHOOSE, DP_CANCEL, DP_PLAN, DP_RADAR, DP_LOCK
};
typedef struct { int op, arg, token; } DpAction;
typedef struct { int page, index; } DpLocation;
static struct {
    DutyDisplay display;
    DpLocation here, trail[DP_PAGE_COUNT];
    int depth, role, hidden, car, radar_on, radar_lock, tab;
    int mdt_depth;
    PeoEntityRef terminal_car;
    uint32_t terminal_slot;
    DutyDocumentView files[6];
    int file_count;
    char group[32];
    uint32_t radio_ms;
    int radio_new; /* Number of recent lines, up to two. */
    PeoEntityRef shift_owner;
    DpAction action[DUTY_WINDOW], pending;
    int confirm_key, confirm_tests, confirm_evidence, confirm_phase;
    int confirm_main, confirm_event;
    int selection_lost;
    char confirm[DUTY_LINE], feedback[DUTY_LINE];
    uint32_t feedback_ms, waiting_ms;
    int error;
    PeoEntityRef owner;
} dp;

static void dp_help(const char *line) {
    DP_COPY(dp.display.help, line);
}
static DutyMenuLine *dp_line(const char *name, const char *value, int op, int arg, int token, int disabled) {
    DutyDisplay *d = &dp.display;
    int i = d->total++ - d->start;
    if ((unsigned)i >= DUTY_WINDOW) return NULL;
    DutyMenuLine *r = d->row+i;
    DP_COPY(r->section,dp.group);
    DP_COPY(r->name,name);
    DP_COPY(r->value,value);
    r->disabled = !!disabled;
    dp.action[i] = (DpAction){op,arg,token};
    d->count = i+1;
    return r;
}
static void dp_page(const char *label, int page) {
    dp_line(label, "›", DP_PAGE, page, 0, 0);
}
static void dp_cmd(const char *label, const char *value, int field, int token, int blocked) {
    dp_line(label, value, DP_COMMAND, field, token, blocked || (field!=PH_CALLOUT_MASK && token<=0));
}
static void dp_info(const char *label, const char *value) {
    dp_line(label,value,DP_INFO,0,0,0);
}
static void dp_count(const char *label, int count) {
    char s[20];
    DP_FMT(s,"%d",count);
    dp_info(label,s);
}

static const char *dp_reason(const int32_t *v, int en) {
    if (v[PH_DUTY_DRESS]>=4) return DP("正在还原服装","Restoring clothes");
    switch (v[PH_DUTY_REASON]) {
        case DUTY_OK: return DP("在警局签到上岗","Sign in at the station");
        case DUTY_STATION: return DP("请先到警局 30 米内签到","Move within 30 m of a station");
        case DUTY_WANTED: case DUTY_PLAYER_CASE: return DP("玩家处于通缉中","Wanted");
        case DUTY_GANG: return DP("请先结束帮派订单","Finish gang order first");
        case DUTY_CALL: return DP("请先结束通话","End the call first");
        case DUTY_SUSPENDED: return DP("暂时停职","Suspended");
        default: return DP("暂时无法上岗","Sign-in unavailable");
    }
}

static void dp_station(const int32_t *v, int en) {
    char location[52];
    DP_FMT(location,"%s  %d m",duty_bearing_text[v[PH_DUTY_POST_DIR]&7][en],v[PH_DUTY_POST_M]);
    dp_cmd(peo_duty_station_name(v[PH_DUTY_POST],en),location,PH_DUTY_PIN,v[PH_DUTY_KEY],!v[PH_DUTY_POST]);
    if (dp.display.total-1 == dp.here.index)
        dp_help(v[PH_DUTY_PINNED] ? DP("取消警局标记","Remove station marker") :
                                     DP("在地图上标记最近警局","Mark nearest station on map"));
}

static void dp_home(const int32_t *v, int en) {
    DutyDisplay *d = &dp.display;
    int key = v[PH_DUTY_KEY], active = v[PH_DUTY_ACTIVE];
    DP_COPY(d->title,DP("警员执勤","Police duty"));
    if (!active) {
        int agency = v[PH_DUTY_AGENCY], uniform = v[PH_DUTY_UNIFORM];
        DP_COPY(d->subtitle,dp_reason(v,en));
        dp_help(DP("左右切换，配车在上岗后领取","Change with ← → / Collect car on duty"));
        DP_COPY(dp.group,DP("签到信息","SIGN IN"));
        dp_station(v,en);
        DP_COPY(dp.group,DP("人员与配车","ASSIGNMENT"));
        dp_line(DP("执法单位","Agency"),peo_duty_agency_code(agency),DP_CHOOSE,PH_DUTY_AGENCY,agency,!key);
        dp_line(DP("制服","Uniform"),uniform==2 ? DP("便衣","Own clothes") : uniform==0 ?
                DP("巡逻制服","Patrol") : agency ? DP("水警制服","Marine") : DP("摩巡制服","Motor"),
                DP_CHOOSE,PH_DUTY_UNIFORM,uniform,!key);
        dp_line(DP("警种","Role"),dp.role==DUTY_ROLE_SWAT ? "SWAT" : DP("巡警","Patrol"),DP_ROLE,0,0,0);
        dp_line(DP("配车","Vehicle"),dp_shift_car_name(dp.car,en),DP_PLAN,0,0,0);
        dp_cmd(DP("签到上岗","Sign in"),"",dp.role==DUTY_ROLE_SWAT ? PH_DUTY_SWAT : PH_DUTY_SET,key,
               v[PH_DUTY_REASON]!=DUTY_OK || v[PH_DUTY_DRESS]>=4);
    } else {
        DP_FMT(d->subtitle,"%s   /   %s", d->identity, dp_stage(v[PH_DUTY_FIELD],en));
        DP_COPY(dp.group,DP("当前执勤","OPERATIONS"));
        char jobs[24];
        DP_FMT(jobs,"%d  ›",v[PH_DUTY_COUNT]);
        dp_line(DP("警情与派单","Dispatch"),jobs,DP_PAGE,DP_CASES,0,0);
        dp_page(DP("现场处置","Field actions"),DP_FIELD);
        dp_page(DP("无线电","Radio"),DP_RADIO);
        dp_page(DP("快速增援","Quick backup"),DP_BACKUP);
        DP_COPY(dp.group,DP("警车设备","VEHICLE"));
        dp_page(DP("车载电脑","Police computer"),DP_MDT);
        dp_page(DP("测速与读牌","Radar and plates"),DP_INSTRUMENT);
        if (dp.here.index==4) dp_help(DP("停稳警车后在驾驶位使用","Park in the driver seat of a police vehicle"));
        if (dp.here.index==5) dp_help(DP("驾驶警车时可开启前后测速","Dual radar while driving a police vehicle"));
        dp_page(DP("警车与搭档","Unit and equipment"),DP_UNIT);
    }
    DP_COPY(dp.group,DP("班次管理","SHIFT"));
    dp_page(DP("执勤报告","Shift report"),DP_REPORT);
    dp_page(DP("执勤设置","Settings"),DP_SETTINGS);
    dp_page(DP("手柄操作","Controls"),DP_HELP);
    if (active) dp_cmd(DP("结束执勤","End shift"),"",PH_DUTY_SET,key,v[PH_DUTY_FIELD]==DUTY_F_TRANSFER);
}

static void dp_incoming(const int32_t *v, int en) {
    int token = v[PH_DUTY_OFFER];
    if (!token) return;
    char time[24];
    DP_FMT(time,"%d s",v[PH_DUTY_SECONDS]);
    dp_cmd(DP("接受派单","Accept call"),time,PH_DUTY_ACCEPT,token,0);
    dp_cmd(DP("拒绝派单","Decline call"),"",PH_DUTY_DECLINE,token,0);
}

static void dp_cases(const int32_t *v, int en) {
    DutyDisplay *d = &dp.display;
    DP_COPY(d->title,DP("警情与派单","Dispatch"));
    DP_COPY(d->subtitle,d->title_hud);
    DP_COPY(dp.group,DP("等待应答","INCOMING"));
    dp_incoming(v,en);
    DP_COPY(dp.group,DP("辖区案件","CASES"));
    for (int i=0;i<v[PH_DUTY_COUNT] && i<PEO_DUTY_MAX;++i) {
        const int32_t *r = v+PH_DUTY_AT(i,0);
        int state=r[DUTY_STATE], token=r[DUTY_TOKEN], current=token==v[PH_DUTY_SELECTED];
        char range[48];
        DP_FMT(range,"%s%s  %d m",current ? "◆ " : "",duty_bearing_text[r[DUTY_BEARING]&7][en],r[DUTY_METERS]);
        if (dp.here.index==d->total)
            DP_FMT(d->help,DP("%s  /  %d 星  /  %s","%s  /  %d stars  /  %s"),
                   duty_state_text[(unsigned)state<5 ? state : 0][en],r[DUTY_STARS],
                   current ? DP("现场处置","Field actions") : DP("切换主案","Take case"));
        dp_line(peo_duty_crime(r[DUTY_KIND],en),range,current ? DP_PAGE : DP_COMMAND,
                current ? DP_FIELD : PH_DUTY_FOCUS,token,
                !current && (state==DUTY_PENDING || state==DUTY_CUSTODY || v[PH_DUTY_FIELD]>=DUTY_F_CUFFED));
    }
    if (dp.here.page==DP_MDT) return;
    DP_COPY(dp.group,DP("其他操作","TOOLS"));
    dp_page(DP("警情指南","Callout guide"),DP_GUIDE);
    dp_page(DP("现场处置","Field actions"),DP_FIELD);
    int main = v[PH_DUTY_SELECTED] ? v[PH_DUTY_SELECTED] : v[PH_DUTY_EVENT_ACTIVE];
    dp_cmd(DP("退出当前警情","Leave assignment"),"",PH_DUTY_LEAVE,main,0);
}

static void dp_field(const int32_t *v, int en) {
    DutyDisplay *d = &dp.display;
    int token=v[PH_DUTY_SELECTED], phase=v[PH_DUTY_FIELD], tests=v[PH_DUTY_TESTS];
    const int32_t *subject=dp_row(v,token);
    int inquiry=subject && subject[DUTY_STATE]==DUTY_INQUIRY;
    int reachable=subject && (inquiry || subject[DUTY_STATE]==DUTY_VISIBLE || phase!=DUTY_F_IDLE);
    DP_FMT(d->subtitle,"%s  /  %s",d->title_hud,dp_stage(phase,en));
    if (dp.here.page==DP_FIELD) {
        int stop=reachable && (phase==DUTY_F_IDLE || phase==DUTY_F_RESIST);
        int handoff=phase>=DUTY_F_CUFFED && phase<DUTY_F_TRANSFER;
        DP_COPY(d->title,DP("现场处置","Field actions"));
        DP_COPY(dp.group,DP("接触","CONTACT"));
        dp_cmd(DP("主动盘查","Start interview"),"",PH_DUTY_INSPECT,v[PH_DUTY_KEY],
               token || v[PH_DUTY_EVENT_ACTIVE] || phase!=DUTY_F_IDLE || v[PH_DUTY_COUNT]>=PEO_DUTY_MAX);
        dp_cmd(DP("拦停嫌疑人","Stop subject"),"",PH_DUTY_STOP,token,!stop);
        dp_page(DP("盘查与处罚","Checks and citations"),DP_CHECKS);
        dp_cmd(DP("命令投降","Order surrender"),"",PH_DUTY_SURRENDER,token,!stop && phase!=DUTY_F_STOPPED);
        DP_COPY(dp.group,DP("拘捕与押送","CUSTODY"));
        dp_cmd(DP("上铐拘捕","Cuff suspect"),"",PH_DUTY_CUFF,token,phase!=DUTY_F_HANDS_UP || inquiry);
        dp_cmd(DP("押送嫌疑人","Escort suspect"),"",PH_DUTY_ESCORT,token,phase!=DUTY_F_CUFFED);
        dp_cmd(DP("移交嫌疑人","Hand over"),"",PH_DUTY_HANDOVER,token,!handoff);
        dp_cmd(DP("移交并下岗","Hand over and sign out"),"",PH_DUTY_RELIEVE,token,!handoff);
        dp_page(DP("快速增援","Quick backup"),DP_BACKUP);
        dp_help(phase==DUTY_F_TRANSFER ? DP("等待移交回执","Awaiting receipt") :
                !token && v[PH_DUTY_EVENT_ACTIVE] ? d->task :
                !token ? DP("靠近并面向目标或先接案","Face a nearby subject or take a case") :
                inquiry && phase==DUTY_F_HANDS_UP ? DP("先核查身份与证据","Check ID and evidence first") : d->task);
    } else if (dp.here.page==DP_CHECKS) {
        static const char *const check[][2] = {
            {"查验身份","ID"},{"查验驾照","License"},{"核查车牌","Plate"},
            {"酒精检测","Breath test"},{"毒品检测","Drug test"},{"搜查","Search"}
        };
        DP_COPY(d->title,DP("盘查与处罚","Checks"));
        dp_page(DP("证据与指控","Evidence and charges"),DP_EVIDENCE);
        int stopped=phase==DUTY_F_STOPPED || phase==DUTY_F_HANDS_UP || phase==DUTY_F_CUFFED;
        for (int i=0;i<DP_N(check);++i) {
            int field=PH_DUTY_ID+i;
            /* A plate query can itself establish that the subject is driving. */
            int allowed=field==PH_DUTY_PLATE ? reachable && phase<DUTY_F_TRANSFER :
                        stopped && (field!=PH_DUTY_LICENSE || (tests&DE_DRIVER));
            dp_cmd(check[i][en],tests&(1<<i) ? DP("已核查","Done") : "",field,token,!allowed);
        }
        int release=stopped && inquiry && (tests&DE_ID) && !(tests&DE_ARRESTABLE);
        int cite=release && (tests&DE_CITABLE);
        dp_cmd(DP("开具罚单","Issue ticket"),"",PH_DUTY_TICKET,token,!cite);
        dp_cmd(DP("警告放行","Warn and release"),"",PH_DUTY_WARN,token,!cite || (tests&DE_TICKETED));
        dp_cmd(DP("放行","Release"),"",PH_DUTY_RELEASE,token,!release);
        DP_FMT(d->help,DP("紧张程度 %d   /   %s","Stress %d   /   %s"),v[PH_DUTY_PROFILE],
               tests&DE_ARRESTABLE ? DP("有拘捕依据","Arrest grounds") :
               tests&DE_UNRESOLVED ? DP("关键证据待核查","Evidence pending") :
               !(tests&DE_ID) ? DP("先核查身份","Check ID first") :
               tests&DE_TICKETED ? DP("已开罚单","Ticket issued") : DP("已核查","Checked"));
    } else {
        static const char *const fact[][2] = {
            {"在案","Case"},{"在逃","Warrant"},{"无照","Unlicensed"},{"失窃车","Stolen vehicle"},
            {"酒驾","DUI"},{"毒驾","Drug driving"},{"违禁品","Contraband"},{"拒捕","Flight"},
            {"违章","Violation"},{"扰序","Disorder"},{"持械","Armed"},{"抢包","Bag snatch"},{"交接物品","Exchange"}
        };
        DP_COPY(d->title,DP("证据与指控","Evidence"));
        for (int i=0;i<DP_N(fact);++i) if (v[PH_DUTY_CHARGES]&(1<<i))
            dp_info(fact[i][en],v[PH_DUTY_FACTS]&(1<<i) ? DP("已核实","Verified") :
                    v[PH_DUTY_EVIDENCE]&(1<<i) ? DP("已排除","Cleared") : DP("待核查","Alleged"));
        if (!d->total) dp_info(DP("暂无指控","No charges"),"");
    }
}

static void dp_unit(const int32_t *v, int en) {
    static const char *const actions[][2] = {
        {"申请","Request"},{"取消","Cancel"},{"归还","Return"},{"归还中","Returning"}
    };
    static const char *const dress[][2] = {
        {"便衣","Own clothes"},{"换装中","Changing"},{"已换装","In uniform"},
        {"换装失败","Unavailable"},{"还原中","Restoring"},{"等待还原","Restore pending"}
    };
    int car=v[PH_DUTY_CAR], buddy=v[PH_DUTY_BUDDY], key=v[PH_DUTY_KEY];
    int away=!v[PH_DUTY_POST] || v[PH_DUTY_POST_M]>30, state=v[PH_DUTY_DRESS];
    int busy=v[PH_DUTY_SELECTED] || v[PH_DUTY_EVENT_ACTIVE] || v[PH_DUTY_FIELD]!=DUTY_F_IDLE;
    const PeoDutySupply *s=peo_duty_supply(v[PH_DUTY_ROLE]);
    char price[48];
    DP_FMT(price,"%s  $%d",s ? s->name : "-",s ? s->price : 0);
    DP_COPY(dp.display.title,DP("警车与搭档","Patrol unit"));
    DP_FMT(dp.display.subtitle,DP("%s   /   余额 $%d","%s   /   Balance $%d"),
           dress[(unsigned)state<6 ? state : 0][en],v[PH_DUTY_PAY]);
    dp_help(DP("在室外停稳申请车辆或搭档","Stop outside to request a unit"));
    dp_cmd(DP("执勤警车","Vehicle"),actions[car&3][en],PH_DUTY_GARAGE,key,car==DUTY_UNIT_RETURNING);
    dp_cmd(DP("巡逻搭档","Partner"),actions[buddy&3][en],PH_DUTY_PARTNER,key,buddy==DUTY_UNIT_RETURNING);
    dp_cmd(DP("警局领装","Collect equipment"),"",PH_DUTY_EQUIP,key,away || busy);
    dp_cmd(DP("购置装备","Purchase"),price,PH_DUTY_BUY,key,away || busy || !s || v[PH_DUTY_PAY]<s->price);
    if (dp.here.index>=2) dp_help(DP("在警局 30 米内空闲时办理","While free within 30 m of station"));
    dp_station(v,en);
}
