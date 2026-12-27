/* The scripted game clock uses 0..11 for months. No host time or timezone
 * participates in these samples. Rolling the fixture during a call simulates
 * a midnight transition between individual getters. */
static struct {
    PeoWorldClock raw;
    unsigned active, reads, jumps;
} clock_fixture;

static unsigned world_clock_getter(uint32_t rva) {
    ++clock_fixture.reads;
    PeoWorldClock *raw = &clock_fixture.raw;
    switch (rva) {
    case NAT_CLOCK_GET_CLOCK_YEAR: return raw->year;
    case NAT_CLOCK_GET_CLOCK_MONTH: return raw->month;
    case NAT_CLOCK_GET_CLOCK_DAY_OF_MONTH: return raw->day;
    case NAT_CLOCK_GET_CLOCK_HOURS: return raw->hour;
    case NAT_CLOCK_GET_CLOCK_MINUTES: return raw->minute;
    case NAT_CLOCK_GET_CLOCK_SECONDS:
        if (clock_fixture.jumps && clock_fixture.reads % 7 == 0) {
            --clock_fixture.jumps;
            *raw = (PeoWorldClock){2026, 0, 1, 0, 0, (raw->second + 1U) % 60U};
        }
        return raw->second;
    default: assert(0); return 0;
    }
}

static void test_world_clock(void) {
    PeoWorldClock v;
    clock_fixture.active = 1;
    assert(!peo_world_clock(NULL) && !clock_fixture.reads);
    clock_fixture.raw = (PeoWorldClock){2025, 11, 31, 23, 59, 59};
    assert(peo_world_clock(&v) && clock_fixture.reads == 7);
    assert(v.year == 2025 && v.month == 12 && v.day == 31 && v.hour == 23 && v.minute == 59 && v.second == 59);
    clock_fixture.jumps = 1;
    assert(peo_world_clock(&v) && clock_fixture.reads == 21);
    assert(v.year == 2026 && v.month == 1 && v.day == 1 && !v.hour && !v.minute && !v.second);
    assert(peo_world_clock(&v) && !v.second); /* frozen */
    clock_fixture.jumps = 2;
    assert(!peo_world_clock(&v) && clock_fixture.reads == 42 && !v.year && !v.month);
    clock_fixture.raw = (PeoWorldClock){2000, 1, 29, 4, 6, 9};
    assert(peo_world_clock(&v) && v.month == 2 && v.day == 29 && v.hour == 4 && v.minute == 6 && v.second == 9);
    static const PeoWorldClock invalid[] = {
        {2100,1,29,0,0,0}, {2025,1,29,0,0,0}, {2025,3,31,0,0,0}, {2025,0,0,0,0,0},
        {2025,12,1,0,0,0}, {0,0,1,0,0,0}, {2025,0,1,24,0,0}, {2025,0,1,0,60,0},
        {2025,0,1,0,0,60}, {2025,UINT32_MAX,31,0,0,0}
    };
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        clock_fixture.raw = invalid[i];
        v = (PeoWorldClock){2025,1,15,3,4,5};
        assert(!peo_world_clock(&v) && !v.year && !v.month && !v.day && !v.hour && !v.minute && !v.second);
    }
    clock_fixture.active = 0;
    puts("PASS native world clock, zero-based months, freeze, midnight retry, bounded errors and invalid dates");
}
