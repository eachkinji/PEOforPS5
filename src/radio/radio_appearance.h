/* Included by radio_intel.h. Identifiers are spoken labels, never guesses
 * from sex, clothing, role or the order of separate transmissions. */
#pragma once

static inline unsigned intel_subject(const char *text,int en,const char **start) {
    static const struct { unsigned id; const char *term[2]; } terms[]={
        {PEO_SUBJECT_A,{"第一名嫌犯","first suspect"}},{PEO_SUBJECT_B,{"第二名嫌犯","second suspect"}},
        {PEO_SUBJECT_A,{"第一名嫌疑人","suspect one"}},{PEO_SUBJECT_B,{"第二名嫌疑人","suspect two"}},
        {PEO_SUBJECT_A,{"一号嫌犯","suspect #1"}},{PEO_SUBJECT_B,{"二号嫌犯","suspect #2"}},
        {PEO_SUBJECT_A,{"嫌犯a","suspect a"}},{PEO_SUBJECT_B,{"嫌犯b","suspect b"}},
        {PEO_SUBJECT_A,{"嫌犯 a","suspect 1"}},{PEO_SUBJECT_B,{"嫌犯 b","suspect 2"}},
        {PEO_SUBJECT_A,{"嫌疑人a","suspect number one"}},{PEO_SUBJECT_B,{"嫌疑人b","suspect number two"}},
        {PEO_SUBJECT_JASON,{"杰森","jason"}},{PEO_SUBJECT_LUCIA,{"露西娅","lucia"}},
        {PEO_SUBJECT_LUCIA,{"露西亚","lucia"}}
    };
    unsigned id=0;
    *start=NULL;
    for (unsigned i=0;i<sizeof(terms)/sizeof(*terms);++i) {
        const char *p=intel_find(text,terms[i].term[en],en);
        if (p && (!*start || p<*start)) { *start=p; id=terms[i].id; }
    }
    return id;
}

static inline PeoRadioLook *intel_look(PeoRadioIntel *f,unsigned id) {
    for (unsigned i=0;i<2;++i) {
        PeoRadioLook *look=&f->looks[i];
        if (!look->subject) look->subject=(uint8_t)id;
        if (look->subject==id) return look;
    }
    return NULL;
}

/* Only keep an explicit identifier across comma-separated continuations of
 * this sentence. A new anonymous suspect, witness or victim ends the scope. */
static inline void intel_describe(PeoRadioIntel *f,const char *text,int en,int out_en,unsigned *subject,unsigned id) {
    static const char *const features[][2]={
        {"男性","male"},{"女性","female"},{"男子","man"},{"女子","woman"},
        {"20多岁","in their twenties"},{"30多岁","in their thirties"},{"40多岁","in their forties"},
        {"50多岁","in their fifties"},{"年轻","young"},{"中年","middle aged"},
        {"体型瘦小","slim"},{"体型健壮","athletic"},{"体型魁梧","heavy build"},
        {"体型肌肉型","muscular"},{"体型肥胖","heavyset"},
        {"体型中等","medium build"},{"身材高大","tall"},{"身材矮小","short stature"},
        {"黑发","black hair"},{"棕发","brown hair"},{"金发","blond hair"},
        {"红发","red hair"},{"光头","bald"},{"有纹身","tattoo"}
    };
    /* "One suspect ..., another suspect ..." distinguishes two people in
     * this sentence. Do not infer two people from gender or two adjectives. */
    if (!id && *subject==PEO_SUBJECT_UNKNOWN && SAID("另一名","another suspect") &&
        f->looks[0].subject==PEO_SUBJECT_UNKNOWN && *f->looks[0].description && !f->looks[1].subject) {
        f->looks[0].subject=PEO_SUBJECT_A;
        id=PEO_SUBJECT_B;
    }
    if (id) *subject=id;
    else if (SAID("嫌犯","suspect") || SAID("嫌疑人","suspects") || SAID("另一名","another"))
        *subject=PEO_SUBJECT_UNKNOWN;
    if (SAID("受害","victim") || SAID("目击者","witness") || SAID("报案人","caller")) {
        *subject=0;
        return;
    }
    int removed=SAID("不再戴","no longer wearing") || SAID("不再穿","took off") ||
                SAID("摘下","removed") || SAID("脱下","has taken off") || SAID("摘掉","discarded");
    if (!removed && (SAID("未","not") || SAID("没有","no") || SAID("无法","without") ||
                     SAID("不是","is not") || SAID("并非","isn't") || SAID("不明","unidentified") ||
                     SAID("尚待","pending") || SAID("待确认","unconfirmed"))) return;
    int named=id==PEO_SUBJECT_JASON || id==PEO_SUBJECT_LUCIA;
    int identified=SAID("身份已确认","identity confirmed") || SAID("身份确认","identity is confirmed") ||
                   SAID("已确认嫌犯身份","suspect identified") || SAID("已查明身份","identified as") ||
                   (SAID("已确认","confirmed") && SAID("的身份","identity")) ||
                   (named && (f->identified || SAID("嫌犯是","suspect is") ||
                              SAID("杰森·杜瓦","jason duval") || SAID("露西娅·卡米诺斯","lucia caminos")));
    if (identified) f->identified=f->traits=1;
    if (SAID("特征已知","description confirmed") || SAID("已掌握外貌","known description"))
        f->traits=1;
    int assigned=*subject && *subject!=PEO_SUBJECT_UNKNOWN;
    PeoRadioLook *look=identified && assigned ? intel_look(f,*subject) : NULL;
    if (look) {
        look->identified=look->known=1;
        if (named) {
            const char *name=id==PEO_SUBJECT_JASON ? (out_en?"Jason":"杰森") : (out_en?"Lucia":"露西娅");
            intel_copy(look->name,sizeof(look->name),name);
        }
    }
    unsigned key=*subject ? *subject : PEO_SUBJECT_UNKNOWN;
    if (*subject || SAID("体型","build")) {
        for (unsigned i=0;i<sizeof(features)/sizeof(*features);++i) {
            if (!intel_find(text,features[i][en],en)) continue;
            look=intel_look(f,key);
            if (!look) break;
            look->known=f->traits=1;
            char *s=look->description;
            const char *word=features[i][out_en];
            size_t used=strlen(s);
            if (intel_find(s,word,out_en) || used+strlen(word)+2>sizeof(look->description)) continue;
            if (used) s[used++]=' ';
            intel_copy(s+used,sizeof(look->description)-used,word);
        }
    }
    char clothes[3][56]={{0}};
    intel_clothes(clothes,text,en,out_en);
    int headwear=SAID("不再戴","removed his hat") || SAID("摘掉","removed her hat");
    for (unsigned i=0;i<3;++i) {
        if (!*clothes[i] && !(i==0 && removed && headwear)) continue;
        if (removed) {
            look=intel_look(f,key);
            if (look) {
                look->removed|=(uint8_t)(1u<<i);
                *look->clothing[i]=0;
            }
            if (!assigned) *f->clothing[i]=0;
        } else if (assigned) {
            look=intel_look(f,*subject);
            if (look) {
                look->removed&=(uint8_t)~(1u<<i);
                look->known=f->traits=1;
                intel_copy(look->clothing[i],sizeof(look->clothing[i]),clothes[i]);
            }
        } else if (!*f->clothing[i]) {
            f->traits=1;
            intel_copy(f->clothing[i],sizeof(f->clothing[i]),clothes[i]);
        }
    }
}

/* Two descriptions can be joined with "and" instead of punctuation. Split
 * before the next spoken label, so its jacket never fills the first slot. */
static inline void intel_appearance(PeoRadioIntel *f,char *text,int en,int out_en,unsigned *subject) {
    const char *label=NULL;
    unsigned id=intel_subject(text,en,&label);
    while (label) {
        const char *next=NULL;
        unsigned next_id=intel_subject(label+1,en,&next);
        if (!next) break;
        char *boundary=text+(next-text);
        char saved=*boundary;
        *boundary=0;
        intel_describe(f,text,en,out_en,subject,id);
        *boundary=saved;
        text=boundary;
        label=next;
        id=next_id;
    }
    intel_describe(f,text,en,out_en,subject,id);
}
