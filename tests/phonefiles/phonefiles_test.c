/* No PS5 or SDK needed. Simulate both independent app processes on the same
 * clock and disk, replacing only the two host callbacks and wall clock. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

static uint64_t now_us = 100000000ULL;
#define PEO_PHONE_NOW_US() now_us
#define PEO_PHONE_DIR "build/test-phonefiles"
#include "phone_files.c"
#include "../../phone/common/peo_client.c"

typedef struct {
    int live, code, sends, field, value;
    PeoPhoneState state;
} FakeGame;

static FakeGame game = {
    .live = 1, .code = 200,
    .state.value = { [PH_STARS] = 2, [PH_GANG_SIZE] = 3, [PH_GANG_HOLD_RADIUS] = 20,
                     [PH_VCPD_ENABLED] = 1, [PH_DUTY_KEY] = 3 }
};

static int dispatch(int field, int value, void *user) {
    assert(user == &game && game.live && peo_phone_valid(field, value));
    ++game.sends;
    game.field = field;
    game.value = value;
    if (game.code == 200) {
        switch (field) {
            case PH_DUTY_SET:
                assert(value == game.state.value[PH_DUTY_KEY]);
                game.state.value[PH_DUTY_ACTIVE] = value & 1;
                game.state.value[PH_DUTY_KEY] = value ^ 1;
                break;
            case PH_DUTY_FOCUS: game.state.value[PH_DUTY_SELECTED] = value; break;
            case PH_DUTY_LEAVE: game.state.value[PH_DUTY_SELECTED] = 0; break;
            case PH_DUTY_BACKUP: case PH_GANG_CANCEL: case PH_PHOTO_POLICE: case PH_PHOTO_GANG: break;
            case PH_DUTY_ID: case PH_DUTY_LICENSE: case PH_DUTY_PLATE: case PH_DUTY_BREATH:
            case PH_DUTY_DRUG: case PH_DUTY_SEARCH: case PH_DUTY_TICKET: case PH_DUTY_WARN:
            case PH_DUTY_RELEASE: case PH_DUTY_RELIEVE: case PH_DUTY_INSPECT:
            case PH_DUTY_EQUIP: case PH_DUTY_BUY: break;
            case PH_BODYCAM_START: case PH_FPV_START: break;
            default: game.state.value[field] = value;
        }
    }
    return game.code;
}

static int sample(PeoPhoneState *out, void *user) {
    assert(user == &game);
    *out = game.state;
    return game.live;
}

static void tick(int ms) {
    now_us += (uint64_t)ms * 1000U;
    peo_phone_files_poll(dispatch, sample, &game);
    peo_client_poll();
}

static PeoPhoneModelV7 legacy_snapshot(void) {
    PeoPhoneModelV7 old;
    assert(phone_read_file(PEO_PHONE_DIR "/phone.state", &old, 232));
    assert(old.magic == PEO_PHONE_MAGIC && old.version == 7 && !old.padding);
    assert(old.session == hub.model.session && !memcmp(old.ack, hub.model.ack, sizeof(old.ack)));
    assert(!memcmp(old.value, hub.model.state.value, sizeof(old.value)));
    return old;
}

static PeoPhoneModelV8 duty_snapshot(void) {
    PeoPhoneModelV8 duty;
    assert(phone_read_file(PEO_PHONE_DIR "/phone.v8.state", &duty, 488));
    assert(duty.magic == PEO_PHONE_MAGIC && duty.version == 8);
    assert(duty.session == hub.model.session && !memcmp(duty.ack, hub.model.ack, sizeof(duty.ack)));
    PeoPhoneState compatible = hub.model.state;
    for (int i = 0; i < PEO_DUTY_MAX; ++i) {
        int kind = PH_DUTY_AT(i, DUTY_KIND);
        if (i >= compatible.value[PH_DUTY_COUNT])
            memset(compatible.value + PH_DUTY_AT(i, 0), 0, DUTY_STRIDE * sizeof(int32_t));
        if (compatible.value[kind] > 6) compatible.value[kind] = 0;
    }
    if (compatible.value[PH_DUTY_REASON] > DUTY_PLAYER_CASE) {
        compatible.value[PH_DUTY_REASON] = DUTY_UNAVAILABLE;
        compatible.value[PH_DUTY_KEY] = 0;
    }
    assert(!memcmp(duty.value, compatible.value, sizeof(duty.value)));
    return duty;
}

static void check_two_apps(void) {
    peo_client_init(PH_APP_VCPD);
    assert(!peo_client_online() && !peo_client_session() && !peo_client_send(PH_CALL, 0));
    peo_phone_files_init();
    tick(250);
    assert(peo_client_result() == PEO_READY && peo_client_get(PH_STARS) == 2);
    assert(peo_client_get(-1) == 0 && peo_client_get(PH_COUNT) == 0);
    assert(!peo_client_send(PH_GANG_CALL, 0) && !peo_client_send(PH_WANTED, 1));
    assert(!peo_client_send(PH_SCANNER, 3) && !peo_client_send(PH_DISPATCH, -1));
    assert(peo_client_send(PH_STARS, 4) && !peo_client_send(PH_CANCEL, 0));
    PeoClient vcpd = client;
    peo_client_init(PH_APP_GANG);
    assert(peo_client_get(PH_GANG_SIZE) == 3 && !peo_client_send(PH_CALL, 0));
    assert(peo_client_send(PH_GANG_SIZE, 1));
    tick(50);
    assert(game.sends == 1 && game.field == PH_STARS && game.value == 4);
    assert(peo_client_result() == PEO_PENDING);
    tick(50);
    assert(game.sends == 2 && game.field == PH_GANG_SIZE);
    assert(peo_client_result() == PEO_ACCEPTED && peo_client_get(PH_GANG_SIZE) == 1);
    client = vcpd;
    peo_client_poll();
    assert(peo_client_result() == PEO_ACCEPTED && peo_client_get(PH_STARS) == 4);
    uint64_t last = client.model.published_us;
    for (int i = 0; i < 38; ++i) tick(50);
    assert(game.sends == 2 && client.model.published_us == last);
    tick(250);
    assert(client.model.published_us > last);
    game.state.value[PH_STARS] = 5;
    tick(250);
    assert(peo_client_get(PH_STARS) == 5);
}

static void check_ack_and_expiry(void) {
    const int codes[] = { 409, 422, 504, 503, 200 };
    const PeoResult results[] = { PEO_BUSY, PEO_REJECTED, PEO_TIMEOUT, PEO_ERROR, PEO_ACCEPTED };
    int count = game.sends;
    for (unsigned i = 0; i < sizeof(codes) / sizeof(codes[0]); ++i) {
        game.code = codes[i];
        assert(peo_client_send(PH_REINFORCE, 255));
        tick(50);
        assert(peo_client_result() == results[i]);
        tick(250);
        assert(game.sends == ++count && peo_client_result() == results[i]);
    }
    assert(peo_client_send(PH_CALL, 0));
    tick(1600);
    assert(peo_client_result() == PEO_TIMEOUT && game.sends == count);
    assert(peo_client_send(PH_CANCEL, 0));
    now_us += PEO_PHONE_WAIT_US;
    peo_client_poll();
    assert(peo_client_result() == PEO_TIMEOUT);
    tick(50);
    assert(game.sends == count);
    assert(peo_client_send(PH_CALL, 0));
    game.live = 0;
    tick(250);
    assert(!peo_client_online() && game.sends == count);
    game.live = 1;
    tick(250);
    assert(peo_client_online() && game.sends == count);
    assert(peo_client_send(PH_CALL, 0));
    uint64_t old = peo_client_session();
    assert(old);
    peo_phone_files_init();
    tick(250);
    assert(old != peo_client_session() && game.sends == count && peo_client_result() == PEO_READY);
    assert(peo_client_send(PH_CALL, 0));
    peo_client_init(PH_APP_VCPD);
    tick(250);
    assert(game.sends == count && peo_client_result() == PEO_READY);
    now_us += PEO_PHONE_LIVE_US;
    assert(!peo_client_online() && !peo_client_session() && !peo_client_send(PH_CALL, 0));
    tick(250);
    assert(peo_client_online() && game.sends == count);
}

/* Simulate a single failed read without changing the host's epoch or queue. */
static void miss_snapshot(void) {
    now_us += 50000;
    assert(!rename(PEO_PHONE_MODEL, PEO_PHONE_MODEL ".held"));
    peo_client_poll();
    assert(!peo_client_online() && !peo_client_session() && !peo_client_get(PH_STARS));
    assert(peo_client_result() == PEO_OFFLINE && !peo_client_send(PH_CANCEL, 0));
    assert(!rename(PEO_PHONE_MODEL ".held", PEO_PHONE_MODEL));
}

static void check_reply_recovery(void) {
    peo_client_init(PH_APP_VCPD);
    uint64_t session = peo_client_session();
    int count = game.sends;
    for (int accepted = 0; accepted <= 1; ++accepted) {
        game.code = accepted ? 200 : 422;
        assert(peo_client_send(PH_CALL, 0));
        peo_phone_files_poll(dispatch, sample, &game);
        assert(game.sends == ++count);
        miss_snapshot();
        assert(peo_client_waiting());
        tick(250);
        assert(peo_client_session() == session && !peo_client_waiting());
        assert(peo_client_result() == (accepted ? PEO_ACCEPTED : PEO_REJECTED));
        assert(game.sends == count);
    }

    /* Recovery before the acknowledgement is not permission to overwrite it. */
    assert(peo_client_send(PH_CALL, 0));
    miss_snapshot();
    now_us += 50000;
    peo_client_poll();
    assert(peo_client_result() == PEO_PENDING && !peo_client_send(PH_CANCEL, 0));
    tick(50);
    assert(peo_client_result() == PEO_ACCEPTED && game.sends == ++count);

    assert(peo_client_send(PH_CALL, 0));
    miss_snapshot();
    peo_phone_files_init();
    tick(250);
    assert(peo_client_session() != session && peo_client_result() == PEO_READY);
    assert(!peo_client_waiting() && game.sends == count);
    assert(peo_client_send(PH_CALL, 0));
    now_us += PEO_PHONE_WAIT_US;
    miss_snapshot();
    assert(!peo_client_waiting());
    tick(250);
    assert(peo_client_result() == PEO_READY && game.sends == count);
    puts("PASS lost snapshot, original acknowledgement, no duplicate, new session and deadline");
}

static void check_retired_requests(void) {
    int count = game.sends;
    for (int app = 0; app < PH_APPS; ++app) {
        peo_client_init(app);
        const int retired[][2] = {
            {PH_PHOTO_POLICE, 0}, {PH_PHOTO_POLICE, 1}, {PH_PHOTO_POLICE, 2},
            {PH_PHOTO_GANG, 0}, {PH_PHOTO_GANG, 1}, {PH_PHOTO_GANG, 2},
            {PH_GANG_CALL, 0}, {PH_GANG_CALL, 1}
        };
        for (unsigned i = 0; i < sizeof retired / sizeof retired[0]; ++i) {
            assert(!peo_client_send(retired[i][0], retired[i][1]) && peo_client_result() == PEO_REJECTED);
            PeoPhoneCommand cmd = {
                .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION, .session = peo_client_session(),
                .seq = now_us, .sent_us = now_us, .app = (uint32_t)app,
                .field = retired[i][0], .value = retired[i][1]
            };
            assert(phone_replace(phone_mailbox(app), &cmd, sizeof(cmd)));
            tick(50);
            assert(hub.model.ack[app].seq == cmd.seq && hub.model.ack[app].code == 422);
            assert(game.sends == count);
        }
    }
    peo_client_init(PH_APP_VCPD);
    puts("PASS retired photo and gang call commands rejected by client and host");
}

static void check_last_moment_changes(void) {
    int count = game.sends;
    peo_client_init(PH_APP_VCPD);
    int old = peo_client_get(PH_DISPATCH);
    game.state.value[PH_DISPATCH] = !old;
    now_us += 250000;
    peo_phone_files_poll(dispatch, sample, &game);
    assert(peo_client_get(PH_DISPATCH) == old);
    assert(!peo_client_send(PH_CALL, 0));
    assert(peo_client_result() == PEO_REJECTED && peo_client_get(PH_DISPATCH) == !old);
    tick(250);
    assert(game.sends == count);
}

static void check_gang_weapons(void) {
    int stars = peo_client_get(PH_STARS);
    for (int tier = 0; tier <= PEO_GANG_WEAPON_MAX; ++tier) {
        peo_client_init(PH_APP_GANG);
        assert(peo_client_send(PH_GANG_WEAPON, tier));
        tick(50);
        assert(peo_client_result() == PEO_ACCEPTED && peo_client_get(PH_GANG_WEAPON) == tier);
        assert(!peo_client_send(PH_GANG_VEHICLE, 4) && !peo_client_send(PH_GANG_WEAPON, PEO_GANG_WEAPON_MAX + 1));
        peo_client_init(PH_APP_VCPD);
        assert(peo_client_online() && peo_client_get(PH_STARS) == stars);
        assert(!peo_client_send(PH_GANG_WEAPON, tier));
    }
    peo_client_init(PH_APP_VCPD);
}

static void check_gang_factions(void) {
    peo_client_init(PH_APP_GANG);
    assert(!peo_client_get(PH_GANG_FACTION) && !peo_client_get(PH_GANG_CURRENT));
    assert(!peo_client_send(PH_GANG_AIR, -1) && !peo_client_send(PH_GANG_AIR, 2));
    assert(peo_client_send(PH_GANG_AIR, 1));
    tick(50);
    assert(peo_client_get(PH_GANG_AIR) == 1);
    assert(peo_client_send(PH_GANG_AIR, 0));
    tick(50);
    assert(peo_client_get(PH_GANG_AIR) == 0);
    assert(!peo_client_send(PH_GANG_FACTION, -1));
    assert(!peo_client_send(PH_GANG_FACTION, PEO_GANG_FACTION_MAX + 1));
    assert(!peo_client_send(PH_GANG_CURRENT, PEO_FACTION_BLACK_MOTH));
    int vehicle = peo_client_get(PH_GANG_VEHICLE), weapon = peo_client_get(PH_GANG_WEAPON);
    for (int id = 0; id <= PEO_GANG_FACTION_MAX; ++id) {
        assert(peo_client_send(PH_GANG_FACTION, id));
        tick(50);
        assert(peo_client_result() == PEO_ACCEPTED && peo_client_get(PH_GANG_FACTION) == id);
        assert(peo_client_get(PH_GANG_VEHICLE) == vehicle && peo_client_get(PH_GANG_WEAPON) == weapon);
        assert(!peo_client_get(PH_GANG_CURRENT));
    }
    int count = game.sends;
    assert(peo_client_send(PH_GANG_FACTION, PEO_FACTION_RANDOM));
    tick(50);
    assert(game.sends == ++count && peo_client_get(PH_GANG_FACTION) == PEO_FACTION_RANDOM);

    /* v2's vehicle field shares the current faction index. Reject old commands
     * before interpreting their fields, and never accept writes to the draw. */
    PeoPhoneCommand cmd = {
        .magic = PEO_PHONE_MAGIC, .version = 2, .session = peo_client_session(),
        .seq = now_us, .sent_us = now_us, .app = PH_APP_GANG, .field = PH_GANG_FACTION, .value = 1
    };
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    tick(50);
    assert(game.sends == count && !peo_client_get(PH_GANG_FACTION));
    cmd.version = 5;
    cmd.seq++;
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    tick(50);
    assert(game.sends == count && !peo_client_get(PH_GANG_FACTION));
    cmd.version = PEO_PHONE_VERSION;
    cmd.field = PH_GANG_CURRENT;
    cmd.seq++;
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    tick(50);
    assert(hub.model.ack[PH_APP_GANG].code == 422 && game.sends == count);

    /* The running order keeps its draw when the user edits the next call. */
    game.state.value[PH_GANG_ACTIVE] = 1;
    game.state.value[PH_GANG_PHASE] = PEO_GANG_PHASE_SUPPORT;
    game.state.value[PH_GANG_CURRENT] = PEO_FACTION_BLACK_MOTH;
    tick(250);
    assert(peo_client_get(PH_GANG_CURRENT) == PEO_FACTION_BLACK_MOTH);
    for (int phase = PEO_GANG_PHASE_CONTROL; phase < PEO_GANG_PHASE_DONE; ++phase) {
        game.state.value[PH_GANG_PHASE] = phase;
        tick(250);
        assert(peo_client_online() && peo_client_get(PH_GANG_PHASE) == phase);
    }
    assert(peo_client_send(PH_GANG_FACTION, PEO_FACTION_FINAL_CHAPTER));
    tick(50);
    assert(peo_client_get(PH_GANG_FACTION) == PEO_FACTION_FINAL_CHAPTER);
    assert(peo_client_get(PH_GANG_CURRENT) == PEO_FACTION_BLACK_MOTH);
    peo_client_init(PH_APP_VCPD);
    assert(peo_client_online() && !peo_client_send(PH_GANG_FACTION, 0));
    assert(!peo_client_send(PH_GANG_CURRENT, 0));
    game.state.value[PH_GANG_ACTIVE] = 0;
    game.state.value[PH_GANG_PHASE] = PEO_GANG_PHASE_DONE;
    game.state.value[PH_GANG_CURRENT] = 0;
    tick(250);
    assert(!peo_client_get(PH_GANG_CURRENT) && peo_client_get(PH_GANG_FACTION) == PEO_FACTION_FINAL_CHAPTER);
}

static void check_order_recall(void) {
    int count = game.sends;
    peo_client_init(PH_APP_GANG);
    game.state.value[PH_GANG_ORDER_ID] = 41;
    game.state.value[PH_CALLING] = 1;
    tick(250);
    assert(peo_client_get(PH_GANG_ORDER_ID) == 41);
    assert(!peo_client_send(PH_GANG_ORDER_ID, 42));
    assert(!peo_client_send(PH_GANG_CANCEL, 0) && !peo_client_send(PH_GANG_CANCEL, -1));

    /* A new snapshot arrived between app review and the final forced read. */
    game.state.value[PH_GANG_ORDER_ID] = 42;
    now_us += 250000;
    peo_phone_files_poll(dispatch, sample, &game);
    assert(!peo_client_send(PH_GANG_CANCEL, 41) && peo_client_result() == PEO_REJECTED);
    assert(peo_client_get(PH_GANG_ORDER_ID) == 42);
    /* Replace the order while a valid command waits in the mailbox. */
    assert(peo_client_send(PH_GANG_CANCEL, 42));
    game.state.value[PH_GANG_ORDER_ID] = 43;
    tick(50);
    assert(game.sends == count && peo_client_result() == PEO_REJECTED);
    /* Accept a dial-time recall when it reaches the same order after pickup. */
    assert(peo_client_send(PH_GANG_CANCEL, 43));
    game.state.value[PH_CALLING] = 0;
    game.state.value[PH_GANG_ACTIVE] = 1;
    tick(50);
    assert(game.sends == count + 1 && peo_client_result() == PEO_ACCEPTED);
    assert(game.field == PH_GANG_CANCEL && game.value == 43);
    PeoPhoneCommand legacy = {
        .magic = PEO_PHONE_MAGIC, .version = 3, .session = peo_client_session(),
        .seq = now_us, .sent_us = now_us, .app = PH_APP_GANG, .field = PH_GANG_CANCEL, .value = 43
    };
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &legacy, sizeof(legacy)));
    tick(250);
    assert(game.sends == count + 1);
    game.state.value[PH_GANG_ORDER_ID] = game.state.value[PH_GANG_ACTIVE] = 0;
    tick(250);
    peo_client_init(PH_APP_VCPD);
    puts("PASS phone order recall across client refresh, mailbox delay, pickup and legacy v3");
}

static void check_legacy_apps(void) {
    int count = game.sends;
    PeoPhoneModelV7 old = legacy_snapshot();
    assert(old.session && old.value[PH_STARS] == peo_client_get(PH_STARS));
    PeoPhoneCommand cmd = {
        .magic = PEO_PHONE_MAGIC, .version = 7, .session = old.session,
        .seq = now_us + 100000, .sent_us = now_us, .app = PH_APP_VCPD, .field = PH_CALL
    };
    const char *path = phone_mailbox(PH_APP_VCPD);
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    old = legacy_snapshot();
    assert(game.sends == ++count && game.field == PH_CALL);
    assert(old.ack[PH_APP_VCPD].seq == cmd.seq && old.ack[PH_APP_VCPD].code == 200);
    client.polled_us = 0;
    peo_client_poll();
    assert(client.seq == cmd.seq);
    /* All formats share the high-water mark. Changing version cannot
     * replay a consumed request or promote a v7 command to a duty action. */
    cmd.version = 8;
    cmd.field = PH_DUTY_SET;
    cmd.value = game.state.value[PH_DUTY_KEY];
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    assert(game.sends == count);
    cmd.version = 7;
    cmd.seq++;
    cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    old = legacy_snapshot();
    assert(old.ack[PH_APP_VCPD].seq == cmd.seq && old.ack[PH_APP_VCPD].code == 422);
    assert(game.sends == count);
    cmd.version = 8;
    for (int active = 1; active >= 0; --active) {
        cmd.value = duty_snapshot().value[PH_DUTY_KEY];
        cmd.seq = cmd.sent_us = now_us;
        assert(phone_replace(path, &cmd, sizeof(cmd)));
        tick(50);
        PeoPhoneModelV8 duty = duty_snapshot();
        assert(game.sends == ++count && duty.value[PH_DUTY_ACTIVE] == active);
        assert(duty.ack[PH_APP_VCPD].seq == cmd.seq && duty.ack[PH_APP_VCPD].code == 200);
    }
    cmd.value = duty_snapshot().value[PH_DUTY_KEY];
    cmd.app = PH_APP_GANG;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    tick(50);
    assert(game.sends == count && legacy_snapshot().ack[PH_APP_GANG].code == 422);
    cmd.version = 7;
    cmd.field = PH_GANG_SIZE;
    cmd.value = 6;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    tick(50);
    assert(game.sends == ++count && legacy_snapshot().value[PH_GANG_SIZE] == 6);
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    tick(1500);
    assert(game.sends == count && legacy_snapshot().ack[PH_APP_GANG].code == 504);

    /* Simulate upgrading a loader with only a v7 snapshot on disk, an older
     * clock, and an outstanding old command. It must get a new session. */
    old = legacy_snapshot();
    cmd.session = old.session = now_us + 5000000;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    assert(phone_replace(PEO_PHONE_MODEL_V7, &old, sizeof(old)));
    assert(!remove(PEO_PHONE_MODEL) && !remove(PEO_PHONE_MODEL_V8));
    peo_phone_files_init();
    tick(250);
    tick(250);
    assert(legacy_snapshot().session > old.session && game.sends == count);
    assert(peo_client_online() && peo_client_session() == hub.model.session);
    PeoPhoneModelV8 duty = duty_snapshot();
    cmd.version = 8;
    duty.session += 5000000;
    cmd.session = duty.session;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(phone_mailbox(PH_APP_GANG), &cmd, sizeof(cmd)));
    assert(phone_replace(PEO_PHONE_MODEL_V8, &duty, sizeof(duty)));
    assert(!remove(PEO_PHONE_MODEL) && !remove(PEO_PHONE_MODEL_V7));
    peo_phone_files_init();
    tick(250);
    tick(250);
    assert(duty_snapshot().session > duty.session && game.sends == count);
    assert(peo_client_online() && peo_client_session() == hub.model.session);
    puts("PASS v7 calls, v8 duty, gang settings, version and app isolation, shared replay barrier, restart");
}

static PeoPhoneModelV12 v12_snapshot(void) {
    PeoPhoneModelV12 old;
    assert(phone_read_file(PEO_PHONE_DIR "/phone.v12.state", &old, 872));
    assert(old.version == 12 && old.magic == PEO_PHONE_MAGIC && old.session == hub.model.session);
    assert(!old.padding && !memcmp(old.ack, hub.model.ack, sizeof(old.ack)));
    assert(!memcmp(old.value, hub.model.state.value, sizeof(old.value)));
    return old;
}

static PeoPhoneModelV13 v13_snapshot(void) {
    PeoPhoneModelV13 old;
    assert(phone_read_file(PEO_PHONE_DIR "/phone.v13.state", &old, 888));
    assert(old.version == 13 && old.magic == PEO_PHONE_MAGIC && old.session == hub.model.session);
    assert(!memcmp(old.ack, hub.model.ack, sizeof(old.ack)));
    assert(!memcmp(old.value, hub.model.state.value, sizeof(old.value)));
    return old;
}

static void check_publication_recovery(void) {
    const char *paths[] = {PEO_PHONE_MODEL_V7, PEO_PHONE_MODEL_V8, PEO_PHONE_MODEL_V9,
                           PEO_PHONE_MODEL_V10, PEO_PHONE_MODEL_V11, PEO_PHONE_MODEL_V12,
                           PEO_PHONE_MODEL_V13, PEO_PHONE_MODEL};
    int count = game.sends;
    uint64_t session = peo_client_session();
    for (unsigned i = 0; i < sizeof paths / sizeof paths[0]; ++i) {
        assert(peo_client_send(PH_CALL, 0));
        /* A directory at the destination forces one atomic replacement to
         * fail. The other files still receive the acknowledgement. */
        assert(!remove(paths[i]));
#ifdef _WIN32
        assert(!_mkdir(paths[i]));
#else
        assert(!mkdir(paths[i], 0700));
#endif
        tick(50);
        assert(game.sends == ++count);
        if (i != 0) assert(legacy_snapshot().ack[PH_APP_VCPD].seq == client.seq);
        if (i != 1) assert(duty_snapshot().ack[PH_APP_VCPD].seq == client.seq);
        PeoPhoneModelV9 v9;
        if (i != 2) assert(phone_read_file(PEO_PHONE_MODEL_V9, &v9, sizeof(v9)) &&
                           v9.ack[PH_APP_VCPD].seq == client.seq);
        PeoPhoneModelV10 v10;
        if (i != 3) assert(phone_read_file(PEO_PHONE_MODEL_V10, &v10, sizeof(v10)) &&
                           v10.ack[PH_APP_VCPD].seq == client.seq);
        PeoPhoneModelV11 v11;
        if (i != 4) assert(phone_read_file(PEO_PHONE_MODEL_V11, &v11, sizeof(v11)) &&
                           v11.ack[PH_APP_VCPD].seq == client.seq);
        if (i != 5) assert(v12_snapshot().ack[PH_APP_VCPD].seq == client.seq);
        if (i != 6) assert(v13_snapshot().ack[PH_APP_VCPD].seq == client.seq);
        if (i != 7) assert(peo_client_result() == PEO_ACCEPTED);
        else assert(!peo_client_online() && peo_client_waiting());
#ifdef _WIN32
        assert(!_rmdir(paths[i]));
#else
        assert(!rmdir(paths[i]));
#endif
        tick(250);
        assert(peo_client_result() == PEO_ACCEPTED && peo_client_session() == session);
        assert(legacy_snapshot().session == session && duty_snapshot().session == session &&
               v12_snapshot().session == session && v13_snapshot().session == session && game.sends == count);
    }
    /* v8 had a duty-only update a second later. The v7 snapshot expires in
     * transit. Its command must stay rejected after the next heartbeat. */
    PeoPhoneModelV7 old = legacy_snapshot();
    game.state.value[PH_DUTY_REASON] = DUTY_UNAVAILABLE;
    tick(1000);
    assert(legacy_snapshot().published_us == old.published_us);
    now_us = old.published_us + PEO_PHONE_LIVE_US - 50000;
    PeoPhoneCommand cmd = {
        .magic = PEO_PHONE_MAGIC, .version = 7, .session = session,
        .seq = now_us, .sent_us = now_us, .app = PH_APP_VCPD, .field = PH_CALL
    };
    assert(phone_replace(phone_mailbox(PH_APP_VCPD), &cmd, sizeof(cmd)));
    game.state.value[PH_DUTY_REASON] = DUTY_OK;
    tick(100);
    tick(250);
    assert(legacy_snapshot().ack[PH_APP_VCPD].code == 504 && game.sends == count);
    assert(peo_client_session() == session);
    /* A v12-only update likewise cannot extend a v8 command's lease. */
    PeoPhoneModelV8 duty = duty_snapshot();
    game.state.value[PH_CALLOUT_MASK] = 1;
    tick(1000);
    assert(duty_snapshot().published_us == duty.published_us);
    now_us = duty.published_us + PEO_PHONE_LIVE_US - 50000;
    cmd.version = 8;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(phone_mailbox(PH_APP_VCPD), &cmd, sizeof(cmd)));
    game.state.value[PH_CALLOUT_MASK] = 15;
    tick(100);
    tick(250);
    assert(duty_snapshot().ack[PH_APP_VCPD].code == 504 && game.sends == count);
    assert(peo_client_session() == session);
    puts("PASS independent snapshot publication, acknowledgement recovery and no duplicate");
}

static void check_duty(void) {
    int count = game.sends;
    int32_t *v = game.state.value;
    peo_client_init(PH_APP_GANG);
    assert(!peo_client_send(PH_DUTY_SET, 3));
    peo_client_init(PH_APP_VCPD);
    assert(!peo_client_send(PH_DUTY_ACTIVE, 1) && !peo_client_send(PH_DUTY_KEY, 3));
    assert(!peo_phone_valid(PH_DUTY_SET, 0) && !peo_phone_valid(PH_DUTY_SET, 1));
    assert(peo_phone_valid(PH_DUTY_SET, 2) && !peo_client_send(PH_DUTY_SET, 2));
    assert(!peo_client_send(PH_DUTY_FOCUS, 11));
    /* A different eligible protagonist has the same active/reason flags.
     * Only the key changes, first before the final read, then in transit. */
    uint64_t session = peo_client_session();
    assert(peo_client_get(PH_DUTY_KEY) == 3);
    v[PH_DUTY_KEY] = 5;
    now_us += 250000;
    peo_phone_files_poll(dispatch, sample, &game);
    assert(!peo_client_send(PH_DUTY_SET, 3) && peo_client_result() == PEO_REJECTED);
    assert(peo_client_get(PH_DUTY_KEY) == 5 && peo_client_send(PH_DUTY_SET, 5));
    v[PH_DUTY_KEY] = 7;
    tick(50);
    assert(game.sends == count && peo_client_result() == PEO_REJECTED);
    assert(peo_client_session() == session && !peo_client_get(PH_DUTY_ACTIVE));
    assert(peo_client_send(PH_DUTY_SET, 7));
    v[PH_DUTY_REASON] = DUTY_WANTED;
    tick(50);
    assert(game.sends == count && peo_client_result() == PEO_REJECTED);
    assert(!peo_client_send(PH_DUTY_SET, 7));
    v[PH_DUTY_REASON] = DUTY_OK;
    tick(250);
    assert(peo_client_send(PH_DUTY_SET, 7));
    tick(50);
    assert(game.sends == ++count && game.value == 7 && peo_client_get(PH_DUTY_ACTIVE));
    assert(peo_client_get(PH_DUTY_KEY) == 6 && !peo_client_send(PH_DUTY_SET, 7));
    PeoPhoneModelV7 old = legacy_snapshot();
    v[PH_DUTY_COUNT] = 2;
    v[PH_DUTY_AT(0, DUTY_TOKEN)] = 11;
    v[PH_DUTY_AT(0, DUTY_STARS)] = 1;
    v[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_PENDING;
    v[PH_DUTY_AT(1, DUTY_TOKEN)] = 22;
    v[PH_DUTY_AT(1, DUTY_STARS)] = 5;
    v[PH_DUTY_AT(1, DUTY_STATE)] = DUTY_SEARCH;
    v[PH_DUTY_AT(1, DUTY_SUPPORT)] = DUTY_INITIAL;
    v[PH_DUTY_AT(1, DUTY_KIND)] = DUTY_CATALOG_BASE + 12;
    tick(250);
    assert(peo_client_get(PH_DUTY_AT(1, DUTY_KIND)) == DUTY_CATALOG_BASE + 12);
    assert(!hub.cameras.value[PH_DUTY_AT(1, DUTY_KIND)] && !duty_snapshot().value[PH_DUTY_AT(1, DUTY_KIND)]);
    assert(!peo_client_send(PH_DUTY_HANDOVER, 22));
    assert(!peo_client_send(PH_DUTY_ACCEPT, 22));
    assert(peo_client_get(PH_DUTY_AT(1, DUTY_SUPPORT)) == DUTY_INITIAL);
    assert(legacy_snapshot().published_us == old.published_us);
    assert(peo_client_get(PH_DUTY_COUNT) == 2 && !peo_client_send(PH_DUTY_FOCUS, 11));
    assert(!peo_client_send(PH_DUTY_FOCUS, 0) && !peo_client_send(PH_DUTY_FOCUS, 1));
    /* A stale screen cannot target the replacement case in the same row. */
    v[PH_DUTY_AT(1, DUTY_TOKEN)] = 33;
    now_us += 250000;
    peo_phone_files_poll(dispatch, sample, &game);
    assert(!peo_client_send(PH_DUTY_FOCUS, 22) && peo_client_result() == PEO_REJECTED);
    assert(peo_client_send(PH_DUTY_FOCUS, 33));
    v[PH_DUTY_AT(1, DUTY_TOKEN)] = 44;
    tick(50);
    assert(game.sends == count && peo_client_result() == PEO_REJECTED);
    /* Reordering the same two cases is safe. */
    assert(peo_client_send(PH_DUTY_FOCUS, 44));
    for (int j = 0; j < DUTY_STRIDE; ++j) {
        int32_t tmp = v[PH_DUTY_AT(0, j)];
        v[PH_DUTY_AT(0, j)] = v[PH_DUTY_AT(1, j)];
        v[PH_DUTY_AT(1, j)] = tmp;
    }
    tick(50);
    assert(game.sends == ++count && game.value == 44 && peo_client_get(PH_DUTY_SELECTED) == 44);
    assert(!peo_client_send(PH_DUTY_BACKUP, 44) && !peo_client_send(PH_DUTY_LEAVE, 11));
    v[PH_DUTY_AT(0, DUTY_STATE)] = v[PH_DUTY_AT(1, DUTY_STATE)] = DUTY_VISIBLE;
    tick(250);
    assert(!peo_client_send(PH_DUTY_BACKUP, 11));
    assert(peo_client_send(PH_DUTY_BACKUP, 44));
    v[PH_DUTY_SELECTED] = 11;
    tick(50);
    assert(game.sends == count && peo_client_result() == PEO_REJECTED);
    assert(peo_client_send(PH_DUTY_BACKUP, 11));
    tick(50);
    assert(game.sends == ++count && game.field == PH_DUTY_BACKUP && game.value == 11);
    v[PH_DUTY_AT(1, DUTY_STATE)] = DUTY_CUSTODY;
    tick(250);
    assert(!peo_client_send(PH_DUTY_BACKUP, 11) && !peo_client_send(PH_DUTY_FOCUS, 11));
    assert(peo_client_send(PH_DUTY_LEAVE, 11));
    tick(50);
    assert(game.sends == ++count && !peo_client_get(PH_DUTY_SELECTED));
    assert(!peo_client_send(PH_DUTY_SET, 0) && !peo_client_send(PH_DUTY_SET, 4));
    assert(peo_client_send(PH_DUTY_SET, 6));
    v[PH_DUTY_COUNT] = 0;
    tick(50);
    assert(game.sends == ++count && !peo_client_get(PH_DUTY_ACTIVE));
    puts("PASS duty player key, pending/visible/search/custody, token replacement, reorder and backup");
}

static PeoPhoneModelV11 v11_snapshot(void) {
    PeoPhoneModelV11 old;
    assert(phone_read_file(PEO_PHONE_MODEL_V11, &old, sizeof(old)));
    assert(old.version == 11 && old.magic == PEO_PHONE_MAGIC && old.session == hub.model.session);
    assert(!memcmp(old.ack, hub.model.ack, sizeof(old.ack)));
    return old;
}

static void check_callouts(void) {
    int count = game.sends;
    uint64_t session = peo_client_session();
    assert(session && hub.model.version == PEO_PHONE_VERSION);
    peo_client_init(PH_APP_GANG);
    assert(!peo_client_send(PH_CALLOUT_MASK, 1));
    peo_client_init(PH_APP_VCPD);
    assert(!peo_client_send(PH_CALLOUT_MASK, -1) && !peo_client_send(PH_CALLOUT_MASK, 16));
    assert(!peo_client_send(PH_CALLOUT_ID, 1) && !peo_client_send(PH_CALLOUT_STAGE, 3));
    const int rejected[][4] = {
        {7, PH_APP_VCPD, PH_RETIRED_ARREST, 0}, {8, PH_APP_VCPD, PH_RETIRED_PURSUIT, 0},
        {9, PH_APP_VCPD, PH_RETIRED_MODE, 2}, {10, PH_APP_VCPD, PH_RETIRED_STATUS, 5},
        {11, PH_APP_VCPD, PH_CALLOUT_MASK, 15}, {11, PH_APP_VCPD, PH_DUTY_ID, 55},
        {12, PH_APP_GANG, PH_CALLOUT_MASK, 15}, {12, PH_APP_VCPD, PH_RETIRED_MODE, 1}
    };
    for (unsigned i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i) {
        PeoPhoneCommand cmd = {
            .magic = PEO_PHONE_MAGIC, .version = rejected[i][0], .session = session,
            .seq = now_us, .sent_us = now_us, .app = rejected[i][1],
            .field = rejected[i][2], .value = rejected[i][3]
        };
        assert(phone_replace(phone_mailbox(cmd.app), &cmd, sizeof(cmd)));
        tick(50);
        assert(hub.model.ack[cmd.app].seq == cmd.seq && hub.model.ack[cmd.app].code == 422);
        assert(game.sends == count);
    }
    for (int mask = 0; mask <= 15; ++mask) {
        assert(peo_client_send(PH_CALLOUT_MASK, mask));
        tick(50);
        assert(peo_client_result() == PEO_ACCEPTED && peo_client_get(PH_CALLOUT_MASK) == mask);
        assert(game.sends == ++count && game.field == PH_CALLOUT_MASK && game.value == mask);
    }

    int32_t *v = game.state.value;
    uint64_t published = v11_snapshot().published_us;
    for (int stage = 1; stage <= 4; ++stage) {
        v[PH_CALLOUT_STAGE] = stage;
        tick(250);
        assert(peo_client_online() && peo_client_get(PH_CALLOUT_STAGE) == stage);
        assert(legacy_snapshot().published_us == published && v11_snapshot().published_us == published);
    }
    PeoPhoneState saved = game.state;
    v[PH_CALLOUT_ID] = CO_DUI;
    v[PH_DUTY_ACTIVE] = 1;
    v[PH_DUTY_KEY] = 8;
    v[PH_DUTY_COUNT] = 2;
    v[PH_DUTY_AT(0, DUTY_TOKEN)] = 70;
    v[PH_DUTY_AT(0, DUTY_STARS)] = 0;
    v[PH_DUTY_AT(0, DUTY_KIND)] = DUTY_CALLOUT_BASE + CO_DUI;
    v[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_INQUIRY;
    v[PH_DUTY_AT(0, DUTY_SUPPORT)] = DUTY_NONE;
    v[PH_DUTY_AT(1, DUTY_TOKEN)] = 71;
    v[PH_DUTY_AT(1, DUTY_STARS)] = 1;
    v[PH_DUTY_AT(1, DUTY_KIND)] = DUTY_CATALOG_BASE + 12;
    v[PH_DUTY_AT(1, DUTY_STATE)] = DUTY_VISIBLE;
    v[PH_DUTY_OFFER] = 70;
    v[PH_DUTY_SECONDS] = 20;
    tick(250);
    assert(peo_client_get(PH_DUTY_COUNT) == 2 && peo_client_get(PH_DUTY_OFFER) == 70);
    assert(v12_snapshot().value[PH_DUTY_AT(0, DUTY_STATE)] == DUTY_INQUIRY);
    PeoPhoneModelV11 old = v11_snapshot();
    assert(old.value[PH_DUTY_COUNT] == 1 && old.value[PH_DUTY_AT(0, DUTY_TOKEN)] == 71);
    assert(old.value[PH_DUTY_AT(0, DUTY_KIND)] == DUTY_CATALOG_BASE + 12);
    assert(!old.value[PH_DUTY_AT(1, DUTY_TOKEN)] && !old.value[PH_DUTY_OFFER] && !old.value[PH_DUTY_SECONDS]);
    assert(hub.cameras.value[PH_DUTY_COUNT] == 1 && !hub.cameras.value[PH_DUTY_AT(0, DUTY_KIND)]);
    PeoPhoneCommand legacy = {
        .magic = PEO_PHONE_MAGIC, .version = 11, .session = session, .seq = now_us, .sent_us = now_us,
        .app = PH_APP_VCPD, .field = PH_DUTY_FOCUS, .value = 70
    };
    assert(phone_replace(phone_mailbox(legacy.app), &legacy, sizeof(legacy)));
    tick(50);
    assert(hub.model.ack[legacy.app].seq == legacy.seq && hub.model.ack[legacy.app].code == 422);
    assert(!v[PH_DUTY_SELECTED] && game.sends == count);
    legacy.version = 12;
    legacy.seq = legacy.sent_us = now_us;
    assert(phone_replace(phone_mailbox(legacy.app), &legacy, sizeof(legacy)));
    tick(50);
    assert(v12_snapshot().ack[legacy.app].code == 200 && v[PH_DUTY_SELECTED] == 70 && game.sends == ++count);
    v[PH_DUTY_SELECTED] = 0;
    client.polled_us = 0;
    peo_client_poll();
    v[PH_DUTY_OFFER] = v[PH_DUTY_SECONDS] = 0;
    assert(peo_client_send(PH_DUTY_FOCUS, 70));
    tick(50);
    assert(game.sends == ++count && peo_client_get(PH_DUTY_SELECTED) == 70 && !v11_snapshot().value[PH_DUTY_SELECTED]);
    assert(!peo_client_send(PH_DUTY_BACKUP, 70) && !peo_client_send(PH_DUTY_SEARCH, 71));
    assert(peo_client_send(PH_DUTY_ID, 70));
    tick(50);
    assert(game.sends == ++count && peo_client_result() == PEO_ACCEPTED);
    assert(peo_client_send(PH_DUTY_LICENSE, 70));
    v[PH_DUTY_AT(0, DUTY_TOKEN)] = v[PH_DUTY_SELECTED] = 72;
    tick(50);
    assert(game.sends == count && peo_client_result() == PEO_REJECTED);
    v[PH_DUTY_SELECTED] = 0;
    v[PH_DUTY_EVENT] = 4;
    v[PH_DUTY_EVENT_ACTIVE] = 73;
    v[PH_DUTY_EVENT_M] = 40;
    tick(250);
    old = v11_snapshot();
    assert(peo_client_get(PH_DUTY_EVENT) == 4 && !old.value[PH_DUTY_EVENT] && !old.value[PH_DUTY_EVENT_ACTIVE]);
    assert(!old.value[PH_DUTY_EVENT_M]);
    game.state = saved;
    v[PH_CALLOUT_STAGE] = 0;
    tick(250);
    assert(!remove(PEO_PHONE_MODEL_V11));
    tick(2100);
    assert(v11_snapshot().published_us == now_us && peo_client_session() == session && game.sends == count);
    puts("PASS v12 callouts, inquiry tokens, v11 projection and recovery, stale targets and retired commands");
}

static void check_duty_buy(void) {
    PeoPhoneState saved = game.state;
    int count = game.sends;
    int32_t *v = game.state.value;
    v[PH_DUTY_ACTIVE] = 1;
    v[PH_DUTY_KEY] = 8;
    v[PH_DUTY_POST] = 1;
    v[PH_DUTY_POST_M] = 15;
    v[PH_DUTY_HISTORY_COUNT] = PEO_DUTY_HISTORY_MAX;
    v[PH_DUTY_LOG(PEO_DUTY_HISTORY_MAX-1, DUTY_LOG_VERDICT)] = 3;
    tick(250);
    PeoPhoneModelV12 old = v12_snapshot();
    assert(old.value[PH_DUTY_BUY - 1] == 3);
    v[PH_DUTY_IDENTITY] = 3;
    v[PH_DUTY_BADGE] = 16;
    v[PH_DUTY_RADIO] = 1;
    v[PH_DUTY_RESULT_SEQ] = 123;
    tick(1000);
    PeoPhoneModelV13 current = v13_snapshot();
    assert(current.version == 13 && current.published_us == now_us && old.published_us == v12_snapshot().published_us);
    assert(peo_client_get(PH_DUTY_IDENTITY) == 3 && peo_client_get(PH_DUTY_BADGE) == 16);
    assert(peo_client_get(PH_DUTY_RADIO) == 1 && peo_client_get(PH_DUTY_RESULT_SEQ) == 123);
    assert(!peo_client_send(PH_DUTY_IDENTITY, 1) && !peo_client_send(PH_DUTY_BADGE, 2));
    assert(!peo_client_send(PH_DUTY_RADIO, 0) && !peo_client_send(PH_DUTY_RESULT_SEQ, 1));
    const char *path = phone_mailbox(PH_APP_VCPD);
    PeoPhoneCommand cmd = {
        .magic = PEO_PHONE_MAGIC, .version = 12, .session = old.session,
        .app = PH_APP_VCPD, .field = PH_DUTY_EQUIP, .value = 8
    };
    /* v13-only updates never extend the v12 command lease. */
    now_us = old.published_us + PEO_PHONE_LIVE_US - 50000;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(100);
    assert(v12_snapshot().ack[cmd.app].code == 504 && game.sends == count);
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    assert(v12_snapshot().ack[cmd.app].code == 200 && game.sends == ++count);
    cmd.field = PH_DUTY_BUY;
    for (cmd.version = 7; cmd.version <= 12; ++cmd.version) {
        cmd.seq = cmd.sent_us = now_us;
        assert(phone_replace(path, &cmd, sizeof(cmd)));
        tick(50);
        assert(v12_snapshot().ack[cmd.app].seq == cmd.seq && hub.model.ack[cmd.app].code == 422);
        assert(game.sends == count);
    }
    peo_client_init(PH_APP_GANG);
    assert(!peo_client_send(PH_DUTY_BUY, 8));
    peo_client_init(PH_APP_VCPD);
    assert(!peo_client_send(PH_DUTY_BUY, 6) && peo_client_send(PH_DUTY_BUY, 8));
    v[PH_DUTY_POST_M] = 31;
    tick(50);
    assert(game.sends == count && peo_client_result() == PEO_REJECTED && !peo_client_send(PH_DUTY_BUY, 8));
    v[PH_DUTY_POST_M] = 30;
    tick(250);
    assert(peo_client_send(PH_DUTY_BUY, 8));
    tick(50);
    assert(game.sends == ++count && game.field == PH_DUTY_BUY && peo_client_result() == PEO_ACCEPTED);
    tick(250);
    assert(game.sends == count);
    /* Upgrade from v12 with a clock rollback and a pending mailbox. */
    old = v12_snapshot();
    cmd.session = old.session = now_us + 5000000;
    cmd.version = 12;
    cmd.field = PH_DUTY_EQUIP;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    assert(phone_replace(PEO_PHONE_MODEL_V12, &old, sizeof(old)) && !remove(PEO_PHONE_MODEL));
    peo_phone_files_init();
    tick(250);
    tick(250);
    assert(v12_snapshot().session > old.session && game.sends == count && peo_client_online());
    game.state = saved;
    tick(250);
    puts("PASS v13 identity, explicit purchase, v7-v12 purchase exclusion, v12 recovery and independent lease");
}

static void check_v14_preferences(void) {
    PeoPhoneState saved = game.state;
    int count = game.sends;
    int32_t *v = game.state.value;
    v[PH_DUTY_ACTIVE] = 1;
    v[PH_DUTY_KEY] = 12;
    v[PH_DUTY_POST] = 1;
    v[PH_DUTY_POST_M] = 15;
    v[PH_DUTY_RESULT_SEQ] = 37;
    tick(250);
    PeoPhoneModelV13 old = v13_snapshot();
    v[PH_DUTY_DRESS] = 5;
    tick(500);
    PeoPhoneModel current;
    assert(phone_read_file(PEO_PHONE_DIR "/phone.v14.state", &current, 904));
    assert(current.version == 14 && !current.padding && current.published_us == now_us);
    assert(v13_snapshot().published_us == old.published_us && old.value[PH_DUTY_RESULT_SEQ] == 37);
    assert(peo_client_get(PH_DUTY_DRESS) == 5 && !peo_client_send(PH_DUTY_DRESS, 1));

    /* Updating dress alone cannot renew a v13 command's lease. */
    const char *path = phone_mailbox(PH_APP_VCPD);
    PeoPhoneCommand cmd = {
        .magic = PEO_PHONE_MAGIC, .version = 13, .session = old.session,
        .app = PH_APP_VCPD, .field = PH_DUTY_BUY, .value = 12
    };
    now_us = old.published_us + PEO_PHONE_LIVE_US - 50000;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(100);
    assert(v13_snapshot().ack[cmd.app].code == 504 && game.sends == count);
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    assert(v13_snapshot().ack[cmd.app].code == 200 && game.sends == ++count && game.field == PH_DUTY_BUY);
    assert(!peo_client_send(PH_DUTY_AGENCY, 1) && !peo_client_send(PH_DUTY_UNIFORM, 1));

    v[PH_DUTY_ACTIVE] = 0;
    v[PH_DUTY_KEY] = 15;
    v[PH_DUTY_REASON] = DUTY_OK;
    for (int stage = 4; stage <= 5; ++stage) {
        v[PH_DUTY_DRESS] = stage;
        tick(250);
        assert(!peo_client_send(PH_DUTY_SET, 15) && !peo_client_send(PH_DUTY_SWAT, 15));
    }
    v[PH_DUTY_DRESS] = 0;
    v[PH_DUTY_REASON] = DUTY_STATION;
    v[PH_DUTY_POST_M] = 900;
    tick(250);
    cmd.field = PH_DUTY_AGENCY;
    cmd.value = 0;
    cmd.reserved = 15;
    for (cmd.version = 7; cmd.version <= 13; ++cmd.version) {
        cmd.seq = cmd.sent_us = now_us;
        assert(phone_replace(path, &cmd, sizeof(cmd)));
        tick(50);
        assert(hub.model.ack[cmd.app].code == 422 && game.sends == count);
    }
    for (int field = PH_DUTY_AGENCY; field <= PH_DUTY_UNIFORM; ++field) {
        assert(!peo_client_send(field, -1) && !peo_client_send(field, 3));
        assert(!phone_allowed(PH_APP_GANG, field, 1) && !phone_allowed(PH_APP_FPV, field, 1));
        for (int value = 0; value <= 2; ++value) {
            assert(peo_client_send(field, value) && phone_read_file(path, &cmd, sizeof(cmd)));
            assert(cmd.version == 14 && cmd.value == value && cmd.reserved == 15);
            tick(50);
            assert(game.sends == ++count && game.field == field && peo_client_get(field) == value);
        }
    }
    /* Same process and session: a changed player between render, click and
     * dispatch must invalidate the old selection at either boundary. */
    v[PH_DUTY_KEY] = 17;
    now_us += 250000;
    peo_phone_files_poll(dispatch, sample, &game);
    assert(!peo_client_send(PH_DUTY_AGENCY, 0) && peo_client_get(PH_DUTY_KEY) == 17);
    assert(peo_client_send(PH_DUTY_UNIFORM, 0));
    v[PH_DUTY_KEY] = 19;
    tick(50);
    assert(peo_client_result() == PEO_REJECTED && game.sends == count);
    assert(peo_client_send(PH_DUTY_AGENCY, 1));
    v[PH_DUTY_ACTIVE] = 1;
    v[PH_DUTY_KEY] = 20;
    tick(50);
    assert(peo_client_result() == PEO_REJECTED && game.sends == count);
    v[PH_DUTY_ACTIVE] = 0;
    v[PH_DUTY_KEY] = 0;
    tick(250);
    assert(!peo_client_send(PH_DUTY_UNIFORM, 0));
    v[PH_DUTY_KEY] = 21;
    v[PH_SUSPENDED] = 1;
    tick(250);
    assert(!peo_client_send(PH_DUTY_UNIFORM, 1));
    v[PH_SUSPENDED] = 0;
    tick(250);
    cmd.field = PH_DUTY_UNIFORM;
    cmd.value = 1;
    cmd.reserved = 0;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    assert(hub.model.ack[cmd.app].code == 422 && game.sends == count);

    /* Recover the epoch from v13 when a clock rollback leaves pending mail. */
    old = v13_snapshot();
    cmd.session = old.session = now_us + 5000000;
    cmd.version = 13;
    cmd.field = PH_SCANNER;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    assert(phone_replace(PEO_PHONE_MODEL_V13, &old, sizeof(old)) && !remove(PEO_PHONE_MODEL));
    peo_phone_files_init();
    tick(250);
    tick(250);
    assert(v13_snapshot().session > old.session && game.sends == count && peo_client_online());
    game.state = saved;
    tick(250);
    puts("PASS v14 off-duty preferences, player changes, dress recovery, v13 lease and upgrade");
}

static void check_camera_apps(void) {
    PeoPhoneModel current;
    int count = game.sends;
    assert(phone_read_file(PEO_PHONE_DIR "/phone.v10.state", &current, 544) && current.version == 10);
    for (int app = 0; app < PH_APPS; ++app) {
        peo_client_init(app);
        if (app < PH_APP_FPV) {
            assert(!peo_client_send(PH_FPV_START, 0) && !peo_client_send(PH_BODYCAM_START, 0));
            continue;
        }
        int field = app == PH_APP_FPV ? PH_FPV_START : PH_BODYCAM_START;
        assert(!peo_client_send(app == PH_APP_FPV ? PH_BODYCAM_START : PH_FPV_START, 0));
        assert(!peo_client_send(PH_CALL, 0) && !peo_client_send(PH_GANG_SIZE, 3));
        int choices = app == PH_APP_FPV ? 1 : PEO_BODYCAM_OPTIONS;
        assert(!peo_client_send(PH_CAMERA_STATE, 0) && !peo_client_send(field, choices));
        assert(!peo_client_send(field, -1));
        for (int choice = 0; choice < choices; ++choice) {
            assert(peo_client_send(field, choice));
            tick(50);
            assert(peo_client_result() == PEO_ACCEPTED && game.field == field && game.sends == ++count);
            assert(game.value == choice && peo_client_get(field) == 0);
            tick(250);
            assert(game.sends == count);
        }
        PeoPhoneCommand stale = {.magic = PEO_PHONE_MAGIC, .version = 9, .session = current.session,
            .seq = now_us, .sent_us = now_us, .app = app, .field = field};
        assert(phone_replace(phone_mailbox(app), &stale, sizeof(stale)));
        tick(50);
        assert(game.sends == count && hub.model.ack[app].code == 422);
        assert(peo_client_send(field, 0));
        game.state.value[PH_CAMERA_STATE] = PEO_CAMERA_BUSY;
        tick(50);
        assert(game.sends == count && peo_client_result() == PEO_REJECTED && !peo_client_send(field, 0));
        game.state.value[PH_CAMERA_STATE] = PEO_CAMERA_READY;
        tick(250);
    }
    peo_client_init(PH_APP_VCPD);
    PeoPhoneCommand old = {.magic = PEO_PHONE_MAGIC, .version = 9, .session = current.session,
        .seq = now_us, .sent_us = now_us, .app = PH_APP_VCPD, .field = PH_SCANNER, .value = 0};
    assert(phone_replace(phone_mailbox(PH_APP_VCPD), &old, sizeof(old)));
    tick(50);
    PeoPhoneModelV9 v9;
    assert(phone_read_file(PEO_PHONE_MODEL_V9, &v9, sizeof(v9)) && v9.ack[0].seq == old.seq &&
           v9.ack[0].code == 200 && game.sends == count + 1);
    old.version = PEO_PHONE_VERSION_V10;
    old.seq = old.sent_us = now_us;
    old.field = PH_DUTY_PIN;
    old.value = 3;
    assert(phone_replace(phone_mailbox(PH_APP_VCPD), &old, sizeof(old)));
    tick(50);
    assert(hub.cameras.ack[0].code == 422 && game.sends == count + 1);
    puts("PASS v10 four independent app mailboxes, old app compatibility, duplicates and busy camera");
}

static void check_bad_files(void) {
    int count = game.sends;
    const char *path = phone_mailbox(PH_APP_VCPD);
    PeoPhoneCommand cmd = {
        .magic = PEO_PHONE_MAGIC, .version = PEO_PHONE_VERSION, .session = client.model.session,
        .seq = now_us, .sent_us = now_us, .app = PH_APP_VCPD, .field = PH_CALL
    };
    assert(phone_replace(path, &cmd, sizeof(cmd) - 1));
    tick(50);
    cmd.app = PH_APP_GANG;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    cmd.app = PH_APP_VCPD;
    cmd.field = PH_PHOTO_GANG;
    cmd.value = 1;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    assert(hub.model.ack[0].code == 422);
    cmd.seq++;
    cmd.field = PH_STARS;
    cmd.value = 6;
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    assert(hub.model.ack[0].code == 422);
    cmd.value = 1; /* Same sequence, new content is still a duplicate. */
    assert(phone_replace(path, &cmd, sizeof(cmd)));
    tick(50);
    assert(game.sends == count);
    PeoPhoneModel bad = hub.model;
    bad.version = 1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!read_model(&bad));
    bad = hub.model;
    bad.version = 2;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!read_model(&bad));
    bad = hub.model;
    bad.version = 3;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!read_model(&bad));
    bad = hub.model;
    bad.version = 4;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!read_model(&bad));
    const int commands[] = {PH_PHOTO_POLICE, PH_PHOTO_GANG, PH_GANG_CALL, PH_GANG_CANCEL,
                            PH_DUTY_SET, PH_DUTY_FOCUS, PH_DUTY_LEAVE, PH_DUTY_BACKUP};
    for (unsigned i = 0; i < sizeof commands / sizeof commands[0]; ++i) {
        bad = hub.model;
        bad.state.value[commands[i]] = 1;
        assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
        assert(!read_model(&bad));
    }
    bad = hub.model;
    bad.state.value[PH_DUTY_COUNT] = PEO_DUTY_MAX + 1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_DUTY_KEY] = 1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_DUTY_KEY] = 2;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_DUTY_COUNT] = 1;
    bad.state.value[PH_DUTY_AT(0, DUTY_SUPPORT)] = DUTY_INITIAL + 1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_DUTY_COUNT] = 2;
    bad.state.value[PH_DUTY_AT(1, DUTY_TOKEN)] = bad.state.value[PH_DUTY_AT(0, DUTY_TOKEN)];
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_DUTY_COUNT] = 1;
    bad.state.value[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_INQUIRY + 1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_GANG_ORDER_ID] = -1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!read_model(&bad));
    const int invalid_values[][2] = {
        {PH_RETIRED_MODE, 1}, {PH_RETIRED_STATUS, 1}, {PH_RETIRED_ARREST, 1}, {PH_RETIRED_PURSUIT, 1},
        {PH_CALLOUT_MASK, -1}, {PH_CALLOUT_MASK, 16}, {PH_CALLOUT_STAGE, -1}, {PH_CALLOUT_STAGE, 5},
        {PH_CALLOUT_ID, CO_COUNT}, {PH_DUTY_PROFILE, 101}, {PH_DUTY_VERDICT, 4}, {PH_DUTY_AGE, -1},
        {PH_DUTY_HISTORY_COUNT, PEO_DUTY_HISTORY_MAX + 1}, {PH_DUTY_SEARCH, 1}, {PH_DUTY_INSPECT, 1},
        {PH_DUTY_BUY, 1}, {PH_DUTY_IDENTITY, -1}, {PH_DUTY_IDENTITY, 4}, {PH_DUTY_BADGE, -1}, {PH_DUTY_BADGE, 17},
        {PH_DUTY_RADIO, -1}, {PH_DUTY_RADIO, 2}, {PH_DUTY_RESULT_SEQ, -1},
        {PH_DUTY_AGENCY, -1}, {PH_DUTY_AGENCY, 3}, {PH_DUTY_UNIFORM, -1}, {PH_DUTY_UNIFORM, 3},
        {PH_DUTY_DRESS, -1}, {PH_DUTY_DRESS, 6},
        {PH_FPV_START, 1}, {PH_BODYCAM_START, 1}, {PH_CAMERA_STATE, 4}, {PH_CAMERA_OFFICERS, -1}, {PH_CAMERA_OFFICERS, 161}
    };
    for (unsigned i = 0; i < sizeof(invalid_values) / sizeof(invalid_values[0]); ++i) {
        bad = hub.model;
        bad.state.value[invalid_values[i][0]] = invalid_values[i][1];
        assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    }
    const int faction_fields[] = {PH_GANG_FACTION, PH_GANG_CURRENT};
    const int invalid[] = {-1, PEO_GANG_FACTION_MAX + 1};
    for (unsigned i = 0; i < sizeof(faction_fields) / sizeof(faction_fields[0]); ++i) {
        for (unsigned j = 0; j < sizeof(invalid) / sizeof(invalid[0]); ++j) {
            bad = hub.model;
            bad.state.value[faction_fields[i]] = invalid[j];
            assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
            assert(!read_model(&bad));
        }
    }
    bad = hub.model;
    bad.state.value[PH_GANG_PHASE] = PEO_GANG_PHASE_HOLDING;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(read_model(&bad));
    bad.state.value[PH_GANG_PHASE] = PEO_GANG_PHASE_HOLDING + 1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_CRIME] = 120;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!peo_client_send(PH_CALL, 0) && !peo_client_online());
    assert(phone_replace(PEO_PHONE_MODEL, &hub.model, sizeof(hub.model)));
    tick(250);
    assert(peo_client_online());
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad) - 2));
    tick(250);
    assert(peo_client_result() == PEO_OFFLINE);
}

static void check_profile(void) {
    PeoDutyCareer c;
    peo_phone_load_career(&c);
    assert(!c.xp && c.reputation == 80 && c.pay == 750);
    PeoPhoneState snapshot = {0};
    int32_t *v = snapshot.value;
    v[PH_DUTY_RANK] = 2;
    v[PH_DUTY_XP] = 250;
    v[PH_DUTY_REP] = 91;
    v[PH_DUTY_TAKEN] = 4;
    v[PH_DUTY_BOOKED] = 2;
    v[PH_DUTY_RESOLVED] = 3;
    v[PH_DUTY_PAY] = 570;
    save_career(v, now_us);
    peo_phone_load_career(&c);
    assert(c.xp == 250 && c.reputation == 91 && c.taken == 4 && c.booked == 2 && c.resolved == 3 && c.pay == 570);
    v[PH_DUTY_PAY] = 300;
    save_career(v, now_us);
    v[PH_DUTY_PAY] = 0;
    save_career(v, now_us + 100000U);
    peo_phone_load_career(&c);
    assert(!c.pay && c.xp == 250 && c.reputation == 91 && c.taken == 4);
    v[PH_DUTY_TAKEN] = 1;
    save_career(v, now_us);
    peo_phone_load_career(&c);
    assert(c.taken == 4);
    assert(phone_replace(DUTY_PROFILE, &c, sizeof(c)-1));
    peo_phone_load_career(&c);
    assert(c.reputation == 80 && !c.xp);
    assert(!remove(DUTY_PROFILE));
    assert(peo_duty_rank(249) == 1 && peo_duty_rank(8000) == 9);
    puts("PASS new duty balance, legacy balance including zero, fast debit, restart and invalid profile");
}

int main(void) {
#ifdef _WIN32
    assert(!_mkdir(PEO_PHONE_DIR));
#else
    assert(!mkdir(PEO_PHONE_DIR, 0700));
#endif
    check_profile();
    check_two_apps();
    check_ack_and_expiry();
    check_reply_recovery();
    check_retired_requests();
    check_last_moment_changes();
    check_gang_weapons();
    check_gang_factions();
    check_order_recall();
    check_legacy_apps();
    check_publication_recovery();
    check_duty();
    check_callouts();
    check_duty_buy();
    check_v14_preferences();
    check_camera_apps();
    check_bad_files();
    peo_phone_files_stop();
    tick(250);
    assert(!peo_client_online() && !legacy_snapshot().session && !duty_snapshot().session &&
           !v12_snapshot().session && !v13_snapshot().session);
    remove(phone_mailbox(PH_APP_VCPD));
    remove(phone_mailbox(PH_APP_GANG));
    remove(phone_mailbox(PH_APP_FPV));
    remove(phone_mailbox(PH_APP_BODYCAM));
    assert(!remove(PEO_PHONE_MODEL_V9));
    assert(!remove(PEO_PHONE_MODEL_V10));
    assert(!remove(PEO_PHONE_MODEL_V11));
    assert(!remove(PEO_PHONE_MODEL_V12));
    assert(!remove(PEO_PHONE_MODEL_V13));
    assert(!remove(PEO_PHONE_MODEL));
    assert(!remove(PEO_PHONE_MODEL_V8));
    assert(!remove(PEO_PHONE_MODEL_V7));
#ifdef _WIN32
    assert(!_rmdir(PEO_PHONE_DIR));
#else
    assert(!rmdir(PEO_PHONE_DIR));
#endif
    puts("PASS four phone apps, command ranges, ack, restart, faction selection, stale reviews and malformed files");
}
