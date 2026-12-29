#pragma once
#include "game_api.h"
#include "peo_callout.h"

/* Script-thread only. A scene supplies world behaviour; LAW owns every case. */
#define PEO_SCENE_CAP 4
void callout_scene_select(unsigned index);
int callout_scene_available(void);
int callout_scene_live(void);
/* Across the entire pool, independent of the selected dispatch record.
 * Occupancy includes actors still held by cleanup. Observation requires
 * fresh evidence and a current identity, never merely a matching offer. */
int callout_scene_has_actor(PeoEntityRef ref);
/* Read-only shootout membership, scoped to one frame. Returns the 1-based
 * scene slot, never a LAW incident or an identifier for persistent UI. */
uint8_t callout_scene_radio(const PeoPedSnap *p, uint8_t *faction, uint8_t *attending);
int callout_scene_observation(const PeoFrameCtx *ctx, PeoEntityRef ref);
/* Called only for a fresh collision from crime_traffic_scan. No report here. */
void callout_scene_impact(const PeoFrameCtx *ctx, PeoEntityRef driver, PeoEntityRef vehicle);
int callout_scene_start(const PeoFrameCtx *ctx, int id, PeoVec3 near, uint32_t seed);
/* Zero when no pursuit is available. Key identifies the nearest eligible case. */
uint32_t callout_scene_join_key(const PeoFrameCtx *ctx);
/* Attendance controls local guidance only. A finding is tied to the original actor. */
void callout_scene_attending(int accepted);
int callout_scene_finding(PeoEntityRef ref);
/* 0 preparing, 1 active, 2 cleared (crash/firefight), -1 unavailable or lost. */
int callout_scene_tick(const PeoFrameCtx *ctx, PeoEntityRef controlled);
void callout_scene_reset(const PeoFrameCtx *ctx);
void callout_scene_drain(const PeoFrameCtx *ctx);
PeoEntityRef callout_scene_target(void);
/* Original verified driver's car for a record check, also after alighting. */
PeoEntityRef callout_scene_vehicle(PeoEntityRef ref);
PeoVec3 callout_scene_point(void);
int callout_scene_member(PeoEntityRef ref);
int callout_scene_suspect(PeoEntityRef ref);
