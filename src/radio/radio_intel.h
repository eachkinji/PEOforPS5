/* Optional display facts from accepted G6SB police cues. Never a source of
 * evidence, entity identity, wanted levels, or game dispatch commands. */
#pragma once
#include <string.h>
#include "peo_radio.h"
#include "radio_db.h"

static inline void intel_copy(char *dst, size_t n, const char *src) {
    size_t len=strlen(src);
    if (len>=n) {
        len=n-1;
        while (len && ((unsigned char)src[len]&192)==128) --len;
    }
    memcpy(dst,src,len);
    dst[len]=0;
}

static inline int intel_word_char(char c) {
    return (c>='a' && c<='z') || (c>='0' && c<='9') || c=='_';
}

/* Match English words, including the final word in a phrase. In particular,
 * escape/capture are not hats and dispatched is not a dispatch order. */
static inline const char *intel_find(const char *text, const char *term, int en) {
    if (!en) return strstr(text,term);
    size_t n=strlen(term);
    const char *p=text;
    while ((p=strstr(p,term))) {
        if ((p==text || !intel_word_char(p[-1])) && !intel_word_char(p[n])) return p;
        ++p;
    }
    return NULL;
}

static inline int intel_before(const char *text, const char *p, const char *term, int en) {
    size_t n=strlen(term);
    if ((size_t)(p-text)<n) return 0;
    p-=n;
    return (!en || p==text || !intel_word_char(p[-1])) && !memcmp(p,term,n);
}

static inline unsigned intel_people(const char *text, int en) {
    if (en) {
        if (intel_find(text,"suspect vehicle",1) || intel_find(text,"suspect vehicles",1) ||
            intel_find(text,"suspect car",1)) return 0;
        static const char *const counts[][2]={
            {"one suspect","1 suspect"},{"two suspects","2 suspects"},
            {"three suspects","3 suspects"},{"four suspects","4 suspects"}
        };
        for (unsigned i=0;i<4;++i)
            if (intel_find(text,counts[i][0],1) || intel_find(text,counts[i][1],1)) return i+1;
        if (intel_find(text,"both suspects",1)) return 2;
        return (intel_find(text,"suspects",1) || intel_find(text,"second suspect",1) ||
                intel_find(text,"third suspect",1) || intel_find(text,"fourth suspect",1) ||
                intel_find(text,"suspect has an accomplice",1)) ? 5 : 0;
    }
    const char *p=strstr(text,"嫌犯");
    if (!p) p=strstr(text,"嫌疑人");
    if (!p && strstr(text,"已拘捕")) p=strstr(text,"目标人员");
    if (!p) return 0;
    if (strstr(p,"有同伙") || intel_before(text,p,"一伙",0)) return 5;
    if (!intel_before(text,p,"名",0) && !intel_before(text,p,"个",0)) return 0;
    p-=strlen("名");
    static const char *const counts[]={"一","二","三","四","两","多","数","几","五","六","七","八","九","十"};
    for (unsigned i=0;i<sizeof(counts)/sizeof(*counts);++i) {
        int digit=i<4 && p>text && p[-1]=='1'+(int)i;
        if (!digit && !intel_before(text,p,counts[i],0)) continue;
        const char *start=p-(digit?1:strlen(counts[i]));
        /* "第三名嫌犯" identifies a member, not an exact group size. */
        if (intel_before(text,start,"第",0)) return i==0 ? 0 : 5;
        if (intel_before(text,start,"十",0) || (start>text && intel_word_char(start[-1]))) return 5;
        return i==4 ? 2 : i<4 ? i+1 : 5;
    }
    if (p>text && p[-1]>='5' && p[-1]<='9') return 5;
    return 0;
}

static inline void intel_clothes(char clothes[3][56], const char *text, int en, int out_en) {
    /* Longest styles first. Use just the adjacent modifier in this clause,
     * never the vehicle color metadata or a different article's color. */
    static const struct { unsigned slot; const char *name[2]; } items[]={
        {0,{"棒球帽","baseball cap"}},{0,{"头盔","helmet"}},{0,{"帽子","cap"}},
        {0,{"帽子","hat"}},{0,{"面罩","face mask"}},{0,{"针织帽","beanie"}},
        {0,{"水手帽","sailor hat"}},{0,{"头带","headband"}},{0,{"面具","mask"}},
        {1,{"机车夹克","biker jacket"}},{1,{"飞行夹克","bomber jacket"}},
        {1,{"牛仔夹克","denim jacket"}},{1,{"夹克","jacket"}},
        {1,{"连帽衫","hoodie"}},{1,{"帽衫","hooded sweatshirt"}},
        {1,{"t恤","t-shirt"}},{1,{"衬衫","shirt"}},{1,{"上衣","shirt"}},
        {1,{"卫衣","sweatshirt"}},{1,{"马甲","vest"}},{1,{"外套","coat"}},
        {2,{"牛仔裤","jeans"}},{2,{"短裤","shorts"}},{2,{"卡其裤","khakis"}},
        {2,{"长裤","pants"}},{2,{"半身裙","skirt"}},{2,{"长裤","trousers"}}
    };
    static const char *const colors[][2]={
        {"深灰色","dark gray"},{"深蓝色","dark blue"},{"深红色","dark red"},
        {"浅灰色","light gray"},{"浅蓝色","light blue"},{"深色","dark"},{"浅色","light"},
        {"黑色","black"},{"白色","white"},{"红色","red"},{"蓝色","blue"},
        {"灰色","gray"},{"灰色","grey"},{"绿色","green"},{"黄色","yellow"},
        {"棕色","brown"},{"紫色","purple"},{"粉色","pink"},{"橙色","orange"},
        {"印花","printed"}
    };
    for (unsigned i=0;i<sizeof(items)/sizeof(*items);++i) {
        char *item=clothes[items[i].slot];
        if (*item) continue;
        const char *p=intel_find(text,items[i].name[en],en);
        if (!p) continue;
        if (en && p>text && p[-1]==' ') --p;
        if (!en && intel_before(text,p,"的",0)) p-=strlen("的");
        size_t n=sizeof(clothes[0]);
        for (unsigned j=0;j<sizeof(colors)/sizeof(*colors);++j) {
            if (!intel_before(text,p,colors[j][en],en)) continue;
            intel_copy(item,n,colors[j][out_en]);
            size_t len=strlen(item);
            if (out_en && len+1<n) {
                item[len]=' ';
                item[len+1]=0;
            }
            break;
        }
        size_t used=strlen(item);
        intel_copy(item+used,n-used,items[i].name[out_en]);
    }
}

#define SAID(zh,eng) (intel_find(text,en ? (eng) : (zh),en)!=NULL)
#include "radio_appearance.h"
#include "radio_support.h"

static inline void intel_threat(PeoRadioIntel *f,const char *text,int en,int unsure) {
    int suspect=SAID("嫌犯","suspect") || SAID("嫌疑人","suspects") ||
                SAID("涉事者","offender") || SAID("他们携带","they have");
    if (suspect && (SAID("没有武器","unarmed") || SAID("未携带武器","not armed") ||
                    SAID("手无寸铁","no weapon") || SAID("没有携带武器","without a weapon"))) {
        if (!unsure) f->threat=PEO_THREAT_CLEAR;
        return;
    }
    if (SAID("没有","no") || SAID("未","not") || SAID("并非","isn't") || SAID("缴获","seized")) return;
    int gun=SAID("持枪","has a gun") || SAID("持有枪械","carrying a gun") ||
            SAID("手枪","pistol") || SAID("步枪","rifle") || SAID("冲锋枪","smg") ||
            SAID("霰弹枪","shotgun") || SAID("机枪","machine gun") ||
            (SAID("有枪","armed with a gun") && !SAID("有枪击","shooting reported"));
    int blade=SAID("持刀","has a knife") || SAID("刀具","knife") || SAID("拿着刀","carrying a knife");
    int armed=SAID("持有武器","armed") || SAID("携带武器","has a weapon") || SAID("武装嫌犯","armed suspect") ||
              SAID("有武器","carrying a weapon") || SAID("嫌犯持械","has a weapon") ||
              SAID("持有球棒","armed with a bat") || SAID("火箭筒","rocket launcher") ||
              SAID("榴弹发射器","grenade launcher");
    if ((!gun && !blade && !armed) || SAID("枪声","shots fired") ||
        !(suspect || SAID("持枪","gunman") || SAID("持刀","knifeman") || SAID("看到有武器","possibly armed"))) return;
    if (unsure) {
        if (!f->threat) f->threat=PEO_THREAT_POSSIBLE;
    } else if (gun || blade || (f->threat!=PEO_THREAT_GUN && f->threat!=PEO_THREAT_KNIFE))
        f->threat=gun?PEO_THREAT_GUN:blade?PEO_THREAT_KNIFE:PEO_THREAT_ARMED;
}

typedef struct IntelSentence {
    unsigned subject,units;
    int tentative,tracker;
} IntelSentence;

static inline void intel_clause(PeoRadioIntel *f,char *text,int en,int out_en,IntelSentence *sentence) {
    if (SAID("是否","whether") || SAID("如果","if") || SAID("一旦","once") ||
        SAID("能否","can you") || SAID("请确认","confirm whether")) return;
    int unsure=sentence->tentative || SAID("好像","possibly") || SAID("疑似","possible") || SAID("似乎","maybe") ||
               SAID("可能","might") || SAID("貌似","may") || SAID("大概","i think");
    int negative=SAID("未","not") || SAID("没","no") || SAID("无法","unable") ||
                 SAID("并非","isn't") || SAID("不是","can't") || SAID("不曾","never");
    int future=SAID("准备","prepare") || SAID("尝试","trying") || SAID("设法","attempting") ||
               SAID("等待","awaiting") || SAID("希望","hope") || SAID("以便","to regain");
    int historical=SAID("最后看","last seen") || SAID("最后一次","last sighting") ||
                   SAID("最后目击","last spotted") || SAID("最后发现","last saw") ||
                   SAID("最后在","last located") || SAID("据目击者","witness reports") || SAID("目击者称","witness saw");
    int vehicle=SAID("的车辆","suspect vehicle") || SAID("空车","empty car") ||
                SAID("嫌犯车辆","suspect car") || SAID("的车","suspect's vehicle");
    int camera=SAID("闭路电视","cctv") || SAID("监控","security camera") || SAID("摄像头","surveillance camera");
    int visual=SAID("恢复目视","regained visual") || SAID("发现嫌疑人","suspect in sight") ||
               SAID("目视目标","have a visual") || SAID("看到嫌犯","eyes on the suspect") ||
               SAID("发现嫌犯","suspect spotted") || SAID("重新发现目标","visual confirmed") ||
               SAID("重新看见","suspects in sight") || SAID("看见嫌犯","visual on the suspect") ||
               SAID("看到了嫌犯","i see the suspect") || SAID("重新看到","visual regained") ||
               SAID("再次看到","eyes back on") || SAID("看到了男性嫌犯","possible sighting") ||
               SAID("看到了女性嫌犯","possible visual") || SAID("发现目标","suspect sighting");
    intel_threat(f,text,en,unsure);
    if (unsure) {
        /* "I think, uh, I lost them" remains tentative across the filler. */
        sentence->tentative=!visual && !SAID("嫌犯","suspect") && !SAID("嫌疑人","suspects") &&
                            !SAID("可能","might") && !SAID("疑似","possible");
        if (visual && !negative && !historical && !vehicle && !camera && !future) f->suspected=1;
        return;
    }
    sentence->units=intel_support(f,text,en,sentence->units);
    if (!negative && !future && !historical) {
        if (camera && (SAID("拍到","caught on") || SAID("发现","spotted") || SAID("定位","located")) &&
            !SAID("篡改","tampered")) f->source=PEO_LOC_CCTV;
        int tracker=SAID("追踪器","tracker") || SAID("追踪信号","tracking signal") || SAID("定位器","gps");
        if (tracker && (SAID("丢失","lost") || SAID("失去","offline") || SAID("停止更新","stopped updating")))
            f->source=PEO_LOC_LOST;
        else if ((tracker && (SAID("已取得","tracking") || SAID("正在接收","receiving") ||
                  SAID("重新收到","reacquired") || SAID("恢复","restored") || SAID("已获取","obtained") ||
                  SAID("监控","monitoring") || SAID("定位到","located") || SAID("显示","shows"))) ||
                 (sentence->tracker && SAID("监控其位置","monitoring its position"))) f->source=PEO_LOC_TRACKER;
        sentence->tracker=tracker;
        if (SAID("分头逃","split up") || SAID("分开逃","split off") ||
            SAID("分散逃","fled separately")) f->split=1;
    }
    if (!negative && !future) {
        if (SAID("解除通缉","wanted status cleared") || SAID("通缉已解除","all clear") ||
            SAID("案件已结","case closed") || SAID("解除区域警戒","area alert lifted") ||
            SAID("警戒解除","all units resume patrol")) {
            f->phase=PEO_PHASE_INACTIVE;
            f->search=PEO_SEARCH_STANDDOWN;
            return;
        }
        if (SAID("保持警戒","remain on alert") || SAID("区域警戒","area alert") ||
            SAID("仍在逃","still at large") || SAID("已摆脱眼下的追捕","evaded pursuit"))
            f->phase=PEO_PHASE_HEAT_UNKNOWN;
        else if (!f->phase && (SAID("接到报告","report of") || SAID("接报","reports of") ||
                 SAID("接到报警","received a call") || SAID("报警人称","caller reports") ||
                 SAID("接到报案","crime reported") || SAID("有人报案","we have a report") ||
                 (SAID("接到","received") && (SAID("报告","report") || SAID("报警","call")))))
            f->phase=PEO_PHASE_REPORTED;
        if (SAID("部署警力","deploy units") || SAID("派遣警力","units respond to") ||
            SAID("派遣所有可用","all units respond") || SAID("附近单位请响应","units please respond") ||
            SAID("单位请响应","units respond") || SAID("单位前往","units en route") ||
            SAID("请前往处置","respond to") || SAID("正在出警","units responding")) {
            f->deployment=1;
            if (!f->phase || f->phase==PEO_PHASE_REPORTED) f->phase=PEO_PHASE_RESPONDING;
        }
    }
    unsigned count=negative ? 0 : intel_people(text,en);
    if (count && (!f->suspects || count<5)) f->suspects=(uint8_t)count;
    if ((SAID("帮派活动","gang activity") || SAID("帮派相关活动","gang related activity") ||
         SAID("帮派作案","gang-related activity") ||
         SAID("帮派枪击","gang shooting") || SAID("帮派火并","gang shootout")) &&
        !negative && !SAID("非帮派","not")) f->gang=1;
    if (!historical && !future && !camera) intel_appearance(f,text,en,out_en,&sentence->subject);
    if (future || historical) return;
    if (!negative && (SAID("停止搜索","stop searching") || SAID("停止搜寻","end search") ||
        SAID("撤回搜索","call off the search") || SAID("取消搜索","cancel search") ||
        SAID("所有出警单位撤回","all units stand down") || SAID("撤销报告","disregard the report") ||
        SAID("撤销刚才的报告","false alarm"))) {
        f->search=PEO_SEARCH_STANDDOWN;
        return;
    }
    if (!negative && (SAID("正在搜索","searching the area") || SAID("继续搜索","continue searching") ||
        SAID("继续搜寻","continue the search") || SAID("正在寻找","searching for the suspect") ||
        SAID("正在搜寻","searching for suspects") || SAID("继续按程序","still searching")))
        f->search=PEO_SEARCH_ACTIVE;
    else if (!negative && (SAID("展开搜索","begin search") || SAID("扩大搜索","expand search") ||
             SAID("搜查该区域","search the area") || SAID("搜索该区域","start searching") ||
             SAID("搜索附近","search nearby"))) f->search=PEO_SEARCH_ORDERED;
    else if (!negative && !vehicle && !camera &&
             (SAID("已被捕","in custody") || SAID("嫌犯被捕","under arrest") ||
              SAID("已拘捕","suspect arrested") || SAID("已被控制","suspect detained") ||
              SAID("已逮捕","suspects arrested") || SAID("已被拘捕","has been arrested"))) {
        f->sight=PEO_STOPPED;
        return;
    } else if (!vehicle && !camera &&
              (SAID("失去目视","lost visual") || SAID("丢失目标","lost sight") ||
               SAID("跟丢了","lost them") || SAID("看不到嫌疑人","no visual") ||
               SAID("看不到嫌犯","lost the suspect") || SAID("失去目标","lost contact") ||
               SAID("看不见嫌犯","cannot see the suspect") || SAID("没看到嫌犯","can't see the suspect") ||
               SAID("没有看到嫌犯","no sight of the suspect") ||
               (SAID("失去","lost") && SAID("目视","visual contact"))) &&
               !SAID("没有失去","never lost") && !SAID("未失去","not lost")) {
        f->sight=PEO_LOST;
        f->regained=0;
        f->phase=PEO_PHASE_LOST;
        return;
    } else if (!negative && !camera && !vehicle && visual && !SAID("如发现","when spotted") &&
               !SAID("发现嫌犯请","when you see") && !SAID("请报告","report if")) {
        f->regained=(uint8_t)(SAID("恢复目视","regained") || SAID("重新","again") ||
                              SAID("再次","eyes back on"));
        f->sight=PEO_SEEN;
        f->phase=PEO_PHASE_PURSUIT;
        f->suspected=f->search=0;
    }
    if (f->search==PEO_SEARCH_ACTIVE || f->search==PEO_SEARCH_ORDERED) {
        f->sight=PEO_SEARCH;
        if (f->phase!=PEO_PHASE_HEAT_UNKNOWN) f->phase=PEO_PHASE_LOST;
    }
    if (!negative && !SAID("徒步巡逻","officer on foot") && !SAID("步行街","officers on foot") &&
        !SAID("警员","patrol on foot") && !SAID("警察","we're on foot") &&
        (SAID("徒步逃","on foot") || SAID("弃车逃","bailed out") ||
         SAID("正徒步","fleeing on foot") || SAID("是徒步","fled on foot") ||
         (SAID("嫌犯","suspect") && SAID("步行","walking")))) f->on_foot=1;
}
#undef SAID

static inline void intel_phrases(PeoRadioIntel *f, const char *src, int en, int out_en) {
    /* Ignore the entire question, including its comma-separated lead-in. */
    char buf[sizeof(((RadioMatch *)0)->zh)];
    intel_copy(buf,sizeof(buf),src);
    char *begin=buf;
    for (char *p=buf;;) {
        int end=!*p, question=*p=='?' || !strncmp(p,"？",3);
        int width=(end || strchr(".!?;\r\n",*p)) ? 1 :
            (!strncmp(p,"。",3) || !strncmp(p,"！",3) ||
             !strncmp(p,"？",3) || !strncmp(p,"；",3)) ? 3 : 0;
        if (!width) {
            if (*p>='A' && *p<='Z') *p=(char)(*p+32);
            ++p;
            continue;
        }
        *p=0;
        if (!question && p>begin) {
            IntelSentence sentence={0};
            for (char *q=begin;;++q) {
                int last=!*q;
                if (!last && *q!=',' && strncmp(q,"，",3)) continue;
                int sep=*q==',' ? 1 : 3;
                *q=0;
                if (q>begin) intel_clause(f,begin,en,out_en,&sentence);
                if (last) break;
                begin=q+sep;
                q=begin-1;
            }
        }
        if (end) break;
        p+=width;
        begin=p;
    }
}

static inline void peo_radio_intel(PeoRadioIntel *f, const RadioMatch *m, unsigned language) {
    memset(f,0,sizeof(*f));
    if (m->candidate || m->ambiguous || m->cue==UINT32_MAX || m->channel!=3 || m->role<6 || m->role>8) return;
    f->role=(uint8_t)m->role;
    f->track=m->track;
    f->cue=m->cue;
#define COPY_FACT(field) intel_copy(f->field,sizeof(f->field),m->field)
    COPY_FACT(code);
    COPY_FACT(unit);
    COPY_FACT(vehicle);
    if (*m->vehicle || strstr(m->zh,"驾驶一辆") || strstr(m->zh,"驾驶着一辆"))
        COPY_FACT(color);
    if (*m->zh) intel_phrases(f,m->zh,0,language==2);
    if (*m->original) intel_phrases(f,m->original,1,language==2);
    /* Two spoken descriptions establish plurality, not a total headcount. */
    unsigned a=f->looks[0].subject, b=f->looks[1].subject;
    if (f->suspects<2 && ((a==PEO_SUBJECT_A && b==PEO_SUBJECT_B) ||
        (a==PEO_SUBJECT_B && b==PEO_SUBJECT_A) ||
        (a==PEO_SUBJECT_JASON && b==PEO_SUBJECT_LUCIA) ||
        (a==PEO_SUBJECT_LUCIA && b==PEO_SUBJECT_JASON))) f->suspects=5;
    if (*f->vehicle) f->traits=1;
    if (f->traits && f->phase==PEO_PHASE_HEAT_UNKNOWN) f->phase=PEO_PHASE_HEAT_KNOWN;
    if (f->traits && f->phase==PEO_PHASE_REPORTED) f->phase=PEO_PHASE_RESPONDING;
    char lower[sizeof(m->original)];
    intel_copy(lower,sizeof(lower),m->original);
    for (char *p=lower;*p;++p) if (*p>='A' && *p<='Z') *p=(char)(*p+32);
    if (f->deployment || !(strstr(m->zh,"行驶方向") || intel_find(lower,"heading toward",1) ||
                           strstr(m->zh,"正在前往") || intel_find(lower,"en route to",1) ||
                           strstr(m->zh,"受害人位于") || intel_find(lower,"victim is at",1)))
        COPY_FACT(location);
#undef COPY_FACT
}
