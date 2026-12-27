#pragma once
#include "game_api.h"

typedef struct VehicleLook {
    float pan, tilt, zoom, dt; /* normalized stick / triggers, seconds */
} VehicleLook;

typedef struct VehicleView {
    PeoVec3 pos, rotation;
    float fov;
    uint64_t officer_model;
    uint32_t slot, index, count, elapsed_s;
    unsigned speed_kmh, zoom_x10;
} VehicleView;

void vehicle_cam_reset(void);
/* Each group remembers its own live channel. No entity pointer is retained. */
int vehicle_cam_view(const PeoFrameCtx *ctx, uint32_t now, int air, int step, int entering,
                     VehicleLook look, VehicleView *out);
