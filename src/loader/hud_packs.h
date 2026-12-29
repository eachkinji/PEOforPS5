#pragma once
#include <stddef.h>
#include <stdint.h>
#include "peo_hud_assets.h"

typedef struct PeoPackReport {
    unsigned installed, unchanged, failed;
} PeoPackReport;

/* dir is the assets directory. Its parent must already exist. */
PeoPackReport peo_packs_install(const char *dir);

/* 1 = verified disk page, 2 = bundled fallback, 0 = invalid arguments. */
int peo_pack_read(const char *dir, unsigned page, uint8_t *out, size_t capacity);

typedef struct PeoPackReader {
    uint32_t first;
    uint8_t data[PEO_ASSET_MASK_BYTES];
} PeoPackReader;

/* Fixed-size replies use the HUD's existing display channel, never a file path. */
int peo_pack_reply(PeoPackReader *reader, const char *dir, uint32_t ticket, PeoHudChunk *out);
