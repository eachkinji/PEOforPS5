/* Only world queries are available. This detector cannot dispatch or draw. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "crime_traffic.h"
#include "law_events.h"

static int hit;
static unsigned actors[] = {0, 1, 2, 3};
void *peo_memset(void *p, int c, size_t n) { return memset(p, c, n); }
int peo_law_eligible(const PeoPedSnap *p) { return p->slot == 1; }
int peo_law_report_pending(PeoEntityRef ref) { return 0; }
int peo_is_virtual_anchor_slot(uint32_t slot) { return 0; }
int peo_ent_exists(PeoEntityRef ref) { return ref.lo > 0 && ref.lo < 4; }
void *peo_resolve_entity_ref(const PeoEntityRef *ref) { return &actors[ref->lo]; }
uint32_t peo_entity_slot(void *p) { return *(unsigned *)p; }
int peo_ent_is_dead(PeoEntityRef ref) { return 0; }
int peo_ped_is_human(PeoEntityRef ref) { return ref.lo <= 2; }
int peo_veh_is_police_ptr(void *v, PeoEntityRef ref) { return 0; }
int peo_find_police_vehicles(PeoVec3 pos, float radius, PeoEntityRef *out, int capacity) { return 0; }
PeoVec3 peo_ent_coords(PeoEntityRef ref) { return (PeoVec3){0}; }
int peo_ped_is_in_any_vehicle(PeoEntityRef ref) { return ref.lo == 1; }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef ref) { return (PeoEntityRef){3,1}; }
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef v, int seat) {
    assert(v.lo == 3 && seat == -1);
    return (PeoEntityRef){1,1};
}
float peo_ent_speed(PeoEntityRef ref) { return 8.f; }
int peo_ent_damaged_by(PeoEntityRef victim, PeoEntityRef attacker) {
    assert(victim.lo == 2 && attacker.lo == 3);
    return hit;
}

int main(void) {
    PeoFrameCtx f = {.player_valid=1, .ped_count=2, .peds={
        {.ref={1,1}, .ptr=&actors[1], .slot=1, .in_vehicle=1},
        {.ref={2,1}, .ptr=&actors[2], .slot=2}}};
    CrimeImpact out[CRIME_TRAFFIC_MAX_IMPACTS];
    for (int i = 0; i < 3; ++i) {
        hit = 0;
        f.now_ms += 50;
        assert(!crime_traffic_scan(&f, 1, out));
        if (i == 1) crime_traffic_reset();
        f.now_ms += (i == 2 ? 351 : 50);
        hit = 1;
        assert(crime_traffic_scan(&f, 1, out) == (unsigned)(i == 0));
        if (!i) assert(out[0].driver == &f.peds[0] && out[0].victim == &f.peds[1] && out[0].vehicle.lo == 3);
        f.now_ms += 50;
        assert(!crime_traffic_scan(&f, 1, out));
    }
    puts("PASS independent traffic detector, single impact, reset and gap");
}
