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
    assert(!memcmp(duty.value, hub.model.state.value, sizeof(duty.value)));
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

static void check_publication_recovery(void) {
    const char *paths[] = {PEO_PHONE_MODEL_V7, PEO_PHONE_MODEL_V8, PEO_PHONE_MODEL_V9, PEO_PHONE_MODEL};
    int count = game.sends;
    uint64_t session = peo_client_session();
    for (int i = 0; i < 4; ++i) {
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
        if (i != 3) assert(peo_client_result() == PEO_ACCEPTED);
        else assert(!peo_client_online() && peo_client_waiting());
#ifdef _WIN32
        assert(!_rmdir(paths[i]));
#else
        assert(!rmdir(paths[i]));
#endif
        tick(250);
        assert(peo_client_result() == PEO_ACCEPTED && peo_client_session() == session);
        assert(legacy_snapshot().session == session && duty_snapshot().session == session && game.sends == count);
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
    /* A v9-only update likewise cannot extend a v8 command's lease. */
    PeoPhoneModelV8 duty = duty_snapshot();
    game.state.value[PH_RANDOM_MODE] = PEO_RANDOM_OBSERVE;
    tick(1000);
    assert(duty_snapshot().published_us == duty.published_us);
    now_us = duty.published_us + PEO_PHONE_LIVE_US - 50000;
    cmd.version = 8;
    cmd.seq = cmd.sent_us = now_us;
    assert(phone_replace(phone_mailbox(PH_APP_VCPD), &cmd, sizeof(cmd)));
    game.state.value[PH_RANDOM_MODE] = PEO_RANDOM_OFF;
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
    tick(250);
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

static void check_random(void) {
    int count = game.sends;
    PeoPhoneModelV9 current;
    assert(phone_read_file(PEO_PHONE_DIR "/phone.v9.state", &current, 496) && current.version == 9);
    peo_client_init(PH_APP_GANG);
    assert(!peo_client_send(PH_RANDOM_MODE, PEO_RANDOM_MELEE));
    peo_client_init(PH_APP_VCPD);
    assert(!peo_client_send(PH_RANDOM_MODE, -1) && !peo_client_send(PH_RANDOM_MODE, 3));
    assert(!peo_client_send(PH_RANDOM_STATUS, PEO_RANDOM_SCAN));

    const int rejected[][4] = {
        {7, PH_APP_VCPD, PH_RANDOM_MODE, PEO_RANDOM_MELEE},
        {8, PH_APP_VCPD, PH_RANDOM_MODE, PEO_RANDOM_OBSERVE},
        {9, PH_APP_GANG, PH_RANDOM_MODE, PEO_RANDOM_MELEE},
        {9, PH_APP_VCPD, PH_RANDOM_MODE, 3},
        {9, PH_APP_VCPD, PH_RANDOM_STATUS, PEO_RANDOM_WITNESSED}
    };
    for (unsigned i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i) {
        PeoPhoneCommand cmd = {
            .magic = PEO_PHONE_MAGIC, .version = rejected[i][0], .session = current.session,
            .seq = now_us, .sent_us = now_us, .app = rejected[i][1],
            .field = rejected[i][2], .value = rejected[i][3]
        };
        assert(phone_replace(phone_mailbox(cmd.app), &cmd, sizeof(cmd)));
        tick(50);
        assert(hub.model.ack[cmd.app].seq == cmd.seq && hub.model.ack[cmd.app].code == 422);
        assert(game.sends == count);
    }
    for (int mode = PEO_RANDOM_OFF; mode <= PEO_RANDOM_MELEE; ++mode) {
        assert(peo_client_send(PH_RANDOM_MODE, mode));
        tick(50);
        assert(peo_client_result() == PEO_ACCEPTED && peo_client_get(PH_RANDOM_MODE) == mode);
        assert(game.sends == ++count && game.field == PH_RANDOM_MODE && game.value == mode);
    }
    uint64_t published = duty_snapshot().published_us;
    for (int status = PEO_RANDOM_WAIT; status <= PEO_RANDOM_WITNESSED; ++status) {
        game.state.value[PH_RANDOM_STATUS] = status;
        tick(250);
        assert(peo_client_online() && peo_client_get(PH_RANDOM_STATUS) == status);
        assert(legacy_snapshot().published_us == published && duty_snapshot().published_us == published);
    }
    assert(!remove(PEO_PHONE_MODEL_V8));
    tick(750);
    assert(duty_snapshot().published_us == now_us && peo_client_session() == current.session);
    assert(game.sends == count);
    puts("PASS v9 VCPD random mode, read-only status, legacy limits, heartbeat and file recovery");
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
        .seq = now_us, .sent_us = now_us, .app = PH_APP_VCPD, .field = PH_RANDOM_MODE, .value = PEO_RANDOM_OFF};
    assert(phone_replace(phone_mailbox(PH_APP_VCPD), &old, sizeof(old)));
    tick(50);
    PeoPhoneModelV9 v9;
    assert(phone_read_file(PEO_PHONE_MODEL_V9, &v9, sizeof(v9)) && v9.ack[0].seq == old.seq &&
           v9.ack[0].code == 200 && game.sends == count + 1);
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
    bad.state.value[PH_DUTY_AT(0, DUTY_STATE)] = DUTY_CUSTODY + 1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)) && !read_model(&bad));
    bad = hub.model;
    bad.state.value[PH_GANG_ORDER_ID] = -1;
    assert(phone_replace(PEO_PHONE_MODEL, &bad, sizeof(bad)));
    assert(!read_model(&bad));
    const int invalid_random[][2] = {
        {PH_RANDOM_MODE, -1}, {PH_RANDOM_MODE, 3}, {PH_RANDOM_STATUS, -1}, {PH_RANDOM_STATUS, 6},
        {PH_FPV_START, 1}, {PH_BODYCAM_START, 1}, {PH_CAMERA_STATE, 4}, {PH_CAMERA_OFFICERS, -1}, {PH_CAMERA_OFFICERS, 161}
    };
    for (unsigned i = 0; i < sizeof(invalid_random) / sizeof(invalid_random[0]); ++i) {
        bad = hub.model;
        bad.state.value[invalid_random[i][0]] = invalid_random[i][1];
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

int main(void) {
#ifdef _WIN32
    assert(!_mkdir(PEO_PHONE_DIR));
#else
    assert(!mkdir(PEO_PHONE_DIR, 0700));
#endif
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
    check_random();
    check_camera_apps();
    check_bad_files();
    peo_phone_files_stop();
    tick(250);
    assert(!peo_client_online() && !legacy_snapshot().session && !duty_snapshot().session);
    remove(phone_mailbox(PH_APP_VCPD));
    remove(phone_mailbox(PH_APP_GANG));
    remove(phone_mailbox(PH_APP_FPV));
    remove(phone_mailbox(PH_APP_BODYCAM));
    assert(!remove(PEO_PHONE_MODEL_V9));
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
