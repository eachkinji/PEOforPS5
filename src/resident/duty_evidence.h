/* Per-person simulation. No native writes, dispatch or custody side effects. */
#pragma once
#include "game_api.h"
#include "peo_evidence.h"
#include "duty_document_types.h"

typedef struct DutyFinding {
    unsigned number, bac, positive, facts, fee;
} DutyFinding;

void duty_evidence_reset(void);
void duty_evidence_begin(const PeoFrameCtx *ctx, const PeoPedSnap *p, int id, uint32_t seed);
int  duty_evidence_matches(PeoEntityRef ref);
int  duty_evidence_subject(const PeoPedSnap *p);
void duty_evidence_scene(const PeoPedSnap *p, int id);
void duty_evidence_tick(const PeoFrameCtx *ctx, const PeoPedSnap *p);
void duty_evidence_publish(PeoEntityRef ref, int32_t *v);
int  duty_evidence_document(const PeoPedSnap *p, DutyDocumentView *out);
uint32_t duty_evidence_crime(PeoEntityRef ref, int *stars);
int  duty_evidence_verdict(PeoEntityRef ref);
int  duty_evidence_stress(PeoEntityRef ref);
/* Read-only simulated plate. Unknown vehicles do not allocate a file. */
uint32_t duty_evidence_plate_view(PeoEntityRef car, int *checked, int *stolen, int *expired);

/* Only called after duty_field has checked the live actor, reach and custody. */
void duty_evidence_confirm(PeoEntityRef ref, uint32_t incident);
int  duty_evidence_driver(PeoEntityRef ref, PeoEntityRef car);
int  duty_evidence_check(PeoEntityRef ref, unsigned test, int weapon, DutyFinding *out);
int  duty_evidence_ticket(PeoEntityRef ref, DutyFinding *out);
int  duty_evidence_close(PeoEntityRef ref, int result);
int  duty_evidence_resists(PeoEntityRef ref, int stopped, int force);
void duty_evidence_fled(PeoEntityRef ref);
