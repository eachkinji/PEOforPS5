/*
 * 宿主内置轻量 HTTP 遥控面板（端口默认 6191，适配手机浏览器）
 */
#pragma once
#include <stdint.h>
#if !defined(PEO_WEB_UNIT_TEST) || !defined(_WIN32)
#include <pthread.h>
#endif
#include "ps5dbg.h"
#include "peo_ipc.h"

typedef struct PeoWebContext {
    Ps5DbgClient      *dbg;
    pthread_mutex_t   *dbg_lock;
    const char        *token;
    const char        *bind_ip;
    volatile int      *stop_flag;
    uint64_t           ctrl_va;
    uint16_t           port;
    int                listen_fd;
    int                command_busy;
    uint32_t           last_phone_tick;
    unsigned           phone_stale_samples;
    PeoRadioBatch      radio;
    uint32_t           hud_ticket;
    unsigned           hud_age;
} PeoWebContext;

int  peo_web_valid_bind(const char *address);
int  peo_web_valid_token(const char *token);
int  peo_web_start(PeoWebContext *ctx, pthread_t *out_tid);
void peo_web_stop(void);

/* Local clients use the existing single-command queue even when HTTP is disabled. */
int peo_phone_submit(int field, int value, void *opaque);
int peo_phone_snapshot(PeoPhoneState *state, void *opaque);
uint32_t peo_hud_request(PeoWebContext *ctx);
int peo_hud_publish(PeoWebContext *ctx, const PeoHudUpdate *update);
