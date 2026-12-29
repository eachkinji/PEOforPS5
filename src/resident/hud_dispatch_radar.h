/* Patrol speed instrument, in the same 1920 x 1080 space as dispatch.
 * The readout is built solely from the published snapshot, never game refs. */
#pragma once
#include "duty_radar_types.h"

static void radar_digits(DispatchLayer *l,float x,float y,int speed,unsigned color) {
    /* Seven individual bars, separated so the numerals remain legible
     * against bright scenery. A stopped car is 000, missing data is ---. */
    static const uint8_t segments[]={63,6,91,79,102,109,125,7,127,111};
    static const uint8_t bars[][4]={
        {5,0,24,5},{30,5,5,22},{30,29,5,22},{5,51,24,5},
        {0,29,5,22},{0,5,5,22},{5,26,24,5}
    };
    int valid=speed>=0 && speed<=999;
    for (int i=0,place=100;i<3;++i,place/=10) {
        unsigned mask=valid ? segments[(speed/place)%10] : 64;
        unsigned ink=valid && i<2 && speed<place ? 0x37546a : color;
        for (int b=0;b<7;++b) if (mask & (1U<<b))
            dispatch_quad(l,x+44*i+bars[b][0],y+bars[b][1],bars[b][2],bars[b][3],0,ink,255);
    }
}

static void radar_column(DispatchLayer *l,const DutyRadarView *r,int rear,int en) {
    const DutyRadarTarget *t=rear ? &r->rear : &r->front;
    int lock=r->locked==1+rear;
    int lost=lock && r->lost;
    float x=rear ? 1592.f : 1360.f;
    unsigned ink=lock ? DP_GOLD : rear ? DP_SKY : DP_SNOW;
    const char *beam=rear ? (en ? "REAR" : "后车") : (en ? "FRONT" : "前车");
    if (lock) {
        beam=rear ? (en ? "R LOCK" : "后车锁定") : (en ? "F LOCK" : "前车锁定");
        dispatch_quad(l,x+13,810,94,28,0,DP_GOLD,255);
    }
    dispatch_text(l,beam,x+20,824,19,84,0,lock ? DP_DARK : ink);
    if (t->present && !lost) {
        char range[12];
        peo_snprintf(range,sizeof(range),"%d m",t->meters);
        dispatch_text(l,range,x+212,824,19,90,1,DP_MIST);
    }
    radar_digits(l,x+54,849,t->present && !lost ? t->kmh : -1,
                 t->present && !lost ? ink : DP_MUTED);
    if (!t->present || lost) {
        dispatch_text(l,lost ? (en ? "LOCK LOST" : "锁定丢失") :
                              (en ? "NO SIGNAL" : "未读取"),
                      x+20,947,19,190,0,lost ? DP_GOLD : DP_MUTED);
        return;
    }
    char plate[10];
    duty_radar_plate_text(plate,t->plate);
    dispatch_text(l,plate,x+20,947,20,113,0,ink);
    const char *tag=!t->checked ? (en ? "UNREAD" : "未核查") :
                    t->stolen ? (en ? "STOLEN" : "失窃") :
                    t->expired ? (en ? "EXP" : "过期") : (en ? "CLEAR" : "正常");
    unsigned status=!t->checked ? DP_MUTED : t->stolen ? DP_RED : t->expired ? DP_GOLD : DP_MINT;
    dispatch_text(l,tag,x+212,947,18,70,1,status);
}

static void dispatch_radar(DispatchLayer *l,const DutyDisplay *d) {
    if (!d || !d->radar.active) return;
    const DutyRadarView *r=&d->radar;
    int en=d->english;
    dispatch_quad(l,1360,754,464,220,0,DP_NAVY,243);
    dispatch_quad(l,1360,801,464,119,0,DP_DARK,245);
    dispatch_quad(l,1360,754,320,4,0,DP_BLUE,255);
    dispatch_quad(l,1680,754,144,4,0,DP_SNOW,255);
    dispatch_quad(l,1591,811,2,150,0,0x38536a,236);
    dispatch_text(l,en ? "RADAR / SIM ID" : "车载测速  /  模拟车牌",
                  1380,780,20,215,0,DP_SKY);
    dispatch_text(l,en ? "OWN" : "本车",1652,780,19,49,0,DP_MIST);
    char speed[10]="---";
    if (r->own_kmh>=0 && r->own_kmh<=999) peo_snprintf(speed,sizeof(speed),"%d",r->own_kmh);
    dispatch_text(l,speed,1751,780,27,54,1,DP_SNOW);
    dispatch_text(l,"km/h",1804,780,18,49,1,DP_MIST);
    radar_column(l,r,0,en);
    radar_column(l,r,1,en);
}
