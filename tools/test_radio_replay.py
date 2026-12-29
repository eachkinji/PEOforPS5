"""Build and run the offline dispatch replay with a local G6SB v1 database."""
import argparse
import os
from pathlib import Path
import shlex
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("database", type=Path, help="Local simplified Chinese v1.0.3 subs.raw.bin")
    db = parser.parse_args().database.resolve()
    if not db.is_file():
        parser.error("Specify an existing subs.raw.bin file")
    cc = shlex.split(os.environ.get("HOST_CC", "clang"))
    cxx = shlex.split(os.environ.get("HOST_CXX", "")) or cc
    flags = ["-O1", "-UNDEBUG", "-Wall", "-Wextra", "-Isrc/common", "-Isrc/radio"]
    (ROOT / "build").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="dispatch-") as tmp:
        obj = []
        for name in ("radio_db", "radio_timeline"):
            target = Path(tmp) / (name + ".o")
            subprocess.run([*cc, "-std=c11", *flags, "-c", f"src/radio/{name}.c",
                            "-o", target], check=True, cwd=ROOT)
            obj.append(target)
        exe = Path(tmp) / ("replay.exe" if os.name == "nt" else "replay")
        subprocess.run([*cxx, "-std=c++17", "-fno-exceptions", "-fno-rtti", *flags,
                        "tests/radio/dispatch_replay.cpp", "src/radio/rage_tracker.cpp",
                        "src/radio/radio_tracker.cpp", *obj, "-o", exe], check=True, cwd=ROOT)
        subprocess.run([exe, db], check=True, cwd=tmp, timeout=60)


if __name__ == "__main__":
    main()
