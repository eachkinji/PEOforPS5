/* Exercise the script sampler and read-only evidence projection together,
 * with a moving game world and a counting sprite sink. */
#include <assert.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "duty_evidence.c"
#include "duty_panel_radar.h"
#include "duty_display.h"

enum { PLAYER=1, PATROL=20, FRONT=21, REAR=22, OTHER=23 };
#define R(i) ((PeoEntityRef){(i),42})
static PeoFrameCtx frame;
static int32_t v[PH_COUNT];
static int car[64],driver[64],blocked[64],dead[64],los_queries,speed_queries,mutate;
static int police;
static float yaw,speed[64];
static unsigned slot[64];
static PeoVec3 pos[64];

void *peo_memset(void *p,int c,size_t n) { return memset(p,c,n); }
float peo_sqrtf(float v) { return sqrtf(v); }
int peo_snprintf(char *s,size_t size,const char *fmt,...) {
    va_list ap; va_start(ap,fmt); int n=vsnprintf(s,size,fmt,ap); va_end(ap); return n;
}
int peo_ent_exists(PeoEntityRef r) { return r.lo<64 && r.hi==42 && slot[r.lo]; }
int peo_ent_is_dead(PeoEntityRef r) { return dead[r.lo]; }
int peo_veh_is_police_ptr(void *veh,PeoEntityRef r) { return police && veh==&slot[r.lo]; }
void *peo_resolve_entity_ref(const PeoEntityRef *r) { return peo_ent_exists(*r) ? &slot[r->lo] : NULL; }
uint32_t peo_entity_slot(void *p) { return *(unsigned*)p; }
int peo_ped_snapshot_current(const PeoPedSnap *p) {
    return p->ptr==peo_resolve_entity_ref(&p->ref) && p->slot==slot[p->ref.lo];
}
int peo_ped_is_in_any_vehicle(PeoEntityRef r) { return car[r.lo]!=0; }
PeoEntityRef peo_ped_get_vehicle(PeoEntityRef p) { return R(car[p.lo]); }
PeoEntityRef peo_veh_ped_in_seat(PeoEntityRef r,int seat) {
    assert(seat==-1); return R(driver[r.lo]);
}
PeoVec3 peo_ent_coords(PeoEntityRef r) { return pos[r.lo]; }
float peo_ent_heading(PeoEntityRef r) { return yaw; }
float peo_ent_speed(PeoEntityRef r) {
    ++speed_queries;
    if (mutate==(int)r.lo) driver[r.lo]=0;
    return speed[r.lo];
}
int peo_ent_has_los(PeoEntityRef a,PeoEntityRef b) {
    assert(a.lo==PLAYER); ++los_queries; return !blocked[b.lo];
}

static void add(int actor,int veh,float x,float y,float z,float pace) {
    car[actor]=veh;
    driver[veh]=actor;
    speed[veh]=pace;
    pos[veh]=(PeoVec3){x,y,z};
    frame.peds[frame.ped_count++]=(PeoPedSnap){
        .ref=R(actor),.ptr=&slot[actor],.slot=slot[actor],.in_vehicle=1,.pos=pos[veh]
    };
}
static void setup(void) {
    duty_evidence_reset();
    dp_radar_reset();
    memset(car,0,sizeof(car)); memset(driver,0,sizeof(driver));
    memset(dead,0,sizeof(dead)); memset(blocked,0,sizeof(blocked));
    for (unsigned i=1;i<64;++i) slot[i]=i+100;
    v[PH_DUTY_ACTIVE]=1;
    frame=(PeoFrameCtx){.player_valid=1,.player_ref=R(PLAYER),.player_ptr=&slot[PLAYER],
        .player_on_duty=1,.now_ms=UINT32_MAX-200};
    car[PLAYER]=PATROL; driver[PATROL]=PLAYER; speed[PATROL]=12.5f;
    pos[PATROL]=(PeoVec3){0};
    yaw=0;
    police=1;
    speed_queries=los_queries=mutate=0;
    add(2,FRONT,0,30,0,20);
    add(3,REAR,0,-19,0,0);
}
static DutyRadarView tick(unsigned ms,int lock) {
    DutyRadarView out;
    frame.now_ms+=ms;
    dp_radar_tick(&frame,v,1,lock);
    dp_radar_view(&out,&frame,v,1,lock);
    return out;
}

static void eligibility(void) {
    setup();
    dp_radar_tick(&frame,v,0,0);
    v[PH_DUTY_ACTIVE]=0;
    assert(!tick(300,0).active);
    v[PH_DUTY_ACTIVE]=1;
    frame.player_on_duty=0;
    assert(!tick(300,0).active);
    frame.player_on_duty=1;
    frame.mission_suspended=1;
    assert(!tick(300,0).active);
    frame.mission_suspended=0;
    driver[PATROL]=4;
    assert(!tick(300,0).active);
    driver[PATROL]=PLAYER;
    dead[PLAYER]=1;
    assert(!tick(300,0).active && !speed_queries && !los_queries);
    dead[PLAYER]=0;
    police=0;
    assert(!tick(300,0).active && !speed_queries);
    frame.duty_car=R(PATROL);
    assert(tick(300,0).active);
    frame.duty_car=(PeoEntityRef){0};
    police=1;
    assert(tick(300,0).active);
    car[PLAYER]=0;
    assert(!tick(300,0).active);
    puts("PASS duty, issued or native police car, driver seat, exit and mission gating");
}

static void beams(void) {
    setup();
    add(4,24,21,11,0,4); /* cross street */
    add(5,25,0,9,9,8);   /* bridge */
    add(6,26,0,7,0,18); frame.peds[4].is_cop=1;
    add(7,27,0,12,0,10); driver[27]=10;
    DutyRadarView a=tick(0,0);
    assert(a.active && a.own_kmh==45 && a.front.present && a.front.kmh==72 && a.front.meters==30);
    assert(a.rear.present && !a.rear.kmh && a.rear.meters==19);
    int reads=speed_queries;
    blocked[FRONT]=1;
    assert(tick(200,0).front.present && speed_queries==reads);
    assert(!tick(50,0).front.present);
    blocked[FRONT]=0;
    mutate=FRONT;
    assert(!tick(300,0).front.present); /* seat change during read */
    setup();
    yaw=1.5707963f;
    frame.peds[0].pos=pos[FRONT]=(PeoVec3){-28,0,0};
    frame.peds[1].pos=pos[REAR]=(PeoVec3){21,0,0};
    a=tick(0,0);
    assert(a.front.meters==28 && a.rear.meters==21);
    speed[FRONT]=NAN;
    assert(!tick(300,0).front.present);
    yaw=INFINITY;
    assert(!tick(300,0).rear.present);
    setup();
    for (int i=4;i<15;++i) add(i,i+25,0,(float)i*1.5f,0,10);
    memset(blocked,1,sizeof(blocked));
    assert(!tick(0,0).front.present && los_queries<=2*DP_RADAR_PROBES);
    puts("PASS front/rear reads, units, seat checks, clock wrap, occlusion and bounded candidate probes");
}

static void retention(void) {
    setup();
    DutyRadarView first=tick(0,0);
    assert(first.front.plate!=first.rear.plate);
    add(4,OTHER,0,10,0,11);
    DutyRadarView held=tick(10,1);
    assert(held.locked==1 && !held.lost && held.front.plate==first.front.plate);
    blocked[FRONT]=1;
    held=tick(300,1);
    assert(held.lost && !held.front.present && held.rear.present);
    blocked[FRONT]=0;
    assert(tick(300,1).front.plate==first.front.plate);
    ++slot[FRONT];
    held=tick(300,1);
    assert(held.lost && !held.front.present);
    assert(tick(10,0).front.plate!=first.front.plate);
    setup();
    blocked[FRONT]=1;
    tick(0,0);
    assert(tick(1,1).locked==2);
    car[3]=OTHER; driver[OTHER]=3;
    pos[OTHER]=pos[REAR];
    assert(tick(300,1).lost);
    setup();
    tick(0,0); tick(1,1);
    car[PLAYER]=OTHER; driver[OTHER]=PLAYER; pos[OTHER]=pos[PATROL];
    held=tick(300,1);
    assert(!held.locked && held.lost);
    setup();
    assert(tick(0,1).lost && !tick(300,1).locked);
    puts("PASS lock binds previous vehicle and driver, rejects changed seats, generation reuse and automatic retargeting");
}

static void files(void) {
    setup();
    DutyRadarView a=tick(0,0);
    assert(!next_vehicle && !a.front.checked && !duty_evidence_matches(R(2)));
    PeoPedSnap *p=frame.peds;
    duty_evidence_begin(&frame,p,CO_STOLEN,12);
    assert(duty_evidence_driver(p->ref,R(FRONT)));
    Evidence before=*record(p->ref);
    DutyRadarView b=tick(300,0);
    assert(!b.front.checked && !b.front.stolen && !b.front.expired && a.front.plate==b.front.plate);
    assert(!memcmp(&before,record(p->ref),sizeof(before)));
    DutyFinding check;
    assert(duty_evidence_check(p->ref,DE_PLATE,0,&check));
    b=tick(300,0);
    assert(b.front.checked && b.front.plate==check.number && !b.rear.checked);
    assert(b.front.stolen==!!(check.facts & DE_STOLEN));
    assert(!b.front.expired && next_vehicle==1);
    char label[10];
    duty_radar_plate_text(label,123456); assert(!strcmp(label,"LE-123456"));
    duty_radar_plate_text(label,0); assert(!strcmp(label,"LE-------"));
    puts("PASS simulated plates agree with the field check; passive reads neither create files nor expose hidden flags");
}

enum { DP_NAVY,DP_DARK,DP_BLUE,DP_SKY,DP_SNOW,DP_RED,DP_MIST,DP_MUTED,DP_GOLD,DP_MINT };
typedef struct { unsigned count; } DispatchLayer;
static void dispatch_quad(DispatchLayer *l,float x,float y,float w,float h,unsigned glyph,unsigned color,int alpha) {
    assert(x>=1360.f && y>=742.f && x+w<=1824.f && y+h<=980.f && w>0 && h>0);
    ++l->count;
}
static float dispatch_text(DispatchLayer *l,const char *s,float x,float y,float size,float width,int right,unsigned ink) {
    assert(x>=1360.f && x<=1824.f && y>=742.f && y<=980.f);
    for (;*s;++s) if (*s!=' ' && ((unsigned char)*s&192)!=128) ++l->count;
    return 0;
}
#include "hud_dispatch_radar.h"
static void layout(void) {
    unsigned peak=0;
    for (int en=0;en<2;++en) for (int lock=0;lock<=2;++lock) for (int speed=0;speed<1000;++speed) {
        DispatchLayer l={0};
        DutyRadarTarget t={.present=1,.meters=115,.kmh=speed,.plate=123456,.checked=1,.stolen=1};
        DutyDisplay d={.english=en,.radar={.active=1,.own_kmh=180,.front=t,.rear=t,.locked=lock}};
        dispatch_radar(&l,&d);
        assert(l.count>0 && l.count<120);
        if (l.count>peak) peak=l.count;
        l.count=0; d.radar.active=0;
        dispatch_radar(&l,&d); assert(!l.count);
    }
    printf("PASS radar instrument budget in both languages, max %u sprites\n",peak);
}
int main(void) {
    eligibility(); beams(); retention(); files(); layout();
    return 0;
}
