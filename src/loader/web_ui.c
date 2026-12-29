/*
 * 轻量 HTTP 控制台服务器实现（零外部库依赖，直接读写游戏共享控制页）
 */
#include "web_ui.h"
#include <stdio.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#ifndef PEO_WEB_UNIT_TEST
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <netinet/in.h>
#endif

static const char g_index_html[] =
"<!DOCTYPE html><html lang='zh-CN'><head><meta charset='utf-8'>"
"<meta name='viewport' content='width=device-width,initial-scale=1'>"
"<title>PEO 1.5 PS5 控制台</title><style>"
"body{font-family:system-ui,-apple-system,sans-serif;background:#11151c;color:#e6edf3;margin:0;padding:12px}"
".card{background:#1b2230;border:1px solid #2d3748;border-radius:10px;padding:12px;margin-bottom:12px}"
"h1{font-size:18px;margin:0 0 8px}h2{font-size:15px;margin:0 0 8px;color:#93c5fd}"
"[hidden]{display:none!important}.row{display:flex;gap:8px;flex-wrap:wrap;margin:6px 0}"
"button{border:0;border-radius:8px;padding:10px 12px;font-size:14px;font-weight:600;color:#fff;background:#2563eb;cursor:pointer;flex:1;min-width:72px}"
"button.warn{background:#dc2626}button.sec{background:#374151}button.ok{background:#059669}"
"button.star{background:#1f2937;border:1px solid #4b5563}button.star.on{background:#d97706;border-color:#fbbf24}"
"table{width:100%;border-collapse:collapse;font-size:13px}td{padding:5px 4px;border-bottom:1px solid #263043}"
"td:last-child{text-align:right;font-family:monospace;color:#93c5fd}"
".sw{display:flex;justify-content:space-between;align-items:center;padding:6px 0;border-bottom:1px solid #263043}"
"input{background:#11151c;color:#fff;border:1px solid #4b5563;border-radius:8px;padding:9px;flex:4;min-width:120px}"
"button:disabled{opacity:.5;cursor:wait}.msg{font-size:13px;color:#fde68a;margin-top:6px;min-height:18px}"
"</style></head><body>"
"<div class='card'><h1>PEO 1.5 PS5 (GTA VI 01.002.001)</h1>"
"<form class='row' id='auth' autocomplete='off'><input id='key' type='password' required minlength='16' maxlength='64' "
"aria-label='控制令牌' placeholder='输入控制令牌' autocomplete='off' spellcheck='false'><button>连接</button></form>"
"<div id='st' class='msg'>HTTP 明文连接，请仅在可信网络使用。</div>"
"<div id='result' class='msg' role='status'></div></div><main id='panel' hidden>"
"<div class='card'><h2>VCPD 911 报警调度</h2>"
"<div class='row' id='stars'></div>"
"<div class='row'>"
"<button onclick='callPolice(1)'>蓝圈报警 (玩家0星)</button>"
"<button class='warn' onclick='callPolice(0)'>直接通缉玩家</button></div>"
"<div class='row'>"
"<button class='sec' onclick='cmd(2,0,0)'>撤回可确认的报警</button>"
"<button class='sec' onclick='cmd(3,0,0)'>电台:自动</button>"
"<button class='ok' onclick='cmd(3,1,0)'>电台:开</button>"
"<button class='sec' onclick='cmd(3,2,0)'>电台:关</button></div></div>"
"<div class='card'><h2>五大模块开关</h2><div id='mods'></div></div>"
"<div class='card'><h2>实时遥测</h2><table id='tel'></table></div>"
"<div class='card'><h2>维护</h2><div class='row'>"
"<button class='warn' onclick='if(confirm(\"确定请求停止 PEO？清理结果请查看宿主日志。\"))cmd(7,0,0)'>请求停止</button></div></div></main>"
"<script>"
"let selStar=2,token='',busy=false,reading=false;"
"const el=id=>document.getElementById(id);"
"el('auth').onsubmit=e=>{e.preventDefault();token=el('key').value;el('key').value='';el('result').textContent='';refresh();};"
"async function api(path,method='GET'){"
"let r=await fetch(path,{method,headers:{Authorization:'Bearer '+token},credentials:'omit',redirect:'error',cache:'no-store'});"
"if(r.status===401){token='';el('auth').hidden=false;el('panel').hidden=true;throw Error('令牌无效，请重新输入');}"
"if(!r.ok){let msg={400:'参数无效',409:'上一条命令尚未确认',422:'游戏拒绝了本次操作',503:'控制页通信失败',504:'确认超时，命令仍可能生效'};"
"throw Error(msg[r.status]||'请求失败');}return r.json();}"
"async function send(path){if(busy||!token)return;busy=true;"
"el('result').textContent='等待确认…';el('panel').querySelectorAll('button').forEach(b=>b.disabled=true);"
"try{let r=await api(path,'POST');el('result').textContent=r.stopping?'已请求停止，清理结果请查看宿主日志。':'游戏已确认';"
"if(r.stopping){token='';el('panel').hidden=true;el('st').textContent='正在停止';}}"
"catch(e){el('result').textContent=e.message;}finally{busy=false;el('panel').querySelectorAll('button').forEach(b=>b.disabled=false);refresh();}}"
"function drawStars(){let h='';for(let i=1;i<=5;i++)h+=`<button class='star ${selStar==i?'on':''}' onclick='selStar=${i};drawStars()'>${i}★</button>`;document.getElementById('stars').innerHTML=h;}"
"function cmd(t,a,b){return send('/api/cmd?type='+t+'&arg0='+a+'&arg1='+b);}"
"function callPolice(m){cmd(1,selStar,m);}"
"function tog(m,v){return send('/api/toggle?mod='+m+'&val='+(v?1:0));}"
"async function refresh(){if(!token||busy||reading)return;reading=true;try{let d=await api('/api/status');"
"if(!token||busy)return;el('auth').hidden=true;el('panel').hidden=false;"
"document.getElementById('st').textContent=(d.alive?'运行中':'未响应')+' | '+d.msg;"
"let ms=[['vcpd','callVCPD 报警与电台',d.c_vcpd],['crime','NpcCrimeReport 目击报警',d.c_crime],['ai','PoliceAiFix 警用AI修复',d.c_ai],['pursuit','PursuitDispatch 追捕升星',d.c_pursuit],['arrest','ArrestNPC 抓捕押送',d.c_arrest]];"
"document.getElementById('mods').innerHTML=ms.map(x=>`<div class='sw'><span>${x[1]}</span><button style='flex:0 0 84px' class='${x[2]?'ok':'sec'}' onclick='tog(\"${x[0]}\",${x[2]?0:1})'>${x[2]?'已开启':'已关闭'}</button></div>`).join('');"
"let rows=[['脚本心跳 / 游戏时钟',d.tick+' / '+d.gt+'ms'],['任务保护状态',d.ms?'任务中已暂停':'正常生效'],['逮捕原生补丁',d.pat+'/3'],['活跃蓝圈 / 虚拟锚点',d.bc+' / '+d.anc],['累计路人报警',d.rep],['接敌警员 / 追捕 / 逮捕',d.cop+' / '+d.pur+' / '+d.arr],['扫描Ped / 警员总数',d.peds+' / '+d.cops],['调度电台状态',d.sc?'开启':'关闭']];"
"document.getElementById('tel').innerHTML=rows.map(x=>`<tr><td>${x[0]}</td><td>${x[1]}</td></tr>`).join('');"
"}catch(e){el('st').textContent=e.message;}finally{reading=false;}}"
"drawStars();refresh();setInterval(refresh,1500);"
"</script></body></html>";

static int parse_bind(const char *address, uint32_t *result) {
    if (!address) return 0;
    unsigned octet[4];
    for (int i = 0; i < 4; ++i) {
        const char *start = address;
        unsigned v = 0;
        while (*address >= '0' && *address <= '9') {
            if (address - start >= 3) return 0;
            v = v * 10U + (unsigned)(*address++ - '0');
        }
        if (start == address || (address - start > 1 && *start == '0') || v > 255U) return 0;
        if (*address != (i == 3 ? '\0' : '.')) return 0;
        if (i != 3) ++address;
        octet[i] = v;
    }
    if (octet[0] != 127U && octet[0] != 10U &&
        !(octet[0] == 192U && octet[1] == 168U) &&
        !(octet[0] == 172U && octet[1] >= 16U && octet[1] <= 31U)) return 0;
    if (result) *result = (octet[0] << 24) | (octet[1] << 16) | (octet[2] << 8) | octet[3];
    return 1;
}

int peo_web_valid_bind(const char *address) {
    return parse_bind(address, NULL);
}

static int alnum_ascii(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

int peo_web_valid_token(const char *token) {
    if (!token) return 0;
    size_t n = 0;
    while (token[n]) {
        if (n >= 64 || (!alnum_ascii(token[n]) && token[n] != '-' && token[n] != '_')) return 0;
        ++n;
    }
    return n >= 16;
}

typedef struct WebRequest {
    uint32_t type;
    int32_t arg0, arg1;
    uint32_t reserved;
} WebRequest;

enum WebRoute { WEB_HOME = 1, WEB_STATUS, WEB_COMMAND };

static int valid_command(const WebRequest *cmd) {
    switch (cmd->type) {
        case PEO_CMD_CALL_VCPD:
            return cmd->arg0 >= 1 && cmd->arg0 <= 5 && (cmd->arg1 == 0 || cmd->arg1 == 1);
        case PEO_CMD_SET_SCANNER:
            return cmd->arg0 >= 0 && cmd->arg0 <= 2 && cmd->arg1 == 0;
        case PEO_CMD_CANCEL_VCPD:
        case PEO_CMD_GANG_CANCEL:
        case PEO_CMD_SHUTDOWN:
            return cmd->arg0 == 0 && cmd->arg1 == 0;
        default:
            return 0;
    }
}

/* 只允许网页实际发送的十进制字段，拒绝重复、截断、负值和未知字段。 */
static int parse_fields(char *query, int toggle, WebRequest *cmd) {
    if (!query) return 0;
    unsigned seen = 0;
    *cmd = (WebRequest){0};
    for (;;) {
        char *next = strchr(query, '&');
        if (next) *next++ = '\0';
        char *value = strchr(query, '=');
        if (!value) return 0;
        *value++ = '\0';
        unsigned field;
        if (toggle && !strcmp(query, "mod")) {
            field = 1U;
            if (!strcmp(value, "vcpd")) cmd->arg0 = PEO_MOD_VCPD;
            else if (!strcmp(value, "crime")) cmd->arg0 = PEO_MOD_CRIME;
            else if (!strcmp(value, "ai")) cmd->arg0 = PEO_MOD_AI;
            else if (!strcmp(value, "pursuit")) cmd->arg0 = PEO_MOD_PURSUIT;
            else if (!strcmp(value, "arrest")) cmd->arg0 = PEO_MOD_ARREST;
            else return 0;
            cmd->type = PEO_CMD_SET_MODULE;
        } else {
            if (value[0] < '0' || value[0] > '9' || value[1]) return 0;
            int v = value[0] - '0';
            if (toggle) {
                if (strcmp(query, "val") || v > 1) return 0;
                field = 2U;
                cmd->arg1 = v;
            } else if (!strcmp(query, "type")) {
                field = 1U;
                cmd->type = (uint32_t)v;
            } else if (!strcmp(query, "arg0")) {
                field = 2U;
                cmd->arg0 = v;
            } else if (!strcmp(query, "arg1")) {
                field = 4U;
                cmd->arg1 = v;
            } else return 0;
        }
        if (seen & field) return 0;
        seen |= field;
        if (!next) break;
        query = next;
    }
    return toggle ? seen == 3U : (seen == 7U && valid_command(cmd));
}

static int same_header(const char *name, const char *lowercase) {
    for (; *name && *lowercase; ++name, ++lowercase) {
        char c = *name;
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
        if (c != *lowercase) return 0;
    }
    return !*name && !*lowercase;
}

static int authorized(const char *header, const char *token) {
    if (!header || strncmp(header, "Bearer ", 7) || !peo_web_valid_token(token)) return 0;
    const char *given = header + 7;
    size_t n = strlen(token);
    if (strlen(given) != n) return 0;
    volatile unsigned diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= (unsigned char)given[i] ^ (unsigned char)token[i];
    return diff == 0U;
}

/* 原地解析完整首部。控制台没有请求体，不提供跨域访问或 URL 令牌。 */
static int parse_request(char *req, size_t n, const char *token, WebRequest *cmd) {
    if (n < 4 || memcmp(req + n - 4, "\r\n\r\n", 4) || memchr(req, 0, n)) return 400;
    req[n] = '\0';
    char *line = strstr(req, "\r\n");
    if (!line) return 400;
    *line = '\0';
    char *path = strchr(req, ' ');
    if (!path) return 400;
    *path++ = '\0';
    char *version = strchr(path, ' ');
    if (!version) return 400;
    *version++ = '\0';
    if (strcmp(version, "HTTP/1.1") && strcmp(version, "HTTP/1.0")) return 400;

    const char *auth = NULL;
    int host = 0, length_seen = 0;
    line += 2;
    while (line[0] != '\r') {
        char *end = strstr(line, "\r\n");
        if (!end) return 400;
        *end = '\0';
        char *value = strchr(line, ':');
        if (!value || value == line) return 400;
        *value++ = '\0';
        for (char *p = line; *p; ++p) if (*p != '-' && !alnum_ascii(*p)) return 400;
        while (*value == ' ' || *value == '\t') ++value;
        for (char *p = value; *p; ++p) if ((unsigned char)*p < 32 || *p == 127) return 400;
        if (same_header(line, "authorization")) {
            if (auth) return 400;
            auth = value;
        } else if (same_header(line, "host")) {
            if (host++ || !*value) return 400;
        } else if (same_header(line, "content-length")) {
            if (length_seen++ || strcmp(value, "0")) return 400;
        } else if (same_header(line, "transfer-encoding")) return 400;
        line = end + 2;
    }
    if (line != req + n - 2 || (!host && !strcmp(version, "HTTP/1.1"))) return 400;
    if (!strcmp(path, "/")) return !strcmp(req, "GET") ? WEB_HOME : 405;
    if (!authorized(auth, token)) return 401;
    if (!strcmp(path, "/api/status")) return !strcmp(req, "GET") ? WEB_STATUS : 405;
    char *query = strchr(path, '?');
    if (query) *query++ = '\0';
    int toggle = !strcmp(path, "/api/toggle");
    if (!toggle && strcmp(path, "/api/cmd")) return 404;
    if (strcmp(req, "POST")) return 405;
    return parse_fields(query, toggle, cmd) ? WEB_COMMAND : 400;
}

static void json_escape(const char *src, char *dst, size_t cap) {
    size_t o = 0;
    for (size_t i = 0; src[i] && o + 2 < cap; ++i) {
        unsigned char c = (unsigned char)src[i];
        if (c == '"' || c == '\\') {
            dst[o++] = '\\';
            dst[o++] = (char)c;
        } else if (c >= 0x20) {
            dst[o++] = (char)c;
        }
    }
    dst[o] = '\0';
}

/* 控制页只允许一个在途命令。读取确认前不得覆写参数或重用相同序列号。 */
typedef struct WebProgress {
    uint32_t shutdown, seq, ack;
} WebProgress;

_Static_assert(offsetof(PeoControlPage, cmd_ack) == offsetof(PeoControlPage, shutdown_req) + 8, "IPC progress layout");
_Static_assert(sizeof(WebRequest) == 16 && offsetof(PeoControlPage, cmd_reserved) ==
               offsetof(PeoControlPage, cmd_type) + 12, "IPC command layout");

static int read_progress(PeoWebContext *ctx, WebProgress *progress) {
    return ps5dbg_read(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, shutdown_req),
                       progress, sizeof(*progress)) == 0 && !progress->shutdown;
}

static int stopping(const PeoWebContext *ctx) {
    return __atomic_load_n(ctx->stop_flag, __ATOMIC_ACQUIRE);
}

static int submit_exclusive(PeoWebContext *ctx, const WebRequest *cmd) {
    if (stopping(ctx)) return 503;
    if (cmd->type == PEO_CMD_SHUTDOWN) {
        __atomic_store_n(ctx->stop_flag, 1, __ATOMIC_RELEASE);
        return 202; /* 请求已提交。此处不能宣称游戏和显示线程已清理完毕。 */
    }
    WebProgress progress;
    uint32_t seq = 0;
    int rc = 503;
    pthread_mutex_lock(ctx->dbg_lock);
    if (read_progress(ctx, &progress)) {
        if (progress.seq != progress.ack) rc = 409;
        else {
            seq = progress.seq + 1U;
            if (!seq) seq = 1;
            /* 一次发布参数，成功才提交序号。命令不再覆盖 cfg 的其他字段。 */
            if (!stopping(ctx) &&
                !ps5dbg_write(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, cmd_type), cmd, sizeof(*cmd)) &&
                !ps5dbg_write(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, cmd_seq), &seq, sizeof(seq))) {
                rc = 504;
            }
        }
    }
    pthread_mutex_unlock(ctx->dbg_lock);
    if (rc != 504) return rc;

    /* 每次轮询都释放锁，避免挡住宿主日志和清理。超时后保留在途状态。 */
    for (unsigned i = 0; i < 40; ++i) {
        if (stopping(ctx)) return 503;
        usleep(25000);
        pthread_mutex_lock(ctx->dbg_lock);
        if (!read_progress(ctx, &progress) || progress.seq != seq) rc = 503;
        else if (progress.ack == seq) {
            uint32_t rejected;
            if (ps5dbg_read(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, cmd_rejected),
                            &rejected, sizeof(rejected))) rc = 503;
            else rc = rejected == seq ? 422 : 200;
        }
        pthread_mutex_unlock(ctx->dbg_lock);
        if (rc != 504) break;
    }
    /* A paused script can wake up long after a phone timeout. If it has
     * not started this command yet, invalidate that sequence only. The
     * result remains unknown when consumption raced the timeout. */
    if ((rc == 504 || rc == 503) && cmd->type == PEO_CMD_PHONE) {
        pthread_mutex_lock(ctx->dbg_lock);
        if (!stopping(ctx))
            (void)ps5dbg_write(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, expired_phone_seq),
                               &seq, sizeof(seq));
        pthread_mutex_unlock(ctx->dbg_lock);
    }
    return rc;
}

static int submit_command(PeoWebContext *ctx, const WebRequest *cmd) {
    /* Reserve the slot until the submitter has read its own acknowledgement.
     * Keep the I/O lock free during waits. Shutdown must never queue behind UI. */
    if (cmd->type == PEO_CMD_SHUTDOWN) return submit_exclusive(ctx, cmd);
    if (__atomic_exchange_n(&ctx->command_busy, 1, __ATOMIC_ACQUIRE)) return 409;
    int result = submit_exclusive(ctx, cmd);
    __atomic_store_n(&ctx->command_busy, 0, __ATOMIC_RELEASE);
    return result;
}

int peo_phone_submit(int field, int value, void *opaque) {
    if (!peo_phone_valid(field, value)) return 422;
    WebRequest cmd = { PEO_CMD_PHONE, field, value, 0 };
    return submit_command(opaque, &cmd);
}

static int sample_display(PeoWebContext *ctx, PeoTelemetry *tel) {
    pthread_mutex_lock(ctx->dbg_lock);
    int ok = !stopping(ctx) &&
             !ps5dbg_read(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, tel), tel, sizeof(*tel));
    pthread_mutex_unlock(ctx->dbg_lock);
    if (!ok) return 0;
    ctx->hud_ticket = peo_asset_part_size(tel->hud_ticket) ? tel->hud_ticket : 0;
    ctx->hud_age = 0;
    return 1;
}

/* Phone snapshots usually provide this field. Keep the HUD independent of
 * the phone switch and poll the next half promptly during a transfer. */
uint32_t peo_hud_request(PeoWebContext *ctx) {
    if (ctx->hud_age && (ctx->hud_ticket || ctx->hud_age >= 5)) {
        PeoTelemetry tel;
        if (!sample_display(ctx, &tel)) return 0;
    }
    ++ctx->hud_age;
    return ctx->hud_ticket;
}

int peo_phone_snapshot(PeoPhoneState *state, void *opaque) {
    PeoWebContext *ctx = opaque;
    PeoTelemetry tel;
    if (!sample_display(ctx, &tel) || !tel.resident_alive || !tel.tick_count ||
        !peo_phone_valid(PH_STARS, tel.phone.value[PH_STARS]) ||
        !peo_phone_valid(PH_GANG_SIZE, tel.phone.value[PH_GANG_SIZE])) return 0;
    /* The file publisher polls at 250 ms intervals. Don't keep showing
     * stale game data as live just because the loader itself is running. */
    if (ctx->last_phone_tick == tel.tick_count) {
        if (ctx->phone_stale_samples >= 10) return 0;
        ++ctx->phone_stale_samples;
    } else {
        ctx->last_phone_tick = tel.tick_count;
        ctx->phone_stale_samples = 0;
    }
    *state = tel.phone;
    ctx->radio = tel.radio;
    return 1;
}

/* Local display mailbox only. A caption-only refresh leaves an outstanding
 * sheet intact until its reader acknowledges the part by changing ticket. */
int peo_hud_publish(PeoWebContext *ctx, const PeoHudUpdate *update) {
    if (!update) return 0;
    const PeoRadioFrame *frame = &update->captions;
    uint32_t ticket = update->asset.begin;
    if (ticket && (!peo_asset_part_size(ticket) || ticket != update->asset.end ||
                   ticket != ctx->hud_ticket)) return 0;
    if ((!ticket && !frame->serial) || frame->police_count > 4 || frame->size > 2) return 0;
    uint32_t size = ticket ? sizeof(*update) : sizeof(*frame);
    pthread_mutex_lock(ctx->dbg_lock);
    int ok = !stopping(ctx) &&
        !ps5dbg_write(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, hud), update, size) &&
        !ps5dbg_write(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, captions_end),
                      &frame->serial, sizeof(frame->serial));
    pthread_mutex_unlock(ctx->dbg_lock);
    return ok;
}

static int get_status(PeoWebContext *ctx, char *body, size_t cap) {
    PeoConfig cfg;
    PeoTelemetry tel;
    pthread_mutex_lock(ctx->dbg_lock);
    int ok = !stopping(ctx) &&
             !ps5dbg_read(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, cfg), &cfg, sizeof(cfg)) &&
             !ps5dbg_read(ctx->dbg, ctx->ctrl_va + offsetof(PeoControlPage, tel), &tel, sizeof(tel));
    pthread_mutex_unlock(ctx->dbg_lock);
    if (!ok) return 503;
    char esc_msg[256];
    tel.last_status_msg[sizeof(tel.last_status_msg) - 1] = '\0';
    json_escape(tel.last_status_msg, esc_msg, sizeof(esc_msg));

    int blen = snprintf(body, cap,
        "{\"ok\":%d,\"alive\":%u,\"tick\":%u,\"gt\":%u,\"ms\":%u,\"pat\":%u,"
        "\"bc\":%u,\"anc\":%u,\"rep\":%u,\"cop\":%u,\"pur\":%u,\"arr\":%u,"
        "\"peds\":%u,\"cops\":%u,\"sc\":%u,"
        "\"c_vcpd\":%u,\"c_crime\":%u,\"c_ai\":%u,\"c_pursuit\":%u,\"c_arrest\":%u,"
        "\"msg\":\"%s\"}",
        1,
        tel.resident_alive, tel.tick_count, tel.game_time_ms,
        tel.mission_suspended, tel.arrest_patches_applied,
        tel.active_blue_circles, tel.vcpd_active_anchors,
        tel.crime_reports_total, tel.ai_engaged_cops,
        tel.pursuit_active_count, tel.arrest_active_sessions,
        tel.last_ped_pool_count, tel.last_cop_count, tel.scanner_active,
        cfg.vcpd_enabled, cfg.crime_enabled, cfg.ai_enabled,
        cfg.pursuit_enabled, cfg.arrest_enabled, esc_msg);
    return blen > 0 && (size_t)blen < cap ? 200 : 503;
}

#ifndef PEO_WEB_UNIT_TEST
static int send_all(int fd, const char *data, size_t len) {
    while (len) {
        ssize_t n = send(fd, data, len, MSG_NOSIGNAL);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return 0;
        data += n;
        len -= (size_t)n;
    }
    return 1;
}

static const char *reason(int code) {
    switch (code) {
        case 200: return "OK";
        case 202: return "Accepted";
        case 400: return "Bad Request";
        case 401: return "Unauthorized";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 409: return "Conflict";
        case 422: return "Unprocessable Entity";
        case 504: return "Gateway Timeout";
        default: return "Service Unavailable";
    }
}

static void send_http(int fd, int code, const char *body, int html) {
    char hdr[640];
    size_t blen = strlen(body);
    int hlen = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 %d %s\r\n"
        "Content-Type: %s; charset=utf-8\r\n"
        "Content-Length: %zu\r\n"
        "Cache-Control: no-store\r\n"
        "X-Content-Type-Options: nosniff\r\n"
        "X-Frame-Options: DENY\r\n"
        "Referrer-Policy: no-referrer\r\n"
        "Content-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; "
        "connect-src 'self'; frame-ancestors 'none'; form-action 'none'; base-uri 'none'\r\n"
        "%sConnection: close\r\n\r\n",
        code, reason(code), html ? "text/html" : "application/json", blen,
        code == 401 ? "WWW-Authenticate: Bearer\r\n" : "");
    if (hlen > 0 && (size_t)hlen < sizeof(hdr) && send_all(fd, hdr, (size_t)hlen))
        (void)send_all(fd, body, blen);
}

static void handle_client(PeoWebContext *ctx, int fd) {
    struct timeval tv = { 2, 0 };
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv))) return;

    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start)) return;
    char req[4097];
    size_t used = 0;
    while (used < sizeof(req) - 1 && !stopping(ctx)) {
        ssize_t n = recv(fd, req + used, sizeof(req) - 1 - used, 0);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0 || clock_gettime(CLOCK_MONOTONIC, &now) || now.tv_sec - start.tv_sec > 3) return;
        used += (size_t)n;
        req[used] = '\0';
        if (strstr(req, "\r\n\r\n")) break;
    }
    WebRequest cmd;
    int route = parse_request(req, used, ctx->token, &cmd);
    if (route == WEB_HOME) {
        send_http(fd, 200, g_index_html, 1);
        return;
    }
    char body[1024];
    int code = route;
    const char *reply = "{\"ok\":0}";
    if (route == WEB_STATUS) {
        code = get_status(ctx, body, sizeof(body));
        if (code == 200) reply = body;
    } else if (route == WEB_COMMAND) {
        code = submit_command(ctx, &cmd);
        if (code == 200) reply = "{\"ok\":1}";
        else if (code == 202) reply = "{\"ok\":1,\"stopping\":true}";
    }
    send_http(fd, code, reply, 0);
}

static int g_listen_fd = -1;
static pthread_mutex_t g_listen_lock = PTHREAD_MUTEX_INITIALIZER;

static void *web_thread(void *arg) {
    PeoWebContext *ctx = arg;
    int sfd = ctx->listen_fd;
    while (!stopping(ctx)) {
        int cfd = accept(sfd, NULL, NULL);
        if (cfd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) continue;
            break;
        }
        handle_client(ctx, cfd);
        close(cfd);
    }
    pthread_mutex_lock(&g_listen_lock);
    g_listen_fd = -1;
    close(sfd);
    pthread_mutex_unlock(&g_listen_lock);
    return NULL;
}

int peo_web_start(PeoWebContext *ctx, pthread_t *out_tid) {
    uint32_t ip;
    if (!ctx || !out_tid || !ctx->dbg || !ctx->dbg_lock || !ctx->stop_flag || stopping(ctx) ||
        !ctx->ctrl_va || !ctx->port || !peo_web_valid_token(ctx->token) ||
        !parse_bind(ctx->bind_ip, &ip)) return -1;
    struct sockaddr_in sin;
    memset(&sin, 0, sizeof(sin));
    sin.sin_family = AF_INET;
    sin.sin_port = htons(ctx->port);
    sin.sin_addr.s_addr = htonl(ip);

    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd < 0) return -1;
    int one = 1;
    struct timeval tv = {1, 0};
    if (setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) ||
        setsockopt(sfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) ||
        bind(sfd, (struct sockaddr *)&sin, sizeof(sin)) || listen(sfd, 4)) {
        close(sfd);
        return -1;
    }
    /* 只有端口实际绑定且创建线程成功，宿主才会报告已监听。 */
    pthread_mutex_lock(&g_listen_lock);
    int rc = -1;
    if (g_listen_fd < 0) {
        ctx->listen_fd = sfd;
        rc = pthread_create(out_tid, NULL, web_thread, ctx);
    }
    if (rc) close(sfd);
    else g_listen_fd = sfd;
    pthread_mutex_unlock(&g_listen_lock);
    return rc;
}

void peo_web_stop(void) {
    pthread_mutex_lock(&g_listen_lock);
    if (g_listen_fd >= 0) shutdown(g_listen_fd, SHUT_RDWR);
    pthread_mutex_unlock(&g_listen_lock);
}
#endif
