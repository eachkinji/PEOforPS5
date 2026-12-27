#pragma once

/* Calendar fields from the game world. The display month is 1..12. */
typedef struct PeoWorldClock {
    unsigned year, month, day, hour, minute, second;
} PeoWorldClock;

/* Script thread only. Invalid or inconsistent readings clear the output. */
int peo_world_clock(PeoWorldClock *out);
