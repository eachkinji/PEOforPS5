#pragma once
#include "game_api.h"
#include "peo_radio.h"

/* Game context candidates, never equivalent to an audible dispatch. Keys
 * cross-checked against Veyra police fixtures and the Dec 11 radio supplement.
 * A single context may have many different recordings. */
static uint32_t radio_speech_key(uint32_t id) {
    switch (id) {
        case 0x00C5D6DAU: return 0x166B0784U; /* dispatch_cancel_wanted_suspect */
        case 0x01925E5EU: return 0x09911885U; /* crime_scene_on_route_robbery_bar */
        case 0x07A28C84U: return 0x0D215973U; /* crime_scene_on_route_robbery_garage */
        case 0x0FD4C574U: return 0x00F37025U; /* dispatch_unable_to_pursue_wanted_suspect_high */
        case 0x1276D2AAU: return 0x1AEE692BU; /* dispatch_confirm_wanted_vehicle */
        case 0x12B062F8U: return 0x098B9756U; /* air_do_you_have_visual */
        case 0x134A9FF2U: return 0x112212E2U; /* crime_scene_on_route_high_active_robbery */
        case 0x167C8737U: return 0x0CED02ACU; /* air_we_lost_visual */
        case 0x1CE54FE6U: return 0x14D0044BU; /* crime_scene_on_route_from_north */
        case 0x2A357EBDU: return 0x1934A7F1U; /* grand_theft_auto_wrap_up_vehicle */
        case 0x2D903E4AU: return 0x00F37025U; /* dispatch_unable_to_pursue_wanted_suspect_high */
        case 0x2E6F863DU: return 0x1BA23515U; /* crime_scene_on_route_from_west */
        case 0x303D09FFU: return 0x0588397FU; /* grand_theft_auto_on_route_looking_for_vehicle */
        case 0x356F0ED9U: return 0x19E5D15DU; /* air_comment_lost_suspect */
        case 0x3C989994U: return 0x1566CC1EU; /* crime_scene_on_route_from_south */
        case 0x474D0F92U: return 0x0DFF4FE7U; /* crime_scene_on_route_robbery_deli */
        case 0x497A0E2DU: return 0x166B0784U; /* dispatch_cancel_wanted_suspect */
        case 0x5C9552D0U: return 0x080B8947U; /* crime_scene_on_route_high_active_shooter */
        case 0x60EFAB49U: return 0x123F3214U; /* dispatch_confirm_wanted_suspect_high */
        case 0x61E78687U: return 0x0A776291U; /* grand_theft_auto_on_route_request_description */
        case 0x6C788831U: return 0x123F3214U; /* dispatch_confirm_wanted_suspect_high */
        case 0x72B28BDBU: return 0x0A0555C3U; /* crime_scene_on_route_robbery_weapon_store */
        case 0x7764A256U: return 0x1AEE692BU; /* dispatch_confirm_wanted_vehicle */
        case 0x7A0C902FU: return 0x1E10893FU; /* grand_theft_auto_nothing_yet_car */
        case 0x7D585D48U: return 0x0AF78CD1U; /* air_we_cant_keep_up */
        case 0x8CCCBEA4U: return 0x19B67BBCU; /* crime_scene_on_route_high_male */
        case 0x95D15BF0U: return 0x10DD929DU; /* crime_scene_on_route_robbery_taco_bomb */
        case 0x96AE3AEFU: return 0x041A2F08U; /* air_copy_suspect_location */
        case 0x96BC329EU: return 0x0C966899U; /* air_comment_lost_suspect_male */
        case 0x9E3C49CEU: return 0x01081322U; /* grand_theft_auto_nothing_yet_truck */
        case 0x9F0524BFU: return 0x06D3742DU; /* crime_scene_on_route_robbery_peewees */
        case 0xA0839EADU: return 0x0278A938U; /* grand_theft_auto_nothing_yet_bike */
        case 0xB283BFC7U: return 0x0D3D0A3DU; /* crime_scene_on_route_robbery_chaceys */
        case 0xC3227348U: return 0x083EFD8CU; /* dispatch_unable_to_id_wanted_suspect_high */
        case 0xC897DCB2U: return 0x04AEB1A5U; /* air_comment_lost_suspect_female */
        case 0xC92E5380U: return 0x1D1E8101U; /* crime_scene_on_route_robbery_pollo_diablo */
        case 0xC9CE20F0U: return 0x13F86BBDU; /* air_keep_spotlight_on_suspect */
        case 0xDC9D1CFFU: return 0x0BD38FE8U; /* dispatch_player_fleeing */
        case 0xE1BB0205U: return 0x09436817U; /* crime_scene_on_route_robbery_electronics_store */
        case 0xE51F98D4U: return 0x0BD38FE8U; /* dispatch_player_fleeing */
        case 0xE5C779CFU: return 0x06998CFFU; /* grand_theft_auto_nothing_yet_vehicle */
        case 0xEE9D9733U: return 0x1471BADFU; /* crime_scene_on_route_from_east */
        case 0xEF1ED547U: return 0x01DEE5F2U; /* air_request_update_on_suspect */
        case 0xF2D37C4BU: return 0x083EFD8CU; /* dispatch_unable_to_id_wanted_suspect_high */
        case 0xF9984194U: return 0x0593E398U; /* crime_scene_on_route_robbery_gas_station */
        case 0xFC2F1167U: return 0x1D2E710BU; /* crime_scene_on_route_robbery_warehouse */
        case 0xFCA2A5EBU: return 0x0EA82B4EU; /* air_request_spotlight_on_suspect */
        default: return 0;
    }
}

static void radio_observe_cops(const PeoFrameCtx *ctx, PeoRadioBatch *out, int enabled) {
    static unsigned cursor;
    static uint32_t last;
    if (out->seq && ctx->now_ms - last < 100U) return;
    last = ctx->now_ms;
    PeoRadioBatch batch = { .seq = out->seq + 1, .now_ms = last };
    if (!batch.seq) batch.seq = 1;
    batch.suspended = !ctx->player_valid || ctx->mission_suspended;
    if (enabled && !batch.suspended) {
        const PeoPedSnap *cops[PEO_MAX_SCANNED_PEDS];
        unsigned count = 0;
        const PeoPedSnap *list[] = {ctx->peds, ctx->witness_cops};
        int sizes[] = {ctx->ped_count, ctx->witness_cop_count};
        for (unsigned k = 0; k < 2; ++k) {
            if (!list[k] || sizes[k] < 0 || sizes[k] > PEO_MAX_SCANNED_PEDS) continue;
            for (int i = 0; i < sizes[k] && count < PEO_MAX_SCANNED_PEDS; ++i) {
                const PeoPedSnap *p = &list[k][i];
                if (!p->is_cop || p->is_player || p->is_partner || p->is_dead ||
                    !p->slot || !p->ptr || !peo_ref_valid(p->ref) ||
                    peo_ref_equal(p->ref,ctx->player_ref) || peo_ref_equal(p->ref,ctx->partner_ref)) continue;
                cops[count++] = p;
            }
        }
        if (cursor >= count) cursor = 0;
        for (unsigned i=0; i<count && i<6; ++i) {
            const PeoPedSnap *p = cops[cursor];
            if (++cursor == count) cursor = 0;
            if (!peo_ped_snapshot_current(p)) continue;
            uint32_t key = radio_speech_key(peo_active_speech_context(p->ref));
            if (!key) continue;
            unsigned j = 0;
            while (j < batch.count && batch.events[j].stream_id != key) ++j;
            if (j == batch.count)
                batch.events[batch.count++] = (PeoRadioEvent){3, 1, key, 0, 0, -1};
        }
    }
    *out = batch;
}
