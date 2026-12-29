#pragma once
#include <stdint.h>
#include "peo_radio.h"

/* The first six pages are 256px DDS images. Each 512px font page is
 * transported as three independently encoded 4-bit alpha strips. */
enum {
    PEO_ASSET_HUD = 0, PEO_ASSET_CAMERA = 1, PEO_ASSET_BADGE = 2,
    PEO_ASSET_DUTY = 6, PEO_ASSET_RADIO = 11, PEO_ASSET_COUNT = 36,
    PEO_ASSET_DDS_BYTES = 65664, PEO_ASSET_FONT_DDS_BYTES = 262272,
    PEO_ASSET_PART_BYTES = PEO_ASSET_DDS_BYTES / 2,
    PEO_ASSET_MASK_PART = 32768, PEO_ASSET_MASK_BYTES = 3 * PEO_ASSET_MASK_PART
};

static inline unsigned peo_dds_side(const uint8_t *dds) {
    /* These fixed-size textures are generated with equal width/height. */
    return dds && dds[13] == 2 && dds[17] == 2 ? 512U : 256U;
}

static inline unsigned peo_dds_bytes(const uint8_t *dds) {
    return peo_dds_side(dds) == 512 ? PEO_ASSET_FONT_DDS_BYTES : PEO_ASSET_DDS_BYTES;
}

static inline uint32_t peo_asset_size(unsigned page) {
    return page < PEO_ASSET_DUTY ? PEO_ASSET_DDS_BYTES :
           page < PEO_ASSET_COUNT ? PEO_ASSET_MASK_BYTES : 0;
}

/* Six-bit page number, two-bit strip and a nonzero generation. */
static inline unsigned peo_asset_page(uint32_t ticket) { return (ticket >> 2) & 63U; }
static inline unsigned peo_asset_part_size(uint32_t ticket) {
    if (!(ticket >> 8)) return 0;
    unsigned size = peo_asset_size(peo_asset_page(ticket));
    if (size == PEO_ASSET_DDS_BYTES && (ticket & 3U) < 2) return PEO_ASSET_PART_BYTES;
    if (size == PEO_ASSET_MASK_BYTES && (ticket & 3U) < 3) return PEO_ASSET_MASK_PART;
    return 0;
}

typedef struct PeoHudChunk {
    uint32_t begin;
    uint32_t words[PEO_ASSET_PART_BYTES / 4];
    uint32_t end;
} PeoHudChunk;

/* Caption-only updates use just the prefix. A sheet response repeats the
 * latest caption serial so that it cannot restart a subtitle timer. */
typedef struct PeoHudUpdate {
    PeoRadioFrame captions;
    PeoHudChunk asset;
} PeoHudUpdate;
