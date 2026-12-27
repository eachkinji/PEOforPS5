#pragma once
#include <stdint.h>
#include "peo_gang_weapons.h"
#include "peo_gang_phase.h"
#include "peo_gang_factions.h"

/* Duty is a view of existing individual cases. No object pointers or entity
 * handles are exported. Commands carry the opaque token the player saw. */
#define PEO_DUTY_MAX 8
enum PeoDutyReason { DUTY_OK, DUTY_UNAVAILABLE, DUTY_WANTED, DUTY_GANG, DUTY_CALL, DUTY_PLAYER_CASE };
enum PeoDutyState { DUTY_PENDING, DUTY_VISIBLE, DUTY_SEARCH, DUTY_CUSTODY };
enum PeoDutySupport {
    DUTY_NONE, DUTY_REQUESTED, DUTY_APPROACHING, DUTY_ARRIVED, DUTY_LOST, DUTY_INITIAL
};
enum PeoDutyColumn {
    DUTY_TOKEN, DUTY_STARS, DUTY_KIND, DUTY_METERS, DUTY_BEARING, DUTY_STATE, DUTY_SUPPORT,
    DUTY_STRIDE
};
#define PH_DUTY_AT(i, column) (PH_DUTY_ROWS + (int)(i) * DUTY_STRIDE + (column))

enum PeoRandomMode { PEO_RANDOM_OFF, PEO_RANDOM_OBSERVE, PEO_RANDOM_MELEE };
enum PeoRandomStatus {
    PEO_RANDOM_DISABLED, PEO_RANDOM_WAIT, PEO_RANDOM_SCAN, PEO_RANDOM_PREPARE,
    PEO_RANDOM_ATTEMPT, PEO_RANDOM_WITNESSED
};

/* Values are also the PH_BODYCAM_START argument. Old phones send zero. */
enum PeoBodycamMount {
    PEO_BODYCAM_CHEST = 0, PEO_BODYCAM_LEFT_CHEST, PEO_BODYCAM_LEFT, PEO_BODYCAM_EYES,
    PEO_BODYCAM_MOUNTS
};
/* A v1.35.0 request (0..3) still selects the same mount with effects on. */
enum { PEO_BODYCAM_FX_OFF = 4, PEO_BODYCAM_OPTIONS = 8 };
_Static_assert(PEO_BODYCAM_MOUNTS == 4, "two low bits carry the mount");
enum PeoCameraState { PEO_CAMERA_READY, PEO_CAMERA_BUSY, PEO_CAMERA_ON_FOOT, PEO_CAMERA_NO_PAD };

/* The four phone apps and the resident use the same indices and absolute values.
 * PH_GANG_CANCEL takes the order ID. PH_GANG_CALL, PH_PHOTO_POLICE and
 * PH_PHOTO_GANG are retired (target selection now runs in native WAiNK).
 * PH_DUTY_SET takes the published key, other duty actions take a case token.
 * Remaining buttons take zero. Reinforcement cap 255 means unlimited. */
enum PeoPhoneField {
    PH_STARS, PH_CRIME, PH_REINFORCE, PH_DISPATCH, PH_SCANNER,
    PH_FAKE, PH_REPORT, PH_AI, PH_HIDEOUT, PH_PURSUIT, PH_ARREST, PH_GUARD,
    PH_CALL, PH_CANCEL, PH_TEST_ARREST, PH_TEST_PURSUIT, PH_PHOTO_POLICE,
    PH_GANG_ENABLED, PH_GANG_SIZE, PH_GANG_REINFORCE, PH_GANG_WEAPON,
    PH_GANG_FACTION, PH_GANG_AIR, PH_GANG_VEHICLE, PH_GANG_HOLD_RADIUS, PH_GANG_CALL, PH_GANG_CANCEL, PH_PHOTO_GANG,
    /* Read-only values. */
    PH_VCPD_ENABLED, PH_SUSPENDED, PH_CALLING, PH_WANTED, PH_ANCHORS,
    PH_MEMBERS, PH_WAVE, PH_GANG_ACTIVE, PH_SCANNER_ACTIVE, PH_GANG_PHASE,
    PH_GANG_CURRENT, PH_GANG_ORDER_ID, PH_PHOTO_STAGE, PH_PHOTO_COUNT,
    /* Uses the last four bytes of the v6 model (previously zero padding).
     * Existing app indices, file size and command validation are unchanged. */
    PH_ENGLISH,
    /* v8 append-only extension. Never renumber the legacy v7 prefix. */
    PH_DUTY_SET, PH_DUTY_FOCUS, PH_DUTY_LEAVE, PH_DUTY_BACKUP,
    PH_DUTY_ACTIVE, PH_DUTY_REASON, PH_DUTY_SELECTED, PH_DUTY_COUNT,
    PH_DUTY_ROWS,
    /* Binds start/end to the current player. The low bit is the requested
     * state. Zero means no available action. This fills the v8 tail padding. */
    PH_DUTY_KEY = PH_DUTY_ROWS + PEO_DUTY_MAX * DUTY_STRIDE,
    /* v9. VCPD alone may change the mode. Status is resident-owned. */
    PH_RANDOM_MODE, PH_RANDOM_STATUS,
    /* v10. Dedicated launch actions. The phone never provides a ped or coordinates. */
    PH_FPV_START, PH_BODYCAM_START, PH_CAMERA_STATE, PH_CAMERA_OFFICERS, PH_COUNT
};
#define PEO_PHOTO_MAX 4
enum PhotoStage { PHOTO_IDLE, PHOTO_READY, PHOTO_START, PHOTO_FRAME, PHOTO_CAPTURE, PHOTO_REVIEW, PHOTO_EXIT };
enum PeoPhoneApp { PH_APP_VCPD, PH_APP_GANG, PH_APP_FPV, PH_APP_BODYCAM, PH_APPS };
typedef struct { int32_t value[PH_COUNT]; } PeoPhoneState;

static inline int peo_phone_valid(int field, int value) {
    if (value < 0) return 0;
    switch (field) {
        case PH_STARS: return value >= 1 && value <= 5;
        case PH_CRIME: return value < 120;
        case PH_REINFORCE: return value <= 10 || value == 255;
        case PH_SCANNER: return value <= 2;
        case PH_RANDOM_MODE: return value <= PEO_RANDOM_MELEE;
        case PH_DISPATCH: case PH_FAKE: case PH_REPORT: case PH_AI:
        case PH_HIDEOUT: case PH_PURSUIT: case PH_ARREST: case PH_GUARD:
        case PH_GANG_ENABLED: case PH_GANG_AIR: return value <= 1;
        case PH_GANG_SIZE: return value >= 1 && value <= 12;
        case PH_GANG_REINFORCE: return value <= 10;
        case PH_GANG_HOLD_RADIUS: return value >= 5 && value <= 30;
        case PH_GANG_WEAPON: return value <= PEO_GANG_WEAPON_MAX;
        case PH_GANG_FACTION: return value <= PEO_GANG_FACTION_MAX;
        case PH_GANG_VEHICLE: return value <= 3;
        case PH_BODYCAM_START: return value < PEO_BODYCAM_OPTIONS;
        case PH_FPV_START:
        case PH_CALL: case PH_CANCEL: case PH_TEST_ARREST: case PH_TEST_PURSUIT:
            return value == 0;
        case PH_DUTY_SET: return value >= 2;
        case PH_DUTY_FOCUS: case PH_DUTY_LEAVE: case PH_DUTY_BACKUP:
        case PH_GANG_CANCEL: return value > 0;
        default: return 0;
    }
}

static inline int peo_camera_action_current(const PeoPhoneState *state, int field) {
    if (field != PH_FPV_START && field != PH_BODYCAM_START) return 1;
    return state && !state->value[PH_SUSPENDED] && !state->value[PH_CALLING] &&
           state->value[PH_CAMERA_STATE] == PEO_CAMERA_READY;
}

/* Mailbox and client can refuse stale actions early. The resident always
 * rechecks the entity generation, original report and current incident. */
static inline int peo_duty_action_current(const PeoPhoneState *state, int field, int value) {
    if (field < PH_DUTY_SET || field > PH_DUTY_BACKUP) return 1;
    if (!state || !peo_phone_valid(field, value)) return 0;
    const int32_t *v = state->value;
    if (field == PH_DUTY_SET) {
        if (value != v[PH_DUTY_KEY]) return 0;
        return (value & 1) ? (!v[PH_DUTY_ACTIVE] && v[PH_DUTY_REASON] == DUTY_OK)
                           : v[PH_DUTY_ACTIVE] == 1;
    }
    if (v[PH_DUTY_ACTIVE] != 1 || (unsigned)v[PH_DUTY_COUNT] > PEO_DUTY_MAX) return 0;
    if (field == PH_DUTY_LEAVE) return value == v[PH_DUTY_SELECTED];
    for (int i = 0; i < v[PH_DUTY_COUNT]; ++i) {
        if (v[PH_DUTY_AT(i, DUTY_TOKEN)] != value) continue;
        int phase = v[PH_DUTY_AT(i, DUTY_STATE)];
        if (field == PH_DUTY_FOCUS) return phase == DUTY_VISIBLE || phase == DUTY_SEARCH;
        return value == v[PH_DUTY_SELECTED] && phase == DUTY_VISIBLE;
    }
    return 0;
}
