/* 显示层持有全部搜索圈句柄。业务层按个人提供案件位置和目击状态。 */
#include "crime_search.h"
#include "law_dispatch.h" /* LAW_REPORT_WAIT_MS */
#include "law_events.h"

#define CRIME_BLIP_RETRY_MS 500U
#define CRIME_BLIPS 16

/* 每案只保留一个淡蓝色核心圈，圈本身不触发警戒。 */
typedef struct SearchRing {
    int32_t handle;
    PeoVec3 drawn_pos;
    uint32_t attempt_ms, drawn_ms, checked_ms, logged_ms;
    float radius;
    uint8_t retry;
} SearchRing;

typedef struct WantedBlipState {
    PeoEntityRef ref;
    uint32_t incident;
    SearchRing ring;
    PeoVec3 last_pos;
    uint32_t reported_ms, lost_ms, last_seen_ms, slot;
    uint8_t lost, spotted, present, pending, stars, seen;
} WantedBlipState;

static WantedBlipState g_blips[CRIME_BLIPS];

static int valid_center(PeoVec3 pos) {
    return __builtin_isfinite(pos.x) && __builtin_isfinite(pos.y) && __builtin_isfinite(pos.z);
}

static void remove_ring(SearchRing *ring) {
    if (ring->handle > 0 && peo_blip_exists(ring->handle)) peo_blip_remove(ring->handle);
    *ring = (SearchRing){0};
}

static void drop_blip(WantedBlipState *b, int remove, const char *why) {
    if (remove) {
        if (b->ring.handle)
            peo_logf("[Search] end slot=0x%X id=0x%X reason=%s", b->slot, b->incident, why);
        remove_ring(&b->ring);
    }
    peo_memset(b, 0, sizeof(*b));
}

void crime_search_reset(int remove_handles) {
    for (int i = 0; i < CRIME_BLIPS; ++i)
        if (g_blips[i].slot) drop_blip(&g_blips[i], remove_handles, "reset");
}

int crime_search_tracks(uint32_t slot) {
    if (!slot) return 0;
    for (int i = 0; i < CRIME_BLIPS; ++i)
        if (g_blips[i].slot == slot) return 1;
    return 0;
}

/* 逻辑中心逐帧更新，地图只提交最新位置。每案独立限速，计时允许回卷。 */
static int draw_ring(SearchRing *r, PeoVec3 center, float radius, uint32_t now) {
    if (!valid_center(center)) return 0;
    uint32_t drawn_ms = now;
    if (r->handle) {
        int due = now - r->drawn_ms >= LAW_POSITION_UPDATE_MS;
        int move = due && peo_dist_sq(r->drawn_pos, center) > 0.f;
        int resize = peo_fabsf(r->radius - radius) >= 0.5f &&
                     (!r->retry || now - r->attempt_ms >= CRIME_BLIP_RETRY_MS);
        if (!move && !resize && now - r->checked_ms < LAW_POSITION_UPDATE_MS) return 0;
        if (!due) {
            /* 换半径只改大小，保留原圈心和下一次允许移动的时间。 */
            center = r->drawn_pos;
            drawn_ms = r->drawn_ms;
        }
        r->checked_ms = now;
        if (!peo_blip_exists(r->handle)) {
            *r = (SearchRing){0};
        } else if (resize) {
            /* 星级变化不重建搜索圈。 */
            peo_blip_remove(r->handle);
            if (peo_blip_exists(r->handle)) {
                /* 引擎尚未回收时保留旧圈。限速重试换圈，避免叠圈。 */
                r->retry = 1;
                r->attempt_ms = now;
                return 0;
            }
            *r = (SearchRing){0};
        } else {
            if (move) {
                peo_blip_set_coords(r->handle, center);
                r->drawn_ms = now;
                r->drawn_pos = center;
            }
            return 0;
        }
    }
    if (r->retry && now - r->attempt_ms < CRIME_BLIP_RETRY_MS) return 0;
    r->attempt_ms = now;
    int32_t h = peo_blip_add_radius(PEO_BLIP_STYLE_RADIUS, center, radius);
    if (h <= 0 || !peo_blip_exists(h)) { r->retry = 1; return 0; }
    r->retry = 0;
    r->handle = h;
    r->radius = radius;
    r->drawn_ms = drawn_ms;
    r->checked_ms = r->logged_ms = now;
    r->drawn_pos = center;
    peo_blip_add_modifier(h, PEO_BLIP_MOD_BLUE);
    return 1;
}

static void draw_search(WantedBlipState *b, uint32_t now, const PeoConfig *cfg) {
    /* 临时案、原生案和已绑定案件共用小圈。旧大半径最多取原一星大小。 */
    float radius = cfg->crime_blip_radius;
    if (!(radius > 0.f)) radius = 22.5f;
    if (radius > 30.f) radius = 30.f;
    if (b->spotted && now - b->last_seen_ms >= cfg->crime_blip_lost_grace_ms &&
        now != b->last_seen_ms) {
        b->spotted = 0;
        peo_logf("[Search] lost slot=0x%X id=0x%X", b->slot, b->incident);
    }
    if (draw_ring(&b->ring, b->last_pos, radius, now))
        peo_logf("[Search] show slot=0x%X id=0x%X stars=%u seen=%u ring=%d radius=%.1f t=%u",
                 b->slot, b->incident, b->stars, b->spotted, b->ring.handle, radius, now);
    else if (cfg->debug_log && b->ring.handle && b->ring.drawn_ms == now &&
             now - b->ring.logged_ms >= 2000U) {
        b->ring.logged_ms = now;
        peo_logf("[Search] move slot=0x%X id=0x%X ring=%d seen=%d t=%u",
                 b->slot, b->incident, b->ring.handle, b->present && b->seen, now);
    }
}

/* 同一实体可在后续案件中再次出现。回执只能接续原上报时间对应的临时圈。 */
static int continues_case(const WantedBlipState *b, const PeoPedSnap *p, const CrimeContact *contact) {
    if (!peo_ref_equal(b->ref, p->ref)) return 0;
    if (b->pending)
        return contact->state != CRIME_CONTACT_EXTERNAL && b->reported_ms == contact->reported_ms;
    return contact->state != CRIME_CONTACT_PENDING && b->incident == p->incident_id;
}

static void update_contacts(const PeoFrameCtx *ctx, const PeoConfig *cfg, const CrimeContact *contacts) {
    uint32_t now = ctx->now_ms;
    for (int i = 0; i < CRIME_BLIPS; ++i) g_blips[i].present = 0;
    for (int i = 0; i < ctx->ped_count && i < PEO_MAX_SCANNED_PEDS; ++i) {
        const PeoPedSnap *p = &ctx->peds[i];
        if (!p->slot || !peo_ref_valid(p->ref)) continue;
        const CrimeContact *contact = &contacts[i];
        if (contact->state == CRIME_CONTACT_SKIP) continue;
        int pending = contact->state == CRIME_CONTACT_PENDING;
        int hide = contact->state == CRIME_CONTACT_HIDE || !contact->stars ||
                   p->is_dead || (!pending && peo_law_case_closed(p->ref, p->incident_id));
        WantedBlipState *b = NULL, *free_slot = NULL;
        for (int j = 0; j < CRIME_BLIPS; ++j) {
            WantedBlipState *x = &g_blips[j];
            if (x->slot == p->slot) {
                if (hide || !continues_case(x, p, contact))
                    drop_blip(x, 1, hide ? "closed" : "changed");
                else b = x;
            }
            if (!x->slot && !free_slot) free_slot = x;
        }
        if (hide) continue;
        /* An external case has no report location here. Until the first
         * witness, even its initial scan would reveal the fleeing actor. */
        if (!b && contact->state == CRIME_CONTACT_EXTERNAL && !contact->seen) continue;
        PeoVec3 center = contact->pos;
        int valid = valid_center(center);
        if (!valid && !b) continue;
        if (!b && free_slot) {
            b = free_slot;
            *b = (WantedBlipState){.ref=p->ref, .slot=p->slot, .last_pos=center};
        }
        if (!b) continue;
        b->pending = (uint8_t)pending;
        b->reported_ms = contact->reported_ms;
        b->incident = pending ? PEO_INCIDENT_NONE : p->incident_id;
        b->present = 1;
        b->lost = 0;
        b->stars = contact->stars > 5 ? 5 : contact->stars;
        b->seen = valid && contact->seen;
        if (b->seen) {
            if (!b->spotted)
                peo_logf("[Search] spotted slot=0x%X id=0x%X", b->slot, b->incident);
            b->spotted = 1;
            b->last_seen_ms = now;
        }
        /* The report seeds the ring. Only another real observation can
         * move it. Blip recreation, receipt and config changes cannot. */
        if (b->seen) b->last_pos = center;
    }
    for (int i = 0; i < CRIME_BLIPS; ++i) {
        WantedBlipState *b = &g_blips[i];
        if (!b->slot) continue;
        if (!b->present) {
            /* 原生回执有进展时 LAW 可延长受理期。只给没有快照的旧圈设兜底。 */
            if (b->pending && now - b->reported_ms >= LAW_REPORT_WAIT_MS) {
                drop_blip(b, 1, "unbound");
                continue;
            }
            if (!b->lost) { b->lost = 1; b->lost_ms = now; }
            if (now - b->lost_ms >= cfg->crime_blip_lost_grace_ms || peo_law_case_closed(b->ref, b->incident)) {
                drop_blip(b, 1, "missing");
                continue;
            }
        }
        draw_search(b, now, cfg);
    }
}

void crime_search_update(const PeoFrameCtx *ctx, const PeoConfig *cfg,
                         const CrimeContact *contacts) {
    if (!cfg->crime_wanted_blip_enabled) { crime_search_reset(1); return; }
    update_contacts(ctx, cfg, contacts);
}
