#include "phone_files.h"
#include "peo_phone_wire.h"
#include "peo_duty_account.h"
#include <string.h>

static struct {
    PeoPhoneModel model;
    PeoPhoneModelV13 identity;
    PeoPhoneModelV12 callouts;
    PeoPhoneModelV11 previous;
    PeoPhoneModelV10 cameras;
    PeoPhoneModelV9 random;
    PeoPhoneModelV8 duty;
    PeoPhoneModelV7 legacy;
    uint64_t epoch, sampled_us;
    int running, dirty;
} hub;

/* This file is independent of phone sessions and never carries world objects. */
#define DUTY_PROFILE PEO_PHONE_DIR "/duty.career"
typedef struct {
    uint32_t format;
    PeoDutyCareer career;
} DutyProfile;
#define DUTY_PROFILE_V1 0x50444301U
static PeoDutyCareer saved_career;
static uint64_t last_save_us;
static int32_t last_save_balance;

static int valid_career(PeoDutyCareer c) {
    return c.xp >= 0 && c.reputation >= 0 && c.reputation <= 100 &&
           c.taken >= 0 && c.booked >= 0 && c.resolved >= c.booked &&
           c.taken >= c.resolved && c.pay >= 0;
}

void peo_phone_load_career(PeoDutyCareer *out) {
    DutyProfile disk;
    /* V1 already stored pay. A valid zero balance is a spent account. */
    saved_career = (PeoDutyCareer){.reputation = 80, .pay = PEO_DUTY_START_BALANCE};
    if (phone_read_file(DUTY_PROFILE, &disk, sizeof(disk)) &&
        disk.format == DUTY_PROFILE_V1 && valid_career(disk.career)) saved_career = disk.career;
    *out = saved_career;
    last_save_us = 0;
    last_save_balance = saved_career.pay;
}

static void save_career(const int32_t *v, uint64_t now) {
    /* Save a new payout or purchase immediately, but throttle retries if
     * the storage device rejected the write of that same balance. */
    if (!v[PH_DUTY_RANK] || (v[PH_DUTY_PAY] == last_save_balance &&
        phone_fresh(now, last_save_us, 1000000ULL))) return;
    DutyProfile disk = {DUTY_PROFILE_V1, {v[PH_DUTY_XP], v[PH_DUTY_REP], v[PH_DUTY_TAKEN],
                         v[PH_DUTY_BOOKED], v[PH_DUTY_RESOLVED], v[PH_DUTY_PAY]}};
    if (!valid_career(disk.career) || peo_duty_rank(disk.career.xp) != v[PH_DUTY_RANK] ||
        !memcmp(&disk.career, &saved_career, sizeof(saved_career))) return;
    last_save_us = now;
    last_save_balance = disk.career.pay;
    if (phone_replace(DUTY_PROFILE, &disk, sizeof(disk))) saved_career = disk.career;
}

/* Each older schema has its own successful publication time. Changes outside
 * its prefix never force a rewrite. A failed replace leaves its retry pending. */
static void publish_projection(const char *path, void *next, void *last, size_t size,
                               uint64_t *published, uint64_t now) {
    if (phone_fresh(now, *published, 2000000ULL) && !memcmp(next, last, size)) return;
    *published = now;
    if (phone_replace(path, next, size)) memcpy(last, next, size);
}

static void publish(uint64_t now) {
    if (hub.dirty || !phone_fresh(now, hub.model.published_us, 2000000ULL)) {
        PeoPhoneModel next = hub.model;
        next.published_us = now;
        hub.dirty = !phone_replace(PEO_PHONE_MODEL, &next, sizeof(next));
        if (!hub.dirty) hub.model.published_us = now;
    }

    PeoPhoneModelV13 identity = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V13,
        .session = hub.model.session, .published_us = hub.identity.published_us
    };
    memcpy(identity.ack, hub.model.ack, sizeof(identity.ack));
    memcpy(identity.value, hub.model.state.value, sizeof(identity.value));
    publish_projection(PEO_PHONE_MODEL_V13, &identity, &hub.identity, sizeof(identity), &identity.published_us, now);

    /* v12 ends at the last history entry. Its trailing alignment bytes must
     * stay zero even if the first v13 field becomes nonzero. */
    PeoPhoneModelV12 callouts = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V12,
        .session = hub.model.session, .published_us = hub.callouts.published_us
    };
    memcpy(callouts.ack, hub.model.ack, sizeof(callouts.ack));
    memcpy(callouts.value, hub.model.state.value, sizeof(callouts.value));
    publish_projection(PEO_PHONE_MODEL_V12, &callouts, &hub.callouts, sizeof(callouts), &callouts.published_us, now);

    /* The old board cannot represent an inquiry. Compact only real cases.
     * Never reveal an offer or a selection without a matching row. */
    PeoPhoneModelV11 previous = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V11,
        .session = hub.model.session, .published_us = hub.previous.published_us
    };
    memcpy(previous.ack, hub.model.ack, sizeof(previous.ack));
    memcpy(previous.value, hub.model.state.value, sizeof(previous.value));
    int32_t *v = previous.value;
    int n = 0;
    for (int i = 0; i < v[PH_DUTY_COUNT] && i < PEO_DUTY_MAX; ++i) {
        int32_t *row = v + PH_DUTY_AT(i,0);
        if (row[DUTY_STATE] == DUTY_INQUIRY) {
            if (v[PH_DUTY_OFFER] == row[DUTY_TOKEN]) v[PH_DUTY_OFFER] = v[PH_DUTY_SECONDS] = 0;
            if (v[PH_DUTY_SELECTED] == row[DUTY_TOKEN]) v[PH_DUTY_SELECTED] = v[PH_DUTY_FIELD] = 0;
            continue;
        }
        if (i != n) memcpy(v + PH_DUTY_AT(n,0), row, DUTY_STRIDE * sizeof(*v));
        ++n;
    }
    v[PH_DUTY_COUNT] = n;
    memset(v + PH_DUTY_AT(n,0), 0, (PEO_DUTY_MAX - n) * DUTY_STRIDE * sizeof(*v));
    if (v[PH_DUTY_EVENT] > 3) {
        v[PH_DUTY_EVENT] = v[PH_DUTY_EVENT_ACTIVE] = v[PH_DUTY_OFFER] = v[PH_DUTY_SECONDS] = 0;
        v[PH_DUTY_EVENT_M] = v[PH_DUTY_EVENT_DIR] = 0;
    }
    publish_projection(PEO_PHONE_MODEL_V11, &previous, &hub.previous, sizeof(previous), &previous.published_us, now);
    PeoPhoneModelV10 cameras = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V10,
        .session = hub.model.session, .published_us = hub.cameras.published_us
    };
    memcpy(cameras.ack, hub.model.ack, sizeof(cameras.ack));
    memcpy(cameras.value, previous.value, sizeof(cameras.value));
    for (int i = 0; i < PEO_DUTY_MAX; ++i) {
        int index = PH_DUTY_AT(i, DUTY_KIND);
        if (cameras.value[index] >= DUTY_CATALOG_BASE) cameras.value[index] = 0;
    }
    if (cameras.value[PH_DUTY_REASON] > DUTY_PLAYER_CASE) {
        cameras.value[PH_DUTY_REASON] = DUTY_UNAVAILABLE;
        cameras.value[PH_DUTY_KEY] = 0;
    }
    publish_projection(PEO_PHONE_MODEL_V10, &cameras, &hub.cameras, sizeof(cameras), &cameras.published_us, now);

    PeoPhoneModelV9 random = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V9,
        .session = hub.model.session, .published_us = hub.random.published_us
    };
    memcpy(random.ack, hub.model.ack, sizeof(random.ack));
    memcpy(random.value, cameras.value, sizeof(random.value));
    publish_projection(PEO_PHONE_MODEL_V9, &random, &hub.random, sizeof(random), &random.published_us, now);

    PeoPhoneModelV8 duty = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V8,
        .session = hub.model.session, .published_us = hub.duty.published_us
    };
    memcpy(duty.ack, hub.model.ack, sizeof(duty.ack));
    memcpy(duty.value, cameras.value, sizeof(duty.value));
    publish_projection(PEO_PHONE_MODEL_V8, &duty, &hub.duty, sizeof(duty), &duty.published_us, now);

    PeoPhoneModelV7 old = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V7,
        .session = hub.model.session, .published_us = hub.legacy.published_us
    };
    memcpy(old.ack, hub.model.ack, sizeof(old.ack));
    memcpy(old.value, hub.model.state.value, sizeof(old.value));
    publish_projection(PEO_PHONE_MODEL_V7, &old, &hub.legacy, sizeof(old), &old.published_us, now);
}

static void disconnect_phone(void) {
    hub.model = (PeoPhoneModel){ .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION };
    hub.dirty = 1;
}

void peo_phone_files_init(void) {
    PeoPhoneModel prev;
    if (phone_read_file(PEO_PHONE_MODEL, &prev, sizeof(prev)) &&
        prev.magic == PEO_PHONE_MAGIC && prev.version == PEO_PHONE_VERSION &&
        prev.session > hub.epoch && prev.session != UINT64_MAX)
        hub.epoch = prev.session;
    PeoPhoneModelV13 identity;
    if (phone_read_file(PEO_PHONE_MODEL_V13, &identity, sizeof(identity)) &&
        identity.magic == PEO_PHONE_MAGIC && identity.version == PEO_PHONE_VERSION_V13 &&
        identity.session > hub.epoch && identity.session != UINT64_MAX)
        hub.epoch = identity.session;
    hub.identity = (PeoPhoneModelV13){0};
    PeoPhoneModelV12 callouts;
    if (phone_read_file(PEO_PHONE_MODEL_V12, &callouts, sizeof(callouts)) &&
        callouts.magic == PEO_PHONE_MAGIC && callouts.version == PEO_PHONE_VERSION_V12 &&
        callouts.session > hub.epoch && callouts.session != UINT64_MAX)
        hub.epoch = callouts.session;
    hub.callouts = (PeoPhoneModelV12){0};
    PeoPhoneModelV11 previous;
    if (phone_read_file(PEO_PHONE_MODEL_V11, &previous, sizeof(previous)) &&
        previous.magic == PEO_PHONE_MAGIC && previous.version == PEO_PHONE_VERSION_V11 &&
        previous.session > hub.epoch && previous.session != UINT64_MAX)
        hub.epoch = previous.session;
    hub.previous = (PeoPhoneModelV11){0};
    PeoPhoneModelV10 cameras;
    if (phone_read_file(PEO_PHONE_MODEL_V10, &cameras, sizeof(cameras)) &&
        cameras.magic == PEO_PHONE_MAGIC && cameras.version == PEO_PHONE_VERSION_V10 &&
        cameras.session > hub.epoch && cameras.session != UINT64_MAX)
        hub.epoch = cameras.session;
    hub.cameras = (PeoPhoneModelV10){0};
    PeoPhoneModelV9 random;
    if (phone_read_file(PEO_PHONE_MODEL_V9, &random, sizeof(random)) &&
        random.magic == PEO_PHONE_MAGIC && random.version == PEO_PHONE_VERSION_V9 &&
        random.session > hub.epoch && random.session != UINT64_MAX)
        hub.epoch = random.session;
    PeoPhoneModelV8 duty;
    if (phone_read_file(PEO_PHONE_MODEL_V8, &duty, sizeof(duty)) &&
        duty.magic == PEO_PHONE_MAGIC && duty.version == PEO_PHONE_VERSION_V8 &&
        duty.session > hub.epoch && duty.session != UINT64_MAX)
        hub.epoch = duty.session;
    PeoPhoneModelV7 old;
    if (phone_read_file(PEO_PHONE_MODEL_V7, &old, sizeof(old)) &&
        old.magic == PEO_PHONE_MAGIC && old.version == PEO_PHONE_VERSION_V7 &&
        old.session > hub.epoch && old.session != UINT64_MAX)
        hub.epoch = old.session;
    hub.random = (PeoPhoneModelV9){0};
    hub.duty = (PeoPhoneModelV8){0};
    hub.legacy = (PeoPhoneModelV7){0};
    disconnect_phone();
    hub.sampled_us = 0;
    hub.running = 1;
}

void peo_phone_files_stop(void) {
    if (!hub.running) return;
    last_save_us = 0;
    if (hub.model.session) save_career(hub.model.state.value, PEO_PHONE_NOW_US());
    hub.running = 0;
    disconnect_phone();
    publish(PEO_PHONE_NOW_US());
}

static int next_request(int app, PeoPhoneCommand *cmd) {
    return phone_read_file(phone_mailbox(app), cmd, sizeof(*cmd)) &&
        cmd->magic == PEO_PHONE_MAGIC && cmd->session == hub.model.session &&
        cmd->version >= PEO_PHONE_VERSION_V7 && cmd->version <= PEO_PHONE_VERSION &&
        cmd->app == (uint32_t)app && cmd->seq > hub.model.ack[app].seq;
}

static int projected_duty_action(const PeoPhoneCommand *cmd) {
    if (!peo_duty_field(cmd->field) || cmd->version == PEO_PHONE_VERSION) return 1;
    PeoPhoneState projection = {0};
    switch (cmd->version) {
        case PEO_PHONE_VERSION_V13: memcpy(projection.value, hub.identity.value, sizeof(hub.identity.value)); break;
        case PEO_PHONE_VERSION_V12: memcpy(projection.value, hub.callouts.value, sizeof(hub.callouts.value)); break;
        case PEO_PHONE_VERSION_V11: memcpy(projection.value, hub.previous.value, sizeof(hub.previous.value)); break;
        case PEO_PHONE_VERSION_V10: memcpy(projection.value, hub.cameras.value, sizeof(hub.cameras.value)); break;
        case PEO_PHONE_VERSION_V9: memcpy(projection.value, hub.random.value, sizeof(hub.random.value)); break;
        case PEO_PHONE_VERSION_V8: memcpy(projection.value, hub.duty.value, sizeof(hub.duty.value)); break;
        default: return 0;
    }
    return peo_duty_action_current(&projection, cmd->field, cmd->value);
}

static int version_live(uint32_t version, uint64_t now) {
    if (version == PEO_PHONE_VERSION_V13)
        return hub.identity.session == hub.model.session &&
               phone_fresh(now, hub.identity.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V12)
        return hub.callouts.session == hub.model.session &&
               phone_fresh(now, hub.callouts.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V7)
        return hub.legacy.session == hub.model.session &&
               phone_fresh(now, hub.legacy.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V8)
        return hub.duty.session == hub.model.session &&
               phone_fresh(now, hub.duty.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V11)
        return hub.previous.session == hub.model.session &&
               phone_fresh(now, hub.previous.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V10)
        return hub.cameras.session == hub.model.session &&
               phone_fresh(now, hub.cameras.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V9)
        return hub.random.session == hub.model.session &&
               phone_fresh(now, hub.random.published_us, PEO_PHONE_LIVE_US);
    return version == PEO_PHONE_VERSION && phone_fresh(now, hub.model.published_us, PEO_PHONE_LIVE_US);
}

/* A character change need not start a new phone session. Keep the value an
 * absolute choice and bind only off-duty preferences to the displayed player. */
static int command_owner_matches(const PeoPhoneCommand *cmd, const PeoPhoneState *live) {
    if (cmd->version <= PEO_PHONE_VERSION_V13 && cmd->field >= PH_DUTY_AGENCY) return 0;
    if (!peo_duty_preference(cmd->field)) return cmd->reserved == 0;
    return cmd->reserved == (uint32_t)live->value[PH_DUTY_KEY] &&
           cmd->reserved == (uint32_t)hub.model.state.value[PH_DUTY_KEY] &&
           peo_duty_action_current(&hub.model.state, cmd->field, cmd->value);
}

void peo_phone_files_poll(int (*send)(int, int, void *),
                          int (*snapshot)(PeoPhoneState *, void *), void *opaque) {
    if (!hub.running || !send || !snapshot) return;
    uint64_t now = PEO_PHONE_NOW_US();
    if (hub.model.session && !version_live(PEO_PHONE_VERSION, now) && !version_live(PEO_PHONE_VERSION_V13, now) &&
        !version_live(PEO_PHONE_VERSION_V12, now) && !version_live(PEO_PHONE_VERSION_V11, now) &&
        !version_live(PEO_PHONE_VERSION_V10, now) && !version_live(PEO_PHONE_VERSION_V9, now) && !version_live(PEO_PHONE_VERSION_V8, now) &&
        !version_live(PEO_PHONE_VERSION_V7, now))
        disconnect_phone();

    /* At most one in-flight action per app. Keep the high-water mark even
     * when a command is rejected, the resident times out or publication fails. */
    int handled = 0;
    if (hub.model.session) {
        for (int app = 0; app < PH_APPS; ++app) {
            PeoPhoneCommand cmd;
            if (!next_request(app, &cmd)) continue;
            PeoPhoneState live;
            if (!snapshot(&live, opaque)) {
                disconnect_phone();
                publish(PEO_PHONE_NOW_US());
                return;
            }
            now = PEO_PHONE_NOW_US();
            PeoPhoneAck *ack = &hub.model.ack[app];
            ack->seq = cmd.seq;
            /* Consume a request even if only its snapshot expired. A subsequent
             * heartbeat must not resurrect it while the other app is live. */
            if (!version_live(cmd.version, now) ||
                !phone_fresh(now, cmd.sent_us, PEO_PHONE_COMMAND_US))
                ack->code = 504;
            else if (!phone_allowed(app, cmd.field, cmd.value) || !command_owner_matches(&cmd, &live) ||
                     (cmd.version == PEO_PHONE_VERSION_V7 && cmd.field > PH_ENGLISH) ||
                     (cmd.version == PEO_PHONE_VERSION_V8 && cmd.field > PH_DUTY_KEY) ||
                     (cmd.version <= PEO_PHONE_VERSION_V12 && cmd.field >= PH_DUTY_BUY) ||
                     (cmd.version == PEO_PHONE_VERSION_V11 && cmd.field > PH_DUTY_EVENT_ACTIVE) ||
                     (cmd.version == PEO_PHONE_VERSION_V10 && cmd.field > PH_CAMERA_OFFICERS) ||
                     (cmd.version < PEO_PHONE_VERSION_V10 &&
                      (app >= PEO_PRE_CAMERA_APPS || cmd.field > PH_RETIRED_STATUS)) ||
                     !peo_camera_action_current(&live, cmd.field) ||
                     !projected_duty_action(&cmd) || !peo_duty_action_current(&live, cmd.field, cmd.value) ||
                     (cmd.field == PH_GANG_CANCEL && cmd.value != live.value[PH_GANG_ORDER_ID]))
                ack->code = 422;
            else
                ack->code = send(cmd.field, cmd.value, opaque);
            hub.dirty = 1;
            handled = 1;
            /* A synchronous send can take up to a second. Don't let a second
             * command delay publication of the first acknowledgement. */
            break;
        }
    }

    if (!handled && phone_fresh(now, hub.sampled_us, 250000ULL)) return;
    PeoPhoneState current = {0};
    int available = now && snapshot(&current, opaque);
    hub.sampled_us = now = PEO_PHONE_NOW_US();
    if (!available || !now) {
        if (hub.model.session) disconnect_phone();
        if (hub.dirty || hub.identity.session || hub.callouts.session || hub.previous.session || hub.cameras.session ||
            hub.random.session || hub.duty.session || hub.legacy.session) publish(now);
        return;
    }
    if (!hub.model.session) {
        hub.epoch = now > hub.epoch ? now : hub.epoch + 1;
        hub.model.session = hub.epoch;
        hub.dirty = 1;
    }
    save_career(current.value, now);
    if (memcmp(&current, &hub.model.state, sizeof(current))) {
        hub.model.state = current;
        hub.dirty = 1;
    }
    publish(now);
}
