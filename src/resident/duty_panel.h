/* Private to entry.c. Consume pad edges on the script thread only. Use the
 * same validated commands as the phone, without sending a mailbox request. */
#pragma once
#include "duty_panel_input.h"
#include "duty_radio_panel.h"
#include "duty_panel_status.h"
#include "duty_panel_shift.h"
#include "duty_panel_pages.h"
#include "duty_panel_radio.h"
#include "duty_panel_radar.h"
#include "duty_panel_document.h"
#include "duty_panel_mdt.h"

static void dp_close(void) {
    dp.here=(DpLocation){0};
    dp.pending=(DpAction){0};
    dp.selection_lost=0;
    dp.depth=dp.mdt_depth=0;
    dp.terminal_slot=0;
    dp.terminal_car=(PeoEntityRef){0};
    dp.waiting_ms=0;
    mod_phone_ui_set_panel(0);
}

static void dp_reset(void) {
    dp_close();
    peo_memset(&dp,0,sizeof(dp));
    dp_radar_reset();
    duty_radio_sync(NULL,NULL);
    mod_hud_gfx_panel(NULL);
}

static void dp_go(int page) {
    if (page<=DP_CLOSED || page>=DP_PAGE_COUNT || page==dp.here.page) return;
    /* A shortcut can return to an earlier page from inside a sub-menu.
     * Reuse that page instead of growing a circular navigation stack. */
    for (int i=dp.depth-1;i>=0;--i) {
        if (dp.trail[i].page!=page) continue;
        dp.depth=i;
        dp.here=dp.trail[i];
        dp.selection_lost=0;
        return;
    }
    if (dp.here.page) dp.trail[dp.depth++]=dp.here;
    dp.here=(DpLocation){page,0};
    if (page==DP_MDT) {
        dp.tab=MDT_CASES;
        dp.mdt_depth=dp.depth;
    }
    mod_phone_ui_set_panel(dp.mdt_depth ? 2 : 1);
}

static void dp_back(void) {
    dp.selection_lost=0;
    if (dp.here.page==DP_CONFIRM) dp.pending=(DpAction){0};
    if (dp.here.page==DP_MDT) {
        dp.mdt_depth=0;
        dp.terminal_slot=0;
        dp.terminal_car=(PeoEntityRef){0};
        mod_phone_ui_set_panel(1);
    }
    if (dp.depth) dp.here=dp.trail[--dp.depth];
    else dp_close();
}

static void dp_flash(const PeoFrameCtx *ctx, const char *text, int error) {
    DP_COPY(dp.feedback,text);
    dp.feedback_ms=ctx->now_ms;
    dp.error=error;
}

static void dp_build(const PeoFrameCtx *ctx, const int32_t *v, int en) {
    DutyDisplay *d=&dp.display;
    dp.group[0]=0;
    d->mdt=(DutyMdtView){0};
    d->total=d->count=0;
    d->index=dp.here.index;
    d->start=d->index>=DUTY_WINDOW ? d->index-DUTY_WINDOW+1 : 0;
    DP_COPY(d->subtitle,d->identity);
    dp_help(DP("方向键选择    左右翻页","D-pad to move / Left and right to page"));
    switch (dp.here.page) {
        case DP_MDT: dp_mdt(ctx,v,en); break;
        case DP_INSTRUMENT: dp_instruments(ctx,en); break;
        case DP_HOME: dp_home(v,en); break;
        case DP_CASES: dp_cases(v,en); break;
        case DP_FIELD: case DP_CHECKS: case DP_EVIDENCE: dp_field(v,en); break;
        case DP_UNIT: dp_unit(v,en); break;
        case DP_RADIO: case DP_MESSAGES: case DP_GUIDE: dp_radio_page(v,en); break;
        case DP_BACKUP: dp_backup_page(ctx,v,en); break;
        case DP_SETTINGS: case DP_TYPES: case DP_REPORT: case DP_HELP: dp_settings(v,en); break;
        case DP_CONFIRM:
            DP_COPY(d->title,DP("确认操作","Confirm"));
            DP_COPY(d->subtitle,dp.confirm);
            dp_line(DP("取消","Cancel"),"",DP_CANCEL,0,0,0);
            dp_line(DP("确认执行","Confirm"),"",dp.pending.op,dp.pending.arg,dp.pending.token,0);
            dp_help(DP("请核对当前案件与操作","Review the case and action"));
            break;
    }
}

/* Rebuild on publication or user input, never in the per-frame renderer. */
static void dp_present(const PeoFrameCtx *ctx, const int32_t *v) {
    int en=!!v[PH_ENGLISH];
    DutyDisplay *d=&dp.display;
    if (dp.here.page && d->active!=v[PH_DUTY_ACTIVE]) {
        dp_close();
    }
    if (dp.here.page && (!ctx->player_valid || ctx->mission_suspended ||
        (ctx->player_wanted_level && !ctx->player_on_duty) || !peo_ref_equal(dp.owner,ctx->player_ref))) dp_close();
    if (!d->open && !d->active && !d->notice[0] && !dp.here.page && !v[PH_DUTY_ACTIVE] && !dp.feedback[0]) return;
    peo_memset(d,0,sizeof(*d));
    d->open=dp.here.page;
    dp_patrol(d,v,en);
    d->cases=v[PH_DUTY_COUNT];
    d->english=en;
    d->hidden=dp.hidden && !d->offer && !v[PH_DUTY_SELECTED] && !v[PH_DUTY_EVENT_ACTIVE] && !v[PH_DUTY_FIELD];
    if (d->active) {
        dp_document_view(&d->document,ctx,v,en);
        dp_save_record(&d->document);
        d->document_open=d->document.active && (d->open==DP_CHECKS || d->open==DP_EVIDENCE || d->open==DP_FIELD);
        dp_radar_view(&d->radar,ctx,v,dp.radar_on || d->open==DP_MDT,dp.radar_lock);
        uint32_t age=ctx->now_ms-dp.radio_ms;
        if (dp.radio_new && age<6000U) {
            d->radio_life=(6000U-age)/60U;
            d->radio_count=dp.radio_new<duty_radio_count() ? dp.radio_new : duty_radio_count();
            for (int i=0;i<d->radio_count;++i) DP_COPY(d->radio[i],duty_radio_line(i,en));
        } else dp.radio_new=0;
    } else if (d->open==DP_HOME) dp_shift_view(&d->shift,v,dp.role,dp.car,en);
    if (d->open) {
        dp_build(ctx,v,en);
        if (dp.here.index>=d->total && dp.here.index) {
            dp.here.index=d->total>0 ? d->total-1 : 0;
            dp_build(ctx,v,en);
        }
        if (dp.selection_lost) dp_help(DP("警情已更新，请移动光标重新选择","Job changed / Move to reselect"));
    }
    if (dp.feedback[0] && ctx->now_ms-dp.feedback_ms<2400U) {
        DP_COPY(d->notice,dp.feedback);
        d->error=dp.error;
    } else dp.feedback[0]=0;
    mod_hud_gfx_panel(d);
}

/* Offers occupy two temporary rows. Keep the cursor on the same command or
 * case token across insertions, reordering and withdrawal. A disappeared
 * subject can never silently redirect the next Cross to their neighbour. */
static void dp_reconcile(const int32_t *v) {
    const DutyDisplay *d=&dp.display;
    if (!d->open || d->open!=dp.here.page || dp.here.index!=d->index ||
        (d->open!=DP_CASES && d->open!=DP_RADIO && !(d->open==DP_MDT && dp.tab==MDT_CASES))) return;
    int i=d->index-d->start;
    if ((unsigned)i>=(unsigned)d->count) return;
    DpAction a=dp.action[i];
    if (a.op==DP_COMMAND && (a.arg==PH_DUTY_ACCEPT || a.arg==PH_DUTY_DECLINE)) {
        if (a.token!=v[PH_DUTY_OFFER]) dp.selection_lost=1;
        return;
    }
    if (d->open==DP_MDT && a.op==DP_INFO && !d->cases && !d->offer) {
        if (v[PH_DUTY_OFFER] || v[PH_DUTY_COUNT]) dp.selection_lost=1;
        return;
    }
    int offset=v[PH_DUTY_OFFER] ? 2 : 0;
    int delta=offset-(d->offer ? 2 : 0);
    if (d->open==DP_CASES || d->open==DP_MDT) {
        if ((a.op==DP_COMMAND && a.arg==PH_DUTY_FOCUS) || (a.op==DP_PAGE && a.token)) {
            for (int j=0;j<v[PH_DUTY_COUNT] && j<PEO_DUTY_MAX;++j) {
                if (v[PH_DUTY_AT(j,DUTY_TOKEN)]!=a.token) continue;
                dp.here.index=offset+j;
                return;
            }
            dp.selection_lost=1;
            return;
        }
        delta+=v[PH_DUTY_COUNT]-d->cases;
    }
    if (dp.here.index+delta>=0) dp.here.index+=delta;
}

static void dp_messages(const PeoFrameCtx *ctx,int added) {
    if (!added) return;
    int n=added+(ctx->now_ms-dp.radio_ms<6000U ? dp.radio_new : 0);
    dp.radio_new=n>2 ? 2 : n;
    dp.radio_ms=ctx->now_ms;
}

static void dp_publish(const PeoFrameCtx *ctx, const int32_t *v) {
    dp_reconcile(v);
    int recent=duty_air.head;
    duty_radio_sync(ctx,v);
    if (peo_ref_valid(dp.shift_owner) && (!duty_air.active || !peo_ref_equal(dp.shift_owner,ctx->player_ref))) {
        dp.shift_owner=(PeoEntityRef){0};
        dp.radar_on=dp.radar_lock=dp.radio_new=dp.file_count=0;
        peo_memset(dp.files,0,sizeof(dp.files));
        dp_radar_reset();
    }
    if (duty_air.active) {
        dp.shift_owner=ctx->player_ref;
        dp_messages(ctx,(RADIO_LOG_SIZE+duty_air.head-recent)%RADIO_LOG_SIZE);
    }
    if (dp.mdt_depth && !dp_mdt_safe(ctx,0)) dp_close();
    dp_radar_tick(ctx,v,dp.radar_on || dp.here.page==DP_MDT,dp.radar_lock);
    dp_present(ctx,v);
}

static int dp_confirm(int field, const int32_t *v) {
    return (field==PH_DUTY_SET && v[PH_DUTY_ACTIVE]) || field==PH_DUTY_LEAVE ||
           field==PH_DUTY_RELIEVE || field==PH_DUTY_BUY || field==PH_DUTY_RELEASE ||
           field==PH_DUTY_TICKET || field==PH_DUTY_WARN || (field==PH_DUTY_FOCUS && v[PH_DUTY_SELECTED]);
}

static void dp_execute(PeoControlPage *ctrl, PeoFrameCtx *ctx, DpAction a, const char *label, int direction) {
    const int32_t *v=ctrl->tel.phone.value;
    int en=!!v[PH_ENGLISH], ok=0, feedback=0, confirming=dp.here.page==DP_CONFIRM;
    if (a.op==DP_PAGE) {
        if (a.arg==DP_MDT) {
            if (dp.mdt_depth || !dp_mdt_safe(ctx,1)) {
                dp_flash(ctx,DP("请在警车驾驶位停稳","Park in the driver seat of a police vehicle"),1);
                return;
            }
            dp_radar_tick(ctx,v,1,dp.radar_lock);
        }
        dp_go(a.arg);
        return;
    }
    if (a.op==DP_PLAN) { dp.car=(dp.car+DUTY_CAR_PLANS+direction)%DUTY_CAR_PLANS; return; }
    if (a.op==DP_RADAR || a.op==DP_LOCK) {
        if (a.op==DP_RADAR) { dp.radar_on=!dp.radar_on; dp.radar_lock=0; }
        else dp.radar_lock=!dp.radar_lock;
        dp_radar_tick(ctx,v,dp.radar_on,dp.radar_lock);
        return;
    }
    if (a.op==DP_CANCEL) { dp_back(); return; }
    if (a.op==DP_INFO) return;
    if (a.op==DP_ROLE) { dp.role=dp.role==DUTY_ROLE_SWAT ? DUTY_ROLE_PATROL : DUTY_ROLE_SWAT; return; }
    if (a.op==DP_HUD) { dp.hidden=!dp.hidden; return; }
    if (a.op==DP_CHOOSE) {
        a.op=DP_COMMAND;
        a.token=(a.token+3+direction)%3;
    }
    if (confirming) {
        if (a.op!=dp.pending.op || a.arg!=dp.pending.arg || a.token!=dp.pending.token ||
            dp.confirm_key!=v[PH_DUTY_KEY] || dp.confirm_phase!=v[PH_DUTY_FIELD] ||
            dp.confirm_tests!=v[PH_DUTY_TESTS] || dp.confirm_evidence!=v[PH_DUTY_EVIDENCE] ||
            dp.confirm_main!=v[PH_DUTY_SELECTED] || dp.confirm_event!=v[PH_DUTY_EVENT_ACTIVE]) {
            dp_back();
            dp_flash(ctx,DP("案件已变化，请重新选择","Case changed / Select again"),1);
            return;
        }
        dp_back();
    } else if (a.op==DP_COMMAND && dp_confirm(a.arg,v)) {
        dp.pending=a;
        dp.confirm_key=v[PH_DUTY_KEY];
        dp.confirm_phase=v[PH_DUTY_FIELD];
        dp.confirm_tests=v[PH_DUTY_TESTS];
        dp.confirm_evidence=v[PH_DUTY_EVIDENCE];
        dp.confirm_main=v[PH_DUTY_SELECTED];
        dp.confirm_event=v[PH_DUTY_EVENT_ACTIVE];
        DP_FMT(dp.confirm,"%s   /   %s",label,dp.display.title_hud);
        dp_go(DP_CONFIRM);
        return;
    }
    if (a.op==DP_COMMAND) {
        /* Remote commands still require an enabled phone. A local wardrobe
         * change is validated by the resident even when that app is off. */
        if (peo_phone_valid(a.arg,a.token) &&
            (peo_duty_preference(a.arg) || peo_duty_action_current(&ctrl->tel.phone,a.arg,a.token)))
            ok=phone_action(ctrl,ctx,a.arg,a.token);
        if (ok && !dp.display.active && ctx->player_on_duty &&
            (a.arg==PH_DUTY_SET || a.arg==PH_DUTY_SWAT)) duty_fleet_plan(ctx,dp.car);
        if (ok && (a.arg==PH_DUTY_ACCEPT || a.arg==PH_DUTY_FOCUS || a.arg==PH_DUTY_DECLINE ||
                   a.arg==PH_DUTY_SET || a.arg==PH_DUTY_SWAT)) dp_close();
        if (ok && a.arg==PH_DUTY_INSPECT && dp.here.page==DP_FIELD) dp.here.index=1;
        if (ok && (a.arg==PH_DUTY_WARN || a.arg==PH_DUTY_RELEASE || a.arg==PH_DUTY_LEAVE)) dp_back();
    } else if (a.op==DP_AIR) {
        int previous=duty_air.head;
        ok=duty_radio_command(ctx,v,a.arg);
        feedback=previous!=duty_air.head;
        if (ok && a.arg==DUTY_RADIO_REQUEST) dp_close();
    } else if (a.op==DP_AID) {
        ok=mod_duty_backup(ctx,a.arg,a.token);
        duty_radio_support(a.arg,ok);
        feedback=1;
        if (ok) dp_close();
    }
    if (feedback) {
        dp_messages(ctx,1);
        if (!ok) dp_flash(ctx,duty_radio_line(0,en),1);
        else if (dp.here.page) dp_flash(ctx,duty_radio_line(0,en),0);
        else dp.feedback[0]=0;
    }
    else if (ok) {
        char text[DUTY_LINE];
        DP_FMT(text,DP("已执行  /  %s","Done  /  %s"),confirming ? dp.confirm : label);
        dp_flash(ctx,text,0);
    } else if (a.op==DP_COMMAND && a.arg==PH_DUTY_GARAGE)
        dp_flash(ctx,DP("请在警局或室外停稳后重试","Stop near a station or outdoors"),1);
    else dp_flash(ctx,DP("当前条件不满足，请核对位置和状态","Check position and current status"),1);
    dp.pending=(DpAction){0};
    refresh_phone_state(ctrl,ctx);
}

static void dp_input(PeoControlPage *ctrl, PeoFrameCtx *ctx, int event) {
    DutyDisplay *d=&dp.display;
    const int32_t *v=ctrl->tel.phone.value;
    int en=!!v[PH_ENGLISH];
    /* Idle safety is checked at telemetry cadence. Validate the seat again
     * before any terminal action, including nested pages. */
    if (event==DUTY_PANEL_CLOSE || (event!=DUTY_PANEL_NONE && dp.mdt_depth && !dp_mdt_safe(ctx,0)) || ctx->mission_suspended || !ctrl->cfg.vcpd_enabled ||
        (dp.here.page && d->active!=ctx->player_on_duty) ||
        !ctx->player_valid || (dp.here.page && !peo_ref_equal(ctx->player_ref,dp.owner))) {
        if (dp.here.page) { dp_close(); dp_present(ctx,v); }
        return;
    }
    if (event==DUTY_PANEL_NONE) {
        if (dp.here.page && !mod_hud_gfx_panel_visible()) {
            if (!dp.waiting_ms) dp.waiting_ms=ctx->now_ms;
            if (ctx->now_ms-dp.waiting_ms>3000U) { dp_close(); dp_present(ctx,v); }
        } else dp.waiting_ms=0;
        return;
    }
    if (event==DUTY_PANEL_MENU) {
        if (dp.here.page) return;
        refresh_phone_state(ctrl,ctx);
        dp.owner=ctx->player_ref;
        dp.feedback[0]=0;
        dp_go(DP_HOME);
        /* The first row is the exact displayed offer. Back still reaches Home. */
        if (ctx->player_on_duty && v[PH_DUTY_OFFER]) dp_go(DP_CASES);
    } else if (event==DUTY_PANEL_RADIO || event==DUTY_PANEL_BACKUP) {
        if (!dp.here.page || !ctx->player_on_duty || !v[PH_DUTY_ACTIVE] ||
            !mod_hud_gfx_panel_visible() || dp.here.page==DP_CONFIRM) return;
        int page=event==DUTY_PANEL_RADIO ? DP_RADIO : DP_BACKUP;
        dp.selection_lost=0;
        if (dp.here.page==page) dp_back();
        else {
            if (dp.here.page==DP_RADIO || dp.here.page==DP_BACKUP) dp_back();
            if (dp.here.page!=page) dp_go(page);
        }
    } else if (!dp.here.page) return;
    else if (event==DUTY_PANEL_BACK) dp_back();
    else if (!mod_hud_gfx_panel_visible() || !d->count) return;
    else {
        int at=dp.here.index-d->start;
        if ((unsigned)at>=(unsigned)d->count) return;
        int dir=(event==DUTY_PANEL_LEFT || event==DUTY_PANEL_UP) ? -1 : 1;
        DpAction a=dp.action[at];
        int horizontal=event==DUTY_PANEL_LEFT || event==DUTY_PANEL_RIGHT;
        if (dp.selection_lost && event==DUTY_PANEL_OK) return;
        if (event!=DUTY_PANEL_OK) dp.selection_lost=0;
        if (horizontal && dp.here.page==DP_MDT) {
            dp.tab=(dp.tab+MDT_TABS+dir)%MDT_TABS;
            dp.here.index=0;
        } else if (event==DUTY_PANEL_OK || (horizontal && (a.op==DP_PLAN || a.op==DP_RADAR || a.op==DP_LOCK || a.op==DP_CHOOSE || a.op==DP_ROLE || a.op==DP_HUD ||
            (a.op==DP_COMMAND && a.arg==PH_CALLOUT_MASK)))) {
            if (!d->row[at].disabled) dp_execute(ctrl,ctx,a,d->row[at].name,dir);
            else dp_flash(ctx,dp.here.page==DP_HOME && !d->active ? dp_reason(v,en) :
                          DP("当前不可用","Currently unavailable"),1);
        } else if (horizontal) {
            int i=dp.here.index+dir*DUTY_WINDOW;
            dp.here.index=i<0 ? 0 : i>=d->total ? d->total-1 : i;
        } else dp.here.index=(dp.here.index+dir+d->total)%d->total;
    }
    dp_present(ctx,v);
}

#undef DP
#undef DP_N
#undef DP_FMT
#undef DP_COPY
