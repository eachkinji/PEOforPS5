#pragma once
#include "game_api.h"

/* Only populated by a fresh unobstructed sample. No stale pointer or
 * previously valid bone can carry an attachment across a missed frame. */
typedef struct BodycamAnchor {
    PeoVec3 offset;     /* metres in the wearer's heading frame */
    int bone, position;
} BodycamAnchor;

/* A pose is published only after revalidating its officer. The shared camera
 * controller owns input, HUD, and the one script camera for both tools. */
typedef struct BodycamView {
    PeoVec3 pos, rotation;  /* world coordinates, radians */
    uint32_t slot, index, count, elapsed_s;
    uint64_t model;
    int in_vehicle, dead;
    BodycamAnchor anchor;
    PeoPedSnap direct; /* Reacquired by ref + slot outside the current scan. */
    const PeoPedSnap *officer; /* Only valid in the current frame. Never retain. */
} BodycamView;

void bodycam_reset(void);
void bodycam_set_mount(int position);
int bodycam_count(const PeoFrameCtx *ctx);
int bodycam_view(const PeoFrameCtx *ctx, uint32_t now, int direction, BodycamView *out);
