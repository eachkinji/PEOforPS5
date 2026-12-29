"""Encode 512px HUD glyphs as BC7 selectors, three bounded transfers per sheet."""
import re

import numpy as np

EDGE = 512
SIDE = 42
GRID = 12
PART = 32768
STRIDE = 3 * PART
BLOCKS = 43 * (EDGE // 4)


def pack_runs(data):
    """Low tag 0..127 means 1..128 literals, high bit means a repeated byte."""
    packed = bytearray()

    def emit_literals(begin, end):
        while begin < end:
            n = min(128, end - begin)
            packed.append(n - 1)
            packed.extend(data[begin:begin+n])
            begin += n

    cursor = 0
    for run in re.finditer(rb"(.)\1{2,}", data, re.DOTALL):
        emit_literals(cursor, run.start())
        cursor = run.start()
        while cursor < run.end():
            n = min(128, run.end() - cursor)
            packed.extend((128 | (n - 1), data[cursor]))
            cursor += n
    emit_literals(cursor, len(data))
    return packed


def pack_sheet(alpha):
    # Match BC7 mode 6 interpolation weights. High opacity samples use the
    # flipped anchor trick at runtime, so every sample keeps its four bits.
    assert alpha.shape == (EDGE, EDGE) and alpha.dtype == np.uint8
    weights = np.array([0,4,9,13,17,21,26,30,34,38,43,47,51,55,60,64], dtype=int)
    levels = (255 * weights + 32) // 64
    lookup = abs(np.arange(256)[:, None] - levels).argmin(axis=1).astype(np.uint8)
    blocks = lookup[alpha].reshape(128,4,128,4).transpose(0,2,1,3).reshape(-1,2)
    pairs = bytes(blocks[:, 0] | (blocks[:, 1] << 4))
    parts = []
    for start in range(0, len(pairs), BLOCKS * 8):
        runs = pack_runs(pairs[start:start + BLOCKS*8])
        if len(runs) + 2 > PART:
            raise ValueError(f"Glyph strip uses {len(runs)+2} of {PART} bytes")
        parts.append((len(runs).to_bytes(2, "little") + runs).ljust(PART, b"\0"))
    assert len(parts) == 3
    return b"".join(parts)


def append_sheet(lines, data):
    # Adjacent byte literals keep compilation of the generated tables cheap.
    assert len(data) == STRIDE
    lines.append("    {")
    for start in range(0, STRIDE, PART):
        chunk = data[start:start+PART]
        end = 2 + int.from_bytes(chunk[:2], "little")
        lines.append("        {")
        for offset in range(0, end, 48):
            fragment = chunk[offset:min(end, offset + 48)]
            lines.append('            "' + "".join(f"\\x{v:02x}" for v in fragment) + '"')
        lines.append("        },")
    lines.append("    },")
