#!/usr/bin/env python3
"""Pack the local department insignia as four 2x2 BC7 atlases and a model-key lookup.

Regeneration needs Pillow, numpy, build/kerosene-peds-1021.json and the supplied
GTA6_执法单位警徽 directory. Normal builds use the generated header directly.
"""
import argparse
import csv
import hashlib
import json
import re
from pathlib import Path

import numpy as np
from PIL import Image

if __package__:
    from .gen_hud_atlas import decode_bc7_linear_dds, encode_bc7_linear_dds
else:
    from gen_hud_atlas import decode_bc7_linear_dds, encode_bc7_linear_dds

ROOT = Path(__file__).resolve().parents[1]
ART = ROOT / "GTA6_执法单位警徽"
PEDS = ROOT / "build/kerosene-peds-1021.json"
HEADER = ROOT / "src/resident/bodycam_badges.h"
MODEL = re.compile(r"s_[mf]_x_([a-z]{2})_(police[a-z]+|tactical(?:light|heavy))_[0-9]{2}")

# Keep district order in sync with the PEO_警员身份对照 catalogue. These matches
# are based on model naming, never location, vehicle or the suspect's district.
# Slot 15 is intentionally blank. There is no Capri motorcycle model in 1.0.2.1.
BADGES = (
    ("vc", "VCPD", "蓝金圆徽"),
    ("vb", "VBPD", "银色警徽"),
    ("ha", "HPD", "彩色警徽"),
    ("bv", "BPD", "绿色圆徽"),
    ("ws", "WSPD", "金色圆徽"),
    ("ab", "APD", "盾形车身徽"),
    ("pg", "PGPD", "银色鹰徽"),
    ("ca", "CPD", "制服警徽"),
    ("kl", "KLPD", "圆形局徽"),
    ("wb", "WBPD", "盾形警徽"),
    ("vd", "VDPD", "金色鹰徽"),
    ("lc", "LCSO", "警长星徽"),
    ("kc", "KCSO", "警长星徽"),
    ("mc", "MCSO", "警长星徽"),
    ("lx", "LSO", "警长圆徽"),
)


def model_entries():
    db = json.loads(PEDS.read_text(encoding="utf-8"))
    columns = [field["key"] for field in db["columns"]]
    name_col, key_col = columns.index("name"), columns.index("key")
    regions = {code: i for i, (code, _, _) in enumerate(BADGES)}
    entries, names = {}, set()
    for row in db["rows"]:
        name = row[name_col]
        match = MODEL.fullmatch(name)
        if not match:
            continue
        index = regions[match[1]]
        key = int(row[key_col], 16)
        if name in names or key in entries or not 0 < key < 2**64:
            raise ValueError(f"Invalid or duplicate model {name} {key:#x}")
        entries[key] = (index, name)
        names.add(name)
    if len(entries) != 101 or {index for index, _ in entries.values()} != set(range(15)):
        raise ValueError("Expected 101 district models across all 15 local agencies")
    return entries


def transparent_padding(dds):
    """Pin the transparent endpoint of each perimeter block to alpha 0.

    The HUD encoder fits a shared RGBA line to each 4x4 BC7 block. In a
    multicolored badge this can turn fully transparent padding partly opaque.
    Keep the original palette indices and reset only the clear endpoint.
    """
    data = bytearray(dds)
    for block in range(64 * 64):
        row, col = divmod(block, 64)
        if col % 32 not in (0, 31) and row % 32 not in (0, 31):
            continue
        offset = 128 + block * 16
        bits = int.from_bytes(data[offset:offset+16], "little")
        if bits & 127 != 64:
            raise ValueError("Expected BC7 mode 6")
        # Alpha endpoints occupy bits 49..62. Clear the matching shared
        # precision bit too, otherwise a nominally blank pixel can have A=1.
        low = int(((bits >> 56) & 127) < ((bits >> 49) & 127))
        bits &= ~((127 << (49 + low * 7)) | (1 << (63 + low)))
        data[offset:offset+16] = bits.to_bytes(16, "little")
    return bytes(data)


def encode_badges():
    with (ART / "来源清单.csv").open(encoding="utf-8-sig", newline="") as stream:
        manifest = list(csv.DictReader(stream))
    pages = np.zeros((4, 256, 256, 4), dtype=np.uint8)
    for i, (_, agency, kind) in enumerate(BADGES):
        row, = [r for r in manifest if r["缩写"] == agency and r["图样"] == kind
                and r["透明背景"] == "是" and r["类型"] != "玩家复刻"]
        path = (ART / row["相对路径"]).resolve()
        if not path.is_relative_to(ART.resolve()) or hashlib.sha256(path.read_bytes()).hexdigest() != row["SHA256"]:
            raise ValueError(f"Badge source mismatch for {agency}")
        with Image.open(path) as image:
            if image.mode != "RGBA" or image.getchannel("A").getextrema() != (0, 255):
                raise ValueError(f"Missing transparent alpha for {agency}")
            if agency == "VCPD" and image.size != (640, 640):
                raise ValueError("VCPD requires the 640x640 blue and gold seal")
            # Discard only empty PNG margins. Pillow downsamples RGBA in
            # premultiplied space to preserve the original antialiased edges.
            bounds = image.getchannel("A").getbbox()
            badge = image.crop(bounds)
            badge.thumbnail((120, 120), Image.Resampling.LANCZOS)
            x = i % 2 * 128 + (128 - badge.width) // 2
            y = i // 2 % 2 * 128 + (128 - badge.height) // 2
            pages[i//4, y:y + badge.height, x:x + badge.width] = np.asarray(badge)

    dds = [transparent_padding(encode_bc7_linear_dds(page)) for page in pages]
    decoded = [decode_bc7_linear_dds(data) for data in dds]
    if any(len(data) != 65664 for data in dds) or decoded[3][128:, 128:, 3].any():
        raise ValueError("Invalid BC7 atlas or nonempty reserved tile")
    preview = np.zeros((512, 512, 4), dtype=np.uint8)
    for i, (_, agency, _) in enumerate(BADGES):
        x, y = i % 2 * 128, i // 2 % 2 * 128
        tile = decoded[i//4][y:y+128, x:x+128]
        alpha = tile[:, :, 3]
        if np.count_nonzero(alpha > 127) < 300:
            raise ValueError(f"Empty badge after BC7 conversion for {agency}")
        edges = [0, 1, -2, -1]
        if alpha[:, edges].any() or alpha[edges, :].any():
            raise ValueError(f"Texture bleed at the edge of {agency}")
        x, y = i % 4 * 128, i // 4 * 128
        preview[y:y+128,x:x+128] = tile
    return dds, preview


def header_text(entries, dds):
    lines = [
        "/* Generated by tools/gen_bodycam_badges.py. 128x128 cells, four per page. */",
        "#pragma once",
        "#include <stdint.h>",
        "",
        "static const char bodycam_agencies[16][8] = {",
    ]
    for _, agency, _ in BADGES:
        lines.append(f'    "{agency}",')
    lines += [
        '    ""',
        "};",
        "",
        "/* Model keys can share a low word. Only a full match selects a badge. */",
        "static inline unsigned bodycam_badge_index(uint64_t model) {",
        "    static const struct { uint64_t key; uint8_t index; } badges[] = {",
    ]
    for key, (index, name) in sorted(entries.items()):
        lines.append(f"        {{0x{key:016X}ULL, {index:2d}}}, /* {name} */")
    lines += [
        "    };",
        "    unsigned lo = 0, hi = sizeof(badges) / sizeof(badges[0]);",
        "    while (lo < hi) {",
        "        unsigned mid = (lo + hi) / 2;",
        "        if (badges[mid].key < model) lo = mid + 1;",
        "        else if (badges[mid].key > model) hi = mid;",
        "        else return badges[mid].index;",
        "    }",
        "    return 16U;",
        "}",
        "",
        "static const uint8_t g_peo_badges_dds[4][65664] __attribute__((aligned(16))) = {",
    ]
    for page in dds:
        lines.append("  {")
        for i in range(0, len(page), 24):
            lines.append("    " + ",".join(f"0x{x:02X}" for x in page[i:i+24]) + ",")
        lines.append("  },")
    return "\n".join(lines + ["};", ""])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Compare with the committed header")
    parser.add_argument("--preview", type=Path, help="Save the decoded 512x512 RGBA preview")
    args = parser.parse_args()
    entries = model_entries()
    dds, decoded = encode_badges()
    text = header_text(entries, dds)
    if args.check:
        if HEADER.read_text(encoding="utf-8") != text:
            raise SystemExit("bodycam_badges.h does not match the current catalogue")
    else:
        HEADER.write_text(text, encoding="utf-8", newline="\n")
    if args.preview:
        Image.fromarray(decoded).save(args.preview)
    print(f"PASS {len(entries)} models, {len(BADGES)} source badges, {sum(map(len, dds))} bytes BC7 DDS")


if __name__ == "__main__":
    main()
