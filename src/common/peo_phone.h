#pragma once
#include <stdint.h>
#include "peo_callout.h"
#define DUTY_CALLOUT_BASE DUTY_CATALOG_LIMIT
#define PEO_DUTY_HISTORY_MAX 6
#include "peo_gang_weapons.h"
#include "peo_gang_phase.h"
#include "peo_gang_factions.h"

/* Duty is a view of existing individual cases. No object pointers or entity
 * handles are exported. Commands carry the opaque token the player saw. */
#define PEO_DUTY_MAX 8
/* 0..6 are the compact v8 descriptions. New crimes use the VCPD catalogue. */
#define DUTY_CATALOG_BASE 7
#define DUTY_CATALOG_LIMIT (DUTY_CATALOG_BASE + 120)
enum PeoDutyReason { DUTY_OK, DUTY_UNAVAILABLE, DUTY_WANTED, DUTY_GANG, DUTY_CALL, DUTY_PLAYER_CASE,
    DUTY_STATION, DUTY_SUSPENDED };
enum PeoDutyRole { DUTY_ROLE_OFF, DUTY_ROLE_PATROL, DUTY_ROLE_SWAT };
enum PeoDutyUnit { DUTY_UNIT_NONE, DUTY_UNIT_PENDING, DUTY_UNIT_READY, DUTY_UNIT_RETURNING };
enum PeoDutyField { DUTY_F_IDLE, DUTY_F_STOPPING, DUTY_F_STOPPED, DUTY_F_RESIST, DUTY_F_HANDS_UP,
    DUTY_F_CUFFED, DUTY_F_FOLLOW, DUTY_F_IN_CAR, DUTY_F_TRANSFER };
enum PeoDutyState { DUTY_PENDING, DUTY_VISIBLE, DUTY_SEARCH, DUTY_CUSTODY, DUTY_INQUIRY };
enum PeoDutySupport {
    DUTY_NONE, DUTY_REQUESTED, DUTY_APPROACHING, DUTY_ARRIVED, DUTY_LOST, DUTY_INITIAL
};
enum PeoDutyColumn {
    DUTY_TOKEN, DUTY_STARS, DUTY_KIND, DUTY_METERS, DUTY_BEARING, DUTY_STATE, DUTY_SUPPORT,
    DUTY_STRIDE
};
#define PH_DUTY_AT(i, column) (PH_DUTY_ROWS + (int)(i) * DUTY_STRIDE + (column))

enum PeoDutyLog { DUTY_LOG_KIND, DUTY_LOG_OUTCOME, DUTY_LOG_XP, DUTY_LOG_VERDICT, DUTY_LOG_STRIDE };
#define PH_DUTY_LOG(i, col) (PH_DUTY_HISTORY + (int)(i) * DUTY_LOG_STRIDE + (col))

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
 * Duty actions require a shift key, offer ID or case token.
 * Remaining buttons take zero. Reinforcement cap 255 means unlimited. */
enum PeoPhoneField {
    PH_STARS, PH_CRIME, PH_REINFORCE, PH_DISPATCH, PH_SCANNER,
    PH_FAKE, PH_REPORT, PH_AI, PH_HIDEOUT, PH_PURSUIT, PH_ARREST, PH_GUARD,
    PH_CALL, PH_CANCEL, PH_RETIRED_ARREST, PH_RETIRED_PURSUIT, PH_PHOTO_POLICE,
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
    /* Reserved v9 slots. Never accept old commands as new actions. */
    PH_RETIRED_MODE, PH_RETIRED_STATUS,
    /* v10. Dedicated launch actions. The phone never provides a ped or coordinates. */
    PH_FPV_START, PH_BODYCAM_START, PH_CAMERA_STATE, PH_CAMERA_OFFICERS,
    /* v11. Commands bind to a shift, an invitation or the current individual case. */
    PH_DUTY_SWAT, PH_DUTY_PIN, PH_DUTY_GARAGE, PH_DUTY_PARTNER,
    PH_DUTY_ACCEPT, PH_DUTY_DECLINE, PH_DUTY_STOP, PH_DUTY_CHECK, PH_DUTY_SURRENDER,
    PH_DUTY_CUFF, PH_DUTY_ESCORT, PH_DUTY_HANDOVER,
    PH_DUTY_ROLE, PH_DUTY_POST, PH_DUTY_POST_M, PH_DUTY_POST_DIR, PH_DUTY_PINNED,
    PH_DUTY_OFFER, PH_DUTY_SECONDS, PH_DUTY_CAR, PH_DUTY_BUDDY, PH_DUTY_FIELD,
    PH_DUTY_XP, PH_DUTY_REP, PH_DUTY_TAKEN, PH_DUTY_BOOKED, PH_DUTY_RESOLVED,
    PH_DUTY_PAY, PH_DUTY_SUSPEND, PH_DUTY_RANK, PH_DUTY_EVENT, PH_DUTY_EVENT_M,
    PH_DUTY_EVENT_DIR, PH_DUTY_EVENT_ACTIVE,
    /* v12. All field operations bind to the current subject. */
    PH_DUTY_ID, PH_DUTY_LICENSE, PH_DUTY_PLATE, PH_DUTY_BREATH, PH_DUTY_DRUG,
    PH_DUTY_SEARCH, PH_DUTY_TICKET, PH_DUTY_WARN, PH_DUTY_RELEASE, PH_DUTY_RELIEVE, PH_DUTY_INSPECT, PH_DUTY_EQUIP,
    PH_CALLOUT_MASK, PH_DUTY_EVIDENCE, PH_DUTY_CHARGES, PH_DUTY_TESTS, PH_DUTY_FACTS,
    PH_DUTY_PROFILE, PH_DUTY_VERDICT, PH_CALLOUT_ID, PH_CALLOUT_STAGE, PH_DUTY_AGE,
    PH_DUTY_HISTORY_COUNT, PH_DUTY_HISTORY,
    /* v13. Purchases require a current shift key and explicit confirmation. */
    PH_DUTY_BUY = PH_DUTY_HISTORY + PEO_DUTY_HISTORY_MAX * DUTY_LOG_STRIDE,
    PH_DUTY_IDENTITY, PH_DUTY_BADGE, PH_DUTY_RADIO, PH_DUTY_RESULT_SEQ,
    /* v14. Preferences are absolute values. The dress state is read-only. */
    PH_DUTY_AGENCY, PH_DUTY_UNIFORM, PH_DUTY_DRESS, PH_COUNT
};
/* Only long-lived counters are persisted. Never restore a shift, actor or incident. */
typedef struct { int32_t xp, reputation, taken, booked, resolved, pay; } PeoDutyCareer;
static inline int peo_duty_rank(int xp) {
    return 1 + (xp >= 250) + (xp >= 500) + (xp >= 750) + (xp >= 1250) +
           (xp >= 2500) + (xp >= 3750) + (xp >= 5000) + (xp >= 8000);
}
#define PEO_PHOTO_MAX 4
enum PhotoStage { PHOTO_IDLE, PHOTO_READY, PHOTO_START, PHOTO_FRAME, PHOTO_CAPTURE, PHOTO_REVIEW, PHOTO_EXIT };
enum PeoPhoneApp { PH_APP_VCPD, PH_APP_GANG, PH_APP_FPV, PH_APP_BODYCAM, PH_APPS };
typedef struct { int32_t value[PH_COUNT]; } PeoPhoneState;

static inline const char *peo_duty_agency_code(unsigned agency) {
    static const char *const codes[] = {"VCPD", "LCSO", "KCSO"};
    return agency < 3 ? codes[agency] : "LEO";
}

static inline int peo_phone_valid(int field, int value) {
    if (value < 0) return 0;
    switch (field) {
        case PH_STARS: return value >= 1 && value <= 5;
        case PH_CRIME: return value < 120;
        case PH_REINFORCE: return value <= 10 || value == 255;
        case PH_SCANNER: return value <= 2;
        case PH_DUTY_AGENCY: case PH_DUTY_UNIFORM: return value <= 2;
        case PH_CALLOUT_MASK: return value <= 15;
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
        case PH_CALL: case PH_CANCEL:
            return value == 0;
        case PH_DUTY_SET: case PH_DUTY_SWAT: case PH_DUTY_PIN:
        case PH_DUTY_BUY: case PH_DUTY_EQUIP: case PH_DUTY_INSPECT: case PH_DUTY_GARAGE: case PH_DUTY_PARTNER: return value >= 2;
        case PH_DUTY_ACCEPT: case PH_DUTY_DECLINE: case PH_DUTY_STOP: case PH_DUTY_CHECK:
        case PH_DUTY_SURRENDER: case PH_DUTY_CUFF: case PH_DUTY_ESCORT: case PH_DUTY_HANDOVER:
        case PH_DUTY_FOCUS: case PH_DUTY_LEAVE: case PH_DUTY_BACKUP:
        case PH_DUTY_ID: case PH_DUTY_LICENSE: case PH_DUTY_PLATE: case PH_DUTY_BREATH:
        case PH_DUTY_DRUG: case PH_DUTY_SEARCH: case PH_DUTY_TICKET: case PH_DUTY_WARN:
        case PH_DUTY_RELEASE: case PH_DUTY_RELIEVE:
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
static inline int peo_duty_preference(int field) {
    return field == PH_DUTY_AGENCY || field == PH_DUTY_UNIFORM;
}
static inline int peo_duty_field(int field) {
    return (field >= PH_DUTY_SET && field <= PH_DUTY_BACKUP) ||
           (field >= PH_DUTY_SWAT && field <= PH_DUTY_HANDOVER) ||
           (field >= PH_DUTY_ID && field <= PH_DUTY_EQUIP) || field == PH_DUTY_BUY ||
           peo_duty_preference(field);
}
static inline int peo_duty_action_current(const PeoPhoneState *state, int field, int value) {
    if (!peo_duty_field(field)) return 1;
    if (!state || !peo_phone_valid(field, value)) return 0;
    const int32_t *v = state->value;
    if (peo_duty_preference(field))
        return !v[PH_SUSPENDED] && !v[PH_DUTY_ACTIVE] &&
               v[PH_DUTY_KEY] >= 3 && (v[PH_DUTY_KEY] & 1);
    if (field == PH_DUTY_PIN) return value == v[PH_DUTY_KEY] && v[PH_DUTY_POST] > 0;
    if (field == PH_DUTY_SET || field == PH_DUTY_SWAT) {
        if (field == PH_DUTY_SWAT && !(value & 1)) return 0;
        if (value != v[PH_DUTY_KEY]) return 0;
        return (value & 1) ? (!v[PH_DUTY_ACTIVE] && v[PH_DUTY_REASON] == DUTY_OK &&
                              (unsigned)v[PH_DUTY_DRESS] < 4)
                           : v[PH_DUTY_ACTIVE] == 1;
    }
    if (v[PH_DUTY_ACTIVE] != 1 || (unsigned)v[PH_DUTY_COUNT] > PEO_DUTY_MAX) return 0;
    if (field == PH_DUTY_EQUIP || field == PH_DUTY_BUY) return value == v[PH_DUTY_KEY] && v[PH_DUTY_POST] && v[PH_DUTY_POST_M] <= 30;
    if (field == PH_DUTY_INSPECT) return value == v[PH_DUTY_KEY] && !v[PH_DUTY_SELECTED] && !v[PH_DUTY_EVENT_ACTIVE];
    if (field == PH_DUTY_GARAGE || field == PH_DUTY_PARTNER) return value == v[PH_DUTY_KEY];
    if (field == PH_DUTY_ACCEPT || field == PH_DUTY_DECLINE)
        return value == v[PH_DUTY_OFFER] && v[PH_DUTY_SECONDS] > 0;
    if (field == PH_DUTY_LEAVE)
        return value == v[PH_DUTY_SELECTED] || value == v[PH_DUTY_EVENT_ACTIVE];
    for (int i = 0; i < v[PH_DUTY_COUNT]; ++i) {
        if (v[PH_DUTY_AT(i, DUTY_TOKEN)] != value) continue;
        int phase = v[PH_DUTY_AT(i, DUTY_STATE)];
        if (field == PH_DUTY_FOCUS) return phase == DUTY_VISIBLE || phase == DUTY_SEARCH || phase == DUTY_INQUIRY;
        if ((field >= PH_DUTY_STOP && field <= PH_DUTY_HANDOVER) || field >= PH_DUTY_ID)
            return value == v[PH_DUTY_SELECTED] && (phase == DUTY_VISIBLE || phase == DUTY_INQUIRY || v[PH_DUTY_FIELD] != DUTY_F_IDLE);
        return value == v[PH_DUTY_SELECTED] && phase == DUTY_VISIBLE;
    }
    return 0;
}
