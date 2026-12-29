/* The same snapshot can feed the fixed screen card and a checked-records list. */
#pragma once
#include "mod_duty.h"
#include "peo_evidence.h"

static void dp_document_view(DutyDocumentView *out, const PeoFrameCtx *ctx, const int32_t *v, int en) {
    (void)en;
    *out = (DutyDocumentView){0};
    if (!ctx || !ctx->player_valid || !ctx->player_on_duty || ctx->mission_suspended ||
        !v || !v[PH_DUTY_ACTIVE] || v[PH_DUTY_VERDICT] ||
        (unsigned)v[PH_DUTY_COUNT]>PEO_DUTY_MAX) return;
    int token = v[PH_DUTY_SELECTED];
    if (token <= 0) return;
    for (int i=0; i<v[PH_DUTY_COUNT]; ++i) {
        if (v[PH_DUTY_AT(i,DUTY_TOKEN)] != token) continue;
        DutyDocumentView live = {0};
        if (mod_duty_document(ctx,token,&live) && live.active && live.token==token) *out=live;
        return;
    }
}
