/* Radio captions use the dispatch alphabet first. Only the four current
 * police transmissions retain bounded text for independent tickers. */
#pragma once
#include "peo_hud_assets.h"
#include "hud_radio_font.h"

enum { RADIO_CELLS = RADIO_GRID*RADIO_GRID, RADIO_ROW = 64, RADIO_WIDTH = 592 };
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

/* Width is measured in sixteenths of an em. Prefer whole Latin words and
 * retain explicit line breaks for bilingual captions. */
static const char *radio_fit(RadioRow *row, const char *s, unsigned size, unsigned pixels, int last, unsigned *pages) {
    unsigned width=0, break_at=0, max=pixels*16U/size;
    const char *word = NULL;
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
            break;
        }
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

static const char *radio_row(RadioRow *row, const char *s, unsigned size, int last) {
    return radio_fit(row,s,size,RADIO_WIDTH-48,last,&radio_hud.pages);
}

static void radio_caption(RadioCaption *c, const char *s) {
    for (unsigned i=0; i<2 && *s; ++i) {
        RadioRow *r=&c->line[c->count];
        s=radio_row(r, s, radio_hud.size, i==1);
        if (r->sprites) { ++c->count; c->cost+=r->sprites; }
    }
}

#include "hud_radio_style.h"
#include "hud_radio_voices.h"

static void vr_caption_row(const RadioRow *r,float x,float y,unsigned px,unsigned c) {
    for (unsigned i=0;i<r->len;i++) {
        unsigned g=r->cell[i];
        float dx=radio_advance(g)*px/16.f;
        vr_glyph(g,x+.5f*dx,y,px,c,255);
        x+=dx;
    }
}
/* Soft backing for overlay text, without a second draw per glyph. */
static void vr_media_back(float x,float y,float w,float h) {
    for (unsigned i=0;i<4;++i)
        vr_rect(x+i*2,y+i*2,w-i*4,h-i*4,0x141418,32);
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
    if (!frame) { vr_clear_voices(); peo_memset(vr_admit,0,sizeof(vr_admit)); return; }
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
        radio_caption(&radio_hud.media[0],main);
        radio_caption(&radio_hud.media[1],second);
        unsigned body = radio_hud.media[0].cost+radio_hud.media[1].cost;
        if (!*title && body) title=frame->media_channel==2 ? "MUSIC" : "RADIO";
        radio_row(&radio_hud.title, title, radio_hud.size, 1);
        radio_hud.has_media=radio_hud.title.sprites || body;
    }
    if (frame->song.active) radio_hud.pages|=1U;
    radio_hud.media_pages=radio_hud.pages;
    radio_hud.lang=frame->language;
    vr_update_voices(frame,example);
}

static unsigned card_pages;
#include "hud_radio_card.h"

static void vr_media(void) {
    if (!radio_hud.has_media) return;
    if (radio_hud.position) { vr_program_band(); return; }
    const RadioCaption *m=radio_hud.media;
    unsigned rows=!!radio_hud.title.sprites+m[0].count+m[1].count;
    float pitch=radio_hud.size+6.f,x=1920-32-RADIO_WIDTH,y=203,h=26+rows*pitch;
    unsigned ink=radio_hud.channel==2 ? DP_MINT:DP_SKY;
    vr_begin(VR_MEDIA,x,y,RADIO_WIDTH,h);
    vr_media_panel(x,y,RADIO_WIDTH,h);
    vr_rect(x,y+VR_PANEL_RADIUS,4,h-2*VR_PANEL_RADIUS,ink,255);
    y+=13+pitch*.5f;
    if (radio_hud.title.sprites) { vr_caption_row(&radio_hud.title,x+24,y,radio_hud.size,ink); y+=pitch; }
    for (unsigned k=0;k<2;++k) for (unsigned j=0;j<m[k].count;++j) {
        vr_caption_row(&m[k].line[j],x+24,y,radio_hud.size,k?DP_MIST:DP_SNOW); y+=pitch;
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
