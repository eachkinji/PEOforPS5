/* Shift selection, drawn in the existing menu batch. All shapes share the
 * opaque utility tile on font sheet zero. No preview entity or camera. */
#pragma once
#include "duty_shift_types.h"
#include "peo_phone.h"

static void shift_tile(DispatchLayer *l, int x, int y, int w, int h, unsigned ink) {
    dispatch_quad(l,(float)x,(float)y,(float)w,(float)h,0,ink,255);
}

/* Folded shirt on a flat board. The three departments have different
 * colourways. Special detail is motor patrol in VC, marine in the counties. */
static void shift_shirt(DispatchLayer *l, const DutyShiftView *s, unsigned trim) {
    static const unsigned cloth[] = {0x305588,0xbc9d72,0x557e78};
    static const unsigned seam[]  = {0x193762,0x896c49,0x325453};
    int own=s->uniform==2, motor=s->uniform==1 && !s->agency;
    int marine=s->uniform==1 && s->agency;
    unsigned base=own ? 0x8a98aa : motor ? 0x26374e : marine ? 0xd1e4e8 : cloth[s->agency];
    unsigned fold=own ? 0x627289 : motor ? 0x14263a : marine ? 0x98b8bc : seam[s->agency];
    shift_tile(l,872,341,188,216,0x091426);
    shift_tile(l,846,338,224,24,base);
    shift_tile(l,865,358,186,190,base);
    shift_tile(l,865,539,186,9,fold);
    for (int i=0;i<2;++i) {
        int sleeve=818+229*i;
        shift_tile(l,sleeve+12-12*i,350,39,16,base);
        shift_tile(l,sleeve,365,51,motor ? 137 : 58,base);
        shift_tile(l,sleeve,motor ? 502 : 423,51,10,fold);
        shift_tile(l,865+i*179,380,7,159,fold);
        if (!own) {
            shift_tile(l,862+134*i,338,58,9,fold);
            shift_tile(l,sleeve+12,379,26,13,trim);
            shift_tile(l,sleeve+17,392,16,5,trim);
            int pocket=883+93*i;
            shift_tile(l,pocket,434,57,47,fold);
            shift_tile(l,pocket,438,57,37,base);
            shift_tile(l,pocket,432,57,11,fold);
        }
    }
    shift_tile(l,920,320,76,36,fold);
    shift_tile(l,936,328,44,32,0x0d1d32);
    shift_tile(l,946,360,24,12,0x0d1d32);
    if (own) return;
    shift_tile(l,955,372,6,166,fold);
    shift_tile(l,931,348,9,23,fold);
    shift_tile(l,976,348,9,23,fold);
    if (motor || marine) {
        shift_tile(l,865,386,186,8,motor ? 0xe2ef86 : 0x216992);
        shift_tile(l,865,397,186,3,motor ? 0xe2ef86 : 0x216992);
    }
    /* The badge is on the garment, not a world-space player label. */
    shift_tile(l,991,402,25,19,DP_GOLD);
    shift_tile(l,996,421,15,5,DP_GOLD);
    shift_tile(l,998,406,11,9,fold);
    shift_tile(l,882,415,56,10,0x122237);
    shift_tile(l,886,418,35,3,DP_MIST);
    shift_tile(l,865,511,186,15,0x0f1a2a);
    shift_tile(l,940,509,36,19,0xc0cfe2);
    shift_tile(l,946,514,24,9,0x27344a);
}

static void shift_vehicle(DispatchLayer *l, const DutyShiftView *s, unsigned trim) {
    int riot=s->riot;
    unsigned body=riot ? 0x3d5472 : 0xe2eaf1;
    unsigned shade=riot ? 0x203247 : 0x98aecb;
    unsigned glass=0x122942;
    shift_tile(l,1172,536,572,8,0x071326);
    /* Vehicle profile, stepped pillars and split light bar. */
    int roof=riot ? 326 : 367;
    shift_tile(l,riot ? 1190 : 1302,roof,riot ? 366 : 218,456-roof,body);
    for (int i=0;i<3;++i) {
        shift_tile(l,(riot ? 1556 : 1520)+18*i,roof+14+14*i,18,442-roof-14*i,body);
        if (!riot) shift_tile(l,1284-18*i,roof+14+14*i,18,442-roof-14*i,body);
    }
    shift_tile(l,1371,roof-10,103,10,0x0c1724);
    shift_tile(l,1373,roof-20,48,11,0xff526c);
    shift_tile(l,1424,roof-20,48,11,0x429aff);
    if (riot) {
        for (int i=0;i<3;++i) {
            shift_tile(l,1206+79*i,349,65,50,glass);
            shift_tile(l,1206+79*i,349,65,6,0x719bba);
        }
        shift_tile(l,1450,342,95,71,glass);
        shift_tile(l,1545,365,22,48,glass);
        shift_tile(l,1450,342,95,6,0x719bba);
    } else {
        shift_tile(l,1310,378,92,48,glass);
        shift_tile(l,1284,396,26,30,glass);
        shift_tile(l,1260,412,24,14,glass);
        shift_tile(l,1413,378,94,48,glass);
        shift_tile(l,1507,396,26,30,glass);
        shift_tile(l,1533,412,23,14,glass);
        shift_tile(l,1310,378,92,5,0x719bba);
        shift_tile(l,1413,378,94,5,0x719bba);
    }
    shift_tile(l,1190,432,516,76,body);
    shift_tile(l,1183,492,535,16,shade);
    shift_tile(l,1190,451,516,31,riot ? 0x17283d : 0x23497c);
    shift_tile(l,1190,482,516,5,trim);
    shift_tile(l,1188,443,25,14,0xef4857);
    shift_tile(l,1671,443,37,13,0xffe5a7);
    shift_tile(l,1418,437,26,5,shade);
    for (int i=0;i<2;++i) {
        int x=1266+359*i;
        shift_tile(l,x-35,464,70,69,0x060e18);
        shift_tile(l,x-42,476,84,45,0x060e18);
        shift_tile(l,x-24,457,48,82,0x060e18);
        shift_tile(l,x-20,481,40,34,0x6c839f);
        shift_tile(l,x-16,477,32,42,0x6c839f);
        shift_tile(l,x-10,488,20,20,0x253449);
    }
    dispatch_text(l,peo_duty_agency_code(s->agency),1415,467,23,95,0,DP_SNOW);
}

static void dispatch_shift(DispatchLayer *l, const DutyDisplay *d) {
    const DutyShiftView *s=&d->shift;
    if (!s->active || s->agency>2 || s->uniform>2) return;
    int en=!!d->english;
    static const unsigned trims[]={0x5a9eff,0xe6be75,0x45dfb8};
    unsigned trim=trims[s->agency];
    const char *kit=s->uniform==2 ? (en ? "Own clothes" : "便衣") :
                    !s->uniform ? (en ? "Patrol" : "巡逻制服") :
                    s->agency ? (en ? "Marine" : "水警制服") : (en ? "Motor" : "摩巡制服");
    const char *role=s->tactical ? "SWAT" : (en ? "PATROL" : "巡警");
    const char *notes=s->garage ? (en ? "Garage busy" : "车库处理中") :
                      s->riot ? (en ? "Request on duty" : "上岗后可申请领车") :
                      (en ? "Riot if civilian" : "上岗后领车，民用变体改配 Riot");
    dispatch_quad(l,764,192,1032,553,0,0x071120,245);
    shift_tile(l,764,192,1032,77,0x102844);
    shift_tile(l,764,192,7,77,trim);
    shift_tile(l,780,285,355,305,0x192f49);
    shift_tile(l,1145,285,635,305,0x192f49);
    shift_tile(l,790,655,980,2,0x26415e);
    dispatch_text(l,peo_duty_agency_code(s->agency),802,231,36,141,0,DP_SNOW);
    dispatch_text(l,role,952,232,26,149,0,trim);
    dispatch_text(l,en ? "2D PREVIEW" : "上岗预览",1755,233,26,407,1,DP_SNOW);
    shift_shirt(l,s,trim);
    shift_vehicle(l,s,trim);
    dispatch_text(l,kit,806,620,28,315,0,DP_SNOW);
    dispatch_text(l,s->riot ? "RIOT" : "STANIER G2",1167,620,28,324,0,DP_SNOW);
    dispatch_text(l,s->automatic ? (en ? "AUTO" : "自动配车") : (en ? "MANUAL" : "指定配车"),
                  1757,620,22,220,1,trim);
    dispatch_text(l,en ? "FLEET" : "车库",806,699,22,303,0,DP_MIST);
    dispatch_text(l,notes,1757,699,23,607,1,DP_MIST);
}
