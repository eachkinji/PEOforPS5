/* Script-thread copy of completed checks. Never carry game pointers,
 * profiles, hidden allegations or untested values to the renderer. */
#pragma once

typedef struct {
    int active, token;
    unsigned tests, facts, number, plate, expired, bac, positive;
} DutyDocumentView;
