/* 档案中的证件、违禁品、登记和检测为游戏内模拟。只向手机发布已经查到的事实。
 * 案情、查证、指控及裁决分开，案号和星级仍归现有 LAW 系统。 */
#include "duty_evidence.h"
#include "peo_callout.h"

enum {
    DE_MINOR = DE_TRAFFIC | DE_DISORDER | DE_NO_LICENSE,
    DE_MAJOR = DE_CASE | DE_WARRANT | DE_STOLEN | DE_DUI | DE_DRUG_DRIVING |
               DE_CONTRABAND | DE_FLIGHT | DE_WEAPON | DE_TAKING,
    DE_CACHE = 64
};
typedef struct Evidence {
    PeoEntityRef ref, car;
    const void *owner; /* token only, never dereferenced */
    uint32_t slot, incident, updated, touched, number, plate, seed;
    unsigned truth, allegation, known, checked, cited, verdict;
    uint8_t id, bac, substance, stress, threshold, bolted, driving, held, expired;
} Evidence;

static Evidence records[DE_CACHE];
static struct VehicleRecord {
    PeoEntityRef car;
    uint32_t plate;
    unsigned stolen, expired;
} vehicles[DE_CACHE];
static unsigned next_vehicle;

static Evidence *record(PeoEntityRef ref) {
    if (peo_ref_valid(ref))
        for (unsigned i = 0; i < DE_CACHE; ++i)
            if (peo_ref_equal(ref, records[i].ref)) return &records[i];
    return NULL;
}

void duty_evidence_reset(void) {
    for (unsigned i = 0; i < DE_CACHE; ++i) {
        records[i] = (Evidence){0};
        vehicles[i] = (struct VehicleRecord){0};
    }
    next_vehicle = 0;
}

/* World events also open files when nobody is on duty. A busy street must
 * never roll over an active driver's tests or a still-visible LAW case.
 * A short streaming gap is not a release. Prefer refusing a new file over
 * silently replacing one whose subject remains in the world. */
static Evidence *free_record(const PeoFrameCtx *ctx) {
    Evidence *oldest = NULL;
    uint32_t age = 0;
    for (unsigned i = 0; i < DE_CACHE; ++i) {
        Evidence *e = records + i;
        if (!peo_ref_valid(e->ref)) return e;
        uint32_t elapsed = ctx->now_ms - e->touched;
        if (elapsed < 60000U || elapsed <= age) continue;
        int present = 0;
        for (int n = 0; n < ctx->ped_count && n < PEO_MAX_SCANNED_PEDS; ++n) {
            const PeoPedSnap *p = ctx->peds + n;
            if (e->slot == p->slot && e->owner == p->ptr && peo_ref_equal(e->ref, p->ref)) {
                present = 1;
                break;
            }
        }
        if (!present) { oldest = e; age = elapsed; }
    }
    return oldest;
}

int duty_evidence_matches(PeoEntityRef ref) {
    Evidence *e = record(ref);
    return e && !e->verdict;
}

int duty_evidence_subject(const PeoPedSnap *p) {
    Evidence *e = p ? record(p->ref) : NULL;
    return e && !e->verdict && p->slot == e->slot && p->ptr == e->owner &&
           !p->is_cop && !p->is_player && !p->is_partner && !p->is_dead;
}

static uint32_t draw(uint32_t *state, unsigned n) {
    *state = *state * 1664525U + 1013904223U;
    return (*state >> 8) % n;
}

static uint32_t identifier(PeoEntityRef ref) {
    uint32_t s = (uint32_t)ref.lo ^ (uint32_t)(ref.lo >> 32) ^
        (uint32_t)ref.hi * 31337U ^ (uint32_t)(ref.hi >> 32);
    return 100000 + draw(&s, 900000);
}

uint32_t duty_evidence_plate_view(PeoEntityRef car, int *checked, int *stolen, int *expired) {
    *checked=*stolen=*expired=0;
    if (!peo_ref_valid(car)) return 0;
    /* The same car can be driven by another person. Only return results
     * actually obtained by a previous plate check, never the driver's file
     * or an unobserved roll from the vehicle simulation. */
    for (unsigned i=0;i<DE_CACHE;++i) {
        const Evidence *e=records+i;
        if (!(e->checked & DE_PLATE) || !peo_ref_equal(e->car,car)) continue;
        *checked=1;
        *stolen=!!(e->known & DE_STOLEN);
        *expired=e->expired && (e->known & DE_TRAFFIC);
        return e->plate;
    }
    return identifier(car);
}

/* A police check of the original vehicle stays valid after the driver exits.
 * A change of seats or of cars cannot transfer its results to the next driver. */
int duty_evidence_driver(PeoEntityRef ref, PeoEntityRef car) {
    Evidence *e = record(ref);
    if (!e || e->verdict || !peo_ref_valid(car)) return 0;
    if (peo_ref_valid(e->car)) return peo_ref_equal(e->car, car);
    unsigned id = e->id;
    struct VehicleRecord *file = NULL;
    for (unsigned i = 0; i < DE_CACHE; ++i) {
        if (peo_ref_equal(car, vehicles[i].car)) { file = vehicles + i; break; }
    }
    if (!file) {
        /* The plate must agree for every driver of a still-bound car. */
        for (unsigned i = 0; i < DE_CACHE && !file; ++i) {
            struct VehicleRecord *candidate = &vehicles[next_vehicle++ % DE_CACHE];
            int bound = 0;
            if (peo_ref_valid(candidate->car))
                for (unsigned j = 0; j < DE_CACHE; ++j)
                    if (peo_ref_equal(records[j].car, candidate->car)) { bound = 1; break; }
            if (!bound) file = candidate;
        }
        if (!file) return 0;
        file->car = car;
        uint32_t roll = file->plate = identifier(car);
        file->stolen = draw(&roll, 100) < (id == CO_STOLEN ? 84U : 3U);
        file->expired = id == CO_EXPIRED && draw(&roll, 100) < 86;
    }
    e->car = car;
    e->plate = file->plate;
    e->driving = 1;
    if (file->stolen) e->truth |= DE_STOLEN;
    e->expired = (uint8_t)file->expired;
    if (e->expired) e->truth |= DE_TRAFFIC;
    uint32_t s = e->seed;
    if (draw(&s, 100) < (id == CO_SUSPENDED ? 84U : 8U)) e->truth |= DE_NO_LICENSE;
    if (e->bac >= 80) e->truth |= DE_DUI;
    if (e->substance) e->truth |= DE_DRUG_DRIVING;
    return 1;
}

static void new_incident(Evidence *e) {
    e->verdict = e->checked = e->known = e->cited = e->allegation = e->held = e->bolted = 0;
    e->truth &= DE_WARRANT | DE_CONTRABAND;
    e->car = (PeoEntityRef){0};
    e->incident = e->plate = 0;
    e->driving = e->expired = 0;
    e->id = CO_NONE;
}

/* Only a verified, live LAW case is independent authority to arrest. Scene
 * descriptors are leads. A subsequent confirmation must not reroll a file. */
void duty_evidence_confirm(PeoEntityRef ref, uint32_t incident) {
    Evidence *e = record(ref);
    if (!e || !incident || incident == PEO_INCIDENT_NONE || e->verdict) return;
    if (e->incident && e->incident != incident) new_incident(e);
    e->incident = incident;
    if (!(e->known & DE_MAJOR)) {
        e->truth |= DE_CASE;
        e->known |= DE_CASE;
    }
}

void duty_evidence_begin(const PeoFrameCtx *ctx, const PeoPedSnap *p, int id, uint32_t seed) {
    if (!ctx || !p || !peo_ref_valid(p->ref) || !p->slot || !p->ptr || p->is_cop ||
        p->is_dead || p->is_partner || p->is_player || (unsigned)id >= CO_COUNT) return;
    /* Joining a pursuit follows an existing LAW incident. A different
     * confirmed incident may legitimately concern someone already released. */
    if (id == CO_PURSUIT_JOIN) id = CO_NONE;
    Evidence *e = record(p->ref);
    if (e && (e->slot != p->slot || e->owner != p->ptr)) return;
    if (e && !e->verdict) {
        e->touched = ctx->now_ms;
        if (!id && p->wanted_level) duty_evidence_confirm(p->ref, p->incident_id);
        return;
    }
    if (e) {
        /* Closed contacts cannot be replayed. A new live case keeps the person's
         * existing identity and test values, but requires fresh observations. */
        if (id || !p->wanted_level || !p->incident_id || p->incident_id == PEO_INCIDENT_NONE ||
            p->incident_id == e->incident) return;
        new_incident(e);
        e->touched = e->updated = ctx->now_ms;
        duty_evidence_confirm(p->ref, p->incident_id);
        return;
    }
    e = free_record(ctx);
    if (!e) return;
    *e = (Evidence){.ref=p->ref, .owner=p->ptr, .slot=p->slot, .id=(uint8_t)id,
                    .touched=ctx->now_ms, .updated=ctx->now_ms, .number=identifier(p->ref)};
    uint32_t s = seed ^ e->number;
    if (draw(&s, 100) < (id == CO_FUGITIVE ? 85U : 4U)) e->truth |= DE_WARRANT;
    if (draw(&s, 100) < (id == CO_DEALING ? 80U : id == CO_SUSPICIOUS ? 25U : 5U)) e->truth |= DE_CONTRABAND;
    e->bac = draw(&s, 100) < (id == CO_DUI || id == CO_DRUNK ? 78U : 6U)
             ? 80 + draw(&s, 156) : draw(&s, 50);
    e->substance = draw(&s, 100) < (id == CO_DEALING ? 40U : 5U);
    e->stress = 4 + draw(&s, 34) + (peo_callouts[id].risk ? 24 : 0);
    e->threshold = 63 + draw(&s, 55);
    e->seed = s;
    /* 身份比对可核对本次投诉的当事人。车牌、酒毒和搜身仍需对应证据。 */
    switch (id) {
    case CO_DUI: e->allegation = DE_DUI; break;
    case CO_STOLEN: e->allegation = DE_STOLEN; break;
    case CO_SUSPENDED: e->allegation = DE_NO_LICENSE; break;
    case CO_FUGITIVE: e->allegation = DE_WARRANT; break;
    case CO_EXPIRED: case CO_WRONGWAY:
    case CO_TRAFFIC: case CO_RECKLESS: case CO_RACING:
    case CO_ROADRAGE: e->allegation = DE_TRAFFIC; break;
    case CO_DRUNK:
        e->allegation = DE_DISORDER;
        if (e->bac >= 80) e->truth |= DE_DISORDER;
        break;
    case CO_DISTURBANCE: case CO_TRESPASS: e->allegation = DE_DISORDER; break;
    case CO_BAG_SNATCH: case CO_SHOPLIFT: e->allegation = DE_TAKING; break;
    case CO_DEALING: e->allegation = DE_CONTRABAND; break;
    case CO_WEAPON: e->allegation = DE_WEAPON; break;
    case CO_PURSUIT: case CO_HITRUN: case CO_GETAWAY:
        e->allegation = DE_FLIGHT;
        e->stress += 32;
        e->threshold = 53 + draw(&s, 27);
        break;
    case CO_ROBBERY: case CO_SHOOTER:
        e->allegation = DE_WEAPON;
        e->threshold = 55 + draw(&s, 36);
        break;
    default: break;
    }
    if (!id && p->wanted_level) duty_evidence_confirm(p->ref, p->incident_id);
}

/* Directly seeing two people approach and separate proves contact only.
 * No observed property transfer, stolen goods, or restricted-area boundary
 * is available from these scripts. Independent assaults remain LAW's job. */
void duty_evidence_scene(const PeoPedSnap *p, int id) {
    if (!duty_evidence_subject(p)) return;
    Evidence *e = record(p->ref);
    if (e->id != id) return;
    unsigned fact;
    switch (id) {
    case CO_BAG_SNATCH: case CO_DEALING: fact = DE_EXCHANGE; break;
    case CO_WRONGWAY: case CO_TRAFFIC: case CO_RECKLESS: case CO_RACING: case CO_ROADRAGE:
        if (!e->driving || !peo_ref_valid(e->car)) return;
        fact = DE_TRAFFIC;
        break;
    default: return;
    }
    e->truth |= fact;
    e->known |= fact;
}

static unsigned citable(const Evidence *e) {
    return (e->checked & DE_ID) && !(e->known & DE_MAJOR) ? e->known & DE_MINOR & ~e->cited : 0;
}

/* Review only specific leads the officer could actually investigate.
 * In particular a non-driver cannot be penalized for missing driver tests.
 * An unobserved flight allegation has no standalone test. */
static unsigned outstanding(const Evidence *e) {
    unsigned available = DE_WARRANT | DE_CONTRABAND | DE_WEAPON;
    if (e->driving) available |= DE_DUI | DE_DRUG_DRIVING | DE_STOLEN;
    return e->allegation & available & ~e->known;
}

void duty_evidence_publish(PeoEntityRef ref, int32_t *v) {
    if (!v) return;
    Evidence *e = record(ref);
    v[PH_DUTY_EVIDENCE] = e ? e->known : 0;
    v[PH_DUTY_CHARGES] = e ? e->known | e->allegation : 0;
    v[PH_DUTY_TESTS] = e ? e->checked | (e->driving ? DE_DRIVER : 0) |
        (citable(e) && !e->verdict ? DE_CITABLE : 0) | (e->known & DE_MAJOR ? DE_ARRESTABLE : 0) |
        (e->cited ? DE_TICKETED : 0) | (outstanding(e) ? DE_UNRESOLVED : 0) : 0;
    v[PH_DUTY_FACTS] = e ? e->truth & e->known : 0;
    v[PH_DUTY_PROFILE] = e ? e->stress : 0;
    v[PH_DUTY_VERDICT] = e ? e->verdict : 0;
}

/* Reopening a card must not run a test, reroll the facts, or add stress.
 * In particular, a traffic citation alone says nothing about registration. */
int duty_evidence_document(const PeoPedSnap *p, DutyDocumentView *out) {
    if (!out) return 0;
    *out = (DutyDocumentView){0};
    if (!duty_evidence_subject(p)) return 0;
    const Evidence *e = record(p->ref);
    out->tests = e->checked;
    out->facts = e->truth & e->known;
    if (e->checked & (DE_ID | DE_LICENSE)) out->number = e->number;
    if (e->checked & DE_PLATE) {
        out->plate = e->plate;
        out->expired = e->expired;
    }
    if (e->checked & DE_BREATH) out->bac = e->bac;
    if (e->checked & DE_DRUG) out->positive = e->substance;
    return 1;
}

uint32_t duty_evidence_crime(PeoEntityRef ref, int *stars) {
    Evidence *e = record(ref);
    if (stars) *stars = 0;
    if (!e || e->incident || e->verdict || !(e->known & DE_MAJOR)) return 0;
    if (stars) *stars = 1;
    if (e->known & DE_TAKING) return 0xA3BEDE4CU; /* ROBBERY */
    if (e->known & DE_STOLEN) return 0x43A9ECA1U; /* THEFT_VEHICLE */
    if (e->known & DE_FLIGHT) return 0x4A2F4E5AU; /* FAILURE_TO_COMPLY */
    if (e->known & DE_WEAPON) return 0x3A088B44U; /* WEAPON_POSSESSION */
    if (e->known & (DE_DUI | DE_DRUG_DRIVING)) return 0xAC89C840U; /* DANGEROUS_DRIVING */
    return 0xF4757C90U; /* FELONY for a verified warrant or contraband */
}

int duty_evidence_check(PeoEntityRef ref, unsigned test, int weapon, DutyFinding *out) {
    Evidence *e = record(ref);
    if (!e || !out || e->verdict) return 0;
    unsigned applicable = 0;
    switch (test) {
    case DE_ID:
        applicable = DE_WARRANT;
        break;
    case DE_LICENSE:
        if (!e->driving) return 0;
        applicable = DE_NO_LICENSE;
        break;
    case DE_PLATE:
        if (!e->driving) return 0;
        applicable = DE_STOLEN;
        if (e->id == CO_EXPIRED || e->expired) applicable |= DE_TRAFFIC;
        break;
    case DE_BREATH: applicable = e->driving ? DE_DUI : e->id == CO_DRUNK ? DE_DISORDER : 0; break;
    case DE_DRUG: applicable = e->driving ? DE_DRUG_DRIVING : 0; break;
    case DE_SEARCH:
        applicable = DE_CONTRABAND;
        if (weapon) e->checked |= DE_ARMED;
        /* 危险物品与持枪犯罪分开。普通随身武器不等于非法持枪。 */
        if (e->id == CO_WEAPON || e->id == CO_ROBBERY || e->id == CO_SHOOTER) {
            applicable |= DE_WEAPON;
            if (weapon) e->truth |= DE_WEAPON;
        }
        break;
    default: return 0;
    }
    e->known |= e->truth & applicable;
    e->allegation &= ~(applicable & ~e->truth);
    if (!(e->checked & test)) {
        int change = test == DE_SEARCH ? 12 : test == DE_ID ? -8 : 3;
        int stress = e->stress + change;
        e->stress = stress > 100 ? 100 : stress < 0 ? 0 : stress;
    }
    e->checked |= test;
    *out = (DutyFinding){
        .number=test == DE_PLATE ? e->plate : e->number,
        .bac=test == DE_BREATH ? e->bac : 0,
        .positive=test == DE_DRUG ? e->substance : 0,
        .facts=e->known & applicable
    };
    return 1;
}

int duty_evidence_ticket(PeoEntityRef ref, DutyFinding *out) {
    Evidence *e = record(ref);
    if (!e || !out || e->verdict || !citable(e)) return 0;
    unsigned items = citable(e);
    e->cited |= items;
    *out = (DutyFinding){.facts=items, .fee= (items & DE_NO_LICENSE ? 350 : 0) +
        (items & DE_TRAFFIC ? 150 : 0) + (items & DE_DISORDER ? 100 : 0)};
    return 1;
}

int duty_evidence_verdict(PeoEntityRef ref) {
    Evidence *e = record(ref);
    return e ? (int)e->verdict : 0;
}

int duty_evidence_stress(PeoEntityRef ref) {
    Evidence *e = record(ref);
    return e && !e->verdict ? e->stress : 0;
}

int duty_evidence_close(PeoEntityRef ref, int result) {
    Evidence *e = record(ref);
    if (!e || e->verdict) return 0;
    if (result == 1 || result == 2) {
        unsigned proven = e->known & e->truth;
        unsigned charges = outstanding(e) | e->known;
        e->verdict = !(proven & DE_MAJOR) ? 3 : (charges & ~proven) ? 2 : 1;
        return result;
    }
    if (!(e->checked & DE_ID) || (e->known & DE_MAJOR)) return 0;
    if (result == 4) {
        if (!citable(e) || e->cited) return 0;
    } else if (result == 6) {
        if (e->cited) result = 5;
    } else return 0;
    e->verdict = outstanding(e) ? 3 : 1;
    return result;
}

void duty_evidence_tick(const PeoFrameCtx *ctx, const PeoPedSnap *p) {
    if (!ctx || !duty_evidence_subject(p)) return;
    Evidence *e = record(p->ref);
    e->touched = ctx->now_ms;
    if (ctx->now_ms - e->updated < 1000U) return;
    e->updated = ctx->now_ms;
    float dist = peo_dist_sq(ctx->player_pos, p->pos);
    int delta = -2;
    if (dist <= 35.f * 35.f && !p->is_cuffed && !p->is_being_arrested) {
        delta = e->held ? -1 : 1;
        if ((e->truth & DE_MAJOR) && dist <= 15.f * 15.f) delta += 3;
        if (peo_ref_valid(ctx->duty_buddy)) delta -= 2;
    }
    int stress = e->stress + delta;
    e->stress = stress > 100 ? 100 : stress < 0 ? 0 : stress;
}

/* At most one planned flight per contact. The field must separately confirm
 * actual movement before an attempted task can count as an observed escape. */
int duty_evidence_resists(PeoEntityRef ref, int stopped, int force) {
    Evidence *e = record(ref);
    if (!e || e->verdict || e->bolted) return 0;
    e->held = 1;
    unsigned bump = stopped ? 0 : force ? 17 : 8;
    e->stress = e->stress + bump > 100 ? 100 : e->stress + bump;
    if (e->stress < e->threshold) return 0;
    e->bolted = 1;
    return 1;
}

void duty_evidence_fled(PeoEntityRef ref) {
    Evidence *e = record(ref);
    if (!e || e->verdict) return;
    e->truth |= DE_FLIGHT;
    e->known |= DE_FLIGHT;
    e->bolted = 1;
}
