/* Passive music display. The worker supplies a bounded window of timed
 * cues. Only presentation advances here, never the actual lyric index. */
#pragma once

static struct {
    PeoRadioSong song;
    unsigned position, new_track, new_cue, scroll;
    unsigned live, shown, anim_init, track_anim, last_side;
    uint32_t birth, change, enter_ms, track_ms, last_ms;
    float opacity;
    VrMotion y_pos;
} vr_music;

static void vr_music_update(const PeoRadioFrame *frame) {
    if (!frame) {
        peo_memset(&vr_music,0,sizeof(vr_music));
        return;
    }
    if (!frame->song.active) {
        vr_music.live=0;
        return;
    }
    const PeoRadioSong *s=&frame->song,*old=&vr_music.song;
    if (!vr_music.live || !vr_music.shown) {
        vr_music.new_track=vr_music.new_cue=1;
        vr_music.scroll=0;
        vr_music.anim_init=0;
        vr_music.shown=1;
    } else if (s->track!=old->track || frame->music_position!=vr_music.position) {
        vr_music.new_track=vr_music.new_cue=1;
        vr_music.scroll=0;
        vr_music.track_anim=1;
        if (frame->music_position!=vr_music.position) vr_music.anim_init=0;
    } else if (s->position_ms<old->position_ms) {
        vr_music.new_track=vr_music.new_cue=1;
        vr_music.scroll=0;
    } else if (s->cue!=old->cue) {
        vr_music.new_cue=1;
        vr_music.scroll=s->cue!=UINT32_MAX && s->position_ms-old->position_ms<1500 &&
            (old->cue==UINT32_MAX || s->cue==old->cue+1);
    }
    vr_music.live=1;
    vr_music.position=frame->music_position;
    vr_music.song=*s;
#define VR_MUSIC_END(field) vr_music.song.field[sizeof(vr_music.song.field)-1]=0
    VR_MUSIC_END(title); VR_MUSIC_END(artist); VR_MUSIC_END(station);
    VR_MUSIC_END(previous); VR_MUSIC_END(current); VR_MUSIC_END(original); VR_MUSIC_END(next);
#undef VR_MUSIC_END
}

/* Four decorative bars, as in the desktop overlay, smoothly interpolated
 * across each 180 ms playback clock interval for fluid 60 FPS motion. */
static void vr_equalizer(float x,float y,float h,float op) {
    static const unsigned char levels[]={5,12,20,14,7,16,9,19,11,6,15,10};
    unsigned step=vr_music.song.position_ms/180U;
    float f=(float)(vr_music.song.position_ms%180U)/180.f;
    f=f*f*(3.f-2.f*f);
    int a=(int)(179.f*op);
    if (a<1 && op>0.f) a=1;
    for (unsigned i=0;i<4;++i) {
        float u=(float)levels[(step+3*i)%12],v=(float)levels[(step+1+3*i)%12];
        float bar=h*(u+(v-u)*f)*.05f;
        vr_rect(x+6*i,y-bar,3,bar,0xc4c4c8,a);
    }
}

static void vr_music_header(float x,float y,float w,float px,int align,float op,float track_t) {
    const PeoRadioSong *s=&vr_music.song;
    const char *title=*s->title?s->title:"MUSIC";
    float head=px*.75f,sub=px*.5625f;
    float width=vr_min(w-33,vr_text_width(title,head));
    float tx=align==2?x+w-width:x+(align?(w-width+33)*.5f:0);
    unsigned age=vr.now-vr_music.birth;
    vr_equalizer(align?tx-33:tx+width+12,y+head*.83f,px*.5f,op);
    vr_text(title,tx,y+head*.5f,width,head,0xe5e5e5,(int)(220.f*op),0,age,42);
    y+=head+3;
    if (*s->artist) {
        vr_text(s->artist,x,y+sub*.5f,w,sub,0xc4c4c8,(int)(182.f*op),align,age,42);
        y+=sub+3;
    }
    if (*s->station) {
        vr_text(s->station,x,y+sub*.5f,w,sub,0xc4c4c8,(int)(159.f*op),align,age,42);
        y+=sub+3;
    }
    float div_w=96.f*(.35f+.65f*track_t);
    float div_x=align==2?x+w-div_w:align==1?x+(w-div_w)*.5f:x;
    vr_rect(div_x,y+6,div_w,1,VR_MAIN,(int)(46.f*op));
}

static int vr_music_han(const char *s) {
    while (*s) {
        if ((uint8_t)*s>=0xe3 && (uint8_t)*s<=0xe9) return 1;
        ++s;
    }
    return 0;
}

/* A current line may use two rows. For a line too long for both, pan over
 * its full length within the actual cue span instead of cutting the tail. */
typedef struct { const char *s, *second; float px; } VrLyric;
static VrLyric vr_lyric(const char *s,float px,float width) {
    VrLyric line={s,NULL,px};
    float len=vr_text_width(s,px);
    if (len<=width || len>2*width) return line;
    const char *word=NULL,*p=s;
    float used=0;
    while (*p) {
        const char *prior=p;
        unsigned g=radio_glyph(&p);
        used+=radio_advance(g)*px/16.f;
        if (used>width) {
            line.second=radio_skip(word?word:prior);
            break;
        }
        if (!g || g>94) word=p;
    }
    if (line.second && vr_text_width(line.second,px)>width) line.second=NULL;
    return line;
}

static void vr_lyric_draw(VrLyric line,float x,float y,float w,int align,unsigned color,int alpha) {
    if (!*line.s) return;
    if (line.second) {
        char first[sizeof(vr_music.song.current)];
        unsigned i=0;
        while (line.s+i<line.second && i+1<sizeof(first)) { first[i]=line.s[i]; ++i; }
        while (i && (uint8_t)first[i-1]<=32) --i;
        first[i]=0;
        vr_text(first,x,y,w,line.px,color,alpha,align,0,42);
        vr_text(line.second,x,y+line.px+3,w,line.px,color,alpha,align,0,42);
        return;
    }
    float width=vr_text_width(line.s,line.px);
    if (width<=w) { vr_text(line.s,x,y,w,line.px,color,alpha,align,0,42); return; }
    const PeoRadioSong *s=&vr_music.song;
    float p=s->end_ms>s->start_ms && s->position_ms>s->start_ms?
        (float)(s->position_ms-s->start_ms)/(s->end_ms-s->start_ms):0;
    float left=vr.l,right=vr.r;
    vr.l=vr_max(x,left); vr.r=vr_min(x+w,right);
    vr_text(line.s,x-vr_sat((p-.15f)/.70f)*(width-w),y,width,line.px,color,alpha,0,0,42);
    vr.l=left; vr.r=right;
}

static void vr_music_draw(void) {
    const PeoRadioSong *s=&vr_music.song;
    if (!vr_music.shown) return;
    if (vr_music.new_track) { vr_music.birth=vr.now; vr_music.new_track=0; }
    if (vr_music.new_cue) { vr_music.change=vr.now; vr_music.new_cue=0; }
    unsigned pos=vr_music.position;
    /* Suppress just the overlapping display. The playback clock and
     * neighboring cues keep updating behind the program caption. */
    if (radio_hud.has_media &&
        ((pos==PEO_MUSIC_TOP && radio_hud.position==PEO_SHOW_TOP) ||
         (pos==PEO_MUSIC_BOTTOM && radio_hud.position==PEO_SHOW_BOTTOM))) return;
    int snap_y=0;
    if (!vr_music.anim_init) {
        vr_music.enter_ms=vr_music.track_ms=vr_music.last_ms=vr.now;
        if (vr_music.opacity<.28f) vr_music.opacity=.28f;
        vr_music.anim_init=1;
        vr_music.track_anim=0;
        snap_y=1;
    } else if (vr_music.track_anim) {
        vr_music.track_ms=vr.now;
        vr_music.track_anim=0;
    }
    uint32_t dt=vr.now-vr_music.last_ms;
    if (dt>0x7fffffffU) dt=0;
    vr_music.last_ms=vr.now;
    vr_music.opacity=vr_sat(vr_music.opacity+(vr_music.live?dt/260.f:-(float)dt/240.f));
    if (!vr_music.live && vr_music.opacity<=0.f) {
        peo_memset(&vr_music,0,sizeof(vr_music));
        return;
    }
    float op=vr_music.opacity;
    float enter_t=vr_music.live?vr_out((vr.now-vr_music.enter_ms)/280.f):op;
    float track_t=vr_music.live?vr_out((vr.now-vr_music.track_ms)/240.f):1.f;
    float head_op=op*(.34f+.66f*track_t);

    float px=radio_hud.size+7.f;
    float english=radio_hud.size==19?22:radio_hud.size==27?28:25;
    float head=px*.75f+25+(!!*s->artist+!!*s->station)*(px*.5625f+3);
    float left=0,right=0;
    /* Include animated secondary cases and fading voices in the obstacle.
     * The two side columns never cover the game's lower subtitle band. */
    unsigned obstacles=radio_hud.position && vr.layers[VR_MEDIA].cost?vr.layers[VR_MEDIA].begin:vr.n;
    for (unsigned i=0;i<obstacles;++i) {
        const VrQuad *q=&vr.batch[i];
        float b=q->y+q->h*.5f;
        if (q->x<960) left=vr_max(left,b); else right=vr_max(right,b);
    }
    if (pos==PEO_MUSIC_LEFT && left+24+head+170>808) pos=PEO_MUSIC_RIGHT;
    if (pos!=vr_music.last_side) { snap_y=1; vr_music.last_side=pos; }
    int side=pos<=PEO_MUSIC_LEFT, bottom=pos==PEO_MUSIC_BOTTOM;
    int align=pos==PEO_MUSIC_RIGHT?2:pos==PEO_MUSIC_LEFT?0:1;
    int on_right=pos==PEO_MUSIC_RIGHT;
    float w=side?360:bottom?1076:614;
    float x=side?(align?1888-w:32):960-w*.5f;
    float obstacle=align?right:left;
    float goal_y=side?vr_max(367.f,obstacle+24.f+head):bottom?942.f:65.f;
    float y=side?vr_spring(&vr_music.y_pos,goal_y,dt,snap_y):goal_y;
    if (side && obstacle>0.f && y<obstacle+16.f+head) {
        y=obstacle+16.f+head;
        vr_music.y_pos.value=y;
    }
    float h=side?vr_min(302,808-y):bottom?84:173;
    if (bottom && left>=916) { x=548; w=824; }
    int header=side || (!*s->current && !*s->previous && !*s->next);
    float top=header?(side?y-head:y+(h-head)*.5f):y;
    float dx=side?(on_right?10.f:-10.f)*(1.f-vr_min(enter_t,track_t)):0.f;
    if (side) vr_begin(VR_SONG,on_right?1920.f-464.f:0.f,top-14.f,464.f,vr_max(h+y-top,head)+28.f);
    else vr_begin(VR_SONG,x-32.f,top-8.f,w+64.f,vr_max(h+y-top,head)+16.f);
    if (header) {
        if (side) {
            const char *mtitle=*s->title?s->title:"MUSIC";
            float mw=vr_min(w-33.f,vr_text_width(mtitle,px*.75f))+33.f;
            if (*s->artist) mw=vr_max(mw,vr_min(w,vr_text_width(s->artist,px*.5625f)));
            if (*s->station) mw=vr_max(mw,vr_min(w,vr_text_width(s->station,px*.5625f)));
            vr_veil_edge(on_right,top-14.f,head+22.f,vr_min(456.f,vr_max(136.f,mw)+96.f),(int)(62.f*head_op));
        } else vr_media_back_a(x-8.f,top-8.f,w+16.f,head+16.f,head_op);
        float sl=vr.l,sr=vr.r;
        vr.l=vr_max(sl,x); vr.r=vr_min(sr,x+w);
        vr_music_header(x+dx,top,w,px,align,head_op,track_t);
        vr.l=sl; vr.r=sr;
    }
    if (!*s->current && !*s->previous && !*s->next) return;

    float span=s->end_ms>s->start_ms?(float)(s->end_ms-s->start_ms):0;
    float duration=side?vr_min(300,span>0?span*.42f:300):380;
    float p=vr_music.scroll?vr_sat((vr.now-vr_music.change)/duration):1;
    float t=p<.5f?4*p*p*p:1-4*(1-p)*(1-p)*(1-p);
    /* Trade horizontal space between the leaving and incoming lines. Their
     * clipping rectangles never meet, even with two very long strings. */
    float field=bottom?w*(.21f+.29f*t):w;
    float scale=.66f+.34f*t;
    float main=vr_music_han(s->current)?px:english;
    float sub=vr_music_han(s->original)?px:english-5;
    VrLyric a=vr_lyric(s->current,main,field), b=vr_lyric(s->original,sub,field);
    if (!side) a.second=b.second=NULL;
    float aheight=main+(a.second?main+3:0);
    float total=aheight+(*s->original?sub+5+(b.second?sub+3:0):0);
    float pitch=bottom?w*.375f:vr_max(52,total*.5f+24);
    float cy=y+h*.5f, cx=x+w*.5f;
    float reach=bottom?total*.5f+8:vr_min(h*.5f,pitch+20);
    if (side) {
        float lw=vr_max(vr_text_width(s->current,main),vr_text_width(s->original,sub));
        lw=vr_max(lw,vr_max(vr_text_width(s->previous,main*.66f),vr_text_width(s->next,main*.66f)));
        vr_veil_edge(on_right,cy-reach-12.f,(reach+12.f)*2.f,vr_min(456.f,vr_max(140.f,vr_min(w,lw))+96.f),(int)(64.f*op));
    } else vr_media_back_a(x-8.f,cy-reach,w+16.f,reach*2.f,op);
    float ldx=side?(on_right?8.f:-8.f)*(1.f-enter_t):0.f;
    vr.l=x; vr.r=x+w; vr.t=y; vr.b=y+h;
    for (int i=-1;i<=1;i+=2) {
        const char *neighbor=i<0?s->previous:s->next;
        if (!*neighbor) continue;
        float size=(vr_music_han(neighbor)?px:english)*(i<0?1-.40f*t:.66f);
        float phase=i+1-t;
        int alpha=(int)((i<0?(255.f-189.f*t):(115.f*t))*op);
        float neighbor_w=bottom?w*(i<0?.50f-.29f*t:.21f):w;
        float nx=(bottom?cx+phase*pitch-neighbor_w*.5f:x)+ldx;
        float ny=bottom?cy:cy+phase*pitch;
        if (ny-size*.5f<y || ny+size*.5f>y+h) continue;
        vr_text(neighbor,nx,ny,neighbor_w,size,0xe5e5e5,alpha,align,0,42);
    }
    if (!*s->current) return;
    if (bottom) cx+=(1-t)*pitch; else cy+=(1-t)*pitch;
    int alpha=(int)((115.f+140.f*t)*op);
    if (alpha<1 && op>0.f) alpha=1;
    a.px*=scale; b.px*=scale;
    float anchor=cy-total*scale*.5f;
    vr_lyric_draw(a,cx-field*.5f+ldx,anchor+a.px*.5f,field,align,0xfafafa,alpha);
    if (*s->original)
        vr_lyric_draw(b,cx-field*.5f+ldx,anchor+(aheight+5)*scale+b.px*.5f,field,align,0xe5e5e5,alpha);
}
