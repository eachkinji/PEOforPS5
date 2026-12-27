"""Build the record overlay. White ink and its keyline occupy separate BC7 masks."""
from pathlib import Path
import numpy as np

if __package__:
    from .gen_hud_atlas import encode_bc7_linear_dds, decode_bc7_linear_dds, format_header
    from .hud_order_font import glyphs
else:
    from gen_hud_atlas import encode_bc7_linear_dds, decode_bc7_linear_dds, format_header
    from hud_order_font import glyphs

OUT = Path(__file__).resolve().parents[1] / "src/resident/bodycam_overlay_dds.h"


def letter_tiles(out):
    masks = list(glyphs())
    assert "".join(key for key, _ in masks) == (
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:-/指令行动出警接近交战戒拦截拘捕押送未知撤离阵亡")
    for i, (_, src) in enumerate(masks):
        # Two cells per glyph. One black outline pass keeps the same stroke
        # on both dark and bright footage without a background panel.
        han = i >= 39
        height, top, idx = (16, 100, i-39) if han else (20, 0, i)
        mask = np.pad(src if han else np.repeat(np.repeat(src, 2, 0), 2, 1), 3)
        assert mask.shape == (height, 16)
        rim = np.maximum.reduce([np.roll(mask, (y, x), axis=(0, 1)) * (1 if x*y == 0 else .67)
                                 for y in (-1, 0, 1) for x in (-1, 0, 1)])
        for layer, alpha in enumerate((rim, mask)):
            j = idx*2 + layer
            x, y = j%16*16, top + j//16*height
            cell = out[y:y+height, x:x+16]
            cell[:, :, :3] = 1.
            cell[:, :, 3] = alpha


def shutter(out):
    # Six yellow blades on a transparent background, independent of the lens effect.
    n, ss = 96, 4
    y, x = np.mgrid[:n*ss, :n*ss]
    x, y = (x+.5)/ss-n/2, (y+.5)/ss-n/2
    ink = np.hypot(x, y) <= 45
    opening = np.ones_like(ink)
    for angle in np.arange(6)*np.pi/3:
        normal = -x*np.sin(angle) + y*np.cos(angle)
        tangent = x*np.cos(angle) + y*np.sin(angle)
        opening &= normal < 15
        ink &= ~((normal > 10) & (normal < 16) & (tangent > -9))
    cell = out[148:244, 160:256]
    cell[:, :, :3] = 1.
    cell[:, :, 3] = (ink & ~opening).reshape(n, ss, n, ss).mean((1, 3))


def optics(out):
    # The opaque corners and gradual light falloff share one full-screen
    # texture. Sample inside the outer texels so label pixels never bleed in.
    v, u = np.mgrid[:108, :160]
    x, y = (u-79.5)/78.5, (v-53.5)/52.5
    radius = np.sqrt(x*x + .49*y*y)
    def smooth(lo, hi):
        a = np.clip((radius-lo)/(hi-lo), 0., 1.)
        return a*a*(3.-2.*a)
    lens = out[148:256, 0:160]
    dark = smooth(.51, 1.16)
    corner = smooth(1.097, 1.141)
    cold = np.array([.24, .40, .49])
    edge = np.array([.026, .031, .043])
    lens[:, :, :3] = cold + (edge-cold)*(dark**.58)[:, :, None]
    lens[:, :, 3] = np.maximum(.062 + .25*dark, .945*corner)
    # Narrow, low-saturation fringe along the circular lens boundary.
    fringe = smooth(1.070, 1.095) - smooth(1.095, 1.119)
    lens[:, :, 2] += .10*fringe


def main():
    out = np.zeros((256, 256, 4), dtype=float)
    letter_tiles(out)
    shutter(out)
    optics(out)
    data = encode_bc7_linear_dds(np.rint(out*255).astype(np.uint8))
    image = decode_bc7_linear_dds(data)
    for i in range(62):
        top, j, h = (0, i, 20) if i < 39 else (100, i-39, 16)
        u, v = (j%8)*32, top+j//8*h
        pair = image[v:v+h, u:u+32, 3]
        assert pair[:, :16].sum() > pair[:, 16:].sum() > 0
        assert pair[[0, -1]].max() < 4 and pair[:, [0, 15, 16, 31]].max() < 4
    assert image[196, 208, 3] < 3 and image[148:244, 160:, 3].max() > 250
    assert image[150, 1, 3] > 225 and 10 <= image[202, 80, 3] <= 22
    header = format_header(data).replace('g_peo_hud_atlas_dds', 'g_peo_bodycam_overlay_dds')
    header = header.replace('PEO_HUD_ATLAS_DDS_SIZE', 'PEO_BODYCAM_OVERLAY_SIZE')
    OUT.write_text(header.replace('tools/gen_hud_atlas.py', 'tools/gen_bodycam_hud.py'), 'utf8', newline='\n')
    print(f"PASS 62 outlined glyphs, aperture and vignette, {len(data)} bytes")


if __name__ == "__main__":
    main()
