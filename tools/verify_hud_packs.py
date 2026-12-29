"""Check HUD asset placement in a single unstripped PEO release ELF (pyelftools)."""
import argparse
from io import BytesIO
from pathlib import Path
import sys

from elftools.common.exceptions import ELFError
from elftools.elf.elffile import ELFFile


# Each pack is an array of fixed-size pages in the host executable.
PACKS = {
    "g_peo_hud_atlas_dds": (1, 65664),
    "g_peo_bodycam_overlay_dds": (1, 65664),
    "g_peo_badges_dds": (4, 65664),
    "duty_alpha": (5, 98304),
    "radio_alpha": (25, 98304),
}
GLYPH_TABLES = {"duty_codes": 684 * 2, "radio_codes": 3600 * 2}


def object_data(elf, name):
    symbols = elf.get_section_by_name(".symtab")
    if symbols is None:
        raise ValueError("Missing .symtab, use the unstripped release ELF")
    matches = symbols.get_symbol_by_name(name)
    if not matches:
        return None
    sym = matches[0]
    if len(matches) != 1 or sym["st_info"]["type"] != "STT_OBJECT" or not isinstance(sym["st_shndx"], int):
        raise ValueError(f"Expected one defined object named {name}")
    section = elf.get_section(sym["st_shndx"])
    start = sym["st_value"] - section["sh_addr"]
    end = start + sym["st_size"]
    if section["sh_type"] == "SHT_NOBITS" or not 0 <= start < end <= section["sh_size"]:
        raise ValueError(f"Invalid storage for {name}")
    return section.data()[start:end]


def verify_hud_packs(program):
    host = ELFFile(BytesIO(program))
    data = object_data(host, "g_peo_resident_elf")
    if not data:
        raise ValueError("Missing embedded resident ELF")
    resident = ELFFile(BytesIO(data))
    errors = []
    for name, (pages, size) in PACKS.items():
        if object_data(resident, name) is not None:
            errors.append(f"{name} still present in resident")
        payload = object_data(host, name)
        if payload is None or len(payload) != pages * size:
            errors.append(f"{name} missing or wrong size in host (expected {pages * size} bytes)")
            continue
        # Check individual pages too, so a renamed or split copy can't hide in the resident.
        for index in range(pages):
            page = payload[index * size:(index + 1) * size]
            if page in data or program.count(page) != 1:
                errors.append(f"{name}[{index}] must occur exactly once and only in the host")
    for name, size in GLYPH_TABLES.items():
        if len(object_data(resident, name) or b"") != size:
            errors.append(f"Missing or invalid resident glyph table {name} (expected {size} bytes)")
    if errors:
        raise ValueError("\n".join(errors))
    total = sum(pages * size for pages, size in PACKS.values())
    print(f"PASS {len(PACKS)} HUD packs ({total:,} bytes) in host only, both resident glyph tables intact")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    args = parser.parse_args()
    try:
        verify_hud_packs(args.elf.read_bytes())
    except (OSError, ELFError, ValueError) as exc:
        sys.exit(f"{args.elf}: {exc}")
