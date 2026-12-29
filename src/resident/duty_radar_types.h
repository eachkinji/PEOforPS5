/* Value-only snapshot shared by the patrol instrument and the car terminal.
 * A simulated plate is a display label, never a case or driver identity. */
#pragma once
#include <stdint.h>

typedef struct {
    int present, kmh, meters;
    uint32_t plate;
    int checked, stolen, expired;
} DutyRadarTarget;

typedef struct {
    int active, locked, lost, own_kmh;  /* locked: 0 free, 1 front, 2 rear */
    DutyRadarTarget front, rear;
} DutyRadarView;

static inline void duty_radar_plate_text(char out[10], uint32_t plate) {
    out[0]='L'; out[1]='E'; out[2]='-';
    int valid=plate>=100000 && plate<=999999;
    for (int i=8;i>=3;--i) {
        out[i]=valid ? (char)('0'+plate%10) : '-';
        plate/=10;
    }
    out[9]=0;
}
