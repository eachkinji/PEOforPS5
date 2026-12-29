/* Script-side patrol radar. No entity pool traversal, commands or record
 * creation. Only the two selected readings cross the display boundary. */
#pragma once
#include "duty_radar_types.h"
#include "duty_evidence.h"

enum { DP_RADAR_INTERVAL = 225, DP_RADAR_PROBES = 3 };

typedef struct {
    PeoEntityRef driver, car;
    uint32_t driver_slot, car_slot;
} DpRadarPair;

typedef struct {
    const PeoPedSnap *ped;
    float score;
} DpRadarCandidate;

static struct {
    DpRadarPair own, tracks[2], hold;
    DutyRadarView view;
    uint32_t sampled;
    int timed, requested;
} dp_radar;

static void dp_radar_reset(void) {
    peo_memset(&dp_radar,0,sizeof(dp_radar));
}

static int radar_permitted(const PeoFrameCtx *ctx,const int32_t *v,int on) {
    return on && ctx && v && ctx->player_valid && ctx->player_ptr && ctx->player_on_duty &&
           v[PH_DUTY_ACTIVE] && !ctx->mission_suspended && peo_ref_valid(ctx->player_ref);
}

static int radar_same(const DpRadarPair *a,const DpRadarPair *b) {
    return a->driver_slot && a->car_slot && a->driver_slot==b->driver_slot &&
           a->car_slot==b->car_slot && peo_ref_equal(a->driver,b->driver) &&
           peo_ref_equal(a->car,b->car);
}

static int radar_driver(PeoEntityRef ref,uint32_t slot,DpRadarPair *out) {
    if (!slot || !peo_ped_is_in_any_vehicle(ref)) return 0;
    PeoEntityRef car=peo_ped_get_vehicle(ref);
    if (!peo_ref_valid(car) || !peo_ent_exists(car) || peo_ent_is_dead(car) ||
        !peo_ref_equal(peo_veh_ped_in_seat(car,-1),ref)) return 0;
    void *ptr=peo_resolve_entity_ref(&car);
    uint32_t car_slot=ptr ? peo_entity_slot(ptr) : 0;
    if (!car_slot) return 0;
    *out=(DpRadarPair){ref,car,slot,car_slot};
    return 1;
}

static int radar_player(const PeoFrameCtx *ctx,DpRadarPair *out) {
    PeoEntityRef player=ctx->player_ref;
    if (!peo_ent_exists(player) || peo_ent_is_dead(player) ||
        peo_resolve_entity_ref(&player)!=ctx->player_ptr ||
        !radar_driver(player,peo_entity_slot(ctx->player_ptr),out)) return 0;
    if (peo_ref_equal(out->car,ctx->duty_car)) return 1;
    void *ptr=peo_resolve_entity_ref(&out->car);
    return ptr && peo_entity_slot(ptr)==out->car_slot && peo_veh_is_police_ptr(ptr,out->car);
}

/* Antennas face along the car's axis, independent of the camera. Exclude
 * crossing traffic, opposite decks and impossible samples before any natives. */
static int radar_beam(PeoVec3 pos,PeoVec3 origin,float sn,float cs,float *range2,float *score) {
    float dx=pos.x-origin.x,dy=pos.y-origin.y,dz=pos.z-origin.z;
    float along=dy*cs-dx*sn,side=dx*cs+dy*sn;
    float along2=along*along,side2=side*side,d2=dx*dx+dy*dy+dz*dz;
    if (!(d2<=115.f*115.f && along2>=4.f*4.f && dz*dz<=6.f*6.f &&
          side2<=9.f+along2*.025f && side2<=11.f*11.f)) return -1;
    *range2=d2;
    *score=d2+side2*8.f;
    return along<0.f;
}

static int radar_kmh(PeoEntityRef car) {
    float ms=peo_ent_speed(car);
    return ms>=0.f && ms<=180.f ? (int)(ms*3.6f+.5f) : -1;
}

static void radar_scan(const PeoFrameCtx *ctx,DutyRadarView *view) {
    DpRadarCandidate list[2][DP_RADAR_PROBES]={0};
    PeoEntityRef car=dp_radar.own.car;
    float angle=peo_ent_heading(car),sn,cs;
    if (!(angle>=-6.284f && angle<=6.284f)) return;
    peo_sincosf_rad(angle,&sn,&cs);
    PeoVec3 origin=peo_ent_coords(car);
    for (int i=0;i<ctx->ped_count && i<PEO_MAX_SCANNED_PEDS;++i) {
        const PeoPedSnap *p=&ctx->peds[i];
        if (!p->in_vehicle || !p->ptr || !p->slot || p->is_dead || p->is_player ||
            p->is_cop || p->is_partner || p->is_cuffed || !peo_ref_valid(p->ref) ||
            peo_ref_equal(p->ref,ctx->player_ref) || peo_ref_equal(p->ref,ctx->duty_buddy)) continue;
        float d2,score;
        int beam=radar_beam(p->pos,origin,sn,cs,&d2,&score);
        if (beam<0) continue;
        if (beam+1==view->locked && (!peo_ref_equal(p->ref,dp_radar.hold.driver) ||
            p->slot!=dp_radar.hold.driver_slot)) continue;
        DpRadarCandidate *q=list[beam];
        for (int j=0;j<DP_RADAR_PROBES;++j) {
            if (q[j].ped && q[j].score<=score) continue;
            for (int k=DP_RADAR_PROBES-1;k>j;--k) q[k]=q[k-1];
            q[j]=(DpRadarCandidate){p,score};
            break;
        }
    }
    for (int b=0;b<2;++b) {
        for (int j=0;j<DP_RADAR_PROBES && list[b][j].ped;++j) {
            const PeoPedSnap *p=list[b][j].ped;
            DpRadarPair pair,again;
            if (!peo_ped_snapshot_current(p) || peo_ent_is_dead(p->ref) || !radar_driver(p->ref,p->slot,&pair) ||
                peo_ref_equal(pair.car,car) ||
                (b+1==view->locked && !radar_same(&pair,&dp_radar.hold))) continue;
            float d2,score;
            if (radar_beam(peo_ent_coords(pair.car),origin,sn,cs,&d2,&score)!=b ||
                !peo_ent_has_los(ctx->player_ref,pair.car)) continue;
            int speed=radar_kmh(pair.car);
            if (speed<0 || !peo_ped_snapshot_current(p) ||
                !radar_driver(p->ref,p->slot,&again) || !radar_same(&pair,&again)) continue;
            DutyRadarTarget *t=b ? &view->rear : &view->front;
            *t=(DutyRadarTarget){.present=1,.kmh=speed,.meters=(int)(peo_sqrtf(d2)+.5f)};
            t->plate=duty_evidence_plate_view(pair.car,&t->checked,&t->stolen,&t->expired);
            dp_radar.tracks[b]=pair;
            if (b+1==view->locked) view->lost=0;
            break;
        }
    }
}

static void dp_radar_tick(const PeoFrameCtx *ctx,const int32_t *v,int enabled,int lock) {
    if (!radar_permitted(ctx,v,enabled)) {
        if (dp_radar.timed) dp_radar_reset();
        return;
    }
    uint32_t elapsed=ctx->now_ms-dp_radar.sampled;
    if (dp_radar.timed && elapsed<DP_RADAR_INTERVAL && dp_radar.requested==!!lock &&
        (!dp_radar.view.active || peo_ref_equal(ctx->player_ref,dp_radar.own.driver))) return;
    dp_radar.sampled=ctx->now_ms;
    dp_radar.timed=1;
    DpRadarPair own,after;
    if (!radar_player(ctx,&own)) {
        dp_radar.view=(DutyRadarView){0};
        dp_radar.own=(DpRadarPair){0};
        dp_radar.requested=0;
        return;
    }
    DutyRadarView old=dp_radar.view;
    int same=old.active && radar_same(&own,&dp_radar.own);
    DutyRadarView next={.active=1,.own_kmh=radar_kmh(own.car),.lost=!!lock};
    /* Bind exactly the last displayed pair. A vanished, switched or never
     * captured target must not make the next passing vehicle the lock. */
    if (lock && same) {
        if (dp_radar.requested) next.locked=old.locked;
        else if (elapsed<=1000U) {
            next.locked=old.front.present ? 1 : old.rear.present ? 2 : 0;
            if (next.locked) dp_radar.hold=dp_radar.tracks[next.locked-1];
        }
    }
    if (!next.locked) dp_radar.hold=(DpRadarPair){0};
    dp_radar.requested=!!lock;
    dp_radar.own=own;
    radar_scan(ctx,&next);
    dp_radar.view=radar_player(ctx,&after) && radar_same(&own,&after) ? next : (DutyRadarView){0};
}

static void dp_radar_view(DutyRadarView *out,const PeoFrameCtx *ctx,const int32_t *v,int enabled,int lock) {
    *out=(DutyRadarView){0};
    if (!radar_permitted(ctx,v,enabled) || !dp_radar.view.active ||
        ctx->now_ms-dp_radar.sampled>1000U ||
        !peo_ref_equal(ctx->player_ref,dp_radar.own.driver)) return;
    *out=dp_radar.view;
    if (!lock) out->locked=out->lost=0;
}
