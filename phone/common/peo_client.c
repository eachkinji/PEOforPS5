#include "peo_client.h"
#include "peo_phone_wire.h"

typedef struct {
    PeoPhoneModel model;
    uint64_t polled_us, seq, sent_us, pending_session;
    int app, initialized;
    PeoResult result;
} PeoClient;

static PeoClient client;

static PeoResult command_result(int code) {
    switch (code) {
        case 200: return PEO_ACCEPTED;
        case 409: return PEO_BUSY;
        case 422: return PEO_REJECTED;
        case 504: return PEO_TIMEOUT;
        default: return PEO_ERROR;
    }
}

static int valid_duty_rows(const PeoPhoneState *state) {
    const int32_t *v = state->value;
    for (int field = PH_DUTY_SET; field <= PH_DUTY_BACKUP; ++field)
        if (v[field]) return 0;
    if ((unsigned)v[PH_DUTY_ACTIVE] > 1 || (unsigned)v[PH_DUTY_REASON] > DUTY_PLAYER_CASE ||
        v[PH_DUTY_SELECTED] < 0 || (unsigned)v[PH_DUTY_COUNT] > PEO_DUTY_MAX) return 0;
    int key = v[PH_DUTY_KEY];
    if (key && (!peo_phone_valid(PH_DUTY_SET, key) || (key & 1) == v[PH_DUTY_ACTIVE])) return 0;
    for (int i = 0; i < v[PH_DUTY_COUNT]; ++i) {
        const int32_t *row = &v[PH_DUTY_AT(i, DUTY_TOKEN)];
        if (row[DUTY_TOKEN] <= 0 || row[DUTY_STARS] < 1 || row[DUTY_STARS] > 5 ||
            (unsigned)row[DUTY_KIND] > 6 || (unsigned)row[DUTY_METERS] > 99999 ||
            (unsigned)row[DUTY_BEARING] > 7 || (unsigned)row[DUTY_STATE] > DUTY_CUSTODY ||
            (unsigned)row[DUTY_SUPPORT] > DUTY_INITIAL) return 0;
        for (int j = 0; j < i; ++j)
            if (row[DUTY_TOKEN] == v[PH_DUTY_AT(j, DUTY_TOKEN)]) return 0;
    }
    return 1;
}

static int read_model(PeoPhoneModel *m) {
    if (!phone_read_file(PEO_PHONE_MODEL, m, sizeof(*m)) ||
        m->magic != PEO_PHONE_MAGIC || m->version != PEO_PHONE_VERSION || !m->session ||
        !phone_fresh(PEO_PHONE_NOW_US(), m->published_us, PEO_PHONE_LIVE_US)) return 0;
    /* The apps use some of these fields as indices into labels. */
    for (int field = PH_STARS; field < PH_VCPD_ENABLED; ++field) {
        /* Button arguments are never persisted in a snapshot. */
        int value = m->state.value[field];
        int button = field == PH_GANG_CANCEL || field == PH_GANG_CALL ||
                     field == PH_PHOTO_POLICE || field == PH_PHOTO_GANG;
        if (button ? value != 0 : !peo_phone_valid(field, value)) return 0;
    }
    if ((unsigned)m->state.value[PH_PHOTO_STAGE] > PHOTO_EXIT ||
        (unsigned)m->state.value[PH_PHOTO_COUNT] > PEO_PHOTO_MAX) return 0;
    if (m->state.value[PH_GANG_ORDER_ID] < 0 || !valid_duty_rows(&m->state)) return 0;
    if (m->state.value[PH_FPV_START] || m->state.value[PH_BODYCAM_START] ||
        (unsigned)m->state.value[PH_CAMERA_STATE] > PEO_CAMERA_NO_PAD ||
        (unsigned)m->state.value[PH_CAMERA_OFFICERS] > 160) return 0;
    if (!peo_phone_valid(PH_RANDOM_MODE, m->state.value[PH_RANDOM_MODE]) ||
        (unsigned)m->state.value[PH_RANDOM_STATUS] > PEO_RANDOM_WITNESSED) return 0;
    return (unsigned)m->state.value[PH_GANG_PHASE] <= PEO_GANG_PHASE_HOLDING &&
           (unsigned)m->state.value[PH_GANG_CURRENT] <= PEO_GANG_FACTION_MAX;
}

void peo_client_init(enum PeoPhoneApp app) {
    client = (PeoClient){ .app = app, .initialized = (unsigned)app < PH_APPS };
    if (!client.initialized) return;
    /* Never continue the previous app instance's pending action. */
    remove(phone_mailbox(app));
    peo_client_poll();
}

void peo_client_poll(void) {
    if (!client.initialized) return;
    uint64_t interval = client.pending_session ? 50000ULL : 200000ULL;
    if (phone_fresh(PEO_PHONE_NOW_US(), client.polled_us, interval)) return;
    PeoPhoneModel m;
    int ok = read_model(&m);
    uint64_t now = client.polled_us = PEO_PHONE_NOW_US();
    if (!ok) {
        client.model.session = 0;
        client.result = PEO_OFFLINE;
        /* A single unreadable snapshot must not lose an in-flight result.
         * Never resend. Keep only the original session and sequence until timeout. */
        if (!phone_fresh(now, client.sent_us, PEO_PHONE_WAIT_US))
            client.pending_session = 0;
        return;
    }
    PeoPhoneAck ack = m.ack[client.app];
    if (m.session == client.pending_session) {
        if (ack.seq == client.seq) client.result = command_result(ack.code);
        else if (!phone_fresh(now, client.sent_us, PEO_PHONE_WAIT_US)) client.result = PEO_TIMEOUT;
        else client.result = PEO_PENDING;
        if (client.result != PEO_PENDING) client.pending_session = 0;
    } else if (m.session != client.model.session) {
        client.pending_session = 0;
        client.result = PEO_READY;
        client.seq = ack.seq;
    }
    /* During an upgrade an older instance may have used the shared mailbox.
     * Never change the sequence of our own outstanding request. */
    if (!client.pending_session && ack.seq > client.seq) client.seq = ack.seq;
    client.model = m;
}

int peo_client_online(void) {
    return client.model.session &&
           phone_fresh(PEO_PHONE_NOW_US(), client.model.published_us, PEO_PHONE_LIVE_US);
}

int peo_client_waiting(void) {
    return client.pending_session != 0;
}

uint64_t peo_client_session(void) {
    return peo_client_online() ? client.model.session : 0;
}

int peo_client_send(int field, int value) {
    if (!peo_client_online() || peo_client_waiting()) return 0;
    if (!phone_allowed(client.app, field, value) ||
        !peo_camera_action_current(&client.model.state, field) ||
        !peo_duty_action_current(&client.model.state, field, value)) {
        client.result = PEO_REJECTED;
        return 0;
    }
    /* A click made against an older game session must not reach a new one. */
    uint64_t session = client.model.session;
    PeoPhoneState before = client.model.state;
    client.polled_us = 0;
    peo_client_poll();
    if (session != client.model.session) return 0;
    if (!peo_camera_action_current(&client.model.state, field) ||
        !peo_duty_action_current(&client.model.state, field, value) ||
        (field == PH_GANG_CANCEL && value != client.model.state.value[PH_GANG_ORDER_ID])) {
        client.result = PEO_REJECTED;
        return 0;
    }
    /* Another UI can change the order after the last preview was drawn. */
    if (field == PH_CALL) {
        for (int i = PH_STARS; i <= PH_DISPATCH; ++i) {
            if (before.value[i] != client.model.state.value[i]) {
                client.result = PEO_REJECTED;
                return 0;
            }
        }
    }
    uint64_t now = PEO_PHONE_NOW_US();
    if (client.seq == UINT64_MAX || !now) {
        client.result = PEO_ERROR;
        return 0;
    }
    PeoPhoneCommand cmd = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION, .session = session,
        .seq = now > client.seq ? now : client.seq + 1, .sent_us = now,
        .app = (uint32_t)client.app, .field = field, .value = value
    };
    if (!phone_replace(phone_mailbox(client.app), &cmd, sizeof(cmd))) {
        client.result = PEO_ERROR;
        return 0;
    }
    client.seq = cmd.seq;
    client.sent_us = now;
    client.pending_session = session;
    client.result = PEO_PENDING;
    return 1;
}

int peo_client_get(int field) {
    if (!client.model.session || (unsigned)field >= PH_COUNT) return 0;
    return client.model.state.value[field];
}

PeoResult peo_client_result(void) {
    return peo_client_online() ? client.result : PEO_OFFLINE;
}
