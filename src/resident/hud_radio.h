/* Radio captions use the dispatch alphabet first. Only the four current
 * police transmissions retain bounded text for independent tickers. */
#pragma once
#include "peo_hud_assets.h"
#include "hud_radio_font.h"

enum { RADIO_CELLS = RADIO_GRID*RADIO_GRID, RADIO_ROW = 64, RADIO_WIDTH = 376 };
_Static_assert(DUTY_SHEETS + RADIO_SHEETS <= 32, "Caption page mask");
_Static_assert(RADIO_SHEETS == PEO_ASSET_COUNT-PEO_ASSET_RADIO, "Caption pages");
static HudAtlasSlot radio_sheets[RADIO_SHEETS];
static const char radio_names[][15] = {
    "peo_rc15000", "peo_rc15001", "peo_rc15002", "peo_rc15003", "peo_rc15004",
    "peo_rc15005", "peo_rc15006", "peo_rc15007", "peo_rc15008", "peo_rc15009",
    "peo_rc15010", "peo_rc15011", "peo_rc15012", "peo_rc15013", "peo_rc15014",
    "peo_rc15015", "peo_rc15016", "peo_rc15017", "peo_rc15018", "peo_rc15019",
    "peo_rc15020", "peo_rc15021", "peo_rc15022", "peo_rc15023", "peo_rc15024"
};
_Static_assert(sizeof(radio_names)/sizeof(radio_names[0]) == RADIO_SHEETS, "Caption page names");

typedef struct {
    uint16_t cell[RADIO_ROW];
    uint8_t len, sprites;
} RadioRow;
typedef struct {
    RadioRow line[2];
    unsigned count, cost;
} RadioCaption;
static struct {
    union {
        struct { RadioRow title; RadioCaption media[2]; };
        char band[2][320];
    };
    unsigned pages, channel, count, size, has_media, media_pages;
    unsigned lang, position, candidate;
} radio_hud;

static unsigned radio_page(unsigned glyph) {
    return glyph <= DUTY_GLYPHS ? glyph / DUTY_CELLS :
           DUTY_SHEETS + (glyph - DUTY_GLYPHS - 1U)/RADIO_CELLS;
}
static unsigned radio_advance(unsigned glyph) {
    if (!glyph) return 5;
    if (glyph <= DUTY_GLYPHS) return duty_steps[glyph-1];
    return radio_codes[glyph-DUTY_GLYPHS-1] < 256 ? 11 : 16;
}

/* A damaged or unsupported code point occupies just one replacement cell.
 * Never leave the cursor in the middle of an otherwise valid UTF-8 scalar. */
static unsigned radio_glyph(const char **p) {
    unsigned ch = (uint8_t)*(*p)++;
    if (ch >= 128) {
        unsigned n = ch < 0xc2 || ch >= 0xf5 ? 0 : ch < 0xe0 ? 1 : ch < 0xf0 ? 2 : 3;
        if (!n) return '?' - 32;
        ch &= 127U >> (n+1);
        for (unsigned i=0; i<n; ++i) {
            if (((uint8_t)**p & 192) != 128) return '?' - 32;
            ch = (ch << 6) | (*(*p)++ & 63);
        }
        if ((n==2 && ch<2048) || n==3) return '?' - 32;
    }
    if (ch<=32 || ch==0xa0 || ch==0x3000) return 0;
    if (ch>=0xff01 && ch<=0xff5e) ch -= 0xfee0;
    if (ch>=33 && ch<=126) return ch-32;
    for (unsigned extra=0; extra<2; ++extra) {
        const uint16_t *codes = extra ? radio_codes : duty_codes;
        unsigned count = extra ? RADIO_GLYPHS : DUTY_GLYPHS;
        unsigned lo=0, hi=count;
        while (lo<hi) {
            unsigned mid = (lo+hi)/2;
            if (codes[mid]<ch) lo=mid+1;
            else hi=mid;
        }
        if (lo<count && codes[lo]==ch) return lo+1+(extra ? DUTY_GLYPHS : 0);
    }
    return '?' - 32;
}

static const char *radio_skip(const char *s) {
    while (*s && (uint8_t)*s<=32) ++s;
    return s;
}

static int radio_closing_punct(const char *s) {
    unsigned c=(uint8_t)s[0];
    if (c=='.' || c==',' || c=='!' || c=='?' || c==';' || c==':' || c==')' || c==']') return 1;
    if (c==0xe3 && (uint8_t)s[1]==0x80 && ((uint8_t)s[2]==0x81 || (uint8_t)s[2]==0x82)) return 1;
    if (c==0xef && (uint8_t)s[1]==0xbc && ((uint8_t)s[2]==0x8c || (uint8_t)s[2]==0x81 ||
        (uint8_t)s[2]==0x9f || (uint8_t)s[2]==0x9b || (uint8_t)s[2]==0x9a || (uint8_t)s[2]==0x89)) return 1;
    return 0;
}

/* Width is measured in sixteenths of an em. Prefer whole Latin words and
 * retain explicit line breaks for bilingual captions. */
static const char *radio_fit(RadioRow *row, const char *s, unsigned size, unsigned pixels, int last, unsigned *pages) {
    unsigned width=0, break_at=0, max=pixels*16U/size;
    const char *word=NULL, *prev_cjk=NULL;
    s=radio_skip(s);
    while (*s && *s!='\n' && *s!='\r') {
        const char *next=s;
        unsigned glyph=radio_glyph(&next), step=radio_advance(glyph);
        if (!glyph) {
            if (!row->len || !row->cell[row->len-1]) { s=next; continue; }
            word=next;
            break_at=row->len;
        } else if (glyph > 94) word=NULL;
        if (row->len==RADIO_ROW || width+step>max) {
            if (word && !last) { s=word; row->len=break_at; }
            else if (!last && prev_cjk && row->len>1 && radio_closing_punct(s)) {
                s=prev_cjk;
                width-=radio_advance(row->cell[--row->len]);
            }
            break;
        }
        if (glyph > 94) prev_cjk=s;
        row->cell[row->len++]=(uint16_t)glyph;
        width+=step;
        s=next;
    }
    s=radio_skip(s);
    while (row->len && !row->cell[row->len-1]) --row->len;
    if (*s && last) {
        while (row->len && (row->len>RADIO_ROW-3 || width+3*radio_advance('.'-32)>max))
            width-=radio_advance(row->cell[--row->len]);
        for (int j=0;j<3;++j) row->cell[row->len++]='.'-32;
    }
    for (unsigned i=0;i<row->len;++i) {
        if (!row->cell[i]) continue;
        ++row->sprites;
        *pages |= 1U << radio_page(row->cell[i]);
    }
    return s;
}

static unsigned radio_title_px(unsigned sz) { return sz==19?15:sz==27?20:17; }
static unsigned radio_body_px(unsigned sz)  { return sz==19?17:sz==27?23:20; }
static unsigned radio_sub_px(unsigned sz)   { return sz==19?14:sz==27?18:16; }

static const char *radio_row(RadioRow *row, const char *s, unsigned size, int last) {
    return radio_fit(row,s,size,RADIO_WIDTH,last,&radio_hud.pages);
}

static void radio_caption(RadioCaption *c, const char *s, unsigned px) {
    for (unsigned i=0; i<2 && *s; ++i) {
        RadioRow *r=&c->line[c->count];
        s=radio_row(r, s, px, i==1);
        if (r->sprites) { ++c->count; c->cost+=r->sprites; }
    }
}

#include "hud_radio_style.h"
#include "hud_radio_voices.h"

static float vr_row_width(const RadioRow *r,float px) {
    unsigned advance=0;
    for (unsigned j=0;j<r->len;++j) advance+=radio_advance(r->cell[j]);
    return advance*px/16.f;
}
static void vr_caption_row_a(const RadioRow *r,float x,float y,unsigned px,unsigned c,int a) {
    for (unsigned i=0;i<r->len;i++) {
        unsigned g=r->cell[i];
        float dx=radio_advance(g)*px/16.f;
        vr_glyph(g,x+.5f*dx,y,px,c,a);
        x+=dx;
    }
}
static inline void vr_caption_row(const RadioRow *r,float x,float y,unsigned px,unsigned c) {
    vr_caption_row_a(r,x,y,px,c,255);
}
/* Symmetric 4-edge feathered grey-translucent mist for centered bands. */
static void vr_media_back_a(float x,float y,float w,float h,float op) {
    int a=(int)(60.f*op);
    if (w<=0 || h<=0 || a<=0) return;
    float cx=x+w*.5f,hw=w*.5f+24.f;
    vr_symbol(VR_RIGHT,cx-hw,y,hw,h,VR_VEIL_TINT,a);
    vr_symbol(VR_LEFT,cx,y,hw,h,VR_VEIL_TINT,a);
}

typedef struct {
    RadioRow title;
    RadioCaption media[2];
    char band[2][320];
    unsigned pages, channel, size, lang, position, candidate;
    unsigned live, shown, init;
    uint32_t sig, title_sig, enter_ms, cue_ms, last_ms;
    float opacity;
} VrMediaAnim;
static VrMediaAnim vr_media_anim;

static uint32_t vr_str_hash(const char *s) {
    uint32_t h=2166136261U;
    while (s && *s) { h^=(uint8_t)*s++; h*=16777619U; }
    return h;
}

#include "hud_radio_music.h"
#include "hud_radio_program.h"

/* A changing glyph count is independent of the engine's queue pressure.
 * Debounce recovery per layer, including the card's full-detail version. */
typedef struct { uint32_t lack; unsigned blocked, floor; } VrAdmission;
enum { VR_FULL_VOICE=VR_LAYERS, VR_FULL_SURFACE, VR_FIRST_ROW, VR_ADMISSIONS };
static VrAdmission vr_admit[VR_ADMISSIONS];
static unsigned vr_planned;

void mod_hud_radio_update(const PeoRadioFrame *frame) {
    peo_memset(&radio_hud,0,sizeof(radio_hud));
    vr_music_update(frame);
    if (!frame) {
        vr_clear_voices();
        peo_memset(&vr_media_anim,0,sizeof(vr_media_anim));
        peo_memset(vr_admit,0,sizeof(vr_admit));
        return;
    }
    radio_hud.size = frame->size==0 ? 19 : frame->size==2 ? 27 : 23;
    radio_hud.channel = frame->media_channel;
    int example = frame->preview && !frame->police_count && !frame->song.active &&
                  !frame->title[0] && !frame->media[0][0] && !frame->media[1][0];
    /* A song-only frame also carries the old single-channel fields. */
    int duplicate = frame->song.active && frame->media_channel==2;
    const char *title = duplicate ? "" : example ? "电台预览  /  RADIO" : frame->title;
    const char *main=example ? "沿河公路交通顺畅。" : frame->media[0];
    const char *second=example ? "Traffic is light on River Road." : frame->media[1];
    if (frame->radio_position && frame->media_channel!=2) {
        vr_program_update(frame,title,main,second);
    } else if (!duplicate) {
        radio_caption(&radio_hud.media[0],main,radio_body_px(radio_hud.size));
        radio_caption(&radio_hud.media[1],second,radio_sub_px(radio_hud.size));
        unsigned body = radio_hud.media[0].cost+radio_hud.media[1].cost;
        if (!*title && body) title=frame->media_channel==2 ? "MUSIC" : "RADIO";
        radio_fit(&radio_hud.title, title, radio_title_px(radio_hud.size), RADIO_WIDTH-24, 1, &radio_hud.pages);
        radio_hud.has_media=radio_hud.title.sprites || body;
    }
    radio_hud.lang=frame->language;
    if (radio_hud.has_media) {
        uint32_t tsig=vr_str_hash(title);
        uint32_t csig=vr_str_hash(main)^(vr_str_hash(second)*16777619U)^
                      (radio_hud.position<<29)^(radio_hud.size<<24)^(radio_hud.lang<<20);
        if (!vr_media_anim.shown || radio_hud.position!=vr_media_anim.position) {
            vr_media_anim.init=0;
            if (!vr_media_anim.shown) vr_media_anim.opacity=0.f;
        } else if (!vr_media_anim.live || tsig!=vr_media_anim.title_sig) {
            vr_media_anim.init=0;
        } else if (csig!=vr_media_anim.sig) {
            vr_media_anim.init=2;
        }
        vr_media_anim.sig=csig;
        vr_media_anim.title_sig=tsig;
        vr_media_anim.pages=radio_hud.pages|1U;
        vr_media_anim.channel=radio_hud.channel;
        vr_media_anim.size=radio_hud.size;
        vr_media_anim.lang=radio_hud.lang;
        vr_media_anim.position=radio_hud.position;
        vr_media_anim.candidate=radio_hud.candidate;
        if (radio_hud.position) {
            for (unsigned k=0;k<2;++k)
                for (unsigned i=0;i<sizeof(radio_hud.band[k]);++i)
                    vr_media_anim.band[k][i]=radio_hud.band[k][i];
        } else {
            vr_media_anim.title=radio_hud.title;
            vr_media_anim.media[0]=radio_hud.media[0];
            vr_media_anim.media[1]=radio_hud.media[1];
        }
        vr_media_anim.live=vr_media_anim.shown=1;
    } else {
        vr_media_anim.live=0;
        if (vr_media_anim.shown && frame->song.active &&
            ((vr_media_anim.position==PEO_SHOW_TOP && frame->music_position==PEO_MUSIC_TOP) ||
             (vr_media_anim.position==PEO_SHOW_BOTTOM && frame->music_position==PEO_MUSIC_BOTTOM))) {
            vr_media_anim.shown=0;
            vr_media_anim.opacity=0.f;
        }
    }
    if (vr_media_anim.shown) radio_hud.pages|=vr_media_anim.pages;
    if (vr_music.shown) radio_hud.pages|=1U;
    radio_hud.media_pages=radio_hud.pages;
    vr_update_voices(frame,example);
}

static unsigned card_pages;
#include "hud_radio_card.h"

static void vr_media(void) {
    if (!vr_media_anim.shown) return;
    if (!vr_media_anim.init) {
        vr_media_anim.enter_ms=vr_media_anim.cue_ms=vr_media_anim.last_ms=vr.now;
        if (vr_media_anim.opacity<.28f) vr_media_anim.opacity=.28f;
        vr_media_anim.init=1;
    } else if (vr_media_anim.init==2) {
        vr_media_anim.cue_ms=vr.now;
        vr_media_anim.init=1;
    }
    uint32_t dt=vr.now-vr_media_anim.last_ms;
    if (dt>0x7fffffffU) dt=0;
    vr_media_anim.last_ms=vr.now;
    vr_media_anim.opacity=vr_sat(vr_media_anim.opacity+(vr_media_anim.live?dt/240.f:-(float)dt/220.f));
    if (!vr_media_anim.live && vr_media_anim.opacity<=0.f) {
        vr_media_anim.shown=0;
        vr_media_anim.pages=0;
        return;
    }
    float op=vr_media_anim.opacity;
    float enter_t=vr_media_anim.live?vr_out((vr.now-vr_media_anim.enter_ms)/260.f):op;
    float cue_t=vr_media_anim.live?vr_out((vr.now-vr_media_anim.cue_ms)/200.f):1.f;
    if (vr_media_anim.position) { vr_program_band(op,cue_t); return; }

    const RadioCaption *m=vr_media_anim.media;
    unsigned sz=vr_media_anim.size;
    unsigned tpx=radio_title_px(sz),bpx=radio_body_px(sz),spx=radio_sub_px(sz);
    unsigned has_title=vr_media_anim.title.sprites!=0,has_body=(m[0].count+m[1].count)!=0;
    float right=1888.f,y0=203.f,max_w=136.f;
    float tw=has_title?vr_row_width(&vr_media_anim.title,(float)tpx):0.f;
    if (has_title && tw+21.f>max_w) max_w=tw+21.f;
    for (unsigned k=0;k<2;++k) {
        unsigned px=k?spx:bpx;
        for (unsigned j=0;j<m[k].count;++j) {
            float rw=vr_row_width(&m[k].line[j],(float)px);
            if (rw>max_w) max_w=rw;
        }
    }
    float h=28.f+(has_title?tpx+(has_body?15.f:0.f):0.f)+m[0].count*(bpx+5.f)+m[1].count*(spx+4.f);
    float veil_w=vr_min(456.f,max_w+96.f);
    vr_begin(VR_MEDIA,1920.f-veil_w,y0,veil_w,h);
    vr_veil_edge(1,y0,h,veil_w,(int)(64.f*op));
    vr.r=right;
    float head_dx=10.f*(1.f-enter_t);
    float line_dx=head_dx+7.f*(1.f-cue_t);
    float line_op=op*(.36f+.64f*cue_t);
    float wave=vr_pulse((float)((vr.now-vr_media_anim.enter_ms)%1500U),0.f,1500.f);
    float y=y0+14.f;
    if (has_title) {
        float tx=right-tw+head_dx;
        int ia=(int)(op*(138.f+96.f*wave)),ta=(int)(224.f*op);
        if (ia<1 && op>0.f) ia=1;
        if (ta<1 && op>0.f) ta=1;
        vr_symbol(VR_RECEIVE,tx-20.f,y+(tpx-13.f)*.5f,13.f,13.f,0xc4c4c8,ia);
        vr_caption_row_a(&vr_media_anim.title,tx,y+tpx*.5f,tpx,0xe5e5e5,ta);
        y+=tpx;
        if (has_body) {
            float dw=96.f*(.35f+.65f*enter_t);
            vr_rect(right-dw,y+6.f,dw,1.f,VR_MAIN,(int)(46.f*op));
            y+=15.f;
        }
    }
    for (unsigned k=0;k<2;++k) {
        unsigned px=k?spx:bpx;
        float step=px+(k?4.f:5.f);
        unsigned ink=k?0xd4d6dc:0xfafafa;
        int alpha=(int)((k?196.f:244.f)*line_op);
        if (alpha<1 && line_op>0.f) alpha=1;
        for (unsigned j=0;j<m[k].count;++j) {
            float rw=vr_row_width(&m[k].line[j],(float)px);
            vr_caption_row_a(&m[k].line[j],right-rw+line_dx,y+px*.5f,px,ink,alpha);
            y+=step;
        }
    }
}

/* Measure exactly the quads that survive clipping, before duty UI takes any
 * optional space. Never resubmit the previous frame on a full queue. */
static int radio_ready(uint32_t now) {
    vr.now=now; vr.n=vr.pages=0;
    radio_sent_count=radio_sent_mask=vr_planned=0;
    peo_memset(vr.layers,0,sizeof(vr.layers));
    if (!(card_pages|radio_hud.pages)) return 0;
    unsigned seed=1U|(1U<<(DUTY_SHEETS-1));
    int ready=dispatch_ready(seed,now);
    if (!ready) return 0;
    float bounds=vr_card_layout(now);
    vr.bounds=bounds;
    float bottom=vr_voices(now,140+(bounds>0?bounds+8:0));
    /* An outgoing speaker keeps its vertical position during its exit.
     * Reserve the active reply, even when it's below a closing plate. */
    vr.lead=0;
    for (unsigned i=0;i<vr_slots;++i)
        if (voices[vr_order[i]].active) { vr.lead=i; break; }
    vr_other_cases(bottom);
    vr_media();
    vr_music_draw();
    radio_hud.media_pages=(vr_media_anim.shown?vr_media_anim.pages:0)|(vr_music.shown?1U:0);
    radio_hud.pages=radio_hud.media_pages|(vr_slots?1U:0);
    unsigned pages=vr.pages|radio_hud.media_pages|card_pages;
    for (unsigned i=1;i<DUTY_SHEETS-1;++i)
        if (pages & (1U<<i)) dispatch_ready(1U<<i,now);
    for (unsigned i=0;i<RADIO_SHEETS;++i)
        if (pages & (1U<<(DUTY_SHEETS+i)))
            hud_sheet_ready(&radio_sheets[i],radio_names[i],PEO_ASSET_RADIO+i,now);
    return vr.n!=0;
}

static unsigned radio_primary_cost(void) {
    return vr.layers[vr.lead].cost;
}
static unsigned radio_intel_cost(void) { return vr.layers[VR_CARD].cost; }
static unsigned radio_requested_cost(void) {
    unsigned n=0;
    for (unsigned i=0;i<VR_LAYERS;++i) n+=vr.layers[i].cost;
    return n;
}
#include "hud_radio_budget.h"

static void radio_draw(unsigned left) {
    radio_sent_count=radio_sent_mask=0;
    unsigned first=radio_primary_cost();
    if (left>=first) left-=vr_emit(VR_CARD,left-first);
    if (first) {
        unsigned n=vr_emit(vr.lead,left);
        voices[vr_order[vr.lead]].running=n!=0;
        left-=n;
    }
    for (unsigned i=0;i<VR_CHANNELS;++i) {
        if (i==vr.lead || !vr.layers[i].cost) continue;
        unsigned n=vr_optional(i,left);
        voices[vr_order[i]].running=n!=0;
        left-=n;
    }
    left-=vr_optional(VR_OTHER,left);
    left-=vr_optional(VR_MEDIA,left);
    vr_optional(VR_SONG,left);
}
