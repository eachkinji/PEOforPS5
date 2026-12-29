/* Role lamps for the passive Radio plate. Only the light masks change opacity.
 * Keep calls on the HUD clock, independently of the 250 ms case sampler. */
#pragma once

enum { VR_LISTEN, VR_WANTED, VR_ASSIGNED, VR_CLEARED };
enum { VR_AIM=109, VR_RECEIVE, VR_SHIELD, VR_STAR, VR_LEFT, VR_RIGHT, VR_ROOF, VR_GLINT };
_Static_assert(DUTY_GLYPHS < (DUTY_SHEETS-1)*DUTY_CELLS+VR_AIM,"Radio symbols overlap text");

static void vr_symbol(unsigned tile,float x,float y,float w,float h,unsigned color,int a) {
    vr_quad(DUTY_SHEETS-1,x,y,w,h,(tile%12)*21+.25f,(tile/12)*21+.25f,20.5f,20.5f,color,a);
}

static float vr_pulse(float t,float start,float span) {
    float f=(t-start)/span;
    if (f<=0 || f>=1) return 0;
    f=f<.34f?f/.34f:(1-f)/.66f;
    return f*f*(3-2*f);
}

enum { VR_RED_LIGHT=0xff2c3a, VR_BLUE_LIGHT=0x2a7fff,
       VR_RED_CORE=0xff7e71, VR_BLUE_CORE=0x72c9ff };

/* Each role retains a little scattered light between flashes. */
enum { VR_DUTY_PERIOD=1000, VR_WANTED_PERIOD=1400, VR_DUTY_PHASE=2*VR_DUTY_PERIOD };
static float vr_lamp(unsigned mode,uint32_t ms,unsigned lamp) {
    if (lamp>=2 || (mode!=VR_ASSIGNED && mode!=VR_WANTED)) return 0;
    uint32_t period=mode==VR_WANTED?VR_WANTED_PERIOD:VR_DUTY_PERIOD;
    float t=(float)(((ms%period)+lamp*(period/2))%period);
    return .12f+.88f*vr_pulse(t,0,.66f*period);
}

/* Each half has three fixed emitters, indexed from the bend inwards.
 * The outer pair fires first, then the inner pair. A dim idle level
 * keeps the sprite count constant when the card shares a full queue. */
static void vr_roof_flashes(uint32_t ms,unsigned side,float light[3]) {
    float t=(float)(((ms%VR_DUTY_PERIOD)+side*(VR_DUTY_PERIOD/2))%VR_DUTY_PERIOD);
    float first=vr_pulse(t,0,230),second=vr_pulse(t,210,290);
    light[0]=.07f+.93f*first;
    light[1]=.07f+.86f*(first+second);
    light[2]=.07f+.93f*second;
}

static float vr_burst(uint32_t elapsed) {
    unsigned t=elapsed%(2*VR_DUTY_PHASE);
    return vr_sat((t+100.f-VR_DUTY_PHASE)/100.f)*vr_sat((2*VR_DUTY_PHASE-t)/100.f);
}

static void vr_duty_lights(uint32_t elapsed,float x,float y,float w,float h) {
    float appear=vr_sat((w-156)/80);
    if (appear<=0) return;
    const float r=VR_PANEL_RADIUS,len=w*.5f-r;
    const float u=(VR_ROOF%12)*21+.25f,v=(VR_ROOF/12)*21+.25f;
    /* Both halves switch together. Blend during the last 100 ms of
     * each phase, keeping the old beam as afterglow between flashes. */
    float burst=vr_burst(elapsed);
    for (unsigned i=0;i<2;++i) {
        unsigned color=i?VR_RED_LIGHT:VR_BLUE_LIGHT,core=i?VR_RED_CORE:VR_BLUE_CORE;
        float tx=i?x+w*.5f:x+r;
        float light[3];
        vr_roof_flashes(elapsed,i,light);
        float beam=vr_lamp(VR_ASSIGNED,elapsed,i);
        float peak=vr_max(light[0],light[2]);
        float wide=appear*beam*(1-.82f*burst);
        /* Both colours share a fixed centre. Let the roof tint the inside
         * from above, leaving the side rails and lower rim for wanted. */
        float spill=appear*(beam+burst*.32f*(peak-beam));
        /* Skip the hotspot and stretch the soft falloff to the last row. */
        vr_quad(DUTY_SHEETS-1,x+r,y+2,w-2*r,h-4,u,v+1.5f,20.5f,14.5f,color,(int)(124*spill));

        /* Every emitter is a soft radial spot, down to its small hot
         * centre. No strip, line, or corner is drawn by the lamps. */
        vr_symbol(VR_ROOF,tx,y+2,len,38,color,(int)(244*wide));
        vr_symbol(VR_ROOF,tx+len*.12f,y+2,len*.76f,11,core,(int)(171*wide));
        for (unsigned j=0;j<3;++j) {
            float level=appear*(.012f+burst*(light[j]-.012f));
            float cx=tx+len*(.26f+.24f*(i?2-j:j));
            vr_symbol(VR_ROOF,cx-len*.26f,y+2,len*.52f,43,color,(int)(255*level));
            vr_symbol(VR_ROOF,cx-len*.17f,y+2,len*.34f,13,core,(int)(209*level));
        }
    }
}

static void vr_lights(unsigned mode,uint32_t elapsed,float x,float y,float w,float h) {
    if (w<48 || h<36) return;
    if (mode==VR_ASSIGNED) { vr_duty_lights(elapsed,x,y,w,h); return; }
    if (mode!=VR_WANTED) return;
    const float r=VR_PANEL_RADIUS;
    for (unsigned i=0;i<2;++i) {
        float f=vr_lamp(mode,elapsed,i);
        unsigned tile=i?VR_RIGHT:VR_LEFT;
        unsigned color=i?VR_BLUE_LIGHT:VR_RED_LIGHT,core=i?VR_BLUE_CORE:VR_RED_CORE;
        float span=vr_min(66,w*.5f-2),side=h-2*r;
        float mid=span*.43f,spot=span*.21f;
        float edge=i?x+w-2:x+2;
        vr_symbol(tile,i?edge-span:edge,y+r,span,side,color,(int)(202*f));
        vr_symbol(tile,i?edge-mid:edge,y+r,mid,side,color,(int)(209*f));
        vr_symbol(tile,i?edge-spot:edge,y+r+side*.15f,spot,side*.70f,core,(int)(198*f));
    }
}

static void vr_sweep(float x,float y,float width,uint32_t elapsed) {
    if (elapsed>=1050U) return;
    float l=vr.l,r=vr.r;
    vr.l=vr_max(x,l); vr.r=vr_min(x+width,r);
    vr_symbol(VR_GLINT,x-105+(width+105)*elapsed/1050.f,y,105,1.5f,0xe5efff,236);
    vr.l=l; vr.r=r;
}
