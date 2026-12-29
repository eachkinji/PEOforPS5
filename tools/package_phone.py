"""Stage the single release ELF with the resident and all phone apps embedded."""
import re
from importlib.util import find_spec
from pathlib import Path
import tempfile

if __package__:
    from .phone_bundle import ROOT, verify_bundle
else:
    from phone_bundle import ROOT, verify_bundle

BUILD = ROOT / "build"
VERSION = re.search(r"PEO_VERSION\s+\?= ([^\s]+)", (ROOT / "Makefile").read_text("utf-8"))[1]


def check_hud_assets(program):
    if find_spec("elftools") is not None:
        if __package__:
            from .verify_hud_packs import verify_hud_packs
        else:
            from verify_hud_packs import verify_hud_packs
        verify_hud_packs(program)
    else:
        print("HUD placement check skipped (optional pyelftools not installed)")


def main():
    program = (BUILD / f"PEO_PS5_{VERSION}.elf").read_bytes()
    resident = (BUILD / "peo_resident.elf").read_bytes()
    if not resident.startswith(b"\x7fELF") or resident not in program:
        raise ValueError("loader and resident do not match")
    verify_bundle(program, VERSION)
    check_hud_assets(program)

    target = BUILD / f"PEOforPS5_{VERSION}.elf"
    with tempfile.TemporaryDirectory(dir=BUILD) as staging:
        tmp = Path(staging) / target.name
        tmp.write_bytes(program)
        tmp.replace(target)
    print(target.name)


if __name__ == "__main__":
    main()
