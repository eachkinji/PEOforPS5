/* A request or a clearance is not the same event as a unit actually moving.
 * Keep a small slot per type so a roadblock and aircraft can update together. */
#pragma once

static inline unsigned intel_support(PeoRadioIntel *f,const char *text,int en,unsigned previous) {
    int air=SAID("空中支援","air support") || SAID("空中一号","air one") ||
            SAID("空中二号","air two") || SAID("空中单位","air unit") || SAID("直升机","helicopter");
    int tactical=SAID("战术支援","tactical support") || SAID("特警","swat") ||
                 SAID("战术单位","tactical unit") || SAID("战术小队","tactical team");
    int block=SAID("路障","roadblock") || SAID("道路封锁","road block");
    int ground=SAID("地面增援","backup unit") || SAID("地面支援","ground support") ||
               SAID("巡逻车","patrol unit") || SAID("巡逻单位","patrol car") ||
               SAID("增派单位","additional units") || SAID("出警单位","responding units") ||
               (!air && !tactical && SAID("增援","backup"));
    unsigned units=(air<<PEO_AIR)|(tactical<<PEO_TACTICAL)|(ground<<PEO_PATROL)|(block<<PEO_BLOCK);
    int refuel=SAID("正在加油","refueling") || SAID("降落加油","landing to refuel") ||
               SAID("返回加油","returning to refuel") || SAID("返回基地加油","returning for fuel");
    int returning=SAID("返航","return to base") || SAID("返回基地","returning to base");
    int withdraw=SAID("撤离","withdraw") || SAID("撤回","stand down") || SAID("撤退","standdown") ||
                 SAID("脱离追捕","withdrawing") || SAID("停止追捕","leaving the scene");
    int unavailable=SAID("无法提供","unavailable") || SAID("无法出动","not available") ||
                    SAID("无法派遣","unable to dispatch");
    if (!units && (refuel || returning || withdraw || unavailable || SAID("正在赶","we're en route") ||
                   SAID("正在前往","we're responding") || SAID("已到场","we're on scene")))
        units=previous ? previous : f->role==8 ? 1u<<PEO_AIR : 0;
    if (!units || SAID("必要时","if needed") || SAID("视情况","if necessary")) return 0;
    if (!refuel && !unavailable && (SAID("没有","no") || SAID("未","not") || SAID("无法","unable") ||
        SAID("不需要","don't need") || SAID("禁止","do not") || SAID("尚未","hasn't") ||
        SAID("是否","whether") || SAID("可能","possibly") || SAID("似乎","maybe"))) return 0;

    int request=SAID("请求","requesting") || SAID("申请","request") || SAID("需要","need") ||
                SAID("急需","needed") || SAID("呼叫","calling for");
    int approved=SAID("批准","approved") || SAID("获准","cleared") || SAID("准许","authorized") ||
                 SAID("允许","granted") || SAID("可以撤","may withdraw") || SAID("可以返","may return") ||
                 SAID("可以脱离","may stand down") || SAID("可以停止追捕","cleared to disengage");
    int order=SAID("命令","ordered") || SAID("立即","immediately") || SAID("请","please") ||
              SAID("派遣","dispatch") || SAID("派出","send") || SAID("所有出警单位","all responding units");
    int additional=SAID("增派","additional") || SAID("更多增援","more backup");
    unsigned phase=0,plan=0;
    if (refuel) plan=PEO_PLAN_REFUEL;
    else if (unavailable) plan=PEO_PLAN_UNAVAILABLE;
    else if (returning || withdraw) {
        if (approved) plan=returning?PEO_PLAN_RETURN_APPROVED:PEO_PLAN_STANDDOWN_APPROVED;
        else if (request) plan=returning?PEO_PLAN_RETURN_REQUEST:PEO_PLAN_STANDDOWN_REQUEST;
        else if (SAID("已撤离","has withdrawn") || SAID("已撤回","stood down") ||
                 SAID("已返航","returned to base")) plan=PEO_PLAN_WITHDRAWN;
        else if (SAID("正在","withdrawing") || SAID("撤离中","leaving the scene") ||
                 SAID("正返航","returning to base") || SAID("正撤离","standing down")) {
            plan=returning?PEO_PLAN_RETURN:PEO_PLAN_STANDDOWN;
            phase=PEO_WITHDRAWING;
        } else if (order || f->role==6) plan=returning?PEO_PLAN_RETURN_ORDER:PEO_PLAN_STANDDOWN_ORDER;
    } else if (approved) plan=PEO_PLAN_APPROVED;
    else if (request) plan=PEO_PLAN_REQUEST;
    else if (SAID("已到场","on scene") || SAID("已抵达","has arrived") || SAID("已经抵达","have arrived") ||
             SAID("已就位","in position") || SAID("已到达现场","on site")) phase=PEO_ARRIVED;
    else if (SAID("正在派遣","en route") || SAID("正在赶","on the way") ||
             SAID("已派空中","enroute") || SAID("正赶往","on their way") ||
             SAID("已派往","has been sent") || SAID("正在路上","responding to") ||
             SAID("已派出","dispatched") || SAID("正在前往","responding") ||
             SAID("已在路上","on its way") || SAID("正派遣","have been sent") ||
             ((SAID("正向","currently") || SAID("正在","now")) && SAID("派出","sending")))
        phase=PEO_EN_ROUTE;
    else if (additional) plan=PEO_PLAN_ADDITIONAL;
    else if (order) plan=PEO_PLAN_ORDER;
    if (block && !plan) {
        if (SAID("设置完毕","roadblock in place") || SAID("路障已准备就绪","roadblock is in place") ||
            SAID("已设置","roadblock set") || SAID("已设好","roadblock is set") ||
            SAID("已设立","roadblock established") || SAID("已就位","roadblock ready")) phase=PEO_ARRIVED;
        else if (SAID("正在设置","setting up") || SAID("正在部署","setting a roadblock") ||
                 SAID("准备设置","prepare a roadblock") || SAID("设置路障","set up a roadblock") ||
                 SAID("架设路障","set a roadblock") || SAID("设置道路封锁","set up a road block") ||
                 SAID("部署路障","deploy a roadblock")) phase=PEO_EN_ROUTE;
    }
    for (unsigned i=0;i<PEO_UNITS;++i) {
        if (!(units&(1u<<i))) continue;
        if (phase) {
            f->support[i]=(uint8_t)phase;
            f->plan[i]=0; /* Movement supersedes an earlier request in this cue. */
        }
        if (plan && !(plan==PEO_PLAN_UNAVAILABLE && f->plan[i]==PEO_PLAN_REFUEL)) f->plan[i]=(uint8_t)plan;
    }
    return units;
}
