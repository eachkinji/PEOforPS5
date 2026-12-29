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
    for (int field = PH_DUTY_SWAT; field <= PH_DUTY_HANDOVER; ++field)
        if (v[field]) return 0;
    for (int field = PH_DUTY_ID; field <= PH_DUTY_EQUIP; ++field)
        if (v[field]) return 0;
    if ((unsigned)v[PH_DUTY_RADIO] > 1 || v[PH_DUTY_RESULT_SEQ] < 0) return 0;
    if (v[PH_DUTY_BUY] || (unsigned)v[PH_DUTY_IDENTITY] > 3 || (unsigned)v[PH_DUTY_BADGE] > 16) return 0;
    if (!peo_phone_valid(PH_DUTY_AGENCY, v[PH_DUTY_AGENCY]) ||
        !peo_phone_valid(PH_DUTY_UNIFORM, v[PH_DUTY_UNIFORM]) ||
        (unsigned)v[PH_DUTY_DRESS] > 5) return 0;
    if ((unsigned)v[PH_CALLOUT_MASK] > 15 || (unsigned)v[PH_CALLOUT_ID] >= CO_COUNT ||
        (unsigned)v[PH_CALLOUT_STAGE] > 4 || (unsigned)v[PH_DUTY_PROFILE] > 100 ||
        (unsigned)v[PH_DUTY_VERDICT] > 3 || v[PH_DUTY_AGE] < 0 ||
        (unsigned)v[PH_DUTY_HISTORY_COUNT] > PEO_DUTY_HISTORY_MAX) return 0;
    for (int i = 0; i < v[PH_DUTY_HISTORY_COUNT]; ++i)
        if ((unsigned)v[PH_DUTY_LOG(i,DUTY_LOG_KIND)] >= DUTY_CALLOUT_BASE + CO_COUNT ||
            (unsigned)v[PH_DUTY_LOG(i,DUTY_LOG_OUTCOME)] > 9 ||
            (unsigned)v[PH_DUTY_LOG(i,DUTY_LOG_VERDICT)] > 3) return 0;
    for (int field = PH_DUTY_ROLE; field <= PH_DUTY_EVENT_ACTIVE; ++field)
        if (v[field] < 0) return 0;
    if (v[PH_DUTY_ROLE] > DUTY_ROLE_SWAT || v[PH_DUTY_POST] > 13 || v[PH_DUTY_POST_M] > 99999 ||
        v[PH_DUTY_POST_DIR] > 7 || v[PH_DUTY_PINNED] > 1 || v[PH_DUTY_SECONDS] > 20 ||
        v[PH_DUTY_CAR] > DUTY_UNIT_RETURNING || v[PH_DUTY_BUDDY] > DUTY_UNIT_RETURNING ||
        v[PH_DUTY_FIELD] > DUTY_F_TRANSFER || v[PH_DUTY_REP] > 100 || v[PH_DUTY_RANK] > 9 ||
        v[PH_DUTY_EVENT] > 4 || v[PH_DUTY_EVENT_DIR] > 7 || v[PH_DUTY_EVENT_M] > 99999) return 0;
    if ((unsigned)v[PH_DUTY_ACTIVE] > 1 || (unsigned)v[PH_DUTY_REASON] > DUTY_SUSPENDED ||
        v[PH_DUTY_SELECTED] < 0 || (unsigned)v[PH_DUTY_COUNT] > PEO_DUTY_MAX) return 0;
    int key = v[PH_DUTY_KEY];
    if (key && (!peo_phone_valid(PH_DUTY_SET, key) || (key & 1) == v[PH_DUTY_ACTIVE])) return 0;
    for (int i = 0; i < v[PH_DUTY_COUNT]; ++i) {
        const int32_t *row = &v[PH_DUTY_AT(i, DUTY_TOKEN)];
        int inquiry = row[DUTY_STATE] == DUTY_INQUIRY;
        if (row[DUTY_TOKEN] <= 0 || (inquiry ? (row[DUTY_STARS] != 0 ||
            row[DUTY_KIND] < DUTY_CALLOUT_BASE || row[DUTY_KIND] >= DUTY_CALLOUT_BASE + CO_COUNT ||
            row[DUTY_SUPPORT] != DUTY_NONE) : (row[DUTY_STARS] < 1 || row[DUTY_STARS] > 5 ||
            (unsigned)row[DUTY_KIND] >= DUTY_CATALOG_LIMIT)) || (unsigned)row[DUTY_METERS] > 99999 ||
            (unsigned)row[DUTY_BEARING] > 7 || (unsigned)row[DUTY_STATE] > DUTY_INQUIRY ||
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
        int button = field == PH_RETIRED_ARREST || field == PH_RETIRED_PURSUIT ||
                     field == PH_GANG_CANCEL || field == PH_GANG_CALL ||
                     field == PH_PHOTO_POLICE || field == PH_PHOTO_GANG;
        if (button ? value != 0 : !peo_phone_valid(field, value)) return 0;
    }
    if ((unsigned)m->state.value[PH_PHOTO_STAGE] > PHOTO_EXIT ||
        (unsigned)m->state.value[PH_PHOTO_COUNT] > PEO_PHOTO_MAX) return 0;
    if (m->state.value[PH_GANG_ORDER_ID] < 0 || !valid_duty_rows(&m->state)) return 0;
    if (m->state.value[PH_FPV_START] || m->state.value[PH_BODYCAM_START] ||
        (unsigned)m->state.value[PH_CAMERA_STATE] > PEO_CAMERA_NO_PAD ||
        (unsigned)m->state.value[PH_CAMERA_OFFICERS] > 160) return 0;
    if (m->state.value[PH_RETIRED_MODE] || m->state.value[PH_RETIRED_STATUS]) return 0;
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
    /* A toggle must never reverse meaning between the preview and the tap. */
    const int32_t *live = client.model.state.value;
    int start = (field == PH_DUTY_SWAT || field == PH_DUTY_SET) && (value & 1);
    if (((peo_duty_preference(field) || start) &&
         (before.value[PH_DUTY_KEY] != live[PH_DUTY_KEY] ||
          before.value[PH_DUTY_AGENCY] != live[PH_DUTY_AGENCY] ||
          before.value[PH_DUTY_UNIFORM] != live[PH_DUTY_UNIFORM])) ||
        (field == PH_DUTY_BUY && (before.value[PH_DUTY_ROLE] != live[PH_DUTY_ROLE] ||
                                  before.value[PH_DUTY_POST] != live[PH_DUTY_POST] ||
                                  before.value[PH_DUTY_PAY] != live[PH_DUTY_PAY])) ||
        (field == PH_DUTY_PIN && (before.value[PH_DUTY_POST] != live[PH_DUTY_POST] ||
                                  before.value[PH_DUTY_PINNED] != live[PH_DUTY_PINNED])) ||
        (field == PH_DUTY_GARAGE && before.value[PH_DUTY_CAR] != live[PH_DUTY_CAR]) ||
        (field == PH_DUTY_PARTNER && before.value[PH_DUTY_BUDDY] != live[PH_DUTY_BUDDY]) ||
        (((field >= PH_DUTY_STOP && field <= PH_DUTY_HANDOVER) ||
          (field >= PH_DUTY_ID && field <= PH_DUTY_EQUIP) || field == PH_DUTY_BUY) &&
         before.value[PH_DUTY_FIELD] != live[PH_DUTY_FIELD])) {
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
        .app = (uint32_t)client.app, .field = field, .value = value,
        .reserved = peo_duty_preference(field) ? (uint32_t)live[PH_DUTY_KEY] : 0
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
