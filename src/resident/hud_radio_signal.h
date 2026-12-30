/* Role lamps for the passive Radio plate. Only the light masks change opacity.
 * Keep calls on the HUD clock, independently of the 250 ms case sampler. */
#pragma once

enum { VR_LISTEN, VR_WANTED, VR_ASSIGNED, VR_CLEARED };

enum { VR_RED_LIGHT=0xff2c3a, VR_BLUE_LIGHT=0x2a7fff,
       VR_RED_CORE=0xff7e71, VR_BLUE_CORE=0x72c9ff };

/* Each role retains a little scattered light between flashes and scales
 * speed, brightness, and physical glow size across the 6 active phases. */
typedef struct {
    uint16_t duty_ms, wanted_ms, sweep_cycle, sweep_span;
    float power, reach, burst;
} VrPhaseAnim;

static unsigned vr_phase_tier(unsigned phase) {
    switch (phase) {
        case PEO_PHASE_REPORTED:     return 0;
        case PEO_PHASE_HEAT_UNKNOWN: return 1;
        case PEO_PHASE_RESPONDING:   return 2;
        case PEO_PHASE_HEAT_KNOWN:   return 3;
        case PEO_PHASE_LOST:         return 4;
        case PEO_PHASE_PURSUIT:      return 5;
        default:                     return 5;
    }
}

static VrPhaseAnim vr_phase_anim(unsigned phase) {
    static const VrPhaseAnim table[6] = {
        { 1760, 2160, 2900, 1320, .38f, .00f, .00f }, /* 接报 */
        { 1480, 1820, 2480, 1180, .50f, .20f, .22f }, /* 待识别 */
        { 1240, 1520, 2100, 1040, .63f, .40f, .46f }, /* 响应 */
        { 1040, 1260, 1760,  910, .76f, .60f, .70f }, /* 已识别 */
        {  860, 1040, 1440,  790, .88f, .80f, .88f }, /* 失联/搜索 */
        {  700,  840, 1180,  680, 1.0f, 1.0f, 1.0f }  /* 追缉 */
    };
    return table[vr_phase_tier(phase)];
}

static int vr_alpha_floor(int floor_a, float raw) {
    int a = (int)raw;
    return a < floor_a ? floor_a : (a > 255 ? 255 : a);
}

static float vr_lamp_period(uint32_t ms, uint32_t period, unsigned lamp, float burst) {
    if (lamp >= 2 || !period) return 0;
    float t = (float)(((ms % period) + lamp * (period / 2)) % period);
    float s1 = vr_pulse(t, 0, .66f * period);
    float dbl = vr_sat((burst - .55f) / .45f);
    if (dbl <= 0.f) return .12f + .88f * s1;
    float s2 = vr_max(vr_pulse(t, 0, .28f * period), vr_pulse(t, .24f * period, .36f * period));
    return .12f + .88f * ((1.f - dbl) * s1 + dbl * s2);
}

static float vr_lamp(unsigned mode, unsigned phase, uint32_t ms, unsigned lamp) {
    if (lamp >= 2 || phase == PEO_PHASE_INACTIVE || (mode != VR_ASSIGNED && mode != VR_WANTED)) return 0;
    VrPhaseAnim p = vr_phase_anim(phase);
    uint32_t period = mode == VR_WANTED ? p.wanted_ms : p.duty_ms;
    return vr_lamp_period(ms, period, lamp, mode == VR_WANTED ? p.burst : 0.f);
}

/* Each half has three fixed emitters, indexed from the bend inwards.
 * The outer pair fires first, then the inner pair. A dim idle level
 * keeps the sprite count constant when the card shares a full queue. */
static void vr_roof_flashes(uint32_t ms, uint32_t period, unsigned side, float light[3]) {
    float t = (float)(((ms % period) + side * (period / 2)) % period);
    float first = vr_pulse(t, 0, .23f * period), second = vr_pulse(t, .21f * period, .29f * period);
    light[0] = .07f + .93f * first;
    light[1] = .07f + .86f * (first + second);
    light[2] = .07f + .93f * second;
}

static float vr_burst(uint32_t elapsed, uint32_t phase_ms) {
    unsigned t = elapsed % (2U * phase_ms);
    float blend = vr_min(100.f, .12f * phase_ms);
    return vr_sat((t + blend - phase_ms) / blend) * vr_sat((2U * phase_ms - t) / blend);
}

static void vr_duty_lights(unsigned phase, uint32_t elapsed, float x, float y, float w, float h) {
    float appear = vr_sat((w - 156) / 80);
    if (appear <= 0 || phase == PEO_PHASE_INACTIVE) return;
    VrPhaseAnim p = vr_phase_anim(phase);
    uint32_t period = p.duty_ms;
    const float r = VR_PANEL_RADIUS, max_len = w * .5f - r;
    const float len = max_len * (.42f + .58f * p.reach);
    const float u = (VR_ROOF % 12) * 21 + .25f, v = (VR_ROOF / 12) * 21 + .25f;
    /* Both halves switch together. Scale roof span, vertical depth, interior
     * wash, and 6-emitter strobe burst monotonically across the 6 phases. */
    float burst = p.burst * vr_burst(elapsed, 2U * period);
    float sp_w = (w - 2 * r) * (.48f + .52f * p.reach);
    float sp_x = x + (w - sp_w) * .5f;
    float sp_h = vr_min(h, vr_max(16.f, h * (.24f + .76f * p.reach)));
    float bh = 16.f + 26.f * p.reach, ch = 10.f + 4.f * p.reach;
    float eh = 18.f + 28.f * p.reach, ech = 10.f + 5.f * p.reach;
    for (unsigned i = 0; i < 2; ++i) {
        unsigned color = i ? VR_RED_LIGHT : VR_BLUE_LIGHT, core = i ? VR_RED_CORE : VR_BLUE_CORE;
        float tx = i ? x + w * .5f : x + w * .5f - len;
        float light[3];
        vr_roof_flashes(elapsed, period, i, light);
        float beam = vr_lamp_period(elapsed, period, i, 0.f);
        float peak = vr_max(light[0], light[2]);
        float wide = appear * beam * (1.f - .82f * burst);
        float spill = appear * (beam + burst * .32f * (peak - beam));
        int sp_a = vr_alpha_floor(2, 134.f * p.power * (.45f + .55f * p.reach) * spill);
        vr_quad(DUTY_SHEETS - 1, sp_x, y, sp_w, sp_h, u, v + 1.5f, 20.5f, 14.5f, color, sp_a);

        vr_symbol(VR_ROOF, tx, y, len, bh, color, vr_alpha_floor(2, 248.f * p.power * wide));
        vr_symbol(VR_ROOF, tx + len * .12f, y, len * .76f, ch, core, vr_alpha_floor(2, 180.f * p.power * wide));
        for (unsigned j = 0; j < 3; ++j) {
            float level = appear * (.012f + burst * (light[j] - .012f));
            float cx = tx + len * (.26f + .24f * (i ? 2 - j : j));
            vr_symbol(VR_ROOF, cx - len * .26f, y, len * .52f, eh, color,
                      vr_alpha_floor(2, 255.f * p.power * level));
            vr_symbol(VR_ROOF, cx - len * .17f, y, len * .34f, ech, core,
                      vr_alpha_floor(2, 212.f * p.power * level));
        }
    }
}

static void vr_lights(unsigned mode, unsigned phase, uint32_t elapsed, float x, float y, float w, float h) {
    if (w < 48 || h < 36 || phase == PEO_PHASE_INACTIVE) return;
    if (mode == VR_ASSIGNED) { vr_duty_lights(phase, elapsed, x, y, w, h); return; }
    if (mode != VR_WANTED) return;
    VrPhaseAnim p = vr_phase_anim(phase);
    const float r = VR_PANEL_RADIUS, rail = h - 2 * r;
    float span = vr_min(26.f + 62.f * p.reach, w * .5f);
    float mid = vr_max(15.f, span * .45f), spot = vr_max(10.5f, span * .23f);
    float side = vr_min(rail, vr_max(22.f, rail * (.36f + .64f * p.reach)));
    float sy = y + r + (rail - side) * .5f;
    float ch = vr_min(side, vr_max(14.f, side * .70f)), cy = sy + (side - ch) * .5f;
    for (unsigned i = 0; i < 2; ++i) {
        float f = p.power * vr_lamp(mode, phase, elapsed, i);
        unsigned tile = i ? VR_RIGHT : VR_LEFT;
        unsigned color = i ? VR_BLUE_LIGHT : VR_RED_LIGHT, core = i ? VR_BLUE_CORE : VR_RED_CORE;
        float edge = i ? x + w : x;
        vr_symbol(tile, i ? edge - span : edge, sy, span, side, color, vr_alpha_floor(2, 224.f * f));
        vr_symbol(tile, i ? edge - mid : edge, sy, mid, side, color, vr_alpha_floor(2, 232.f * f));
        vr_symbol(tile, i ? edge - spot : edge, cy, spot, ch, core, vr_alpha_floor(2, 220.f * f));
    }
}

static void vr_sweep(unsigned phase, float x, float y, float width, uint32_t elapsed) {
    if (phase == PEO_PHASE_INACTIVE || width <= 0) return;
    VrPhaseAnim p = vr_phase_anim(phase);
    uint32_t t = elapsed % p.sweep_cycle;
    if (t >= p.sweep_span) return;
    float l = vr.l, r = vr.r;
    vr.l = vr_max(x, l); vr.r = vr_min(x + width, r);
    float u = (float)t / (float)p.sweep_span;
    float bw = 52.f + 112.f * p.reach, bh = 1.5f + 5.0f * p.reach;
    float gx = x - bw + (width + bw) * u;
    int alpha = vr_alpha_floor(1, 116.f + 139.f * p.power);
    unsigned tint = p.reach >= .40f ? 0xc8e2ff : 0xe5efff;
    vr_symbol(VR_GLINT, gx, y + .5f - bh * .5f, bw, bh, tint, alpha);
    if (p.reach >= .40f) {
        float cw = bw * .48f, ch = 1.5f + 1.2f * p.reach;
        vr_symbol(VR_GLINT, gx + (bw - cw) * .5f, y + .5f - ch * .5f, cw, ch, 0xffffff, alpha);
    }
    if (p.reach >= .95f && t >= 110U) {
        float u2 = (float)(t - 110U) / (float)p.sweep_span;
        float ew = bw * .62f, eh = bh * .65f;
        vr_symbol(VR_GLINT, x - ew + (width + ew) * u2, y + .5f - eh * .5f, ew, eh, 0x99ccff, (alpha * 3) / 4);
    }
    vr.l = l; vr.r = r;
}
