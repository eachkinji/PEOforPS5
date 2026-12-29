/* Private to the HUD. All file I/O and pack verification run on the host.
 * Keep the two upload addresses stable for the lifetime of the gallery. */
#pragma once
#include "peo_hud_assets.h"
#include "hud_radio_pages.h"

typedef struct HudBank {
    HudAtlasSlot *pending;
    const char *name;
    unsigned cached; /* page + 1, zero while incomplete */
} HudBank;

static HudBank hud_banks[2];
static _Alignas(16) uint8_t hud_image[PEO_ASSET_DDS_BYTES];
static _Alignas(16) HudTexture hud_font;
static struct {
    HudAtlasSlot *target;
    const char *name;
    uint32_t ticket, since, generation;
} hud_fetch;

/* Never overwrite a page while its texture upload is in flight.
 * Ordinary images and the two font packs use separate, fixed addresses. */
static HudBank *hud_bank(unsigned page) {
    return &hud_banks[page>=PEO_ASSET_DUTY];
}

static const uint8_t *hud_bank_bytes(const HudBank *bank) {
    return bank==&hud_banks[0] ? hud_image : (const uint8_t *)&hud_font;
}

static const uint8_t *hud_bytes(unsigned page) {
    return hud_bank_bytes(hud_bank(page));
}

static void hud_cache_reset(void) {
    for (unsigned i=0; i<2; ++i) {
        hud_banks[i].pending=NULL;
        hud_banks[i].cached=0;
    }
    hud_fetch.ticket=0;
    PeoControlPage *ctrl=peo_ctrl();
    if (ctrl) ctrl->tel.hud_ticket=0;
}

static int hud_submit(HudBank *bank, HudAtlasSlot *sheet, const char *name, uint32_t now) {
    int ok=sheet_ready(sheet,name,hud_bank_bytes(bank),now);
    if (sheet->submitted && !sheet->ready) {
        bank->pending=sheet;
        bank->name=name;
    }
    return ok;
}

static void hud_request_part(PeoControlPage *ctrl, uint32_t ticket, uint32_t now) {
    hud_fetch.ticket=ticket;
    hud_fetch.since=now;
    __atomic_store_n(&ctrl->tel.hud_ticket,ticket,__ATOMIC_RELEASE);
}

/* Consume only a complete response for this precise generation and part.
 * Sampling continues if the original caption, badge or menu disappears. */
static void hud_cache_poll(uint32_t now) {
    for (unsigned i=0; i<2; ++i) {
        HudBank *bank=&hud_banks[i];
        HudAtlasSlot *s=bank->pending;
        if (!s) continue;
        if (s->submitted && !s->ready)
            sheet_ready(s,bank->name,hud_bank_bytes(bank),now);
        if (!s->submitted || s->ready) bank->pending=NULL;
    }
    uint32_t ticket=hud_fetch.ticket;
    if (!ticket) return;
    PeoControlPage *ctrl=peo_ctrl();
    if (!ctrl) return;
    unsigned page=peo_asset_page(ticket);
    HudBank *bank=hud_bank(page);
    const PeoHudChunk *part=&ctrl->hud.asset;
    if (__atomic_load_n(&part->end,__ATOMIC_ACQUIRE)!=ticket ||
        __atomic_load_n(&part->begin,__ATOMIC_ACQUIRE)!=ticket) {
        if (now-hud_fetch.since>=3000U) {
            hud_fetch.target->last_try_ms=now;
            hud_request_part(ctrl,0,now);
        }
        return;
    }
    unsigned index=ticket&3U;
    int font=page>=PEO_ASSET_DUTY;
    int complete=1;
    if (font) {
        complete=radio_expand_strip(&hud_font,(const uint8_t *)part->words,index);
    } else {
        peo_memcpy(hud_image+index*PEO_ASSET_PART_BYTES,part->words,PEO_ASSET_PART_BYTES);
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if (__atomic_load_n(&part->begin,__ATOMIC_RELAXED)!=ticket ||
        __atomic_load_n(&part->end,__ATOMIC_RELAXED)!=ticket) return;
    if (!complete) {
        hud_fetch.target->last_try_ms=now;
        hud_request_part(ctrl,0,now);
        return;
    }
    if (index<(font ? 2U : 1U)) {
        hud_request_part(ctrl,ticket+1U,now);
        return;
    }
    hud_request_part(ctrl,0,now);
    bank->cached=page+1;
    hud_submit(bank,hud_fetch.target,hud_fetch.name,now);
}

static int hud_sheet_ready(HudAtlasSlot *sheet, const char *name, unsigned page, uint32_t now) {
    if (page>=PEO_ASSET_COUNT) return 0;
    if (sheet->submitted) return sheet_ready(sheet,name,hud_bytes(page),now);
    if (sheet->last_try_ms && now-sheet->last_try_ms<PEO_HUD_RETRY_COOLDOWN_MS) return 0;
    HudBank *bank=hud_bank(page);
    if (bank->pending) return 0;
    if (bank->cached==page+1) return hud_submit(bank,sheet,name,now);
    if (hud_fetch.ticket) return 0;
    PeoControlPage *ctrl=peo_ctrl();
    if (!ctrl) return 0;
    bank->cached=0;
    hud_fetch.target=sheet;
    hud_fetch.name=name;
    hud_fetch.generation=(hud_fetch.generation+256U) & ~255U;
    if (!hud_fetch.generation) hud_fetch.generation=256U;
    hud_request_part(ctrl,hud_fetch.generation | (page<<2),now);
    return 0;
}
