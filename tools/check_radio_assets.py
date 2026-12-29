"""Read-only preflight for a local G6SB v1 Radio resource directory.

Checks the target, section layout, CRC, track counts and font directory without
loading the database into memory. No text extraction or console connection.
Format reference: gtavi-ps5-native-subs v1.0.3, src/common/subs_format.h.
"""
import argparse
import configparser
from pathlib import Path
import struct
import zlib

HEADER = struct.Struct("<4sHH4I12s15I")
TRACK = struct.Struct("<BBH5I")
CHANNELS = {1: "radio", 2: "music", 3: "police"}
CHANNEL_BITS = {1: 0x20, 2: 0x40, 3: 0x10}


def require(ok, message):
    if not ok:
        raise ValueError(message)


def inspect_database(path):
    with path.open("rb") as f:
        raw = f.read(HEADER.size)
        require(len(raw) == HEADER.size, "truncated G6SB header")
        (magic, version, header_size, flags, size, checksum, game, title, _build,
         keys, key_at, tracks, track_at, cues, cue_at, metadata, meta_at,
         strings_at, inflated, stored, tolerance, _, _) = HEADER.unpack(raw)
        require((magic, version, header_size) == (b"G6SB", 1, HEADER.size), "expected G6SB v1")
        require(title == b"PPSA38500\0\0\0" and game == 0x01002001, "wrong title or game version")
        require(size == path.stat().st_size, "database size mismatch")
        require(flags & 3 in (1, 2) and tolerance <= 1000, "invalid script or tolerance")
        require(not flags & 8, "compressed strings unsupported, use subs.raw.bin")
        require(0 < stored == inflated <= 64 * 1024 * 1024, "invalid string pool size")
        end = header_size
        for start, length in ((key_at, keys * 16), (track_at, tracks * TRACK.size),
                              (cue_at, cues * 20), (meta_at, metadata * 24), (strings_at, stored)):
            require(start % 4 == 0 and end <= start and start + length <= size,
                    "overlapping, misaligned or out-of-range database section")
            end = start + length
        crc = 0
        while block := f.read(128 * 1024):
            crc = zlib.crc32(block, crc)
        require(crc == checksum, "database CRC mismatch")
        for offset in (strings_at, strings_at + stored - 1):
            f.seek(offset)
            require(f.read(1) == b"\0", "invalid string pool boundary")
        counts = dict.fromkeys(CHANNELS.values(), 0)
        f.seek(track_at)
        for first in range(0, tracks, 4096):
            n = min(4096, tracks - first) * TRACK.size
            block = f.read(n)
            require(len(block) == n, "truncated track table")
            for ch, _, count, start, _, name, detail, police in TRACK.iter_unpack(block):
                require(ch in CHANNELS, "unknown channel")
                require(start + count <= cues and max(name, detail) < stored,
                        "track references an invalid cue or string")
                require(police == 0xffffffff or police < metadata, "invalid police record index")
                counts[CHANNELS[ch]] += 1
        for ch, key in CHANNELS.items():
            require(bool(counts[key]) == bool(flags & CHANNEL_BITS[ch]), "channel flags disagree with tracks")
        return dict(size=size, crc=f"{checksum:08X}", script="hans" if flags & 1 else "hant",
                    tracks=counts, cues=cues, police_records=metadata)


def inspect_font(path):
    size = path.stat().st_size
    with path.open("rb") as f:
        header = f.read(12)
        require(len(header) == 12 and header[:4] in (b"OTTO", b"\x00\x01\x00\x00"),
                "expected OpenType or TrueType font")
        n = int.from_bytes(header[4:6], "big")
        require(12 + 16 * n <= size, "truncated font directory")
        tags = set()
        for _ in range(n):
            tag, _, offset, length = struct.unpack(">4sIII", f.read(16))
            require(12 + 16 * n <= offset and offset + length <= size, "invalid font table bounds")
            if length:
                tags.add(tag)
        require({b"cmap", b"head", b"maxp"} <= tags, "missing required font tables")
    return size


def config_notes(path, script):
    if not path.exists():
        return ["config.ini absent, use defaults"]
    cfg = configparser.ConfigParser(interpolation=None, inline_comment_prefixes=(";", "#"))
    cfg.read_string(path.read_text(encoding="utf-8-sig"))
    notes = []
    for section, key, allowed, aliases in (
        ("text", "mode", ("bilingual", "zh", "src"), {"zh_only": "zh", "src_only": "src"}),
        ("hdr", "output", ("auto", "sdr", "hdr"), {"hdr10": "hdr"}),
    ):
        value = cfg.get(section, key, fallback=allowed[0]).lower()
        if value in aliases:
            notes.append(f"[{section}] {key}: {value} -> {aliases[value]} on import")
        elif value not in allowed:
            notes.append(f"[{section}] {key}: unsupported value, use {allowed[0]}")
    if cfg.get("text", "script", fallback="hans").lower() != script:
        notes.append(f"[text] script does not match database ({script})")
    return notes


def main():
    cli = argparse.ArgumentParser(description=__doc__)
    cli.add_argument("directory", type=Path, help="folder containing subs.raw.bin and font.otf")
    root = cli.parse_args().directory
    try:
        db = inspect_database(root / "subs.raw.bin")
        font = inspect_font(root / "font.otf")
        notes = config_notes(root / "config.ini", db["script"])
    except (OSError, ValueError, configparser.Error, struct.error) as error:
        cli.error(str(error))
    print(f"G6SB v1 PPSA38500 01.002.001 {db['script']}   bytes={db['size']} CRC32={db['crc']}")
    print("Tracks:", " ".join(f"{k}={v}" for k, v in db["tracks"].items()))
    print(f"Cues={db['cues']} police_records={db['police_records']} font_bytes={font}")
    for note in notes:
        print("NOTE", note)


if __name__ == "__main__":
    main()
