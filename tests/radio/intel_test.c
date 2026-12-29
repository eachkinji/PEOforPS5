#include <assert.h>
#include "radio_intel.h"

static PeoRadioIntel parse(unsigned cue, unsigned role, const char *zh, const char *en, int language) {
    RadioMatch m={.channel=3,.track=42,.cue=cue,.role=role};
    intel_copy(m.zh,sizeof(m.zh),zh);
    intel_copy(m.original,sizeof(m.original),en);
    PeoRadioIntel f;
    peo_radio_intel(&f,&m,language);
    assert(f.role==role && f.track==42 && f.cue==cue);
    return f;
}

static PeoRadioIntel zh(const char *text) { return parse(0,6,text,"",1); }
static PeoRadioIntel en(const char *text) { return parse(0,7,"",text,2); }

/* Short fragments from police cues in G6SB v1.03, identified by zero-based
 * cue number. These test display semantics, not native trigger availability. */
static void recorded_examples(void) {
    assert(parse(65536,6,"已发现嫌犯。","",1).sight==PEO_SEEN);
    assert(parse(66548,6,"追捕单位失去目视。","",1).sight==PEO_LOST);
    assert(parse(96447,6,"我们已失去多名嫌犯的目视。","",1).sight==PEO_LOST);
    assert(parse(1058541,8,"看不见嫌犯","",1).sight==PEO_LOST);
    assert(parse(1132432,7,"没看到嫌犯。","",1).sight==PEO_LOST);
    assert(parse(1137265,7,"我跟丢了！","",1).sight==PEO_LOST);
    assert(parse(1134076,7,"嫌疑人已被控制。","",1).sight==PEO_STOPPED);
    assert(parse(1137000,7,"正在搜索。","",1).sight==PEO_SEARCH);
    assert(parse(1157912,7,"空中单位重新发现目标。","",1).sight==PEO_SEEN);
    assert(!parse(65776,6,"最后看见嫌犯时","",1).sight);
    assert(!parse(85965,6,"最后一次看到嫌犯时","",1).sight);
    assert(!parse(1133902,7,"好像看到嫌犯了！","",1).sight);
    assert(!parse(1144362,7,"发现嫌疑人的空车。","",1).sight);
    PeoRadioIntel f=parse(1107205,8,"已重新看见两名嫌犯。","",1);
    assert(f.suspects==2 && f.sight==PEO_SEEN && !f.gang && !f.support[PEO_AIR]);
    f=parse(552869,6,"已拘捕两名嫌犯。","",1);
    assert(f.suspects==2 && f.sight==PEO_STOPPED);
    f=parse(68586,6,"已拘捕两名目标人员。","",1);
    assert(f.suspects==2 && f.sight==PEO_STOPPED);
    f=parse(83371,6,"正在寻找四名嫌犯","",1);
    assert(f.suspects==4 && f.sight==PEO_SEARCH);
    assert(parse(70550,6,"第三名嫌犯是","",1).suspects==5);
    assert(parse(65726,6,"多名嫌犯","",1).suspects==5);
    assert(parse(98048,6,"有帮派活动。","",1).gang);
    assert(parse(176636,6,"帮派相关活动","",1).gang);
    assert(parse(1132602,7,"嫌犯正徒步逃跑！","",1).on_foot);
    assert(parse(1058530,8,"嫌犯正朝西北步行。","",1).on_foot);
    assert(parse(65560,6,"空中一号正在赶来。","",1).support[PEO_AIR]==PEO_EN_ROUTE);
    assert(parse(65560,6,"空中一号正在返航。","",1).support[PEO_AIR]==PEO_WITHDRAWING);
    assert(!parse(65560,6,"空中支援无法撤离。","",1).support[PEO_AIR]);
    assert(parse(72682,6,"空中二号正赶往","",1).support[PEO_AIR]==PEO_EN_ROUTE);
    assert(parse(66660,6,"已派空中一号前往。","",1).support[PEO_AIR]==PEO_EN_ROUTE);
    assert(parse(65813,6,"战术支援正在赶来。","",1).support[PEO_TACTICAL]==PEO_EN_ROUTE);
    assert(parse(111295,6,"增援正在赶来。","",1).support[PEO_PATROL]==PEO_EN_ROUTE);
    assert(parse(1155820,7,"路障已准备就绪。","",1).support[PEO_BLOCK]==PEO_ARRIVED);
    assert(parse(1156001,7,"路障已设好。","",1).support[PEO_BLOCK]==PEO_ARRIVED);
    assert(parse(425116,6,"正在设置路障。","",1).support[PEO_BLOCK]==PEO_EN_ROUTE);
    assert(parse(67016,6,"设置道路封锁。","",1).support[PEO_BLOCK]==PEO_EN_ROUTE);
    assert(!parse(71598,6,"现在呼叫空中支援。","",1).support[PEO_AIR]);
    assert(!parse(76075,6,"无法提供空中支援。","",1).support[PEO_AIR]);
    assert(!parse(68120,6,"急需特警支援。","",1).support[PEO_TACTICAL]);
    assert(!parse(1157918,7,"这里需要地面支援。","",1).support[PEO_PATROL]);
    assert(!strcmp(parse(73654,6,"戴着一顶棒球帽。","",2).clothing[0],"baseball cap"));
    assert(!strcmp(parse(100318,6,"穿着深色连帽衫。","",1).clothing[1],"深色连帽衫"));
    assert(!strcmp(parse(71182,6,"穿着深红色机车夹克。","",1).clothing[1],"深红色机车夹克"));
    assert(!strcmp(parse(65620,6,"穿着印花的机车夹克。","",1).clothing[1],"印花机车夹克"));
    f=parse(85030,6,"飞行夹克，下穿半身裙。","",1);
    assert(!strcmp(f.clothing[1],"飞行夹克") && !strcmp(f.clothing[2],"半身裙"));
}

static void synthetic_examples(void) {
    assert(zh("一名嫌疑人").suspects==1 && zh("三名嫌犯").suspects==3);
    assert(zh("十一名嫌犯").suspects==5 && !zh("第一名嫌犯").suspects);
    assert(!zh("两名警员追赶嫌犯").suspects && !zh("带帮派标识的衬衫").gang);
    assert(!zh("未看到嫌犯").sight && !zh("看到嫌犯了吗？").sight);
    assert(!zh("警员徒步巡逻").on_foot && !zh("嫌犯经过步行街").on_foot);
    assert(!zh("空中支援已到场？").support[PEO_AIR]);
    assert(!zh("无法恢复目视").sight && !zh("没有两名嫌犯").suspects);
    assert(!zh("战术背心已到场").support[PEO_TACTICAL]);
    assert(zh("派遣所有可用单位").deployment);
    PeoRadioIntel f=en("Capture the escaping escapee. Caption. HATRED.");
    assert(!*f.clothing[0] && !*f.clothing[1] && !*f.clothing[2]);
    f=en("TWO suspects on foot. Gang activity.");
    assert(f.suspects==2 && f.on_foot && f.gang);
    assert(en("Three suspects.").suspects==3 && en("Suspects in sight.").suspects==5);
    assert(!en("Four units. One suspect vehicle.").suspects);
    assert(!en("No suspects in sight.").suspects && !en("No suspects in sight.").sight);
    assert(!en("Officers on foot.").on_foot);
    assert(!en("No gang activity.").gang && !en("Gang jacket.").gang);
    assert(!en("No air support dispatched.").support[PEO_AIR]);
    f=en("Air support en route, roadblock in place. SWAT has arrived.");
    assert(f.support[PEO_AIR]==PEO_EN_ROUTE && f.support[PEO_BLOCK]==PEO_ARRIVED);
    assert(f.support[PEO_TACTICAL]==PEO_ARRIVED && !f.support[PEO_PATROL]);
    f=en("Red baseball cap, blue jacket and black jeans.");
    assert(!strcmp(f.clothing[0],"red baseball cap") && !strcmp(f.clothing[1],"blue jacket"));
    assert(!strcmp(f.clothing[2],"black jeans"));
    assert(!*en("Redacted cap.").color && !strcmp(en("Redacted cap.").clothing[0],"cap"));
}

static void facts_and_filters(void) {
    RadioMatch m={.channel=3,.role=6,.zh="穿蓝色夹克，驾驶红色轿车。",.color="红色",.vehicle="轿车",
                  .code="10-31",.unit="呼号",.location="街角"};
    PeoRadioIntel f;
    peo_radio_intel(&f,&m,1);
    assert(!strcmp(f.clothing[1],"蓝色夹克") && !strcmp(f.color,"红色") && !strcmp(f.vehicle,"轿车"));
    assert(!strcmp(f.unit,m.unit) && !strcmp(f.code,m.code) && !strcmp(f.location,m.location));
    m.vehicle[0]=0;
    strcpy(m.zh,"穿蓝色夹克");
    peo_radio_intel(&f,&m,2);
    assert(!*f.color && !strcmp(f.clothing[1],"blue jacket"));
    strcpy(m.zh,"受害人位于街角");
    peo_radio_intel(&f,&m,1);
    assert(!*f.location);
    strcpy(m.zh,"多名嫌犯，帮派活动");
    PeoRadioIntel empty={0};
    for (unsigned i=0;i<5;++i) {
        RadioMatch q=m;
        if (i==0) q.ambiguous=1;
        if (i==1) q.candidate=1;
        if (i==2) q.channel=2;
        if (i==3) q.role=5;
        if (i==4) q.cue=UINT32_MAX;
        peo_radio_intel(&f,&q,1);
        assert(!memcmp(&empty,&f,sizeof(f)));
    }
}

static void outline_and_contact(void) {
    assert(parse(65539,6,"接到报告，发生了劫车案。","",1).phase==PEO_PHASE_REPORTED);
    assert(zh("再次接到在东凯莉郡发生趁乱抢劫的报告。").phase==PEO_PHASE_REPORTED);
    assert(parse(65885,6,"已确认劫车案嫌犯的身份。附近单位请响应。","",1).phase==PEO_PHASE_RESPONDING);
    assert(zh("接报，有人穿蓝色夹克。").phase==PEO_PHASE_RESPONDING);
    assert(zh("已发现嫌犯。").phase==PEO_PHASE_PURSUIT);
    assert(zh("追捕单位失去目视。").phase==PEO_PHASE_LOST);
    assert(zh("嫌犯仍未找到，各单位在穿城区保持警戒。").phase==PEO_PHASE_HEAT_UNKNOWN);
    assert(zh("身份不明的肇事逃逸案嫌犯仍在逃。").phase==PEO_PHASE_HEAT_UNKNOWN);
    assert(zh("嫌犯身份已确认。各单位保持警戒。").phase==PEO_PHASE_HEAT_KNOWN);
    assert(zh("解除通缉。").phase==PEO_PHASE_INACTIVE);
    assert(!zh("一名嫌犯已被捕。").phase);
    assert(!zh("尚未解除通缉。").phase && !en("No all clear.").phase);
    PeoRadioIntel f=parse(1107205,8,"已重新看见两名嫌犯。","",1);
    assert(f.regained && f.sight==PEO_SEEN && f.phase==PEO_PHASE_PURSUIT);
    f=parse(1133140,7,"好像看到了男性嫌犯。","",1);
    assert(f.suspected && !f.sight && !f.phase && !f.traits);
    assert(en("Possible sighting.").suspected);
    assert(!zh("追捕单位正设法恢复目视。").sight);
    assert(!zh("最后在该区域看见嫌犯。").sight);
    assert(!zh("各单位保持警戒，发现嫌犯了吗？").phase);
    f=parse(65593,6,"闭路电视在餐厅处发现嫌犯，外观描述稍后通报。","",1);
    assert(f.source==PEO_LOC_CCTV && !f.sight && !f.traits);
    assert(!zh("嫌犯疑似篡改了监控录像。").source);
    assert(!zh("监控在罪恶黑墨纹身拍到了多名嫌犯。").traits);
    assert(parse(144630,6,"我们已取得嫌犯车辆的追踪器数据。","",1).source==PEO_LOC_TRACKER);
    assert(zh("已失去被盗车辆的追踪器信号。").source==PEO_LOC_LOST);
    assert(zh("追踪信号已停止更新。").source==PEO_LOC_LOST);
    assert(zh("追踪器信号丢失。").source==PEO_LOC_LOST);
    assert(zh("追踪信号已恢复，等待进一步信息。").source==PEO_LOC_TRACKER);
    assert(zh("已获取车辆追踪器的实时位置数据。").source==PEO_LOC_TRACKER);
    assert(zh("嫌犯车辆装有追踪器，我们正在监控其位置。").source==PEO_LOC_TRACKER);
    assert(!zh("嫌犯车辆装有追踪器。").source);
    assert(!zh("我好像，呃，跟丢了全部嫌犯。").sight);
    assert(zh("我好像，呃，发现嫌犯。").suspected);
    assert(zh("搜查该区域，多名嫌犯可能还在附近。").search==PEO_SEARCH_ORDERED);
    assert(zh("多名嫌犯可能仍在该区域，继续搜索。").search==PEO_SEARCH_ACTIVE);
    f=zh("所有出警单位撤回。");
    assert(f.search==PEO_SEARCH_STANDDOWN && !f.phase);
    assert(zh("撤销刚才的报告。不相符。").search==PEO_SEARCH_STANDDOWN);
    assert(!zh("解除警报，那不是我们要找的嫌犯。").phase);
}

static void descriptions(void) {
    PeoRadioIntel f=parse(65615,6,"第二名嫌犯是白人女性，体型瘦小。","",1);
    assert(f.looks[0].subject==PEO_SUBJECT_B && f.looks[0].known && f.traits);
    assert(!strcmp(f.looks[0].description,"女性 体型瘦小") && !f.identified);
    f=parse(247626,6,"已找到一名男性嫌犯，另一名女性嫌犯仍在逃。","",1);
    assert(f.looks[0].subject==PEO_SUBJECT_A && f.looks[1].subject==PEO_SUBJECT_B);
    assert(!strcmp(f.looks[0].description,"男性") && !strcmp(f.looks[1].description,"女性"));
    assert(f.suspects==5 && f.phase==PEO_PHASE_HEAT_KNOWN);
    f=zh("第一名嫌犯是男性，戴着黑色棒球帽，穿蓝色衬衫。第二名嫌犯是女性，穿红色夹克。");
    assert(f.looks[0].subject==PEO_SUBJECT_A && f.looks[1].subject==PEO_SUBJECT_B);
    assert(!strcmp(f.looks[0].clothing[0],"黑色棒球帽"));
    assert(!strcmp(f.looks[0].clothing[1],"蓝色衬衫"));
    assert(!strcmp(f.looks[1].clothing[1],"红色夹克") && !*f.clothing[1]);
    f=zh("嫌犯A戴黑色帽子和嫌犯B穿红色夹克。");
    assert(!*f.looks[0].clothing[1] && !*f.looks[1].clothing[0]);
    assert(!strcmp(f.looks[0].clothing[0],"黑色帽子") && !strcmp(f.looks[1].clothing[1],"红色夹克"));
    f=en("Jason wears a black cap and Lucia wears a green shirt.");
    assert(f.looks[0].subject==PEO_SUBJECT_JASON && f.looks[1].subject==PEO_SUBJECT_LUCIA);
    assert(!f.identified && !*f.looks[0].name && !*f.clothing[0]);
    assert(!strcmp(f.looks[0].clothing[0],"black cap") && !strcmp(f.looks[1].clothing[1],"green shirt"));
    f=parse(81605,6,"嫌犯身份已确认。杰森·杜瓦，已在案人员。","",1);
    assert(f.identified && f.looks[0].identified && !strcmp(f.looks[0].name,"杰森"));
    f=parse(143011,6,"身份确认，嫌犯是露西娅·卡米诺斯。","",2);
    assert(f.identified && f.looks[0].identified && !strcmp(f.looks[0].name,"Lucia"));
    f=zh("第一名嫌犯穿红色夹克。穿着蓝色衬衫。");
    assert(!strcmp(f.looks[0].clothing[1],"红色夹克") && !strcmp(f.clothing[1],"蓝色衬衫"));
    f=zh("嫌犯外观更新，他们不再戴一顶针织帽。");
    assert(f.looks[0].subject==PEO_SUBJECT_UNKNOWN && f.looks[0].removed==1 && !*f.clothing[0]);
    f=zh("嫌犯A脱下红色夹克。");
    assert(f.looks[0].subject==PEO_SUBJECT_A && f.looks[0].removed==2 && !*f.looks[0].clothing[1]);
    assert(!zh("嫌犯身份尚未确认。").identified && !zh("尚未发现嫌犯。").sight);
    assert(!zh("受害人穿蓝色夹克。").traits && !en("No suspect wearing a hat.").traits);
    assert(zh("多名嫌犯已分头逃跑。").split && !zh("警员分头搜索。").split);
    assert(zh("嫌犯持有武器。").threat==PEO_THREAT_ARMED);
    assert(zh("嫌犯持有武器。最后看见他们携带霰弹枪。").threat==PEO_THREAT_GUN);
    assert(zh("多名嫌犯持有武器，多名涉事者携带刀具。").threat==PEO_THREAT_KNIFE);
    assert(en("Suspect possibly armed.").threat==PEO_THREAT_POSSIBLE);
    assert(zh("嫌犯没有武器。").threat==PEO_THREAT_CLEAR);
    assert(!zh("接报附近有枪声。").threat);
    assert(!zh("该区域可能有枪击案嫌犯。").threat);
    assert(zh("嫌犯持有榴弹发射器。").threat==PEO_THREAT_ARMED);
}

static void unit_plans(void) {
    assert(zh("请求空中支援。").plan[PEO_AIR]==PEO_PLAN_REQUEST);
    assert(zh("急需特警支援。").plan[PEO_TACTICAL]==PEO_PLAN_REQUEST);
    PeoRadioIntel moved=zh("请求空中支援，空中一号正在赶来。");
    assert(!moved.plan[PEO_AIR] && moved.support[PEO_AIR]==PEO_EN_ROUTE);
    assert(zh("立即派遣巡逻车。").plan[PEO_PATROL]==PEO_PLAN_ORDER);
    assert(zh("批准设置路障。").plan[PEO_BLOCK]==PEO_PLAN_APPROVED);
    assert(!zh("批准设置路障。").support[PEO_BLOCK]);
    assert(zh("无法提供空中支援。").plan[PEO_AIR]==PEO_PLAN_UNAVAILABLE);
    assert(zh("空中单位目前正在加油，暂时无法出动。").plan[PEO_AIR]==PEO_PLAN_REFUEL);
    assert(!zh("在加油站附近请求空中支援。").support[PEO_AIR]);
    assert(zh("空中一号申请返航。").plan[PEO_AIR]==PEO_PLAN_RETURN_REQUEST);
    assert(zh("空中二号，立即返航。").plan[PEO_AIR]==PEO_PLAN_RETURN_ORDER);
    assert(zh("空中二号获准返航。").plan[PEO_AIR]==PEO_PLAN_RETURN_APPROVED);
    assert(zh("空中二号，可以脱离追捕。").plan[PEO_AIR]==PEO_PLAN_STANDDOWN_APPROVED);
    assert(!zh("必要时将增派单位。").plan[PEO_PATROL]);
    assert(zh("特警请求撤离。").plan[PEO_TACTICAL]==PEO_PLAN_STANDDOWN_REQUEST);
    assert(zh("特警立即撤离。").plan[PEO_TACTICAL]==PEO_PLAN_STANDDOWN_ORDER);
    assert(zh("特警获准撤离。").plan[PEO_TACTICAL]==PEO_PLAN_STANDDOWN_APPROVED);
    assert(!zh("空中一号获准返航。").support[PEO_AIR]);
    PeoRadioIntel f=zh("空中二号遭到猛烈射击，正在撤回。");
    assert(f.plan[PEO_AIR]==PEO_PLAN_STANDDOWN && f.support[PEO_AIR]==PEO_WITHDRAWING);
    assert(zh("现正向小哈丁岛派出特警支援。").support[PEO_TACTICAL]==PEO_EN_ROUTE);
    assert(!zh("未批准空中支援。").plan[PEO_AIR]);
    assert(!zh("批准空中支援，空中一号已到场了吗？").plan[PEO_AIR]);
}

int main(void) {
    recorded_examples();
    synthetic_examples();
    facts_and_filters();
    outline_and_contact();
    descriptions();
    unit_plans();
    return 0;
}
