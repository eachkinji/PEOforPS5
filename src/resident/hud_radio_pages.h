/* Rebuild one strip directly in its final BC7 buffer. Both font packs
 * share this layout. No second full-size alpha image is staged. */
#pragma once
#include <stdint.h>
#include "peo_hud_assets.h"
#include "hud_radio_font.h"

typedef struct HudTexture {
    uint32_t header[32];
    uint64_t blocks[16384][2];
} HudTexture;

_Static_assert(sizeof(radio_alpha[0]) == PEO_ASSET_MASK_BYTES, "Caption mask size");
_Static_assert(sizeof(HudTexture) == PEO_ASSET_FONT_DDS_BYTES, "Caption DDS layout");

static int radio_expand_strip(HudTexture *dds, const uint8_t *packed, unsigned part) {
    static const uint32_t header[32] = {
        0x20534444U, 124, 0x81007, 512, 512, 262144, 0, 1,
        [19]=32, [20]=4, [21]=0x20374342U, [27]=0x1000
    };
    if (!dds || !packed || part >= 3) return 0;
    /* Each strip starts with its encoded length. The first two hold 43
     * rows of 128 blocks. The final strip holds the remaining 42 rows. */
    unsigned size=packed[0] | ((unsigned)packed[1] << 8);
    if (!size || size > PEO_ASSET_MASK_PART-2) return 0;
    const uint8_t *p=packed+2, *end=p+size;
    unsigned first=part*43U*128U, last=part==2 ? 16384U : first+43U*128U;
    if (!part) for (unsigned i=0; i<32; ++i) dds->header[i]=header[i];
    /* Store the unpacked selectors in the upper half of their destination.
     * Read eight bytes before emitting sixteen, so no unread byte is lost. */
    uint8_t *src=(uint8_t *)dds+128U+first*16U+(last-first)*8U;
    unsigned used=0, limit=(last-first)*8U;
    while (p<end) {
        unsigned tag=*p++, n=(tag&127U)+1U;
        if (n > limit-used) return 0;
        if (tag & 128U) {
            if (p==end) return 0;
            uint8_t fill=*p++;
            for (unsigned i=0;i<n;++i) src[used++]=fill;
        } else {
            if (n > (unsigned)(end-p)) return 0;
            for (unsigned i=0;i<n;++i) src[used++]=*p++;
        }
    }
    if (used!=limit) return 0;
    for (unsigned b=first; b<last; ++b, src+=8) {
        uint64_t indices;
        __builtin_memcpy(&indices,src,sizeof(indices));
        /* Mode 6. The anchor has three bits. Reverse endpoints and indices
         * if its high bit is set. Bit 64 holds endpoint one's P-bit. */
        int flip=(indices & 8U) != 0;
        if (flip) indices=~indices;
        dds->blocks[b][0]=flip ? 0x80ffffffffffffc0ULL : 0x7f01ffffffffffc0ULL;
        dds->blocks[b][1]=(indices & ~15ULL) | ((indices & 7U)<<1) | (unsigned)!flip;
    }
    return 1;
}
