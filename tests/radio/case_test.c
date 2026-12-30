#include <assert.h>
#include <stdio.h>
#include "radio_case.h"

static PeoFrameCtx world;
static PeoDutyCase reports[PEO_MAX_SCANNED_PEDS + 1];
static uint32_t scenes[PEO_MAX_SCANNED_PEDS + 1];
static int32_t laws[PEO_MAX_SCANNED_PEDS + 1];
static uint8_t sites[PEO_MAX_SCANNED_PEDS + 1], factions[PEO_MAX_SCANNED_PEDS + 1];
static uint32_t assigned_slot, attended_site, external_slot;
static PeoEntityRef subject;

int peo_law_duty_case(const PeoPedSnap *p, PeoDutyCase *out) {
    *out = reports[p->slot];
    return out->reported_ms != 0;
}

uint32_t crime_group_radio(const PeoPedSnap *p, uint8_t *faction) {
    *faction = sites[p->slot] ? 0 : factions[p->slot];
    return scenes[p->slot];
}
uint8_t callout_scene_radio(const PeoPedSnap *p, uint8_t *faction, uint8_t *attending) {
    *faction = sites[p->slot] ? factions[p->slot] : 0;
    *attending = attended_site && sites[p->slot] == attended_site;
    return sites[p->slot];
}
int mod_duty_radio_subject(const PeoPedSnap *p, const PeoDutyCase *c) { return peo_ref_equal(subject,p->ref); }
const PeoCalloutInfo *mod_callouts_actor(PeoEntityRef ref, uint32_t slot) {
    static PeoCalloutInfo result;
    result.accepted = assigned_slot && slot == assigned_slot;
    return &result;
}
int mod_npc_crime_external(const PeoFrameCtx *ctx, int i, uint8_t *stars, uint8_t *visible) {
    const PeoPedSnap *p = &ctx->peds[i];
    if (!external_slot || p->slot != external_slot) return 0;
    *stars = p->wanted_level;
    *visible = 0;
    return 1;
}
int peo_ped_is_in_any_vehicle(PeoEntityRef ref) { assert(peo_ref_equal(world.player_ref,ref)); return 1; }
int32_t patrol_progress_native_case(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    assert(ctx == &world);
    return laws[p->slot];
}

static void reset(int n) {
    world = (PeoFrameCtx){.player_valid = 1, .player_ref = {500, 1}, .now_ms = 1000, .ped_count = n};
    assigned_slot = attended_site = external_slot = 0;
    subject = (PeoEntityRef){0};
    for (int i = 0; i < n; ++i) {
        uint32_t slot = i + 1;
        world.peds[i] = (PeoPedSnap){.ptr = &reports[slot], .slot = slot, .ref = {slot, 1},
            .wanted_level = 2, .incident_id = 100 + slot};
        reports[slot] = (PeoDutyCase){.incident = 100 + slot, .crime = slot, .stars = 2,
            .reported_ms = slot, .visible = 1, .last_sight_ms = 50 + slot};
        laws[slot] = -1;
        sites[slot] = factions[slot] = scenes[slot] = 0;
    }
}

int main(void) {
    PeoRadioCase card;
    reset(5);
    scenes[1] = 102; /* Same value as another person's C4A and a third's LAW. */
    laws[3] = 102;
    radio_case_snapshot(&world, &card, 0);
    assert(card.groups == 5 && card.count == 1 && card.people[0].slot == 5 && !card.people[1].slot);
    assert(!card.assigned && card.key == 105 && card.other_count == 2 && card.other_stars[1] == 4);
    assert(card.other[0].key == 104 && card.other[1].key == 103);
    radio_case_snapshot(&world,&card,104);
    assert(card.key==104 && card.other[0].key==105);
    reports[4].custody=1;
    radio_case_snapshot(&world,&card,104);
    assert(card.key==105);
    reports[4].custody=0;
    /* The same LAW response cannot pull a different PEO incident into
     * this group, even through a later member and a valid native ID 0. */
    scenes[3] = 102;
    laws[2] = laws[3] = 0;
    world.peds[2].in_vehicle = 1;
    radio_case_snapshot(&world, &card, 0);
    assert(card.groups == 4 && card.count == 2 && card.scene == 102);
    assert(card.people[0].slot == 1 && card.people[1].slot == 3);
    assert(card.people[0].in_vehicle == 1 && card.people[1].in_vehicle == 2);
    assert(card.people[1].last_sight_ms == 53 && card.people[1].incident == 103);
    PeoPedSnap tmp = world.peds[0];
    world.peds[0] = world.peds[2];
    world.peds[2] = tmp;
    reports[3].visible = 0;
    reports[3].stars = 5;
    radio_case_snapshot(&world, &card, 0);
    assert(card.people[0].slot == 1 && card.people[1].slot == 3 && !card.people[1].in_vehicle);
    reports[1].custody = reports[2].custody = reports[3].custody = 1;
    radio_case_snapshot(&world, &card, 0);
    assert(card.count == 1 && card.groups == 4 && card.people[0].slot == 5);

    reset(6);
    world.peds[1].incident_id = reports[2].incident = reports[1].incident;
    laws[3] = laws[4] = 7;
    scenes[3] = 4;
    scenes[4] = 5;
    reports[3].reported_ms = reports[4].reported_ms;
    radio_case_snapshot(&world, &card, 0);
    assert(card.groups == 5 && card.count == 2 && !card.scene);
    assert(card.people[0].slot == 1 && card.people[1].slot == 2);
    world.player_on_duty=1;
    subject=world.peds[2].ref;
    radio_case_snapshot(&world,&card,0);
    assert(card.assigned && card.count==1 && card.people[0].slot==3 && card.scene==4);
    ++world.peds[2].incident_id; /* slot reused since the report */
    world.peds[3].is_dead = 1;
    world.peds[4] = world.peds[0];
    world.peds[5].ref = world.player_ref;
    reports[1].custody = 1;
    radio_case_snapshot(&world, &card, 0);
    assert(card.groups == 1 && card.count == 2 && !card.people[0].in_vehicle);
    world.peds[0].is_cop = 1;
    reports[2].reported_ms = 0; /* report closed */
    world.peds[4].incident_id = reports[1].incident = PEO_INCIDENT_NONE;
    radio_case_snapshot(&world, &card, 0);
    assert(!card.groups && !card.count && !card.people[0].slot);

    reset(PEO_MAX_SCANNED_PEDS);
    for (int i = 1; i <= PEO_MAX_SCANNED_PEDS; ++i) scenes[i] = 55;
    reports[2].reported_ms = UINT32_MAX - 50;
    radio_case_snapshot(&world, &card, 0);
    assert(card.count == PEO_MAX_SCANNED_PEDS && card.groups == 1 && card.people[0].slot == 2);
    assert(card.people[1].slot == 1);
    for (int i = 2; i < PEO_MAX_SCANNED_PEDS; ++i) assert(card.people[i].slot == (unsigned)i+1);
    world.mission_suspended = 1;
    radio_case_snapshot(&world, &card, 0);
    assert(!card.count && !card.groups && !card.scene);
    reset(16);
    for (int i=1; i<=14; ++i) {
        sites[i]=2;
        factions[i]=i<=8 ? 5 : 1;
    }
    reports[15].custody = 1;
    reports[16].stars = 5;
    world.player_on_duty = 1;
    radio_case_snapshot(&world, &card, 0);
    assert(card.count == 14 && card.sides == 2 && card.key == 101 && card.groups == 3);
    assert(card.faction[0] == 5 && card.faction[13] == 1 && !card.assigned);
    assert(card.other[0].active == 1 && card.other[1].held == 1 && card.other_stars[4] == 1);
    assert(!card.other_stars[1] && card.other[0].crime == 16);
    attended_site = 2;
    factions[11] = 0;
    radio_case_snapshot(&world, &card, 0);
    assert(card.assigned && !card.sides && card.count == 14);
    factions[11] = 3;
    radio_case_snapshot(&world, &card, 0);
    assert(!card.sides);
    subject = world.peds[15].ref;
    radio_case_snapshot(&world, &card, 0);
    assert(card.assigned && card.key == 116 && card.count == 1 && card.other_stars[1] == 14);
    assert(card.other[0].key == 101 && card.other[0].active == 14);
    attended_site = 0;
    subject = (PeoEntityRef){0};
    assigned_slot = 16;
    radio_case_snapshot(&world, &card, 0);
    assert(card.key == 116 && card.assigned);
    world.player_on_duty = 0;
    radio_case_snapshot(&world, &card, 0);
    assert(!card.assigned && card.key == 101);
    world.player_wanted_level=4;
    radio_case_snapshot(&world, &card, 0);
    assert(card.player_wanted==4 && card.player_vehicle && !card.count && card.groups>1 && !card.key);
    assert(!card.other_count && !card.assigned && !card.other_stars[4]);
    world.peds[3].is_player=1;
    world.peds[3].ref=world.player_ref;
    radio_case_snapshot(&world,&card,0);
    assert(card.key==104 && !card.player_vehicle && !card.count && card.groups>1);
    for (int i=0;i<world.ped_count;++i) world.peds[i].incident_id=104;
    radio_case_snapshot(&world,&card,0);
    assert(card.key==104 && card.groups<=1 && !card.count);
    world.peds[0].incident_id=105;
    world.peds[0].is_cuffed=1;
    radio_case_snapshot(&world,&card,0);
    assert(card.groups<=1);
    world.ped_count=0;
    radio_case_snapshot(&world,&card,0);
    assert(card.player_wanted==4 && !card.key && card.groups<=1);
    reset(2);
    reports[2].reported_ms=0;
    external_slot=2;
    radio_case_snapshot(&world,&card,0);
    assert(card.count==1 && card.key==101 && card.other_count==1 && card.other_stars[1]==1);
    assert(card.other[0].key==102 && !card.other[0].crime);
    world.now_ms=7;
    reports[1].reported_ms=UINT32_MAX-16;
    radio_case_snapshot(&world,&card,0);
    assert(card.key==101 && !card.other[0].crime);
    laws[1]=laws[2]=0;
    radio_case_snapshot(&world,&card,0);
    assert(card.key==101 && card.count==2 && card.people[0].slot==1 && !card.people[1].visible);
    reset(3);
    laws[1]=laws[2]=laws[3]=0;
    reports[2].reported_ms=0;
    external_slot=2;
    radio_case_snapshot(&world,&card,101);
    assert(card.key==101 && card.count==1 && card.groups==3);

    /* Killed suspects stay in an active case roster (even after corpse despawn)
     * and remain on the displayed primary card for its closing transition. */
    world.mission_suspended = 1;
    radio_case_snapshot(&world, &card, 0);
    reset(3);
    scenes[1] = scenes[2] = scenes[3] = 77;
    world.player_on_duty = 1;
    subject = world.peds[0].ref;
    radio_case_snapshot(&world, &card, 0);
    assert(card.count == 3 && card.key == 101 && card.assigned);
    /* Lead suspect (slot 1) is shot dead and C4A cleared; slot 2 is cuffed; slot 3 flees. */
    world.now_ms += 250;
    world.peds[0].is_dead = 1;
    world.peds[0].wanted_level = 0;
    world.peds[0].incident_id = PEO_INCIDENT_NONE;
    reports[1].reported_ms = 0;
    reports[2].custody = 1;
    subject = (PeoEntityRef){0};
    radio_case_snapshot(&world, &card, 101);
    assert(card.count == 3 && card.key == 101 && card.groups == 1);
    assert(card.people[0].slot == 1 && card.people[0].killed == 1 && !card.people[0].custody);
    assert(card.people[1].slot == 2 && card.people[1].custody == 1 && !card.people[1].killed);
    assert(card.people[2].slot == 3 && !card.people[2].custody && !card.people[2].killed);
    /* Corpse of slot 1 despawns from ped pool while slot 3 is still active -> slot 1 stays in roster! */
    world.now_ms += 5000;
    world.peds[0] = world.peds[1];
    world.peds[1] = world.peds[2];
    world.ped_count = 2;
    radio_case_snapshot(&world, &card, 101);
    assert(card.count == 3 && card.key == 101 && card.people[0].slot == 1 && card.people[0].killed == 1);
    /* Remaining suspects are all killed (cuffed slot 2 leaves pool, slot 3 shot dead) -> closing hold. */
    world.now_ms += 250;
    world.peds[0] = world.peds[1];
    world.ped_count = 1;
    world.peds[0].is_dead = 1;
    world.peds[0].wanted_level = 0;
    world.peds[0].incident_id = PEO_INCIDENT_NONE;
    reports[3].reported_ms = 0;
    radio_case_snapshot(&world, &card, 101);
    assert(card.count == 2 && card.key == 101 && card.assigned);
    assert(card.people[0].killed == 1 && card.people[1].killed == 1);
    /* After RADIO_CLOSE_HOLD_MS expires, all-dead finished case is garbage-collected. */
    world.now_ms += RADIO_CLOSE_HOLD_MS + 100U;
    radio_case_snapshot(&world, &card, 101);
    assert(!card.count && !card.groups);

    puts("PASS radio case identity, active duty, player priority, verified factions, killed roster and separate case counts");
    return 0;
}
