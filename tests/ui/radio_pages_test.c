/* Decode the BC7 bitstream independently of the HUD's page expander. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "duty_font_dds.h"
#include "hud_radio_pages.h"

enum { DUTY_SYMBOLS = 35 };

static void check_lights(const uint8_t alpha[512][512]) {
    /* These cells are stretched along a single edge. Catch a swapped
     * direction or a hard seam after BC7 quantization. */
    enum { Y = 9*DUTY_SIDE, LEFT = 5*DUTY_SIDE, RIGHT = 6*DUTY_SIDE,
           TOP = 7*DUTY_SIDE, SWEEP = 8*DUTY_SIDE };
    for (unsigned y=Y; y<Y+DUTY_SIDE; ++y) {
        assert(!alpha[y][LEFT+DUTY_SIDE-1]);
        for (unsigned x=0; x<DUTY_SIDE; ++x) {
            assert(alpha[y][LEFT+x]==alpha[Y+x][TOP+y-Y]);
            assert(alpha[y][LEFT+x]==alpha[y][RIGHT+DUTY_SIDE-1-x]);
            if (x) assert(alpha[y][LEFT+x]<=alpha[y][LEFT+x-1]);
            if (y>Y) assert(alpha[y][TOP+x]<=alpha[y-1][TOP+x]);
        }
        assert(alpha[y][SWEEP]<16 && alpha[y][SWEEP+DUTY_SIDE-1]<32);
        assert(alpha[y][SWEEP+36]>220);
    }
    assert(alpha[Y+21][LEFT]>220 && !alpha[Y][LEFT] && !alpha[Y+41][LEFT]);
    assert(alpha[Y][TOP+21]>220 && !alpha[Y+41][TOP+21]);
    assert(!alpha[Y][TOP] && !alpha[Y][TOP+41]);
}

static unsigned take_bits(const uint8_t *block, unsigned *pos, unsigned count) {
    unsigned value = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned bit = (*pos)++;
        assert(bit < 128);
        value |= ((block[bit / 8] >> (bit % 8)) & 1U) << i;
    }
    return value;
}

/* Expand the control bytes separately, into a flat selector array. */
static void reference(uint8_t *dst, const uint8_t *chunk, unsigned blocks) {
    size_t bytes=chunk[0] + 256U*chunk[1];
    assert(bytes>0 && bytes<=32766U);
    size_t used=0, p=2;
    while (p<2+bytes) {
        uint8_t token=chunk[p++];
        unsigned n=(token & 127U)+1;
        assert(used+n<=8U*blocks);
        if (token>=128) {
            assert(p<2+bytes);
            memset(dst+used,chunk[p++],n);
        } else {
            assert(p+n<=2+bytes);
            memcpy(dst+used,chunk+p,n);
            p+=n;
        }
        used+=n;
    }
    assert(used==8U*blocks);
}

static void check_page(unsigned page, const uint8_t mask[3][32768], HudTexture *tex, FILE *pixels) {
    static const uint32_t header[32] = {
        [0]=0x20534444, [1]=124, [2]=0x81007, [3]=512, [4]=512, [5]=262144,
        [7]=1, [19]=32, [20]=4, [21]=0x20374342, [27]=0x1000
    };
    static const unsigned weight[] = {0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64};
    static uint8_t packed[131072], alpha[512][512];
    for (unsigned k=0; k<3; ++k) {
        reference(packed+44032*k,mask[k],k==2 ? 5376 : 5504);
        assert(radio_expand_strip(tex,mask[k],k));
    }
    const uint8_t *dds=(const uint8_t *)tex;
    unsigned char ink[RADIO_GRID*RADIO_GRID]={0};
    unsigned order[2]={0}, levels=0;
    assert(!memcmp(dds,header,sizeof(header)));
    for (unsigned b=0; b<16384; ++b) {
        const uint8_t *block=dds+sizeof(header)+16*b;
        unsigned pos=0;
        assert(take_bits(block,&pos,7)==0x40);
        for (unsigned k=0;k<6;++k) assert(take_bits(block,&pos,7)==127);
        unsigned a0=take_bits(block,&pos,7);
        unsigned a1=take_bits(block,&pos,7);
        unsigned flip=a0!=0;
        assert(a0==127*flip && a1==127*(1-flip));
        assert(take_bits(block,&pos,1)==flip);
        assert(take_bits(block,&pos,1)==1-flip);
        ++order[flip];
        for (unsigned i=0;i<16;++i) {
            unsigned index=take_bits(block,&pos,i ? 4 : 3);
            if (flip) index=15-index;
            assert(index==((packed[b*8+i/2]>>(4*(i%2)))&15U));
            levels|=1U<<index;
            unsigned x=4*(b%128)+i%4, y=4*(b/128)+i/4;
            unsigned col=x/RADIO_SIDE, row=y/RADIO_SIDE;
            alpha[y][x]=(uint8_t)((255*weight[index]+32)/64);
            if (col>=RADIO_GRID || row>=RADIO_GRID) assert(!index);
            else if (index) ink[row*RADIO_GRID+col]=1;
        }
        assert(pos==128);
    }
    assert(order[0] && order[1] && levels==0xffffU);
    for (unsigned i=0;i<DUTY_CELLS;++i) {
        unsigned id=page*DUTY_CELLS+i;
        int expected=id<=DUTY_GLYPHS || id>=DUTY_CELLS*DUTY_SHEETS-DUTY_SYMBOLS;
        assert(ink[i]==expected);
    }
    if (page==DUTY_SHEETS-1) check_lights(alpha);
    if (!page) for (unsigned y=7;y<=24;++y)
        for (unsigned x=7;x<=24;++x) assert(alpha[y][x]==255);
    if (pixels) assert(fwrite(alpha,sizeof(alpha),1,pixels)==1);
}

static void check_errors(HudTexture *tex) {
    static uint8_t bad[32768];
    assert(!radio_expand_strip(tex,bad,3));
    assert(!radio_expand_strip(tex,bad,0));
    bad[0]=bad[1]=255;
    assert(!radio_expand_strip(tex,bad,1));
    bad[0]=1; bad[1]=0; bad[2]=128;
    assert(!radio_expand_strip(tex,bad,0)); /* missing repeat value */
    bad[2]=126;
    assert(!radio_expand_strip(tex,bad,1)); /* truncated literals */
    bad[0]=0; bad[1]=3;
    memset(bad+2,255,768);
    assert(!radio_expand_strip(tex,bad,2)); /* exceeds strip output */
}

int main(int argc, char **argv) {
    static HudTexture tex;
    _Static_assert(sizeof(tex)==262272,"512px BC7 sheet");
    _Static_assert(DUTY_GRID==12 && RADIO_GRID==12 && DUTY_SIDE==42 && RADIO_SIDE==42,"4K glyphs");
    _Static_assert(RADIO_GLYPHS==RADIO_SHEETS*RADIO_GRID*RADIO_GRID,"Incomplete page");
    _Static_assert(DUTY_GLYPHS+1+DUTY_SYMBOLS<=DUTY_SHEETS*DUTY_CELLS,"Duty text and police symbols");
    assert(argc<=3);
    check_errors(&tex);
    for (unsigned i=0,j=0;i<DUTY_GLYPHS;++i) {
        if (i) assert(duty_codes[i-1]<duty_codes[i]);
        if (i<94) assert(duty_codes[i]==33+i);
        while (j<RADIO_GLYPHS && radio_codes[j]<duty_codes[i]) ++j;
        assert(j==RADIO_GLYPHS || radio_codes[j]!=duty_codes[i]);
    }
    for (unsigned i=1;i<RADIO_GLYPHS;++i) assert(radio_codes[i-1]<radio_codes[i]);
    FILE *out=argc>=2 ? fopen(argv[1],"wb") : NULL;
    FILE *pixels=argc==3 ? fopen(argv[2],"wb") : NULL;
    assert((argc<2 || out) && (argc!=3 || pixels));
    for (unsigned p=0;p<DUTY_SHEETS;++p) check_page(p,duty_alpha[p],&tex,pixels);
    for (unsigned p=0;p<RADIO_SHEETS;++p) {
        check_page(p+DUTY_SHEETS,radio_alpha[p],&tex,pixels);
        if (out) assert(fwrite(&tex,sizeof(tex),1,out)==1);
    }
    if (out) assert(fclose(out)==0);
    if (pixels) assert(fclose(pixels)==0);
    printf("PASS %d duty + %d radio 512px pages, %d+%d glyphs, %d symbols, 42px tiles, 16 opacity levels, BC7 and bounds\n",
           DUTY_SHEETS,RADIO_SHEETS,DUTY_GLYPHS,RADIO_GLYPHS,DUTY_SYMBOLS);
    return 0;
}
