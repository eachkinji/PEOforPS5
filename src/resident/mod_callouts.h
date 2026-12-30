#pragma once
#include "game_api.h"

/* The script thread owns the world. These records identify already active
 * incidents. A patrol token and a native LAW incident are separate IDs. */
typedef struct {
    int id, stage, site, accepted, resolved, finding;
    uint32_t serial, seed, slot, seen_ms;
    PeoEntityRef target, vehicle;
    PeoVec3 point, last_seen;
    uint8_t noticed, declined, attended, preset;
} PeoCalloutInfo;

void mod_callouts_reset(const PeoFrameCtx *ctx);
void mod_callouts_tick(const PeoFrameCtx *ctx);
void mod_callouts_publish(const PeoFrameCtx *ctx, PeoPhoneState *out);
/* All lookups return an empty record on a miss. Never cache across ticks. */
const PeoCalloutInfo *mod_callouts_actor(PeoEntityRef ref, uint32_t slot);
const PeoCalloutInfo *mod_callouts_find(uint32_t serial);
const PeoCalloutInfo *mod_callouts_candidate(const PeoFrameCtx *ctx, int tactical);
int mod_callouts_member(PeoEntityRef ref);
void mod_callouts_impact(const PeoFrameCtx *ctx, PeoEntityRef driver, PeoEntityRef vehicle);
uint32_t mod_callouts_group(PeoEntityRef ref);
int mod_callouts_observation(const PeoFrameCtx *ctx, PeoEntityRef ref);
uint32_t mod_callouts_plate_crime(const PeoFrameCtx *ctx, const PeoPedSnap *p, int *stars);
/* Participation controls markers and credit only. No spawn API is exposed. */
int mod_callouts_reply(const PeoFrameCtx *ctx, uint32_t serial, int accept);
void mod_callouts_detach(void);
void mod_callouts_complete(const PeoFrameCtx *ctx, uint32_t serial);
int mod_callouts_opponent(PeoEntityRef ref);
/* 上岗瞬间提前预设追逐警情，保证切到警察身上即刻有活跃追捕可投入。 */
int mod_callouts_preset_pursuit(const PeoFrameCtx *ctx, PeoVec3 near_pos);
