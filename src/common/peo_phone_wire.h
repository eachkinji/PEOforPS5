#pragma once

/* Local files shared by the loader and FruitBasket apps. They run on the
 * same little-endian system. No pointers, enum-width or size_t fields on disk. */
#include "peo_phone.h"
#include <stdio.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#ifndef PEO_PHONE_DIR
#define PEO_PHONE_DIR "/data/peo"
#endif
#define PEO_PHONE_MODEL_V7 PEO_PHONE_DIR "/phone.state"
#define PEO_PHONE_MODEL_V8 PEO_PHONE_DIR "/phone.v8.state"
#define PEO_PHONE_MODEL_V9 PEO_PHONE_DIR "/phone.v9.state"
#define PEO_PHONE_MODEL_V10 PEO_PHONE_DIR "/phone.v10.state"
#define PEO_PHONE_MODEL_V11 PEO_PHONE_DIR "/phone.v11.state"
#define PEO_PHONE_MODEL_V12 PEO_PHONE_DIR "/phone.v12.state"
#define PEO_PHONE_MODEL_V13 PEO_PHONE_DIR "/phone.v13.state"
#define PEO_PHONE_MODEL PEO_PHONE_DIR "/phone.v14.state"
#define PEO_PHONE_MAGIC 0x50454F46U
/* Installed apps share mailboxes, sessions and sequence numbers. A command
 * can only use fields that exist in the sending version's published model. */
#define PEO_PHONE_VERSION_V7 7U
#define PEO_PHONE_VERSION_V8 8U
#define PEO_PHONE_VERSION_V9 9U
#define PEO_PHONE_VERSION_V10 10U
#define PEO_PHONE_VERSION_V11 11U
#define PEO_PHONE_VERSION_V12 12U
#define PEO_PHONE_VERSION_V13 13U
#define PEO_PHONE_VERSION 14U
#define PEO_PRE_CAMERA_APPS 2
#define PEO_PHONE_LIVE_US    4000000ULL
#define PEO_PHONE_COMMAND_US 1500000ULL
#define PEO_PHONE_WAIT_US    3000000ULL

typedef struct {
    uint64_t seq;
    int32_t code;
    uint32_t reserved;
} PeoPhoneAck;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PEO_PRE_CAMERA_APPS];
    int32_t value[PH_ENGLISH + 1];
    uint32_t padding;
} PeoPhoneModelV7;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PEO_PRE_CAMERA_APPS];
    int32_t value[PH_DUTY_KEY + 1];
} PeoPhoneModelV8;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PEO_PRE_CAMERA_APPS];
    int32_t value[PH_RETIRED_STATUS + 1];
} PeoPhoneModelV9;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PH_APPS];
    int32_t value[PH_CAMERA_OFFICERS + 1];
} PeoPhoneModelV10;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PH_APPS];
    int32_t value[PH_DUTY_EVENT_ACTIVE + 1];
} PeoPhoneModelV11;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PH_APPS];
    int32_t value[PH_DUTY_BUY];
    uint32_t padding;
} PeoPhoneModelV12;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PH_APPS];
    int32_t value[PH_DUTY_AGENCY];
} PeoPhoneModelV13;

typedef struct {
    uint32_t magic, version;
    uint64_t session, published_us;
    PeoPhoneAck ack[PH_APPS];
    PeoPhoneState state;
    uint32_t padding;
} PeoPhoneModel;

typedef struct {
    uint32_t magic, version;
    uint64_t session, seq, sent_us;
    uint32_t app;
    int32_t field, value;
    uint32_t reserved; /* v14 agency/uniform only: key of the off-duty player who chose the value. */
} PeoPhoneCommand;

_Static_assert(PH_ENGLISH == 42 && PH_DUTY_SET == PH_ENGLISH + 1 && sizeof(PeoPhoneModelV7) == 232,
               "Preserve the v7 phone file prefix");
_Static_assert(PH_DUTY_KEY == 107 && PH_RETIRED_MODE == PH_DUTY_KEY + 1 && sizeof(PeoPhoneModelV8) == 488,
               "Preserve the v8 duty file prefix");
_Static_assert(PH_RETIRED_STATUS == 109 && PH_FPV_START == 110 && PH_APP_FPV == PEO_PRE_CAMERA_APPS &&
               sizeof(PeoPhoneModelV9) == 496, "Preserve the v9 legacy file prefix");
_Static_assert(sizeof(PeoPhoneModelV10) == 544 && PH_DUTY_SWAT == 114 &&
               sizeof(PeoPhoneModelV11) == 680 && PH_DUTY_BUY == 195 && sizeof(PeoPhoneModelV12) == 872 &&
               PH_DUTY_RESULT_SEQ == 199 && PH_DUTY_AGENCY == 200 && sizeof(PeoPhoneModelV13) == 888,
               "Preserve v10 through v13 phone files");
_Static_assert(PH_COUNT == 203 && sizeof(PeoPhoneModel) == 904 && sizeof(PeoPhoneCommand) == 48,
               "Review phone file format and bump version");

static inline const char *phone_mailbox(int app) {
    if (app == PH_APP_FPV) return PEO_PHONE_DIR "/peofpv.cmd";
    if (app == PH_APP_BODYCAM) return PEO_PHONE_DIR "/peobodycam.cmd";
    return app == PH_APP_GANG ? PEO_PHONE_DIR "/didihit.cmd" : PEO_PHONE_DIR "/vcpd911.cmd";
}

static inline int phone_allowed(int app, int field, int value) {
    if (field == PH_FPV_START) return app == PH_APP_FPV && value == 0;
    if (field == PH_BODYCAM_START) return app == PH_APP_BODYCAM && peo_phone_valid(field, value);
    int gang = field >= PH_GANG_ENABLED && field < PH_VCPD_ENABLED;
    return peo_phone_valid(field, value) &&
        (gang ? app == PH_APP_GANG : app == PH_APP_VCPD);
}

#ifndef PEO_PHONE_NOW_US
#define PEO_PHONE_NOW_US phone_clock_us
static inline uint64_t phone_clock_us(void) {
#ifdef _WIN32
    return GetTickCount64() * 1000ULL + 1ULL;
#elif defined(CLOCK_MONOTONIC)
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0 && ts.tv_sec >= 0) {
        return (uint64_t)ts.tv_sec * 1000000ULL + (uint64_t)(ts.tv_nsec / 1000L) + 1ULL;
    }
    return 0;
#else
    struct timeval tv;
    if (gettimeofday(&tv, NULL) || tv.tv_sec <= 0) return 0;
    return (uint64_t)tv.tv_sec * 1000000ULL + tv.tv_usec;
#endif
}
#endif

static inline int phone_fresh(uint64_t now, uint64_t then, uint64_t ttl) {
    return then && then <= now && now - then < ttl;
}

static inline int phone_read_file(const char *path, void *data, size_t size) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    int ok = fread(data, 1, size, f) == size && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    return ok;
}

/* Each process writes its own staging file. A failed write leaves the last
 * complete snapshot intact. There is no truncate-in-place fallback. */
static inline int phone_replace(const char *path, const void *data, size_t size) {
    char tmp[sizeof(PEO_PHONE_DIR) + 64];
#ifdef _WIN32
    unsigned owner = GetCurrentProcessId();
#else
    unsigned owner = (unsigned)getpid();
#endif
    int n = snprintf(tmp, sizeof(tmp), "%s.%u.tmp", path, owner);
    if (n <= 0 || (size_t)n >= sizeof(tmp)) return 0;
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    int ok = fwrite(data, 1, size, f) == size;
    if (fclose(f)) ok = 0;
#ifdef _WIN32
    /* Windows readers can briefly deny replacement. Retry the same staged file,
     * never resend a command or truncate the current snapshot. */
    if (ok) {
        for (unsigned attempt = 0; ; ++attempt) {
            if (MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING)) break;
            DWORD error = GetLastError();
            if (attempt == 4 || (error != ERROR_SHARING_VIOLATION &&
                error != ERROR_LOCK_VIOLATION && error != ERROR_ACCESS_DENIED)) {
                ok = 0;
                break;
            }
            Sleep(1U << attempt);
        }
    }
#else
    if (ok) ok = rename(tmp, path) == 0;
#endif
    if (!ok) remove(tmp);
    return ok;
}
