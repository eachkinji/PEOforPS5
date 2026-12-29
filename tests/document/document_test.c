/* Real evidence and card code, simulated dispatcher and sprite sink. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include "duty_evidence.c"
#include "duty_display.h"
#include "duty_panel_document.h"

static int selected, swapped;
static PeoFrameCtx frame;
static int32_t v[PH_COUNT];
int mod_duty_document(const PeoFrameCtx *ctx, int token, DutyDocumentView *out) {
    if (token!=selected || !duty_evidence_document(&ctx->peds[0],out)) return 0;
    out->token=token+swapped;
    out->active=1;
    return 1;
}
int peo_snprintf(char *buf, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap,fmt);
    int n=vsnprintf(buf,cap,fmt,ap);
    va_end(ap);
    return n;
}
typedef struct { unsigned sprites; char text[1024]; } DispatchLayer;
enum { DP_DARK,DP_GOLD,DP_SNOW,DP_NAVY,DP_MIST,DP_RED,DP_MINT,DP_MUTED };
static void dispatch_quad(DispatchLayer *l,float x,float y,float w,float h,unsigned glyph,unsigned ink,int alpha) {
    assert(x>=838.f && y>=210.f && x+w<=1740.f && y+h<=870.f);
    ++l->sprites;
}
static float dispatch_text(DispatchLayer *l,const char *s,float x,float cy,float size,
                           float w,int right,unsigned ink) {
    assert(x-(right ? w : 0)>=838.f && x+(right ? 0 : w)<=1740.f && cy>=210.f && cy<=870.f);
    assert(strlen(l->text)+strlen(s)+1 < sizeof(l->text));
    strcat(l->text,s);
    while (*s) {
        if ((*s & 0xc0)!=0x80 && *s!=' ') ++l->sprites;
        ++s;
    }
    return 0;
}
#include "hud_dispatch_document.h"

static void checked_only(void) {
    DutyDocumentView doc;
    DutyFinding f;
    PeoPedSnap *p=&frame.peds[0];
    frame.player_valid=frame.player_on_duty=frame.ped_count=1;
    *p=(PeoPedSnap){.ptr=p,.ref={15,2},.slot=29,.incident_id=PEO_INCIDENT_NONE};
    duty_evidence_reset();
    duty_evidence_begin(&frame,p,CO_STOLEN,57);
    assert(duty_evidence_driver(p->ref,(PeoEntityRef){17,2}));
    v[PH_DUTY_ACTIVE]=v[PH_DUTY_COUNT]=1;
    v[PH_DUTY_AT(0,DUTY_TOKEN)]=v[PH_DUTY_SELECTED]=selected=91;
    dp_document_view(&doc,&frame,v,0);
    assert(doc.active && !doc.tests && !doc.number && !doc.plate && !doc.bac && !doc.positive && !doc.facts);
    assert(duty_evidence_check(p->ref,DE_ID,0,&f));
    dp_document_view(&doc,&frame,v,0);
    assert(doc.number && doc.number==f.number && doc.facts==f.facts && !doc.plate);
    assert(duty_evidence_check(p->ref,DE_PLATE,0,&f));
    dp_document_view(&doc,&frame,v,0);
    assert(doc.plate && doc.plate==f.number && !doc.bac && !doc.positive);
    assert(duty_evidence_check(p->ref,DE_BREATH,0,&f));
    dp_document_view(&doc,&frame,v,1);
    assert(doc.bac==f.bac);
    assert(duty_evidence_check(p->ref,DE_DRUG,0,&f));
    int stress=duty_evidence_stress(p->ref);
    for (int i=0;i<30;++i) dp_document_view(&doc,&frame,v,1);
    assert(doc.positive==f.positive && duty_evidence_stress(p->ref)==stress);
    unsigned slot=p->slot;
    ++p->slot;
    dp_document_view(&doc,&frame,v,0);
    assert(!doc.active && !doc.number && !doc.plate);
    p->slot=slot;
    swapped=1;
    dp_document_view(&doc,&frame,v,0);
    assert(!doc.active && !doc.number);
    swapped=0;
    v[PH_DUTY_SELECTED]=92;
    dp_document_view(&doc,&frame,v,0);
    assert(!doc.active);
    v[PH_DUTY_SELECTED]=91;
    v[PH_DUTY_VERDICT]=1;
    dp_document_view(&doc,&frame,v,0);
    assert(!doc.active && !doc.number && !doc.bac);
    v[PH_DUTY_VERDICT]=0;
    frame.player_on_duty=0;
    dp_document_view(&doc,&frame,v,0);
    assert(!doc.active && !doc.tests && !doc.facts);
    puts("PASS document visibility, closed and mismatched subject guards, read-only checks");
}

static void presentation(void) {
    DutyDisplay d={.active=1};
    DispatchLayer sink={0};
    dispatch_document(&sink,&d);
    assert(!sink.sprites);
    unsigned high=0;
    for(int en=0; en<=1; ++en) for(int variant=0;variant<5;++variant) {
        d.english=en;
        d.document=(DutyDocumentView){.active=1,.token=3,.number=123456,.plate=567890,.positive=1,.bac=177,
            .tests=variant==0 ? 0 : 63U,.facts=variant==1 ? 0xfff :
                variant==4 ? DE_WARRANT|DE_NO_LICENSE : DE_TRAFFIC,.expired=variant>=3};
        sink=(DispatchLayer){0};
        dispatch_document(&sink,&d);
        if (sink.sprites>high) high=sink.sprites;
        assert(sink.sprites && sink.sprites<=150);
        assert(!!strstr(sink.text,"LD-123456")==!!variant);
        assert(!!strstr(sink.text,"DL-123456")==!!variant);
        assert(!!strstr(sink.text,"LE-567890")==!!variant);
        assert(!!strstr(sink.text,"177 mg/dL")==!!variant);
        assert(!!strstr(sink.text,en ? "Expired" : "登记过期")==(variant>=3));
    }
    printf("PASS fixed-screen document and plate, bilingual, %u sprites max\n",high);
}

int main(void) {
    checked_only();
    presentation();
    return 0;
}
