/* Radio and backup pages share the same actions as the in-menu face buttons. */
#pragma once

static void dp_scanner(const int32_t *v, int en) {
    int value = v[PH_SCANNER];
    dp_line(DP("调度电台","Scanner"),value==1 ? DP("开启","On") :
            value==2 ? DP("关闭","Off") : DP("自动","Auto"),DP_CHOOSE,PH_SCANNER,value,0);
}

static void dp_radio_page(const int32_t *v, int en) {
    DutyDisplay *d = &dp.display;
    int busy = v[PH_DUTY_SELECTED] || v[PH_DUTY_EVENT_ACTIVE] || v[PH_DUTY_FIELD] || v[PH_DUTY_OFFER];
    DP_COPY(d->subtitle,duty_radio_line(0,en));
    if (dp.here.page==DP_MESSAGES) {
        DP_COPY(d->title,DP("无线电记录","Transmissions"));
        DP_COPY(d->subtitle,DP("本班次  /  最新在前","Current shift  /  Newest first"));
        for (int i=0;i<duty_radio_count();++i) dp_info(duty_radio_line(i,en),"");
        if (!d->total) dp_info(DP("暂无记录","No traffic"),"");
        return;
    }
    if (dp.here.page==DP_GUIDE) {
        DP_COPY(d->title,DP("警情指南","Callout guide"));
        DP_COPY(d->subtitle,DP("上下选择   /   左右翻页","Up and down to browse / Left and right to page"));
        for (int id=1;id<CO_COUNT;++id) {
            const PeoCalloutDef *c=peo_callouts+id;
            int enabled = v[PH_CALLOUT_MASK] & (1 << c->family);
            if (dp.here.index==id-1) dp_help(duty_scene_hint(id,0,en));
            char code[24];
            DP_FMT(code,"%02d  %s",id,!enabled ? DP("关闭","Off") : c->risk==2 ?
                   DP("紧急","Urgent") : c->risk ? DP("优先","Priority") : DP("常规","Routine"));
            dp_info(c->name[en],code);
        }
        return;
    }
    DP_COPY(d->title,DP("巡逻无线电","Patrol radio"));
    DP_COPY(dp.group,DP("等待应答","INCOMING"));
    dp_incoming(v,en);
    DP_COPY(dp.group,DP("调度指令","DISPATCH"));
    dp_page(DP("快速增援","Quick backup"),DP_BACKUP);
    dp_line(d->busy ? DP("恢复接警","Available") : DP("暂停接警","Busy"),d->busy ? "10-8" : "10-6",
            DP_AIR,d->busy ? DUTY_RADIO_AVAILABLE : DUTY_RADIO_BUSY,0,busy);
    dp_line(DP("请求派单","Request dispatch"),"",DP_AIR,DUTY_RADIO_REQUEST,0,busy);
    dp_page(DP("警情指南","Callout guide"),DP_GUIDE);
    DP_COPY(dp.group,DP("电台通讯","TRAFFIC"));
    dp_line(DP("报告状态","Unit status"),"",DP_AIR,DUTY_RADIO_STATUS,0,0);
    dp_line(DP("收到","Copy"),"10-4",DP_AIR,DUTY_RADIO_COPY,0,0);
    dp_page(DP("无线电记录","Transmissions"),DP_MESSAGES);
    dp_scanner(v,en);
    DP_COPY(dp.group,DP("勤务","DUTY"));
    dp_page(DP("现场处置","Field actions"),DP_FIELD);
    dp_cmd(DP("移交在押人员","Hand over detainee"),"",PH_DUTY_HANDOVER,v[PH_DUTY_SELECTED],
           v[PH_DUTY_FIELD]<DUTY_F_CUFFED || v[PH_DUTY_FIELD]==DUTY_F_TRANSFER);
    dp_page(DP("警车与搭档","Patrol unit"),DP_UNIT);
    dp_page(DP("执勤设置","Settings"),DP_SETTINGS);
    int job=v[PH_DUTY_SELECTED] ? v[PH_DUTY_SELECTED] : v[PH_DUTY_EVENT_ACTIVE];
    dp_cmd(DP("退出当前警情","Leave assignment"),"",PH_DUTY_LEAVE,job,0);
    dp_cmd(DP("结束执勤","End shift"),"",PH_DUTY_SET,v[PH_DUTY_KEY],v[PH_DUTY_FIELD]==DUTY_F_TRANSFER);
}

static void dp_backup_page(const PeoFrameCtx *ctx, const int32_t *v, int en) {
    static const char *const labels[][2] = {
        {"巡警支援","Patrol"},{"特警支援","SWAT"},{"车辆追捕","Pursuit"},
        {"道路封控","Secure lane"},{"救护车","Ambulance"},{"拖车","Tow truck"},{"Code 4  撤回增援","Code 4  Stand down"}
    };
    static const char *const status[][2] = {
        {"不可用","Unavailable"},{"可请求","Ready"},{"出动中","En route"},{"已到场","On scene"},{"冷却中","Cooldown"}
    };
    _Static_assert(DP_N(labels)==DUTY_BACKUP_COUNT,"Every unit needs a menu row");
    DP_COPY(dp.display.title,DP("快速增援","Quick backup"));
    DP_COPY(dp.display.subtitle,v[PH_DUTY_SELECTED] ? dp.display.title_hud : DP("当前位置","Current location"));
    for (int i=0;i<DUTY_BACKUP_COUNT;++i) {
        if (i==DUTY_BACKUP_POLICE) DP_COPY(dp.group,DP("警力","POLICE"));
        if (i==DUTY_BACKUP_EMS) DP_COPY(dp.group,DP("现场服务","SERVICES"));
        if (i==DUTY_BACKUP_CANCEL) DP_COPY(dp.group,DP("结束支援","STAND DOWN"));
        int state=mod_duty_backup_status(ctx,i);
        if ((unsigned)state>=DP_N(status)) state=0;
        dp_line(labels[i][en],status[state][en],DP_AID,i,v[PH_DUTY_SELECTED],state!=DUTY_BACKUP_READY);
    }
    int i=dp.here.index;
    if (i==DUTY_BACKUP_CANCEL) dp_help(DP("召回本班次额外派出的单位","Recall additional units"));
    else if (i==DUTY_BACKUP_EMS || i==DUTY_BACKUP_TOW)
        dp_help(DP("调派车辆到场支援","Dispatch vehicle to the scene"));
    else if (i==DUTY_BACKUP_CHASE)
        dp_help(DP("目标驾车且可见时派两辆追捕车","Two units for a visible driver"));
    else if (i==DUTY_BACKUP_LANE)
        dp_help(DP("本人或主案目标驾驶的车辆需停稳","Stop your car or the subject's car"));
    else dp_help(DP("按当前警情请求支援","Request assistance"));
}

static void dp_settings(const int32_t *v,int en) {
    DutyDisplay *d=&dp.display;
    if (dp.here.page==DP_HELP) {
        DP_COPY(d->title,DP("手柄操作","Controls"));
        DP_COPY(d->subtitle,DP("长按 → 打开，长按 ○ 收起","Hold → open / Hold ○ close"));
        dp_info(DP("选择 / 翻页或调节","Select / Page or adjust"),"↑ ↓  /  ← →");
        dp_info(DP("确认 / 返回","Confirm / Back"),"×  /  ○");
        dp_info(DP("无线电","Radio"),"□");
        dp_info(DP("快速增援","Quick backup"),"△");
        dp_info(DP("派单页接警","Accept on offer page"),"×");
        dp_info(DP("派单页拒绝","Decline on offer page"),"↓  ×");
        dp_info(DP("拦停 / 查证 / 上铐","Stop / Check / Cuff"),DP("现场处置","Field actions"));
        dp_info(DP("领车 / 归还","Collect / Return"),DP("警车与搭档","Unit and equipment"));
        dp_info(DP("车载电脑","Police computer"),DP("驾驶位停稳","Park first"));
        dp_info(DP("切换栏目 / 退出","Tabs / Exit"),"← →  /  L2 R2");
        dp_info(DP("前后测速","Dual radar"),DP("警车驾驶位","Police driver"));
    } else if (dp.here.page==DP_REPORT) {
        static const char *const out[][2]={
            {"处理中","Pending"},{"收押","Booked"},{"移交","Handover"},{"巡逻完成","Patrol"},
            {"警告","Warning"},{"罚单","Ticket"},{"放行","Released"},{"协助","Assisted"},
            {"中断","Interrupted"},{"现场安全","Secured"},{"现场自行结束","Cleared before arrival"}
        };
        static const char *const verdict[][2]={{"待定","Pending"},{"通过","Upheld"},{"部分撤销","Partial"},{"驳回","Rejected"}};
        DP_COPY(d->title,DP("执勤报告","Shift report"));
        DP_FMT(d->subtitle,"R%d   /   %d XP   /   $%d",v[PH_DUTY_RANK],v[PH_DUTY_XP],v[PH_DUTY_PAY]);
        dp_count(DP("声誉","Reputation"),v[PH_DUTY_REP]);
        dp_count(DP("接案","Taken"),v[PH_DUTY_TAKEN]);
        dp_count(DP("收押","Booked"),v[PH_DUTY_BOOKED]);
        dp_count(DP("结案","Resolved"),v[PH_DUTY_RESOLVED]);
        dp_help(DP("下方为最近六条执勤记录","Last six records below"));
        for (int i=0;i<v[PH_DUTY_HISTORY_COUNT] && i<PEO_DUTY_HISTORY_MAX;++i) {
            int result=v[PH_DUTY_LOG(i,DUTY_LOG_OUTCOME)];
            int ver=v[PH_DUTY_LOG(i,DUTY_LOG_VERDICT)];
            if (dp.here.index==d->total) DP_FMT(d->help,"%s   /   %d XP",verdict[ver&3][en],v[PH_DUTY_LOG(i,DUTY_LOG_XP)]);
            dp_info(result==3 ? DP("巡逻任务","Patrol") : peo_duty_crime(v[PH_DUTY_LOG(i,DUTY_LOG_KIND)],en),
                    out[(unsigned)result<DP_N(out) ? result : 0][en]);
        }
    } else if (dp.here.page==DP_TYPES) {
        static const char *const family[][2]={{"车辆","Vehicle"},{"行人","Pedestrian"},{"事故","Collision"},{"交火","Shootout"}};
        int mask=v[PH_CALLOUT_MASK];
        DP_COPY(d->title,DP("随机警情","Callout types"));
        DP_COPY(d->subtitle,DP("选择允许调度的警情类别","Set dispatch categories"));
        for (int i=0;i<4;++i) dp_cmd(family[i][en],mask&(1<<i) ? DP("开启","On") : DP("关闭","Off"),
                                     PH_CALLOUT_MASK,mask^(1<<i),0);
        dp_cmd(mask ? DP("全部关闭","Disable all") : DP("全部开启","Enable all"),"",PH_CALLOUT_MASK,mask ? 0 : 15,0);
    } else {
        DP_COPY(d->title,DP("执勤设置","Settings"));
        DP_COPY(d->subtitle,DP("当前游戏会话","Current session"));
        dp_line(DP("巡逻 HUD","Patrol HUD"),dp.hidden ? DP("精简","Compact") : DP("完整","Full"),DP_HUD,0,0,0);
        dp_scanner(v,en);
        dp_page(DP("随机警情","Callout types"),DP_TYPES);
        dp_station(v,en);
    }
}
