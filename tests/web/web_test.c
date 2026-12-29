/* In-process tests only. No network connection or debugger is opened. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define PEO_WEB_UNIT_TEST
#ifdef _WIN32
typedef int pthread_mutex_t;
typedef int pthread_t;
#endif
#include "web_ui.h"

static int locked, polls, writes, reads, fail_write, fail_read, ack_at, reject;
static volatile int stop;
static PeoControlPage page;

static void poll_command(unsigned usec) {
    assert(!locked);
    ++polls;
    if (ack_at && polls == ack_at) {
        page.cmd_rejected = reject ? page.cmd_seq : 0;
        page.cmd_ack = page.cmd_seq;
    }
}

#define pthread_mutex_lock(p) do { assert(!locked); locked = 1; } while (0)
#define pthread_mutex_unlock(p) do { assert(locked); locked = 0; } while (0)
#define usleep poll_command
#include "web_ui.c"

int ps5dbg_read(Ps5DbgClient *client, uint64_t addr, void *buf, uint32_t n) {
    assert(locked && addr + n <= sizeof(page));
    if (++reads == fail_read) return -1;
    memcpy(buf, (char *)&page + addr, n);
    return 0;
}

int ps5dbg_write(Ps5DbgClient *client, uint64_t addr, const void *buf, uint32_t n) {
    assert(locked);
    assert((addr == offsetof(PeoControlPage, cmd_type) && n == sizeof(WebRequest)) ||
           (addr == offsetof(PeoControlPage, hud) &&
            (n == sizeof(PeoRadioFrame) || n == sizeof(PeoHudUpdate))) ||
           (addr == offsetof(PeoControlPage, captions_end) && n == 4) ||
           (addr == offsetof(PeoControlPage, expired_phone_seq) && n == 4) ||
           (addr == offsetof(PeoControlPage, cmd_seq) && n == 4));
    if (++writes == fail_write) return -1;
    memcpy((char *)&page + addr, buf, n);
    return 0;
}

#define TEST_TOKEN "OnlyForTests_1234"
#define AUTH "Authorization: Bearer " TEST_TOKEN "\r\n"
#define CALL "/api/cmd?type=1&arg0=2&arg1=1"

static int parse(const char *line, const char *headers, WebRequest *cmd) {
    char req[1024];
    int n = snprintf(req, sizeof(req), "%s HTTP/1.1\r\nHost: 127.0.0.1:6191\r\n%s\r\n", line, headers);
    assert(n > 0 && (size_t)n < sizeof(req));
    return parse_request(req, n, TEST_TOKEN, cmd);
}

static void test_config(void) {
    assert(peo_web_valid_bind("127.0.0.1"));
    assert(peo_web_valid_bind("192.168.0.34"));
    assert(peo_web_valid_bind("172.16.0.1"));
    assert(peo_web_valid_bind("172.31.255.30"));
    assert(peo_web_valid_bind("10.2.3.4"));
    assert(!peo_web_valid_bind("0.0.0.0"));
    assert(!peo_web_valid_bind("172.32.1.2"));
    assert(!peo_web_valid_bind("172.15.1.2"));
    assert(!peo_web_valid_bind("192.168.1.256"));
    assert(!peo_web_valid_bind("10.0.1"));
    assert(!peo_web_valid_bind("10.00.0.1"));
    assert(!peo_web_valid_bind("10.0.0.1 "));
    assert(!peo_web_valid_bind(NULL));
    assert(!peo_web_valid_token(NULL));
    assert(!peo_web_valid_token("short"));
    assert(!peo_web_valid_token("0123456789abcdef "));
    assert(peo_web_valid_token("1234567890abc_-D"));
    char key[66];
    memset(key, 'a', sizeof(key));
    key[65] = 0;
    assert(!peo_web_valid_token(key));
    key[64] = 0;
    assert(peo_web_valid_token(key));
    assert(!strstr(g_index_html, TEST_TOKEN));
}

static void test_http(void) {
    WebRequest cmd;
    assert(parse("GET /", "", &cmd) == WEB_HOME);
    assert(parse("GET /api/status", "", &cmd) == 401);
    assert(parse("GET /api/status", AUTH, &cmd) == WEB_STATUS);
    assert(parse("POST /api/status", AUTH, &cmd) == 405);
    assert(parse("GET " CALL, AUTH, &cmd) == 405);
    assert(parse("POST " CALL, "authorization: Bearer invalid\r\n", &cmd) == 401);
    assert(parse("POST " CALL "&token=" TEST_TOKEN, "", &cmd) == 401);
    assert(parse("POST " CALL, AUTH AUTH, &cmd) == 400);
    assert(parse("POST " CALL, AUTH "Transfer-Encoding: chunked\r\n", &cmd) == 400);
    assert(parse("POST " CALL, AUTH "Content-Length: 1\r\n", &cmd) == 400);
    assert(parse("POST " CALL, AUTH "Content-Length: 0\r\n", &cmd) == WEB_COMMAND);
    assert(cmd.type == PEO_CMD_CALL_VCPD && cmd.arg0 == 2 && cmd.arg1 == 1);
    assert(parse("POST " CALL "&type=7", AUTH, &cmd) == 400);
    assert(parse("POST /api/cmd?type=1&arg0=2", AUTH, &cmd) == 400);
    assert(parse("POST /api/cmd?type=1&arg0=6&arg1=0", AUTH, &cmd) == 400);
    assert(parse("POST /api/cmd?type=1&arg0=2x&arg1=1", AUTH, &cmd) == 400);
    assert(parse("POST /api/cmd?type=3&arg0=3&arg1=0", AUTH, &cmd) == 400);
    assert(parse("POST /api/cmd?type=6&arg0=0&arg1=0", AUTH, &cmd) == 400);
    assert(parse("POST /api/cmd?type=7&arg0=0&arg1=1", AUTH, &cmd) == 400);
    assert(parse("POST /api/cmd?type=11&arg0=0&arg1=3", AUTH, &cmd) == 400);
    assert(parse("POST /api/toggle?mod=bad&val=1", AUTH, &cmd) == 400);
    assert(parse("POST /api/toggle?mod=ai&val=-1", AUTH, &cmd) == 400);
    assert(parse("POST /api/toggle?mod=ai&val=1&", AUTH, &cmd) == 400);
    assert(parse("POST /api/toggle?val=0&mod=arrest", AUTH, &cmd) == WEB_COMMAND);
    assert(cmd.type == PEO_CMD_SET_MODULE && cmd.arg0 == PEO_MOD_ARREST && !cmd.arg1);
    char truncated[] = "POST " CALL " HTTP/1.1\r\n" AUTH;
    assert(parse_request(truncated, strlen(truncated), TEST_TOKEN, &cmd) == 400);
}

static void reset_page(void) {
    memset(&page, 0, sizeof(page));
    page.cmd_seq = page.cmd_ack = 12;
    page.cfg.gang_wave_size = 4;
    page.cfg.arrest_enabled = 1;
    reads = writes = polls = fail_read = fail_write = reject = stop = 0;
    ack_at = 2;
}

static void test_commands(void) {
    PeoWebContext ctx = {.stop_flag = &stop};
    WebRequest cmd = {PEO_CMD_SET_MODULE, PEO_MOD_ARREST, 0, 0};
    reset_page();
    assert(submit_command(&ctx, &cmd) == 200);
    assert(!locked && writes == 2 && polls == 2 && page.cmd_seq == 13);
    assert(page.cmd_type == PEO_CMD_SET_MODULE && page.cmd_arg0 == PEO_MOD_ARREST && !page.cmd_arg1);
    assert(page.cfg.gang_wave_size == 4 && page.cfg.arrest_enabled == 1);
    reset_page();
    fail_write = 1;
    assert(submit_command(&ctx, &cmd) == 503 && writes == 1 && page.cmd_seq == 12);
    reset_page();
    fail_write = 2;
    assert(submit_command(&ctx, &cmd) == 503 && !polls && page.cmd_seq == 12);
    reset_page();
    fail_read = 1;
    assert(submit_command(&ctx, &cmd) == 503 && !writes);
    reset_page();
    fail_read = 4;
    assert(submit_command(&ctx, &cmd) == 503 && polls == 2);
    reset_page();
    reject = 1;
    assert(submit_command(&ctx, &cmd) == 422 && page.cmd_rejected == 13);
    reset_page();
    ack_at = 0;
    assert(submit_command(&ctx, &cmd) == 504 && page.cmd_ack == 12);
    assert(submit_command(&ctx, &cmd) == 409 && writes == 2 && page.cmd_seq == 13);
    reset_page();
    page.shutdown_req = 1;
    assert(submit_command(&ctx, &cmd) == 503 && !writes);
    reset_page();
    page.cmd_seq = page.cmd_ack = UINT32_MAX;
    assert(submit_command(&ctx, &cmd) == 200 && page.cmd_seq == 1);
    reset_page();
    char body[1024];
    strcpy(page.tel.last_status_msg, "\"hello\"");
    assert(get_status(&ctx, body, sizeof(body)) == 200 && strstr(body, "\\\"hello\\\""));
    assert(get_status(&ctx, body, 4) == 503);
    fail_read = reads + 2;
    assert(get_status(&ctx, body, sizeof(body)) == 503);
    cmd = (WebRequest){PEO_CMD_SHUTDOWN, 0, 0, 0};
    assert(submit_command(&ctx, &cmd) == 202 && stop && !writes);
    assert(!locked);
}

static void test_phone_ipc(void) {
    PeoWebContext ctx = {.stop_flag = &stop};
    PeoPhoneState state;
    reset_page();
    assert(!peo_phone_snapshot(&state, &ctx));
    page.tel.tick_count = 1;
    page.tel.resident_alive = 1;
    assert(!peo_phone_snapshot(&state, &ctx));
    page.tel.phone.value[PH_STARS] = 2;
    page.tel.phone.value[PH_GANG_SIZE] = 3;
    assert(peo_phone_snapshot(&state, &ctx) && state.value[PH_STARS] == 2);
    for (unsigned i = 0; i < 10; ++i) assert(peo_phone_snapshot(&state, &ctx));
    assert(!peo_phone_snapshot(&state, &ctx));
    ++page.tel.tick_count;
    assert(peo_phone_snapshot(&state, &ctx));
    assert(peo_phone_submit(PH_STARS, 6, &ctx) == 422 && !writes);
    ctx.command_busy = 1;
    assert(peo_phone_submit(PH_CALL, 0, &ctx) == 409 && !writes);
    ctx.command_busy = 0;
    assert(peo_phone_submit(PH_STARS, 5, &ctx) == 200 && writes == 2);
    assert(page.cmd_type == PEO_CMD_PHONE && page.cmd_arg0 == PH_STARS && page.cmd_arg1 == 5);
    assert(!page.cmd_reserved);
    reset_page();
    assert(peo_phone_submit(PH_BODYCAM_START, PEO_BODYCAM_LEFT_CHEST, &ctx) == 200);
    assert(!page.cmd_reserved && page.cmd_arg1 == PEO_BODYCAM_LEFT_CHEST && writes == 2);
    assert(!ctx.command_busy && !locked);
    reset_page();
    reject = 1;
    assert(peo_phone_submit(PH_GANG_CALL, 0, &ctx) == 422 && !writes);
    assert(peo_phone_submit(PH_PHOTO_GANG, 2, &ctx) == 422 && !writes);
    assert(peo_phone_submit(PH_PHOTO_POLICE, 1, &ctx) == 422 && !writes);
    assert(peo_phone_submit(PH_CALL, 0, &ctx) == 422 && writes == 2);
    assert(!ctx.command_busy && !locked);
    reset_page();
    ack_at = 0;
    assert(peo_phone_submit(PH_CALL, 0, &ctx) == 504);
    assert(page.expired_phone_seq == page.cmd_seq && page.cmd_ack != page.cmd_seq);
    stop = 1;
    assert(!peo_phone_snapshot(&state, &ctx) && peo_phone_submit(PH_CANCEL, 0, &ctx) == 503);
}

static void test_display_updates(void) {
    PeoWebContext ctx = {.stop_flag = &stop};
    static PeoHudUpdate next;
    reset_page();
    /* The HUD also works without an active phone or radio session. */
    page.tel.hud_ticket = 256;
    for (unsigned i=0; i<5; ++i) assert(!peo_hud_request(&ctx));
    assert(peo_hud_request(&ctx) == 256);
    next.asset.begin = 256;
    next.asset.words[0] = 0x20534444;
    assert(!peo_hud_publish(&ctx, &next) && !writes);
    next.asset.end = 256;
    assert(peo_hud_publish(&ctx, &next) && !page.captions_end);
    assert(page.hud.asset.begin == 256 && page.hud.asset.end == 256);
    page.tel.hud_ticket = 257;
    assert(peo_hud_request(&ctx) == 257 && !peo_hud_publish(&ctx, &next));
    next.asset.begin = 0;
    next.asset.words[0] = 0;
    next.captions.serial = 5;
    assert(peo_hud_publish(&ctx, &next));
    assert(page.hud.asset.words[0] == 0x20534444 && page.hud.asset.end == 256);
    assert(page.captions_end == 5 && page.hud.captions.serial == 5);
    next.asset.begin = next.asset.end = 257;
    next.captions.serial = 6;
    assert(peo_hud_publish(&ctx, &next) && page.hud.asset.end == 257 && page.captions_end == 6);
    page.tel.hud_ticket = 258 | (PEO_ASSET_RADIO << 2);
    assert(peo_hud_request(&ctx) == page.tel.hud_ticket);
    page.tel.hud_ticket = 259 | (PEO_ASSET_RADIO << 2);
    assert(!peo_hud_request(&ctx));
    assert(!locked);
    printf("PASS independent HUD pages and caption refresh, control page %zu bytes\n", sizeof(page));
}

int main(void) {
    test_config();
    test_http();
    test_commands();
    test_phone_ipc();
    test_display_updates();
    puts("Web configuration, auth, validation, single-field updates and IPC acknowledgements passed");
    return 0;
}
