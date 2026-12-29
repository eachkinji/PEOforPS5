/* Presentation snapshot. No entity handles, pointers into telemetry or UI commands. */
#pragma once
#include <stdint.h>
#include "duty_shift_types.h"
#include "duty_document_types.h"
#include "duty_radar_types.h"

enum DispatchMode {
    DM_PATROL, DM_OFFER, DM_ROUTE, DM_SCENE, DM_CHASE, DM_STOP, DM_CUSTODY,
    DM_SEARCH, DM_BUSY
};
enum { MDT_CASES, MDT_RECORDS, MDT_CARS, MDT_BACKUP, MDT_TRAFFIC, MDT_SHIFT, MDT_TABS };
typedef struct {
    int open, tab;
    char title[64], detail[4][88], action[64];
} DutyMdtView;

enum { DUTY_WINDOW = 7, DUTY_LINE = 112 };
typedef struct {
    char name[DUTY_LINE], value[56];
    uint8_t disabled;
    char section[32];
} DutyMenuLine;

typedef struct {
    int open, index, total, start, count, english, cases;
    char title[68], subtitle[DUTY_LINE], help[DUTY_LINE];
    DutyMenuLine row[DUTY_WINDOW];
    int active, offer, danger, progress, hidden, busy;
    char identity[64], clock[12], code[20], title_hud[DUTY_LINE], range[56];
    char task[DUTY_LINE], status[DUTY_LINE], hint[DUTY_LINE];
    char notice[DUTY_LINE];
    int error;
    int mode, radio_count, radio_life, document_open;
    char agency[24], phase[36], radio[2][80];
    DutyShiftView shift;
    DutyRadarView radar;
    DutyDocumentView document;
    DutyMdtView mdt;
} DutyDisplay;

void mod_hud_gfx_panel(const DutyDisplay *view);
/* No action on an unseen menu if the texture pool / sprite queue is full. */
int mod_hud_gfx_panel_visible(void);
