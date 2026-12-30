/* Centered radio speech uses the top or lower subtitle band. Match the
 * width to the actual police overlay, including its animated opening. */
#pragma once

static void vr_program_update(const PeoRadioFrame *f,const char *title,
                              const char *current,const char *source) {
    radio_hud.position=f->radio_position;
    if (!*current) {
        /* Tuning alone must never continuously suppress timed lyrics. */
        if (f->song.active || !*title) return;
        current=title;
    } else radio_hud.candidate=vr_prefix(title,"候选 ") || vr_prefix(title,"POSSIBLE ");
    const char *lines[]={current,source};
    for (unsigned k=0;k<2;++k) {
        char *dst=radio_hud.band[k];
        unsigned limit=lines[k]==f->title?sizeof(f->title):sizeof(radio_hud.band[k]);
        for (unsigned i=0;i+1<limit && lines[k][i];++i)
            dst[i]=lines[k][i];
    }
    radio_hud.has_media=1;
    radio_hud.pages|=1U;
}

static float vr_program_width(const RadioRow *r,unsigned px) {
    unsigned advance=0;
    for (unsigned j=0;j<r->len;++j) advance+=radio_advance(r->cell[j]);
    return advance*px/16.f;
}

static void vr_program_band(float op,float cue_t) {
    int top=vr_media_anim.position==PEO_SHOW_TOP;
    float x=192;
    for (unsigned i=0;i<vr.n;++i) {
        const VrQuad *q=&vr.batch[i];
        if (q->x>=960 || q->y+q->h*.5f<(top?86:942) || q->y-q->h*.5f>(top?212:1026)) continue;
        x=vr_max(x,q->x+.5f*q->w+16);
    }
    float w=1728-x;
    const char *lead=vr_media_anim.lang==2?
        (vr_media_anim.candidate?"POSSIBLE RADIO  ":"RADIO  "):
        (vr_media_anim.candidate?"候选电台：":"电台：");
    unsigned px=vr_media_anim.size==19?24:vr_media_anim.size==27?32:27;
    const char *s=vr_media_anim.band[0],*source=vr_media_anim.band[1];
    if (!top && *source && px>25 && vr_text_width(s,px)+vr_text_width(lead,px)>w) px=25;
    unsigned sub=px*4/5;
    float label=vr_text_width(lead,px);
    RadioRow rows[3]={0};
    const char *rest=radio_fit(&rows[0],s,px,(unsigned)(w-label),0,&vr.pages);
    unsigned count=1;
    if (*rest) radio_fit(&rows[count++],rest,px,(unsigned)w,1,&vr.pages);
    if (*source) radio_fit(&rows[count++],source,sub,(unsigned)w,1,&vr.pages);
    /* The 64-cell cap can also create a second row at narrow glyph widths. */
    if (!top && count==3 && px>25) { px=25; sub=20; label=vr_text_width(lead,px); }
    float h=(count-!!*source)*px+(*source?sub:0)+(count-1)*3;
    float y=top?90:1022-h;
    float line_op=op*(.38f+.62f*cue_t);
    int lead_a=(int)(255.f*op),line_a=(int)(255.f*line_op);
    if (lead_a<1 && op>0.f) lead_a=1;
    if (line_a<1 && line_op>0.f) line_a=1;
    vr_begin(VR_MEDIA,x-8,y-4,w+16,h+8);
    for (unsigned k=0;k<count;++k) {
        int secondary=*source && k+1==count;
        unsigned size=secondary?sub:px;
        float width=vr_program_width(&rows[k],size)+(k?0:label);
        float tx=x+(w-width)*.5f;
        vr_media_back_a(tx-8,y-4,width+16,size+8,op);
        if (!k) {
            vr_text(lead,tx,y+size*.5f,label,size,0xf38dbd,lead_a,0,0,42);
            tx+=label;
        }
        vr_caption_row_a(&rows[k],tx,y+.5f*size,size,secondary?0xe5e5e5:0xfafafa,line_a);
        y+=size+3;
    }
}
