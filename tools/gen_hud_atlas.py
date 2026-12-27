#!/usr/bin/env python3
"""
生成 PEO_PS5 原生 2D HUD 图集（256x256 线性行优先 BC7 Mode-6，65664 字节 DDS）
输出到 src/resident/hud_atlas_dds.h，供 mod_hud_gfx.c 经 Gallery 提交并按 UV 切片绘制。

图集布局（256x256，4 个 128x128 象限，小图标按 4px BC7 块对齐）：
- 左上 (0..127, 0..127)     : 专属人物扫描菱形/切角战术锁框（明显区别于车辆圆弧扫描标）
- 右上 (128..255, 0..127)   : 中央 64x80 人物剪影，周围留给飞行准星和距离高度
- 左下 (0..127, 128..255)   : 三段式科技感分析旋转环（按住 R1 时每帧旋转收拢）
- 右下 (128..255, 128..255) :
    - 上半 (128..255, 128..199) : 右下角原厂风格磨砂圆角通话药丸底板
    - 左下 (128..191, 200..255) : 经典倾斜电话听筒图标（白色基底，运行时染原厂通话绿）
    - 余隙 (192..219, 200..227) : 通缉星，28x28
    - 右侧 (220..255, 200..247) : 0–8 数字，每格 12x16
    - 余隙 (192..215, 228..243) : 9 和 x，每格 12x16
    - 余隙 (192..215, 244..255) : 纯白实心块（用于声波条与细进度条）
"""
import argparse
import math
import struct
from pathlib import Path

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
OUT_HEADER = ROOT / "src" / "resident" / "hud_atlas_dds.h"

# BC7 Mode-6 4-bit 插值权重（与 FruitBasket picture.py 保持一致）
_W4 = np.array([0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64])


def _sd_box(px, py, cx, cy, hx, hy):
    dx = np.abs(px - cx) - hx
    dy = np.abs(py - cy) - hy
    return np.hypot(np.maximum(dx, 0.0), np.maximum(dy, 0.0)) + np.minimum(np.maximum(dx, dy), 0.0)


def _sd_round_box(px, py, cx, cy, hx, hy, r):
    return _sd_box(px, py, cx, cy, hx - r, hy - r) - r


def _sd_segment(px, py, ax, ay, bx, by):
    pax, pay = px - ax, py - ay
    bax, bay = bx - ax, by - ay
    denom = bax * bax + bay * bay
    h = np.clip((pax * bax + pay * bay) / denom, 0.0, 1.0)
    return np.hypot(pax - bax * h, pay - bay * h)


def _sd_circle(px, py, cx, cy, r):
    return np.hypot(px - cx, py - cy) - r


def _cov(sd, aa=1.15):
    return np.clip(0.5 - sd / aa, 0.0, 1.0)


def _blend_layer(canvas, rgb, alpha):
    a = np.clip(alpha, 0.0, 1.0)
    src_r, src_g, src_b = rgb
    dst_a = canvas[:, :, 3]
    out_a = a + dst_a * (1.0 - a)
    safe = np.where(out_a > 1e-6, out_a, 1.0)
    canvas[:, :, 0] = (src_r * a + canvas[:, :, 0] * dst_a * (1.0 - a)) / safe
    canvas[:, :, 1] = (src_g * a + canvas[:, :, 1] * dst_a * (1.0 - a)) / safe
    canvas[:, :, 2] = (src_b * a + canvas[:, :, 2] * dst_a * (1.0 - a)) / safe
    canvas[:, :, 3] = out_a


def glyph_origin(index):
    if index < 9:
        return 220 + (index % 3) * 12, 200 + (index // 3) * 16
    return 192 + (index - 9) * 12, 228


def _wanted_icons(img, px, py, ss):
    # 自绘等宽字形。所有图标按 BC7 块对齐，不依赖系统字体。
    def outlined(tile, sd, border):
        _blend_layer(tile, (0.02, 0.04, 0.08), _cov(sd - border, 0.8) * 0.93)
        _blend_layer(tile, (1.0, 1.0, 1.0), _cov(sd, 0.65))

    # 将五角星折叠成十个对称扇区，求星尖与内凹点连线的有符号距离。
    region = np.s_[200*ss:228*ss, 192*ss:220*ss]
    dx, dy = px[region] - 206.0, 215.0 - py[region]
    half = math.pi / 5.0
    angle = np.abs((np.arctan2(dx, dy) + half) % (2.0 * half) - half)
    radius = np.hypot(dx, dy)
    x, y = radius * np.sin(angle), radius * np.cos(angle)
    vx, vy = 5.4 * math.sin(half), 5.4 * math.cos(half)
    sd = _sd_segment(x, y, 0.0, 11.3, vx, vy)
    inside = (11.3 - vy) * x + vx * (y - 11.3) <= 0
    outlined(img[region], np.where(inside, -sd, sd), 1.65)

    # 每笔为一条折线，0 和 8 另用圆角矩形。6 和 9 共用一套笔画。
    six = [(8.3, 3.6), (7, 3), (5.5, 3), (4, 3.6), (3, 5.5), (3, 11),
           (4, 12.4), (5.5, 13), (7, 13), (8.5, 12.2), (9, 10.7), (9, 9.6),
           (8.2, 8.1), (7, 7.6), (5.3, 7.6), (3, 8.6)]
    glyphs = (
        (),
        ([(3.5, 5.5), (6.4, 3), (6.4, 13)], [(3.8, 13), (9, 13)]),
        ([(3, 5), (4, 3.5), (5.5, 3), (7, 3), (8.5, 3.8), (9, 5.3),
          (8.6, 6.9), (3, 12.6), (3, 13), (9, 13)],),
        ([(3.3, 4), (4.6, 3.2), (6.5, 3), (8.3, 3.7), (8.8, 5), (8.5, 6.7),
          (7, 7.9), (5.5, 7.9)], [(7, 7.9), (8.6, 8.8), (9, 10.4), (8.5, 12),
          (7, 13), (5.1, 13), (3.1, 12.1)]),
        ([(8, 13), (8, 3), (7, 3), (2.5, 10), (9.5, 10)],),
        ([(8.8, 3), (3.7, 3), (3.3, 7.7), (5.4, 7.1), (7.4, 7.1), (8.7, 8.2),
          (9, 10.4), (8.4, 12), (7, 13), (5, 13), (3, 12)],),
        (six,),
        ([(3, 3), (9, 3), (4.6, 13)],),
        (),
        ([(12 - gx, 16 - gy) for gx, gy in six],),
        ([(3, 5.6), (9, 12.3)], [(9, 5.6), (3, 12.3)]),
    )
    for index, strokes in enumerate(glyphs):
        u, v = glyph_origin(index)
        region = np.s_[v*ss:(v+16)*ss, u*ss:(u+12)*ss]
        x, y = px[region] - u, py[region] - v
        if index == 0:
            sd = np.abs(_sd_round_box(x, y, 6, 8, 3, 5, 2.8))
        elif index == 8:
            sd = np.minimum(np.abs(_sd_round_box(x, y, 6, 5.5, 2.75, 2.5, 2.3)),
                            np.abs(_sd_round_box(x, y, 6, 10.5, 3, 2.5, 2.3)))
        else:
            sd = np.minimum.reduce([_sd_segment(x, y, *a, *b)
                                    for stroke in strokes for a, b in zip(stroke, stroke[1:])])
        outlined(img[region], sd - 1.1, 1.15)


def _camera_icons(img, px, py, ss):
    # 图标为白色蒙版，按当前状态或距离在运行时着色。每个区域独立对齐 4px。
    def tile(u, v, w, h):
        region = np.s_[v*ss:(v+h)*ss, u*ss:(u+w)*ss]
        assert not img[region][:, :, 3].any()
        return img[region], px[region] - u, py[region] - v

    def lines(x, y, *strokes):
        return np.minimum.reduce([_sd_segment(x, y, *a, *b)
                                  for stroke in strokes for a, b in zip(stroke, stroke[1:])])

    def paint(cell, sd):
        _blend_layer(cell, (1.0, 1.0, 1.0), _cov(sd, 0.85))

    # 正视四轴机，远端桨叶略高。中间为飞行相机和镜头。
    cell, x, y = tile(128, 0, 48, 24)
    x = np.abs(x - 24)
    prop = lines(x, y, [(5, 4), (15, 4)], [(10, 5), (10, 8), (5, 12)],
                 [(12, 9), (21, 9)], [(16.5, 10), (16.5, 13), (5, 16)])
    body = np.maximum(_sd_round_box(x, y, 0, 15, 7, 6, 3), -_sd_circle(x, y, 0, 15, 3.9))
    paint(cell, np.minimum.reduce([prop - 1.2, body, _sd_circle(x, y, 0, 15, 1.6)]))

    # 圆圈退出和取景准星。
    cell, x, y = tile(128, 64, 32, 32)
    paint(cell, np.abs(_sd_circle(x, y, 16, 16, 11.2)) - 1.7)
    cell, x, y = tile(224, 32, 32, 32)
    cross = np.minimum(_sd_segment(np.abs(x-16), y, 7, 16, 12, 16),
                       _sd_segment(x, np.abs(y-16), 16, 7, 16, 12))
    cross = np.minimum(cross - 1.1, _sd_circle(x, y, 16, 16, 1.7))
    _blend_layer(cell, (0.02, 0.04, 0.08), _cov(cross - 1.1) * 0.75)
    paint(cell, cross)

    # 水平双箭头、垂直双箭头、米和负号。
    for i in range(2):
        cell, x, y = tile(128 + i*24, 104, 24, 24)
        if i:
            x, y = y, x
        paint(cell, lines(np.abs(x-12), y, [(0, 12), (9, 12)], [(4, 7), (9, 12), (4, 17)]) - 1.2)
    cell, x, y = tile(176, 104, 20, 24)
    paint(cell, lines(x, y, [(4, 17), (4, 9)], [(4, 12), (7, 9), (9, 10), (10, 12), (10, 17)],
                      [(10, 12), (13, 9), (15, 10), (16, 12), (16, 17)]) - 1.15)
    cell, x, y = tile(196, 104, 20, 24)
    paint(cell, _sd_segment(x, y, 5, 12, 15, 12) - 1.35)


def render_atlas_rgba():
    # 4x4 超采样渲染 1024x1024 再下采样到 256x256，保证边缘平滑无锯齿
    ss = 4
    n = 256 * ss
    ys, xs = np.mgrid[0:n, 0:n].astype(np.float64)
    px = (xs + 0.5) / ss
    py = (ys + 0.5) / ss

    img = np.zeros((n, n, 4), dtype=np.float64)

    # ---------- 象限 0 (0..127, 0..127)：专属人物扫描切角菱形战术锁框 ----------
    cx, cy = 64.0, 64.0
    dx, dy = px - cx, py - cy
    ax, ay = np.abs(dx), np.abs(dy)
    # 45° 切角八边形外框（只在四个折角附近保留粗括弧，中心大面积通透不挡脸）
    sd_oct = np.maximum(np.maximum(ax, ay) - 46.0, (ax + ay - 69.0) * 0.70710678)
    # 仅保留四角区域（避开上下左右正中开口）
    corner_mask = np.minimum(ax, ay) > 17.5
    sd_bracket = np.abs(sd_oct) - 2.35
    a_bracket = _cov(sd_bracket, 1.0) * corner_mask.astype(np.float64)
    # 四角外侧柔和暗影描边，确保亮背景/天空下依然清晰可见
    a_bracket_shadow = _cov(np.abs(sd_oct) - 4.0, 1.5) * corner_mask.astype(np.float64) * 0.45
    # 四个正方向内向短刻度线（指向目标人物中心）
    sd_t1 = _sd_segment(px, py, cx - 50.0, cy, cx - 39.0, cy) - 1.55
    sd_t2 = _sd_segment(px, py, cx + 39.0, cy, cx + 50.0, cy) - 1.55
    sd_t3 = _sd_segment(px, py, cx, cy - 50.0, cx, cy - 39.0) - 1.55
    sd_t4 = _sd_segment(px, py, cx, cy + 39.0, cx, cy + 50.0) - 1.55
    sd_ticks = np.minimum(np.minimum(sd_t1, sd_t2), np.minimum(sd_t3, sd_t4))
    a_ticks = _cov(sd_ticks, 0.95)
    a_ticks_sh = _cov(sd_ticks - 1.6, 1.4) * 0.45

    q0_mask = (px >= 6.0) & (px <= 122.0) & (py >= 6.0) & (py <= 122.0)
    _blend_layer(img, (0.04, 0.06, 0.08), np.maximum(a_bracket_shadow, a_ticks_sh) * q0_mask)
    _blend_layer(img, (1.0, 1.0, 1.0), np.maximum(a_bracket, a_ticks) * q0_mask)

    # ---------- 象限 1 (128..255, 0..127)：专属人物剪影中心图标 ----------
    cx1, cy1 = 192.0, 64.0
    # 极简清晰头部 + 圆肩上半身（纯白带微弱深色外描边，与车标完全区分）
    sd_head = _sd_circle(px, py, cx1, cy1 - 15.5, 11.2)
    # 肩部圆弧（上半椭圆截断）
    ex = (px - cx1) / 25.0
    ey = (py - (cy1 + 21.0)) / 21.0
    sd_torso_ell = (np.hypot(ex, ey) - 1.0) * 21.0
    sd_torso = np.maximum(sd_torso_ell, py - (cy1 + 22.0))
    # 颈部微间距切口让头肩轮廓清晰利落
    sd_neck_cut = -(_sd_circle(px, py, cx1, cy1 - 15.5, 14.3))
    sd_torso_clean = np.maximum(sd_torso, sd_neck_cut)
    sd_person = np.minimum(sd_head, sd_torso_clean)
    # 底部细识别横杠（类似人物档案卡微标）
    sd_bar = _sd_round_box(px, py, cx1, cy1 + 31.5, 19.0, 2.3, 1.8)
    sd_icon = np.minimum(sd_person, sd_bar)

    q1_mask = (px >= 136.0) & (px <= 248.0) & (py >= 8.0) & (py <= 120.0)
    _blend_layer(img, (0.04, 0.06, 0.08), _cov(sd_icon - 2.4, 1.6) * 0.50 * q1_mask)
    _blend_layer(img, (1.0, 1.0, 1.0), _cov(sd_icon, 0.95) * q1_mask)

    # ---------- 象限 2 (0..127, 128..255)：三段式科技感分析旋转环 ----------
    cx2, cy2 = 64.0, 192.0
    r2 = np.hypot(px - cx2, py - cy2)
    ang = np.degrees(np.arctan2(py - cy2, px - cx2)) % 360.0
    # 三段 86° 弧线，每段间留 34° 缺口，旋转时动感极强
    in_arc = ((ang >= 12.0) & (ang <= 98.0)) | ((ang >= 132.0) & (ang <= 218.0)) | ((ang >= 252.0) & (ang <= 338.0))
    # 弧段两端圆角平滑处理：用角度平滑过渡
    arc_edge = np.zeros_like(ang)
    for start_a, end_a in ((12.0, 98.0), (132.0, 218.0), (252.0, 338.0)):
        d_in = np.minimum(ang - start_a, end_a - ang)
        arc_edge = np.maximum(arc_edge, np.clip(d_in / 2.8, 0.0, 1.0))
    sd_ring_outer = np.abs(r2 - 47.0) - 2.9
    sd_ring_inner = np.abs(r2 - 38.5) - 1.15
    a_ring = np.maximum(_cov(sd_ring_outer, 1.0) * arc_edge, _cov(sd_ring_inner, 1.0) * arc_edge * 0.65)
    a_ring_sh = _cov(np.abs(r2 - 47.0) - 4.6, 1.5) * arc_edge * 0.42
    q2_mask = (px >= 6.0) & (px <= 122.0) & (py >= 134.0) & (py <= 250.0)
    _blend_layer(img, (0.04, 0.05, 0.07), a_ring_sh * q2_mask)
    _blend_layer(img, (1.0, 1.0, 1.0), a_ring * q2_mask)

    # ---------- 象限 3A (128..255, 128..199)：右下角原厂风格磨砂圆角药丸底板 ----------
    # 胶囊范围中心 (192, 164)，宽 112 高 50，圆角半径 25（完整半圆胶囊）
    q3a_mask = (px >= 130.0) & (px <= 254.0) & (py >= 132.0) & (py <= 196.0)
    sd_pill = _sd_round_box(px, py, 192.0, 164.0, 56.0, 24.5, 24.5)
    # 外阴影 + 深炭灰半透明磨砂底 + 1.5px 柔和玻璃高光细边框
    a_pill_shadow = _cov(sd_pill - 3.0, 3.2) * 0.48 * q3a_mask
    a_pill_fill = _cov(sd_pill, 1.0) * 0.86 * q3a_mask
    a_pill_border = _cov(np.abs(sd_pill + 0.8) - 0.85, 0.9) * 0.42 * q3a_mask
    _blend_layer(img, (0.02, 0.03, 0.04), a_pill_shadow)
    _blend_layer(img, (0.09, 0.11, 0.14), a_pill_fill)
    _blend_layer(img, (0.78, 0.85, 0.92), a_pill_border)

    # ---------- 象限 3B (128..191, 200..255)：原厂风格倾斜电话听筒图标 ----------
    # 中心 (160, 228)，经典圆润倾斜听筒（弧形手柄 + 上下耳麦块 + 右上两条通话小弧波）
    cx3, cy3 = 158.0, 229.0
    # 旋转坐标系 -42° 使听筒呈自然左下-右上倾斜（与真实手机通话图标一致）
    th = math.radians(-42.0)
    ct, st = math.cos(th), math.sin(th)
    lx = (px - cx3) * ct - (py - cy3) * st
    ly = (px - cx3) * st + (py - cy3) * ct
    # 听筒主弧杆：弯曲的窄桥连接两端耳麦
    # 以圆心 (12.0, 0) 半径 17.5 画左侧弧段（ly in [-13, 13], lx < 3）
    rc = np.hypot(lx - 13.5, ly)
    sd_handle = np.maximum(np.abs(rc - 18.0) - 3.4, np.abs(ly) - 13.5)
    sd_handle = np.maximum(sd_handle, lx - 2.0)
    # 上耳麦块与下话筒块（圆角矩形微倾）
    sd_ear_top = _sd_round_box(lx, ly, 1.2, -12.8, 6.2, 4.4, 2.8)
    sd_ear_bot = _sd_round_box(lx, ly, 1.2, 12.8, 6.2, 4.4, 2.8)
    sd_handset = np.minimum(sd_handle, np.minimum(sd_ear_top, sd_ear_bot))
    # 右上两条精致通话信号小圆弧（原坐标系 cx3+7, cy3-7 处，角度 -85°..5°）
    wx, wy = px - (cx3 + 6.0), py - (cy3 - 6.0)
    wr = np.hypot(wx, wy)
    wang = np.degrees(np.arctan2(wy, wx))
    in_wave = (wang >= -80.0) & (wang <= -5.0)
    w_edge = np.clip(np.minimum(wang - (-80.0), (-5.0) - wang) / 6.0, 0.0, 1.0)
    sd_w1 = np.abs(wr - 9.0) - 1.25
    sd_w2 = np.abs(wr - 14.5) - 1.25
    a_waves = np.maximum(_cov(sd_w1, 0.95), _cov(sd_w2, 0.95)) * w_edge * in_wave.astype(np.float64)

    q3b_mask = (px >= 131.0) & (px <= 189.0) & (py >= 202.0) & (py <= 253.0)
    a_phone = np.maximum(_cov(sd_handset, 0.95), a_waves) * q3b_mask
    a_phone_sh = _cov(sd_handset - 1.8, 1.4) * 0.45 * q3b_mask
    _blend_layer(img, (0.02, 0.04, 0.03), a_phone_sh)
    _blend_layer(img, (1.0, 1.0, 1.0), a_phone)

    # 供声波柱与细进度条拉伸。绘制使用内侧 UV，保留滤波边缘。
    q3c_mask = (px >= 192.0) & (px < 216.0) & (py >= 244.0) & (py < 256.0)
    _blend_layer(img, (1.0, 1.0, 1.0), q3c_mask.astype(np.float64))
    _wanted_icons(img, px, py, ss)
    _camera_icons(img, px, py, ss)

    # Box 下采样到 256x256（预乘 Alpha 下采样避免半透明黑边）
    pre = np.empty_like(img)
    pre[:, :, :3] = img[:, :, :3] * img[:, :, 3:4]
    pre[:, :, 3] = img[:, :, 3]
    down = pre.reshape(256, ss, 256, ss, 4).mean(axis=(1, 3))
    out = np.zeros((256, 256, 4), dtype=np.float64)
    a = down[:, :, 3]
    safe = np.where(a > 1e-6, a, 1.0)
    out[:, :, :3] = np.clip(down[:, :, :3] / safe[:, :, None], 0.0, 1.0)
    out[:, :, 3] = np.clip(a, 0.0, 1.0)
    # 飞行准星透明像素保留白色以避免线性滤波产生黑边。
    out[0:32, 224:256, :3] = 1.0
    return np.clip(np.round(out * 255.0), 0, 255).astype(np.uint8)


def _quant_bc7(v):
    best = None
    for p in (0, 1):
        c = np.clip(np.floor((v - p) / 2.0 + 0.5), 0, 127).astype(np.int64)
        e = (c << 1) | p
        err = ((e - np.floor(v + 0.5)) ** 2).sum(1)
        if best is None:
            best = [c, np.full(len(v), p), e, err]
        else:
            m = err < best[3]
            for i, x in enumerate((c, np.full(len(v), p), e, err)):
                best[i] = np.where(m[:, None] if x.ndim == 2 else m, x, best[i])
    return best[0], best[1], best[2]


def encode_bc7_linear_dds(rgba):
    """RGBA (256, 256, 4) uint8 -> 标准 65664 字节线性行优先 BC7 Mode-6 DDS（对齐 owntex.c）。"""
    h, w, _ = rgba.shape
    assert h == 256 and w == 256
    bh, bw = h // 4, w // 4
    px = rgba.reshape(bh, 4, bw, 4, 4).transpose(0, 2, 1, 3, 4).reshape(-1, 16, 4).astype(np.float64)
    mean = px.mean(1)
    d = px - mean[:, None]
    cov = np.einsum("nia,nib->nab", d, d)
    ax = np.tile(np.array([1.0, 1.0, 1.0, 0.25]), (len(px), 1))
    for _ in range(8):
        nx = np.einsum("nab,nb->na", cov, ax)
        m = (nx ** 2).max(1)
        ok = m >= 1e-6
        ax = np.where(ok[:, None], nx / np.sqrt(np.where(ok, m, 1.0))[:, None], ax)
    l2 = (ax ** 2).sum(1)
    t = np.einsum("nia,na->ni", d, ax) / np.where(l2 > 1e-6, l2, 1.0)[:, None]
    tmin, tmax = t.min(1), t.max(1)
    flat = l2 <= 1e-6
    tmin[flat] = tmax[flat] = 0.0
    v0 = np.clip(mean + tmin[:, None] * ax, 0, 255)
    v1 = np.clip(mean + tmax[:, None] * ax, 0, 255)
    c0, p0, e0 = _quant_bc7(v0)
    c1, p1, e1 = _quant_bc7(v1)
    pal = ((64 - _W4)[None, :, None] * e0[:, None, :] + _W4[None, :, None] * e1[:, None, :] + 32) >> 6
    idx = (((px[:, :, None, :] - pal[:, None, :, :]) ** 2).sum(3)).argmin(2)
    sw = (idx[:, 0] & 8) != 0
    c0[sw], c1[sw] = c1[sw].copy(), c0[sw].copy()
    p0[sw], p1[sw] = p1[sw].copy(), p0[sw].copy()
    idx[sw] = 15 - idx[sw]

    header = [0] * 32
    header[0] = 0x20534444  # "DDS "
    header[1] = 124
    header[2] = 0x81007
    header[3] = 256
    header[4] = 256
    header[5] = 65664 - 128  # 65536
    header[6] = 0
    header[7] = 1
    header[19] = 32
    header[20] = 4
    header[21] = 0x20374342  # "BC7 "
    header[27] = 0x1000

    out = bytearray(65664)
    out[:128] = struct.pack("<32I", *header)
    for n in range(len(px)):
        v = 1 << 6
        bit = 7
        for a in range(4):
            v |= int(c0[n, a]) << bit
            bit += 7
            v |= int(c1[n, a]) << bit
            bit += 7
        v |= int(p0[n]) << bit
        v |= int(p1[n]) << (bit + 1)
        bit += 2
        v |= int(idx[n, 0]) << bit
        bit += 3
        for i in range(1, 16):
            v |= int(idx[n, i]) << bit
            bit += 4
        o = 128 + n * 16
        out[o : o + 16] = v.to_bytes(16, "little")
    return bytes(out)


def decode_bc7_linear_dds(dds):
    """自检：将线性 BC7 Mode-6 DDS 解码回 256x256 RGBA。"""
    assert len(dds) == 65664 and dds[:4] == b"DDS "
    out = np.zeros((256, 256, 4), dtype=np.uint8)
    for n in range(4096):
        v = int.from_bytes(dds[128 + n * 16 : 128 + (n + 1) * 16], "little")
        assert (v & 0x7F) == 0x40
        bit = 7
        c = [[0] * 4, [0] * 4]
        for a in range(4):
            c[0][a] = (v >> bit) & 127
            bit += 7
            c[1][a] = (v >> bit) & 127
            bit += 7
        p = [(v >> bit) & 1, (v >> (bit + 1)) & 1]
        bit += 2
        e = [[(c[j][a] << 1) | p[j] for a in range(4)] for j in range(2)]
        ids = [(v >> bit) & 7]
        bit += 3
        for _ in range(15):
            ids.append((v >> bit) & 15)
            bit += 4
        by, bx = divmod(n, 64)
        for i in range(16):
            wt = _W4[ids[i]]
            out[by * 4 + i // 4, bx * 4 + i % 4] = [
                ((64 - wt) * e[0][a] + wt * e[1][a] + 32) >> 6 for a in range(4)
            ]
    return out


def format_header(dds):
    lines = [
        "/* 自动生成：PEO_PS5 256x256 BC7 透明 HUD 图集（65664 字节标准 DDS，tools/gen_hud_atlas.py） */",
        "#pragma once",
        "#include <stdint.h>",
        "",
        "#define PEO_HUD_ATLAS_DDS_SIZE 65664U",
        "",
        "static const uint8_t g_peo_hud_atlas_dds[PEO_HUD_ATLAS_DDS_SIZE] __attribute__((aligned(16))) = {",
    ]
    for i in range(0, len(dds), 16):
        chunk = ", ".join(f"0x{b:02X}" for b in dds[i : i + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    lines.append("")
    return "\n".join(lines)


def main():
    parser = argparse.ArgumentParser(description="生成 256x256 BC7 HUD 图集头文件")
    parser.add_argument("--preview", type=Path, help="可选：保存解码后的 PNG 预览图")
    args = parser.parse_args()

    rgba = render_atlas_rgba()
    dds = encode_bc7_linear_dds(rgba)
    decoded = decode_bc7_linear_dds(dds)
    assert decoded[214, 206].min() > 230  # 星心
    assert decoded[246:254, 194:214].min() > 245  # 声波及进度条拉伸区
    # 镜头贴片周边留出透明空间，防止线性滤波带入相邻图标。
    for u, v, w, h in ((128, 0, 48, 24), (128, 64, 32, 32), (224, 32, 32, 32),
                       (128, 104, 24, 24), (152, 104, 24, 24), (176, 104, 20, 24),
                       (196, 104, 20, 24)):
        cell = decoded[v:v+h, u:u+w]
        assert np.count_nonzero(cell.min(axis=2) > 180) >= (6 if w == 8 else 20), (u, v)
        assert max(cell[[0, -1], :, 3].max(), cell[:, [0, -1], 3].max()) <= 64, (u, v)
    for i in range(11):
        u, v = glyph_origin(i)
        cell = decoded[v:v+16, u:u+12]
        assert np.count_nonzero(cell.min(axis=2) > 190) >= 12, i
        # BC7 Mode 6 在 4x4 内共用色阶，白字黑边附近透明角会有少量残差。
        assert not rgba[v:v+16:15, u:u+12:11, 3].any(), i
        assert cell[::15, ::11, 3].max() <= 64, i
    mae = float(np.abs(rgba.astype(np.float64) - decoded.astype(np.float64)).mean())
    OUT_HEADER.write_text(format_header(dds), encoding="utf-8", newline="\n")
    print(f"已生成 {OUT_HEADER} ({len(dds)} bytes), BC7 往返平均误差 MAE={mae:.2f}/255")

    if args.preview:
        from PIL import Image
        # 铺深蓝灰棋盘格底便于肉眼查验透明边缘
        bg = np.zeros((256, 256, 3), dtype=np.uint8)
        for y in range(256):
            for x in range(256):
                c = 42 if ((x // 8) ^ (y // 8)) & 1 else 28
                bg[y, x] = (c, c + 6, c + 12)
        a = decoded[:, :, 3:4].astype(np.float64) / 255.0
        comp = np.clip(decoded[:, :, :3] * a + bg * (1.0 - a), 0, 255).astype(np.uint8)
        Image.fromarray(comp, "RGB").resize((512, 512), Image.NEAREST).save(args.preview)
        print(f"已保存预览图 {args.preview}")


if __name__ == "__main__":
    main()
