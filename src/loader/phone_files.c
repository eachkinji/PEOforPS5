#include "phone_files.h"
#include "peo_phone_wire.h"
#include <string.h>

static struct {
    PeoPhoneModel model;
    PeoPhoneModelV9 random;
    PeoPhoneModelV8 duty;
    PeoPhoneModelV7 legacy;
    uint64_t epoch, sampled_us;
    int running, dirty;
} hub;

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

    PeoPhoneModelV9 random = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V9,
        .session = hub.model.session, .published_us = hub.random.published_us
    };
    memcpy(random.ack, hub.model.ack, sizeof(random.ack));
    memcpy(random.value, hub.model.state.value, sizeof(random.value));
    publish_projection(PEO_PHONE_MODEL_V9, &random, &hub.random, sizeof(random), &random.published_us, now);

    PeoPhoneModelV8 duty = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION_V8,
        .session = hub.model.session, .published_us = hub.duty.published_us
    };
    memcpy(duty.ack, hub.model.ack, sizeof(duty.ack));
    memcpy(duty.value, hub.model.state.value, sizeof(duty.value));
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
    hub.running = 0;
    disconnect_phone();
    publish(PEO_PHONE_NOW_US());
}

static int next_request(int app, PeoPhoneCommand *cmd) {
    return phone_read_file(phone_mailbox(app), cmd, sizeof(*cmd)) &&
        cmd->magic == PEO_PHONE_MAGIC && cmd->session == hub.model.session &&
        (cmd->version == PEO_PHONE_VERSION || cmd->version == PEO_PHONE_VERSION_V9 ||
         cmd->version == PEO_PHONE_VERSION_V8 ||
         cmd->version == PEO_PHONE_VERSION_V7) &&
        cmd->app == (uint32_t)app && cmd->seq > hub.model.ack[app].seq;
}

static int version_live(uint32_t version, uint64_t now) {
    if (version == PEO_PHONE_VERSION_V7)
        return hub.legacy.session == hub.model.session &&
               phone_fresh(now, hub.legacy.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V8)
        return hub.duty.session == hub.model.session &&
               phone_fresh(now, hub.duty.published_us, PEO_PHONE_LIVE_US);
    if (version == PEO_PHONE_VERSION_V9)
        return hub.random.session == hub.model.session &&
               phone_fresh(now, hub.random.published_us, PEO_PHONE_LIVE_US);
    return version == PEO_PHONE_VERSION && phone_fresh(now, hub.model.published_us, PEO_PHONE_LIVE_US);
}

void peo_phone_files_poll(int (*send)(int, int, void *),
                          int (*snapshot)(PeoPhoneState *, void *), void *opaque) {
    if (!hub.running || !send || !snapshot) return;
    uint64_t now = PEO_PHONE_NOW_US();
    if (hub.model.session && !version_live(PEO_PHONE_VERSION, now) &&
        !version_live(PEO_PHONE_VERSION_V9, now) && !version_live(PEO_PHONE_VERSION_V8, now) &&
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
            else if (cmd.reserved || !phone_allowed(app, cmd.field, cmd.value) ||
                     (cmd.version == PEO_PHONE_VERSION_V7 && cmd.field > PH_ENGLISH) ||
                     (cmd.version == PEO_PHONE_VERSION_V8 && cmd.field > PH_DUTY_KEY) ||
                     (cmd.version != PEO_PHONE_VERSION &&
                      (app >= PEO_PRE_CAMERA_APPS || cmd.field > PH_RANDOM_STATUS)) ||
                     !peo_camera_action_current(&live, cmd.field) ||
                     !peo_duty_action_current(&live, cmd.field, cmd.value) ||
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
        if (hub.dirty || hub.random.session || hub.duty.session || hub.legacy.session) publish(now);
        return;
    }
    if (!hub.model.session) {
        hub.epoch = now > hub.epoch ? now : hub.epoch + 1;
        hub.model.session = hub.epoch;
        hub.dirty = 1;
    }
    if (memcmp(&current, &hub.model.state, sizeof(current))) {
        hub.model.state = current;
        hub.dirty = 1;
    }
    publish(now);
}
