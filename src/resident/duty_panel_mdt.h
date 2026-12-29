/* Driver terminal. The list carries the very same revalidated action tokens
 * as the duty menu. History entries are inert, value-only records per shift. */
#pragma once

static int dp_terminal_car(const PeoFrameCtx *ctx,DpRadarPair *driver) {
    return ctx && ctx->player_valid && ctx->player_ptr && ctx->player_on_duty &&
           !ctx->mission_suspended && radar_player(ctx,driver) && !peo_ped_is_shooting(ctx->player_ref);
}

static int dp_mdt_safe(const PeoFrameCtx *ctx, int opening) {
    DpRadarPair driver;
    if (!dp_terminal_car(ctx,&driver)) return 0;
    float speed=peo_ent_speed(driver.car);
    if (!(speed>=0.f && speed<=(opening ? .5f : 1.5f))) return 0;
    if (opening) {
        dp.terminal_car=driver.car;
        dp.terminal_slot=driver.car_slot;
    }
    return dp.terminal_slot==driver.car_slot && peo_ref_equal(dp.terminal_car,driver.car);
}

static void dp_save_record(const DutyDocumentView *doc) {
    if (!doc->active || !doc->token || !(doc->tests & (DE_ID|DE_LICENSE|DE_PLATE|DE_DRUG|DE_BREATH|DE_SEARCH))) return;
    int n=0;
    while (n<dp.file_count && dp.files[n].token!=doc->token) ++n;
    if (n==dp.file_count && dp.file_count<DP_N(dp.files)) ++dp.file_count;
    if (n==DP_N(dp.files)) --n;
    for (int i=n;i>0;--i) dp.files[i]=dp.files[i-1];
    dp.files[0]=*doc;
}

static const char *dp_plate_status(int checked,int stolen,int expired,int en) {
    if (!checked) return DP("未核实","Not checked");
    if (stolen) return DP("失窃记录","Stolen");
    return expired ? DP("登记过期","Expired") : DP("无异常记录","Clear");
}

static void dp_mdt_records(int en, int plates) {
    DutyDisplay *d=&dp.display;
    DutyMdtView *m=&d->mdt;
    if (plates) {
        for (int i=0;i<2;++i) {
            const DutyRadarTarget *t=i ? &d->radar.rear : &d->radar.front;
            char tag[10], line[48], value[32];
            duty_radar_plate_text(tag,t->plate);
            const char *side=i ? DP("后方","Rear") : DP("前方","Front");
            DP_FMT(line,"%s   %s",side,t->present ? tag : "—");
            if (t->present) DP_FMT(value,"%d m",t->meters);
            else DP_COPY(value,DP("无目标","No target"));
            if (d->total==d->index) {
                DP_COPY(m->title,line);
                DP_COPY(m->detail[0],DP("模拟号牌  /  实时","Simulated plate  /  Live"));
                if (t->present) {
                    DP_FMT(m->detail[1],"%d km/h     %d m",t->kmh,t->meters);
                    DP_COPY(m->detail[2],dp_plate_status(t->checked,t->stolen,t->expired,en));
                    DP_COPY(m->detail[3],DP("只显示已有查牌结论","Prior checks only"));
                }
            }
            dp_info(line,value);
        }
    }
    for (int i=0;i<dp.file_count;++i) {
        const DutyDocumentView *doc=dp.files+i;
        if (plates && !(doc->tests&DE_PLATE)) continue;
        char person[44], plate[10], seq[32];
        if (doc->number && (doc->tests&(DE_ID|DE_LICENSE))) DP_FMT(person,"%s-%u",doc->tests&DE_ID?"LD":"DL",doc->number);
        else DP_COPY(person,DP("身份待核","ID unknown"));
        duty_radar_plate_text(plate,(doc->tests&DE_PLATE) ? doc->plate : 0);
        DP_FMT(seq,"#%d",doc->token);
        if (d->total==d->index) {
            DP_COPY(m->title,plates ? plate : person);
            DP_FMT(m->detail[0],DP("本班次核验  #%d","Shift check  #%d"),doc->token);
            DP_COPY(m->detail[1],plates ? person : plate);
            if (plates) DP_COPY(m->detail[2],dp_plate_status(1,doc->facts&DE_STOLEN,doc->expired,en));
            else if (doc->tests&DE_LICENSE)
                DP_COPY(m->detail[2],doc->facts&DE_NO_LICENSE ? DP("驾驶资格异常","License invalid") : DP("驾照有效","License valid"));
            else DP_COPY(m->detail[2],DP("未查验驾照","License not checked"));
            if (doc->tests&DE_ID)
                DP_COPY(m->detail[3],doc->facts&DE_WARRANT ? DP("有通缉记录","Warrant found") : DP("未查到通缉","No warrant found"));
        }
        dp_info(plates ? plate : person,seq);
    }
    DP_COPY(d->help,DP("模拟编号，历史结果仅供查阅","Simulated numbers / History is read-only"));
}

static void dp_mdt(const PeoFrameCtx *ctx,const int32_t *v,int en) {
    DutyDisplay *d=&dp.display;
    DutyMdtView *m=&d->mdt;
    m->open=1;
    m->tab=dp.tab;
    DP_COPY(d->title,DP("车载电脑","Mobile terminal"));
    DP_COPY(d->help,DP("L2 或 R2 退出车载电脑","L2 or R2 to exit"));
    if (dp.tab==MDT_CASES) {
        dp_cases(v,en);
        if (d->index<(d->offer ? 2 : 0) || d->index>=d->total)
            dp_help(DP("L2 或 R2 退出车载电脑","L2 or R2 to exit"));
        int i=d->index;
        int offer=d->offer && i<2;
        int token=offer ? d->offer : 0;
        if (d->offer) i-=2;
        if ((unsigned)i<PEO_DUTY_MAX && i<v[PH_DUTY_COUNT]) token=v[PH_DUTY_AT(i,DUTY_TOKEN)];
        const int32_t *r=dp_row(v,token);
        if (token) {
            DP_COPY(m->title,dp_kind(v,r,en));
            if (r) {
                int st=r[DUTY_STATE], aid=r[DUTY_SUPPORT];
                DP_FMT(m->detail[0],"#%d   %s",token,duty_state_text[(unsigned)st<5?st:0][en]);
                DP_FMT(m->detail[1],"%s   %d m",duty_bearing_text[r[DUTY_BEARING]&7][en],r[DUTY_METERS]);
                DP_FMT(m->detail[2],DP("%d 星   %s","%d stars   %s"),r[DUTY_STARS],duty_support_text[(unsigned)aid<6?aid:0][en]);
                if (st==DUTY_SEARCH && token==v[PH_DUTY_SELECTED])
                    DP_FMT(m->detail[3],DP("失联  %d 秒","Lost for %d s"),v[PH_DUTY_AGE]);
            } else DP_COPY(m->detail[0],d->range);
            DP_COPY(m->action,offer ? (d->index ? DP("拒绝","Decline") : DP("接警","Respond")) :
                token==v[PH_DUTY_SELECTED] ? DP("查看处置","Field actions") : DP("选择案件","Select case"));
        }
        if (v[PH_DUTY_EVENT_ACTIVE]) {
            if (d->index==d->total) {
                DP_COPY(m->title,dp_kind(v,NULL,en));
                DP_FMT(m->detail[0],"%s  %d m",duty_bearing_text[v[PH_DUTY_EVENT_DIR]&7][en],v[PH_DUTY_EVENT_M]);
            }
            dp_info(dp_kind(v,NULL,en),DP("参与中","Assigned"));
        }
    } else if (dp.tab==MDT_RECORDS || dp.tab==MDT_CARS) dp_mdt_records(en, dp.tab==MDT_CARS);
    else if (dp.tab==MDT_BACKUP) {
        dp_backup_page(ctx,v,en);
        DP_COPY(m->title,v[PH_DUTY_SELECTED]?d->title_hud:DP("当前位置","Current location"));
        DP_COPY(m->detail[0],d->status);
        DP_COPY(m->action,DP("执行指令","Send request"));
        int selected=d->index-d->start;
        if ((unsigned)selected<(unsigned)d->count) {
            DP_COPY(m->detail[1],d->row[selected].name);
            DP_COPY(m->detail[2],d->row[selected].value);
        }
    } else if (dp.tab==MDT_TRAFFIC) {
        for (int i=0;i<duty_radio_count();++i) dp_info(duty_radio_line(i,en),"");
        DP_COPY(m->title,DP("通讯记录","Radio log"));
        DP_COPY(m->detail[0],DP("本班次  /  最新在前","This shift / Latest first"));
    } else {
        DP_COPY(m->title,d->identity);
        DP_COPY(m->detail[0],d->title_hud);
        DP_COPY(m->detail[1],d->status);
        DP_FMT(m->detail[2],"XP   %d",v[PH_DUTY_XP]);
        DP_FMT(m->detail[3],"$ %d",v[PH_DUTY_PAY]);
        dp_count(DP("已接警","Responded"),v[PH_DUTY_TAKEN]);
        dp_count(DP("已处置","Resolved"),v[PH_DUTY_RESOLVED]);
        dp_count(DP("已收押","Booked"),v[PH_DUTY_BOOKED]);
        dp_count(DP("声誉","Reputation"),v[PH_DUTY_REP]);
        dp_page(DP("查看执勤报告","Review shift"),DP_REPORT);
    }
    if (!d->total) dp_info(DP("暂无记录","No entries"),"");
    if (!m->title[0]) DP_COPY(m->title,DP("等待更新","Awaiting data"));
}

static void dp_instruments(const PeoFrameCtx *ctx,int en) {
    DutyDisplay *d=&dp.display;
    DpRadarPair driver;
    int seat=dp_terminal_car(ctx,&driver);
    DP_COPY(d->title,DP("车载仪器","Instruments"));
    DP_COPY(d->subtitle,seat ? DP("前后双向测速","Dual antenna") : DP("请坐进警车驾驶位","Police driver seat required"));
    dp_line(DP("测速与读牌","Radar and plates"),dp.radar_on ? DP("开启","On") : DP("关闭","Off"),DP_RADAR,0,0,!seat && !dp.radar_on);
    dp_line(DP("目标锁定","Lock target"),!dp.radar_lock ? DP("关闭","Off") :
        d->radar.lost ? DP("已失联","Lost") : DP("开启","On"),DP_LOCK,0,0,!dp.radar_lock &&
        (!seat || !dp.radar_on || (!d->radar.front.present && !d->radar.rear.present)));
    dp_page(DP("车载电脑","Police computer"),DP_MDT);
    dp_help(dp.here.index==1 ? DP("优先锁定前车，失联后请解锁","Front first / Unlock after loss") :
        DP("模拟号牌，测速仅供参考","Simulated plates / Speed advisory"));
}
