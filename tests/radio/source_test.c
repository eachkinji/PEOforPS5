/* Local snapshots and a mock HUD. No game or subtitle assets required. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "radio_speech.h"
#include "radio_display.h"

static uint32_t contexts[24], probes[24];
static unsigned updates, clears;
static PeoRadioFrame shown;
static unsigned pauses,hard_clears;
void mod_hud_radio_intel(const PeoRadioFrame *frame, uint32_t now) { if (!frame) ++hard_clears; (void)now; }
void mod_hud_radio_pause(void) { ++pauses; }

int peo_ped_snapshot_current(const PeoPedSnap *p) {
    return p->ref.lo != 11; /* stale witness */
}

uint32_t peo_active_speech_context(PeoEntityRef ref) {
    assert(ref.lo < 24);
    ++probes[ref.lo];
    return contexts[ref.lo];
}

void mod_hud_radio_update(const PeoRadioFrame *frame) {
    if (frame) {
        ++updates;
        shown = *frame;
    } else {
        ++clears;
        shown = (PeoRadioFrame){0};
    }
}

static PeoPedSnap cop(unsigned id) {
    return (PeoPedSnap){.ptr = &contexts[id], .slot = id, .ref = {id, 0}, .is_cop = 1};
}

static void observe(void) {
    static PeoFrameCtx ctx;
    PeoRadioBatch batch = {0};
    ctx.player_valid = 1;
    ctx.player_ref.lo = 8;
    ctx.partner_ref.lo = 9;
    ctx.ped_count = 10;
    for (int i = 0; i < ctx.ped_count; ++i) ctx.peds[i] = cop(i + 1);
    ctx.peds[0].is_cop = 0;
    ctx.peds[1].is_player = 1;
    ctx.peds[2].is_partner = 1;
    ctx.peds[3].is_dead = 1;
    ctx.peds[4].ptr = NULL;
    ctx.peds[5].slot = 0;
    ctx.peds[6].ref.lo = 0;
    PeoPedSnap witnesses[] = {cop(11), cop(12), cop(13), cop(14)};
    ctx.witness_cops = witnesses;
    ctx.witness_cop_count = 4;
    contexts[10] = 0x00C5D6DAU;
    contexts[12] = 0x497A0E2DU; /* same candidate as 10 */
    contexts[13] = 0x8CCCBEA4U;
    contexts[14] = 0xFFFFFFFFU;
    ctx.now_ms = UINT32_MAX - 49;
    radio_observe_cops(&ctx, &batch, 1);
    for (unsigned i = 0; i < 24; ++i)
        assert(probes[i] == (i == 10 || i == 12 || i == 13 || i == 14));
    assert(batch.seq == 1 && batch.count == 2 && batch.now_ms == ctx.now_ms);
    assert(batch.events[0].stream_id == 0x166B0784U && batch.events[1].stream_id == 0x19B67BBCU);
    for (unsigned i = 0; i < batch.count; ++i) {
        PeoRadioEvent *e = &batch.events[i];
        assert(e->channel == 3 && e->mode == 1 && e->stream_index == -1);
        assert(!e->duration_ms && !e->position_ms); /* never a confirmed playback */
    }
    ctx.now_ms += 99;
    memset(contexts, 0, sizeof(contexts));
    radio_observe_cops(&ctx, &batch, 1);
    assert(batch.seq == 1 && batch.count == 2 && probes[10] == 1);
    ++ctx.now_ms;
    radio_observe_cops(&ctx, &batch, 1);
    assert(batch.seq == 2 && !batch.count && probes[10] == 2);
    ctx.mission_suspended = 1;
    contexts[10] = 0x8CCCBEA4U;
    ctx.now_ms += 100;
    radio_observe_cops(&ctx, &batch, 1);
    assert(batch.seq == 3 && batch.suspended && !batch.count && probes[10] == 2);
    ctx.mission_suspended = ctx.player_valid = 0;
    ctx.now_ms += 100;
    radio_observe_cops(&ctx, &batch, 1);
    assert(batch.seq == 4 && batch.suspended && !batch.count && probes[10] == 2);

    /* Round-robin sampling has a six-officer budget, including on sequence wrap. */
    ctx.player_valid = 1;
    ctx.witness_cop_count = 0;
    ctx.ped_count = 7;
    for (int i = 0; i < ctx.ped_count; ++i) ctx.peds[i] = cop(i + 1);
    batch.seq = UINT32_MAX;
    ctx.now_ms += 100;
    radio_observe_cops(&ctx, &batch, 1);
    assert(batch.seq == 1 && probes[6] == 1 && probes[7] == 0);
    ctx.now_ms += 100;
    radio_observe_cops(&ctx, &batch, 1);
    assert(probes[7] == 1 && probes[6] == 1);
    ctx.now_ms += 100;
    radio_observe_cops(&ctx, &batch, 0);
    assert(!batch.count && !batch.suspended && probes[7] == 1 && probes[6] == 1);
}

static void display(void) {
    static PeoControlPage page;
    PeoRadioFrame *f = &page.hud.captions;
    f->serial = 1;
    f->preview = 1;
    peo_radio_display(&page, 0, 1);
    page.captions_end = 2;
    peo_radio_display(&page, 1, 1);
    f->serial = 2;
    f->size = 3;
    peo_radio_display(&page, 2, 1);
    f->size = 2;
    f->police_count = 5;
    peo_radio_display(&page, 3, 1);
    f->police_count = 4;
    f->media_channel = 3;
    peo_radio_display(&page, 4, 1);
    assert(!updates && !clears);
    f->media_channel = 2;
    f->channels = 8;
    peo_radio_display(&page, 4, 1);
    assert(!updates && !radio_channels);
    f->channels = 7;
    memset(f->title, 't', sizeof(f->title));
    memset(f->media, 'm', sizeof(f->media));
    memset(f->police, 'p', sizeof(f->police));
    peo_radio_display(&page, 5, 1);
    assert(updates == 1 && shown.preview && shown.serial == 2 && !clears && radio_channels == 7);
    assert(!shown.title[sizeof(shown.title)-1] && f->title[sizeof(f->title)-1] == 't');
    for (int i = 0; i < 2; ++i) assert(!shown.media[i][sizeof(shown.media[i])-1]);
    for (int i = 0; i < 4; ++i) assert(!shown.police[i][sizeof(shown.police[i])-1]);
    peo_radio_display(&page, 3005, 1);
    assert(updates == 1 && !clears);
    peo_radio_display(&page, 3006, 1);
    peo_radio_display(&page, 3007, 1);
    assert(updates == 1 && clears == 1 && !shown.serial && pauses==1);
    f->serial = page.captions_end = 3;
    peo_radio_display(&page, 3010, 1);
    f->serial = page.captions_end = 4;
    peo_radio_display(&page, 3011, 0);
    peo_radio_display(&page, 3012, 1);
    assert(updates == 2 && clears == 2 && pauses==2); /* hidden frame cannot be replayed */
    *f = (PeoRadioFrame){.serial = 5, .police_count = 1};
    page.captions_end = 5;
    peo_radio_display(&page, 3013, 1);
    assert(updates == 3 && shown.police_count == 1 && !shown.preview);
    *f = (PeoRadioFrame){.serial = 6};
    page.captions_end = 6;
    peo_radio_display(&page, 3014, 1);
    assert(clears == 3 && !shown.serial);
    *f=(PeoRadioFrame){.serial=7,.channels=4,.police_count=1,.police={"First"}};
    page.captions_end=7;
    peo_radio_display(&page,3015,1);
    f->serial=page.captions_end=8;
    peo_radio_display(&page,6200,1);
    assert(clears==3 && updates==5 && shown.serial==8); /* replacement beats timeout */
    *f=(PeoRadioFrame){.serial=9,.channels=4};
    page.captions_end=9;
    peo_radio_display(&page,6216,1);
    assert(clears==3 && updates==6 && shown.serial==9 && !shown.police_count); /* fade */
    unsigned before=hard_clears;
    *f=(PeoRadioFrame){.serial=10,.channels=4,.card_mode=PEO_CARD_OFF};
    page.captions_end=10;
    peo_radio_display(&page,6228,0);
    assert(pauses==3 && hard_clears==before+1);
    peo_radio_display(&page,6232,0);
    assert(clears==4 && !shown.serial);
    *f=(PeoRadioFrame){.serial=11,.channels=4,.police_count=1,.police={"Still active"}};
    page.captions_end=11;
    peo_radio_display(&page,6500,1);
    f->serial=12;
    peo_radio_display(&page,9501,1);
    assert(clears==5 && !shown.serial); /* interrupted publish cannot refresh expiry */
}

int main(void) {
    observe();
    display();
    puts("PASS officer candidate filters, sampling, HUD commit, expiry and clear");
    return 0;
}
