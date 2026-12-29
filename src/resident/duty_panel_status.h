/* Map the dispatcher's published state to a patrol HUD. No entity scans or tasks here. */
#pragma once
#include "duty_crime.h"
#include "duty_panel_hints.h"
#include "peo_evidence.h"
#include "duty_display.h"
#include "bodycam_badges.h"

#define DP(zh,latin) (en ? (latin) : (zh))
#define DP_FMT(dst,...) peo_snprintf((dst), sizeof(dst), __VA_ARGS__)
#define DP_COPY(dst,src) DP_FMT(dst,"%s",(src))
#define DP_N(a) ((int)(sizeof(a)/sizeof((a)[0])))

static const int32_t *dp_row(const int32_t *v, int token) {
    if (token) for (int i = 0; i < v[PH_DUTY_COUNT] && i < PEO_DUTY_MAX; ++i)
        if (v[PH_DUTY_AT(i,DUTY_TOKEN)] == token) return v + PH_DUTY_AT(i,0);
    return NULL;
}

static const char *dp_stage(int s, int en) {
    static const char *const text[][2] = {
        {"待命","Available"}, {"正在拦停","Stopping"}, {"已拦停","Stopped"},
        {"反抗中","Resisting"}, {"已投降","Surrendered"}, {"已上铐","Cuffed"},
        {"押送中","Escorting"}, {"已上车","In custody"}, {"正在移交","Transferring"}
    };
    return text[(unsigned)s < DP_N(text) ? s : 0][en];
}

static const char *dp_kind(const int32_t *v, const int32_t *row, int en) {
    if (row) return peo_duty_crime(row[DUTY_KIND], en);
    switch (v[PH_DUTY_EVENT]) {
        case 1: return DP("巡逻到场","Area patrol");
        case 2: return DP("下车步巡 8 秒","Foot patrol / 8 s");
        case 3: return DP("停车观察 15 秒","Observe / 15 s");
        case 4: return peo_duty_crime(DUTY_CALLOUT_BASE + v[PH_CALLOUT_ID], en);
    }
    return DP("辖区巡逻","On patrol");
}

static int dp_rank_progress(int xp) {
    static const int level[] = {0,250,500,750,1250,2500,3750,5000,8000};
    int i = peo_duty_rank(xp) - 1;
    if (i >= DP_N(level)-1) return 100;
    return xp > 0 ? 100*(xp-level[i])/(level[i+1]-level[i]) : 0;
}

static void dp_patrol(DutyDisplay *d, const int32_t *v, int en) {
    d->active = v[PH_DUTY_ACTIVE];
    if (!d->active) return;
    d->busy = duty_board_held();
    d->offer = v[PH_DUTY_OFFER];
    const int32_t *r = dp_row(v, d->offer ? d->offer : v[PH_DUTY_SELECTED]);
    int step = v[PH_DUTY_FIELD], site = v[PH_DUTY_EVENT_ACTIVE] || d->offer;
    int id = v[PH_CALLOUT_ID], stars = r ? r[DUTY_STARS] : 0;
    d->danger = r ? duty_response_tier(r[DUTY_KIND],stars) :
        site && v[PH_DUTY_EVENT] == 4 ? duty_response_tier(DUTY_CALLOUT_BASE+id,0) : 0;
    d->progress = d->offer ? v[PH_DUTY_SECONDS] * 5 : dp_rank_progress(v[PH_DUTY_XP]);
    PeoWorldClock now;
    if (peo_world_clock(&now)) DP_FMT(d->clock,"%02u:%02u",now.hour,now.minute);
    else DP_COPY(d->clock,"--:--");
    const char *agency=v[PH_DUTY_IDENTITY]>=2 && (unsigned)v[PH_DUTY_BADGE]<15 ?
                       bodycam_agencies[v[PH_DUTY_BADGE]] : peo_duty_agency_code(v[PH_DUTY_AGENCY]);
    DP_COPY(d->agency,agency);
    int kind=r ? r[DUTY_KIND]-DUTY_CALLOUT_BASE : -1;
    int chasing=step==DUTY_F_RESIST || kind==CO_PURSUIT || kind==CO_PURSUIT_JOIN;
    int distance=r ? r[DUTY_METERS] : v[PH_DUTY_EVENT_M];
    d->mode=d->offer ? DM_OFFER :
        (step>=DUTY_F_CUFFED || (r && r[DUTY_STATE]==DUTY_CUSTODY)) ? DM_CUSTODY :
        step && step!=DUTY_F_RESIST ? DM_STOP :
        r && r[DUTY_STATE]==DUTY_SEARCH ? DM_SEARCH : chasing ? DM_CHASE :
        r || site ? (distance<=22 ? DM_SCENE : DM_ROUTE) : d->busy ? DM_BUSY : DM_PATROL;
    static const char *const phase_name[][2]={
        {"巡逻","PATROL"},{"来警","DISPATCH"},{"赶往现场","EN ROUTE"},{"已到场","ON SCENE"},
        {"追捕","PURSUIT"},{"盘查","STOP"},{"在押","CUSTODY"},{"搜索","SEARCH"},{"暂停","BUSY"}
    };
    DP_COPY(d->phase,phase_name[d->mode][en]);
    DP_FMT(d->identity,"%s   %s   R%d",agency,
           v[PH_DUTY_ROLE] == DUTY_ROLE_SWAT ? "SWAT" : DP("巡警","PATROL"), v[PH_DUTY_RANK]);
    if (d->offer) DP_FMT(d->code,"%02d s",v[PH_DUTY_SECONDS]);
    else DP_COPY(d->code,step >= DUTY_F_CUFFED || (r && r[DUTY_STATE]==DUTY_CUSTODY) ? "10-15" :
              step == DUTY_F_STOPPED || step == DUTY_F_STOPPING ? "10-50" :
              r && r[DUTY_STATE] == DUTY_SEARCH ? "10-29" :
              r && (r[DUTY_KIND]==2 || r[DUTY_KIND]==3) ? "10-32" :
              r && (r[DUTY_KIND]==DUTY_CALLOUT_BASE+CO_PURSUIT ||
                    r[DUTY_KIND]==DUTY_CALLOUT_BASE+CO_PURSUIT_JOIN) ? "10-80" :
              r || site ? ((r ? r[DUTY_METERS] : v[PH_DUTY_EVENT_M])<=22 ? "10-97" : "10-51") :
              d->busy ? "10-6" : "10-8");
    DP_COPY(d->title_hud, dp_kind(v,r,en));
    if (r || site) {
        int dir = r ? r[DUTY_BEARING] : v[PH_DUTY_EVENT_DIR];
        int meters = r ? r[DUTY_METERS] : v[PH_DUTY_EVENT_M];
        static const char *const arrows[]={"↑","↗","→","↘","↓","↙","←","↖"};
        DP_FMT(d->range,"%s %s %d m",arrows[dir&7],duty_bearing_text[dir & 7][en],meters);
    }
    if (r) {
        int phase = r[DUTY_STATE], aid = r[DUTY_SUPPORT];
        const char *label = step ? dp_stage(step,en) : duty_state_text[(unsigned)phase<5 ? phase : 0][en];
        if (!d->offer && phase == DUTY_SEARCH)
            DP_FMT(d->task,"%s  %d s",label,v[PH_DUTY_AGE]);
        else if (stars) DP_FMT(d->task,DP("%s  /  %d 星","%s  /  %d stars"),label,stars);
        else DP_COPY(d->task,label);
        int kind = r[DUTY_KIND] - DUTY_CALLOUT_BASE;
        if (!step && phase==DUTY_SEARCH)
            DP_COPY(d->status,DP("前往最后目击位置搜索","Search the last known location"));
        else if (!step && kind>0 && kind<CO_COUNT)
            DP_COPY(d->status,duty_subject_hint(kind,r[DUTY_TOKEN]==v[PH_DUTY_SELECTED] ? v[PH_DUTY_FACTS] : 0,en));
        else DP_COPY(d->status,duty_support_text[(unsigned)aid<6 ? aid : 0][en]);
    } else if (site) {
        DP_COPY(d->task,duty_scene_hint(v[PH_DUTY_EVENT]==4 ? id : 0,v[PH_CALLOUT_STAGE],en));
        DP_COPY(d->status,DP("调度中心","DISPATCH"));
    } else if (step) {
        DP_COPY(d->title_hud,dp_stage(step,en));
        DP_COPY(d->task,DP("等待移交回执","Awaiting receipt"));
    } else {
        DP_COPY(d->title_hud,d->busy ? DP("暂停接警","Out of service") : DP("巡逻待命","Available"));
        DP_FMT(d->range,"%d XP",v[PH_DUTY_XP]);
        DP_FMT(d->task,DP("%s  /  辖区案件 %d","%s  /  Cases %d"),peo_duty_station_name(v[PH_DUTY_POST],en),v[PH_DUTY_COUNT]);
        DP_FMT(d->status,DP("警车 %s  /  搭档 %s","Car %s  /  Partner %s"),
               v[PH_DUTY_CAR]==DUTY_UNIT_READY ? DP("就绪","ready") : "-",
               v[PH_DUTY_BUDDY]==DUTY_UNIT_READY ? DP("在队","ready") : "-");
    }
    const char *hint = d->open ? DP("□ 无线电   △ 增援   长按 ○ 收起","□ Radio   △ Backup   Hold ○ Close") :
                                 DP("长按 → 打开执勤菜单","Hold → for duty menu");
    if (d->offer && !d->open)
        hint = DP("长按 → 后 × 接警   ↓ × 拒绝","Hold → then × Accept   ↓ × Decline");
    else if (!d->open && step == DUTY_F_HANDS_UP)
        hint = r && r[DUTY_STATE]==DUTY_INQUIRY ?
               DP("现场处置 / 先核查身份与证据","Field actions / Check ID first") :
               DP("长按 → 现场处置 / 上铐","Hold → Field actions / Cuff");
    else if (!d->open && step >= DUTY_F_CUFFED && step < DUTY_F_TRANSFER)
        hint = DP("长按 → 现场处置 / 押送或移交","Hold → Field / Escort or handover");
    else if (!d->open && r && r[DUTY_STATE]!=DUTY_SEARCH && !step)
        hint = DP("长按 → 现场处置 / 拦停","Hold → Field actions / Stop");
    DP_COPY(d->hint,hint);
}
