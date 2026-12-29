/* Three independent speaker plates. A fourth track can be retained by
 * the service and rejoin as soon as a slot is free. */
#pragma once
typedef struct {
    char text[256];
    unsigned role, provisional, lang, size, source, length;
    uint32_t track, cue;
} VrMessage;
typedef struct {
    VrMessage msg,next;
    unsigned active, running, changing, switching, started, role_change;
    uint32_t last, birth, swap, start;
    float progress, height, width, old_w, old_h, overflow, speed;
} VrVoice;
static VrVoice voices[VR_CHANNELS];
static unsigned vr_order[VR_CHANNELS],vr_slots;

static void vr_clear_voices(void) {
    peo_memset(voices,0,sizeof(voices));
    peo_memset(vr_order,0,sizeof(vr_order));
    vr_slots=0;
}

static unsigned vr_prefix(const char *p,const char *key) {
    unsigned i=0;
    while (key[i] && key[i]==p[i]) ++i;
    return key[i]?0:i;
}
static VrMessage vr_message(const PeoRadioFrame *f,unsigned i,int example) {
    const PeoRadioIntel *m=&f->intel[i];
    VrMessage msg={.role=m->role,.track=m->track,.cue=m->cue,.lang=f->language,.size=f->size};
    const char *s=example?"调度中心  现场安全，恢复通行。":f->police[i];
    unsigned prefix=vr_prefix(s,"候选 ")+vr_prefix(s,"POSSIBLE ");
    msg.provisional=!!prefix;
    s+=prefix;
    static const char *const tags[][2]={{"调度中心","DISPATCH"},{"警员","OFFICER"},
                                         {"空中支援","AIR"},{"警频","POLICE"}};
    for (unsigned k=0;k<4;++k) {
        unsigned n=vr_prefix(s,tags[k][0])+vr_prefix(s,tags[k][1]);
        if (n && s[n]==' ') {
            msg.role=k+6;
            s=radio_skip(s+n);
            break;
        }
    }
    if (f->preview) {
        msg.role=6;
        s=f->language==2?"Units, resume patrol.":f->language==1?
          "各单位恢复巡逻。\nUnits, resume patrol.":"各单位恢复巡逻。";
    }
    s=radio_skip(s);
    unsigned n=0;
    for (;s[n] && n<sizeof(msg.text)-1;++n) {
        if (s[n]=='\n') {
            if (msg.lang!=1 || !s[n+1]) break;
            msg.source=n+1;
        } else {
            msg.text[n]=s[n];
            if (!msg.source && ((uint8_t)s[n]&192)!=128) ++msg.length;
        }
    }
    return msg;
}
static int vr_message_same(const VrMessage *a,const VrMessage *b) {
    if (a->track!=b->track || a->cue!=b->cue || a->size!=b->size ||
        a->role!=b->role || a->lang!=b->lang || a->provisional!=b->provisional) return 0;
    for (unsigned i=0;i<sizeof(a->text);++i) if (a->text[i]!=b->text[i]) return 0;
    return 1;
}
static void vr_update_voices(const PeoRadioFrame *f,int example) {
    VrMessage msgs[VR_CHANNELS];
    unsigned old[VR_CHANNELS], previous=vr_slots;
    for (unsigned i=0;i<previous;++i) old[i]=vr_order[i];
    unsigned count=0, used=0;
    for (unsigned i=0;i<(example?1:f->police_count) && i<4 && count<VR_CHANNELS;++i) {
        VrMessage m=vr_message(f,i,example);
        if (m.text[0]) msgs[count++]=m;
    }
    if (!count && !(f->channels&4U)) { vr_clear_voices(); return; }
    for (unsigned i=0;i<count;++i) {
        vr_order[i]=VR_CHANNELS;
        for (unsigned j=0;j<VR_CHANNELS;++j) {
            VrVoice *p=&voices[j];
            if (used&(1U<<j) || !p->msg.text[0] ||
                !vr_message_same(&msgs[i],p->changing?&p->next:&p->msg)) continue;
            used|=1U<<j; vr_order[i]=j; break;
        }
    }
    for (unsigned i=0;i<count;++i) {
        unsigned j=vr_order[i];
        if (j==VR_CHANNELS) {
            int score=-1;
            for (unsigned k=0;k<VR_CHANNELS;++k) if (!(used&(1U<<k))) {
                const VrVoice *v=&voices[k];
                int rank=!v->msg.text[0]?2:!v->active?1:0;
                if (v->msg.text[0] && v->msg.track==msgs[i].track && v->msg.role==msgs[i].role) rank=3;
                if (rank>score) { j=k; score=rank; }
            }
            VrVoice *p=&voices[j];
            if (!p->msg.text[0]) {
                *p=(VrVoice){0}; p->msg=msgs[i];
            } else if (msgs[i].provisional || vr_message_same(&msgs[i],&p->msg)) {
                if (!vr_message_same(&msgs[i],&p->msg)) p->started=p->running=0;
                p->msg=msgs[i]; p->changing=0; p->switching=0;
            } else {
                /* Saturated channels replace the words in-place. Resetting
                 * the whole speaker on every new track can keep it at the
                 * entrance dot indefinitely during rapid replies. */
                if (!p->changing) p->changing=1;
                p->next=msgs[i];
                p->role_change=p->msg.role!=msgs[i].role;
            }
            vr_order[i]=j; used|=1U<<j;
        }
        voices[j].active=1;
    }
    radio_hud.count=count;
    for (unsigned i=0;i<VR_CHANNELS;++i) if (!(used&(1U<<i))) {
        VrVoice *p=&voices[i];
        p->active=0; p->changing=0;
    }
    /* Retracting plates keep their previous position while their height
     * collapses. Surviving speakers retain their own horizontal scroll. */
    vr_slots=count;
    for (unsigned i=0;i<previous && vr_slots<VR_CHANNELS;++i) {
        unsigned k=old[i];
        if (voices[k].active || !voices[k].msg.text[0]) continue;
        unsigned pos=i<vr_slots?i:vr_slots;
        for (unsigned j=vr_slots;j>pos;--j) vr_order[j]=vr_order[j-1];
        vr_order[pos]=k;
        ++vr_slots;
    }
    if (vr_slots) radio_hud.pages|=1U;
}

static float vr_voice_plate(VrVoice *p,unsigned slot,uint32_t now,float y) {
    if (!p->started) { p->last=p->birth=p->start=now; p->started=1; }
    uint32_t dt=now-p->last;
    p->last=now;
    if (dt>0x7fffffffU) dt=0;
    if (!p->running) p->start+=dt;
    p->progress=vr_sat(p->progress+(p->active?dt/360.f:-(float)dt/300.f));
    if (!p->active && !p->progress) { *p=(VrVoice){0}; return 0; }
    if (p->changing==1) { p->swap=now; p->changing=2; }
    if (p->changing && now-p->swap>=60) {
        p->msg=p->next; p->changing=0; p->switching=1;
        p->old_w=p->width; p->old_h=p->height;
        p->start=p->birth=now;
    }
    const VrMessage *m=&p->msg;
    int en=m->lang==2;
    unsigned role=m->role>=6 && m->role<=8 ? m->role-6:3;
    static const char *const labels[][2]={{"调度中心","DISPATCH"},{"警员","OFFICER"},
                                            {"空中支援","AIR"},{"警频","POLICE"}};
    static const unsigned inks[]={0xe9e0c6,0x91b6df,0x7fc7d0,0xbec4ca};
    const char *label=labels[role][en];
    unsigned ink=inks[role];
    float size=m->size==0?14:m->size==2?20:16,sub=size-2;
    const char *other=m->source?m->text+m->source:"";
    float primary=vr_text_width(m->text,size),secondary=vr_text_width(other,sub);
    float reserve=en?82:68;
    float tw=vr_max(300,vr_min(500,vr_max(primary,secondary)+reserve+34));
    if (m->provisional) tw=vr_min(500,48*(int)((tw+47.99f)/48.f));
    float th=vr_max(m->provisional?52:20,m->source?size+sub+13:size+5)+16;
    float t=vr_out((now-p->birth)/(p->role_change?140.f:120.f));
    p->width=p->switching?p->old_w+(tw-p->old_w)*t:tw;
    p->height=p->switching?p->old_h+(th-p->old_h)*t:th;
    float w=vr_width(p->width,p->progress),h=vr_height(p->height,p->progress);
    float x=32,cy=y+h*.5f, pulse=p->switching && p->role_change?1-t:0;
    vr_begin(slot,x,y,w,h);
    vr.primary_end[slot]=0;
    vr_strip(x,y,w,h,m->provisional?VR_LOST:ink,(int)(184+71*pulse));
    if (w>12) {
        float f=p->changing?1-vr_sat((now-p->swap)/60.f):p->switching?t:1;
        /* Keep the badge and text legible across the exact swap frame,
         * including 30/60 Hz clocks that repeatedly land on that frame. */
        int ink_alpha=199+(int)(56*f);
        int a=p->role_change?ink_alpha:255;
        float bw=vr_text_width(label,11)+24,bx=x+12+(reserve-bw)*.5f;
        float by=cy-10+(!p->changing && p->role_change?5*(1-f):0);
        vr_rect(bx,by,bw,20,ink,(int)(a*(m->provisional?.07f:.13f+.10f*pulse)));
        vr_icon(21+(role<3?role:1),bx+4,by+4,12,12,ink,a);
        vr_text(label,bx+20,by+10,bw-23,11,m->provisional?VR_HINT:ink,a,0,0,42);
        if (m->provisional) vr_text(en?"Possible":"暂定",bx,by+30,bw,11,VR_HINT,a,1,0,42);
        a=ink_alpha;
        float field=tw-reserve-33;
        p->overflow=vr_max(0,vr_max(primary,secondary)-field);
        float pass=vr_max(1,vr_min(60,vr_max(4,2.5f+m->length*.25f))-3.2f);
        p->speed=vr_max(42,p->overflow/pass);
        float tx=x+12+reserve+9-(p->changing?0:p->role_change?6:4)*(1-f);
        uint32_t age=now-p->start;
        vr_text(m->text,tx,cy-(m->source?(sub+8)*.5f:0),field,size,
                m->provisional?0xaaaaaa:VR_MAIN,a,1,age,vr_max(42,(primary-field)/pass));
        vr.primary_end[slot]=vr.n;
        if (*other) vr_text(other,tx,cy+(size+8)*.5f,field,sub,VR_META,a,1,age,
                           vr_max(42,(secondary-field)/pass));
    }
    return h+8*vr_sat(p->progress/.36f);
}

static float vr_voices(uint32_t now,float y) {
    unsigned alive=0;
    for (unsigned i=0;i<vr_slots;++i) {
        unsigned idx=vr_order[i];
        VrVoice *p=&voices[idx];
        y+=vr_voice_plate(p,alive,now,y);
        if (p->msg.text[0]) vr_order[alive++]=idx;
    }
    vr_slots=alive;
    radio_hud.pages=radio_hud.media_pages | (alive?1U:0);
    return y;
}
