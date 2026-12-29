/* Layout regression at 1920 × 1080. Optionally emit the real display lists
 * for host-side inspection without a game process or a console. */
#pragma once
#include <stdlib.h>

static void layout_check(const char *name, const DutyDisplay *d, FILE *trace) {
    mod_hud_gfx_panel(d);
    DispatchLayer *layers[]={&dispatch_draw.menu,&dispatch_draw.notice,&dispatch_draw.detail,
                             &dispatch_draw.patrol,&dispatch_draw.traffic};
    unsigned cost=0;
    if (trace) fprintf(trace,"[%s]\n",name);
    for (unsigned j=0;j<5;++j) {
        DispatchLayer *l=layers[j];
        assert(l->count<=400);
        cost+=l->count;
        for (unsigned k=0;k<l->count;++k) {
            const DispatchQuad *q=l->quads+k;
            assert(!q->glyph || duty_codes[q->glyph-1]!='?');
            assert(q->x-q->w*.5f>=0 && q->x+q->w*.5f<=1920);
            assert(q->y-q->h*.5f>=0 && q->y+q->h*.5f<=1080);
            if (trace) fprintf(trace,"%.1f %.1f %.1f %.1f %06x %d %d %u\n",
                q->x,q->y,q->w,q->h,q->color,q->alpha,q->glyph,q->glyph ? duty_codes[q->glyph-1] : 0);
        }
    }
    if (trace) fflush(trace);
    assert(cost<400);
    assert(!d->open || dispatch_draw.menu.count);
    assert(!d->mdt.open || cost==dispatch_draw.menu.count);
    assert(!(d->document_open || d->shift.active || (d->radar.active && !d->mdt.open)) || dispatch_draw.detail.count);
}

static void test_duty_layout(void) {
    const char *path=getenv("PEO_CAPTURE_DISPATCH");
    FILE *trace=path && *path ? fopen(path,"w") : NULL;
    DutyDisplay start={.open=1,.title="警员执勤",.index=4,.count=7,.total=10,
        .subtitle="在警局签到上岗",.help="左右切换，配车在上岗后领取",
        .row={{"罪城警局","北  28 m",0,"签到信息"},{"执法单位","VCPD",0,"人员与配车"},
              {"制服","巡逻制服",0,"人员与配车"},{"警种","巡警",0,"人员与配车"},
              {"配车","Stanier G2",0,"人员与配车"},{"签到上岗","",0,"人员与配车"},
              {"执勤报告","›",0,"班次管理"}},
        .shift={.active=1}};
    layout_check("shift",&start,trace);
    DutyDisplay d={.active=1,.agency="VCPD",.identity="VCPD   巡警   R3",.clock="20:38",
        .mode=DM_OFFER,.offer=62,.progress=65,.phase="来警",.code="13 s",.title_hud="肇事逃逸",
        .range="↗ 东北 246 m",.task="目击中  /  2 星",.status="支援警力正在接近",
        .hint="长按 → 后 × 接警   ↓ × 拒绝",.radio_count=2,.radio_life=68,
        .radio={"派单 肇事逃逸","10-8 上岗"},
        .radar={.active=1,.locked=1,.own_kmh=65,.front={1,103,28,245983,1,1,0},.rear={1,56,38,347629,0,0,0}}};
    layout_check("patrol",&d,trace);
    d.open=2;
    d.count=7;
    d.total=12;
    d.index=2;
    d.mdt=(DutyMdtView){.open=1,.tab=MDT_CASES,.title="肇事逃逸",
        .detail={"#62    目击中","东北    246 m","2 星    支援警力正在接近"},.action="选择案件"};
    strcpy(d.help,"目击中  /  2 星  /  切换主案");
    const char *items[]={"接受派单","拒绝派单","肇事逃逸","武装抢劫","危险驾驶","帮派交火","车辆失窃"};
    const char *range[]={"13 s","","东北  246 m","东  520 m","南  198 m","西北  676 m","北  420 m"};
    for (int i=0;i<7;++i) {
        strcpy(d.row[i].name,items[i]);
        strcpy(d.row[i].value,range[i]);
    }
    layout_check("mdt",&d,trace);
    dispatch_draw.visible=1;
    d.mdt.tab=MDT_TRAFFIC;
    mod_hud_gfx_panel(&d);
    assert(!dispatch_draw.visible);
    d.english=1;
    strcpy(d.phase,"PATROL");
    for (int i=0;i<7;++i) {
        strcpy(d.row[i].name,"Air unit requested / waiting for confirmation");
        d.row[i].value[0]=0;
    }
    strcpy(d.mdt.title,"Radio log");
    strcpy(d.mdt.detail[0],"This shift / Latest first");
    strcpy(d.help,"L2 or R2 to exit");
    d.mdt.action[0]=0;
    layout_check("radio",&d,NULL);
    assert(dispatch_draw.menu.count<322);
    const char *messages[]={"已请求巡警支援","已请求道路警戒","接案 肇事逃逸","派单 肇事逃逸",
                            "调度电台开启","10-8 上岗",""};
    for (int i=0;i<6;++i) strcpy(d.row[i].name,messages[i]);
    d.english=0; d.count=d.total=6;
    strcpy(d.phase,"赶往现场");
    strcpy(d.mdt.title,"通讯记录");
    strcpy(d.mdt.detail[0],"本班次  /  最新在前");
    strcpy(d.help,"L2 或 R2 退出车载电脑");
    layout_check("radio",&d,trace);
    DutyDisplay checks={.active=1,.open=5,.title="盘查与处罚",.index=3,.count=7,.total=11,
        .subtitle="危险驾驶  /  已拦停",.help="先核查身份与证据",
        .row={{"证据与指控","›",0,""},{"查验身份","已核查",0,""},{"查验驾照","已核查",0,""},{"核查车牌","已核查",0,""},
              {"酒精检测","",0,""},{"毒品检测","",0,""},{"搜查","",0,""}},
        .agency="VCPD",.identity="VCPD   巡警   R3",.clock="20:41",.phase="盘查",.mode=DM_STOP,
        .code="10-50",.title_hud="危险驾驶",.range="↑ 北 3 m",.task="已拦停",
        .status="先核查身份与证据",.hint="□ 无线电   △ 增援   长按 ○ 收起",.progress=45,
        .document_open=1,.document={.active=1,.token=71,.tests=DE_ID|DE_LICENSE|DE_PLATE,
            .number=739261,.plate=245983,.facts=DE_STOLEN}};
    layout_check("document",&checks,trace);
    if (trace) fclose(trace);
    mod_hud_gfx_panel(NULL);
    puts("PASS shift, terminal, long radio log, document and radar layout bounds and budgets");
}
