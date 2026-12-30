"""Run host-side tests with a C11 compiler. No game data or console required."""
import os
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]

# Link with only the public header and each module's own dependencies.
EXTRA_SOURCES = {
    "assets/hud_packs_test.c": ["src/loader/hud_packs.c"],
    "assets/hud_stream_test.c": ["src/loader/hud_packs.c"],
    "radio/db_test.c": ["src/radio/radio_db.c"],
    "radio/timeline_test.c": ["src/radio/radio_timeline.c"],
    "radio/vehicle_test.c": ["src/radio/radio_db.c", "src/radio/radio_timeline.c"],
    "fpv/fpv_test.c": ["src/resident/bodycam.c", "src/resident/vehicle_cam.c", "src/resident/police_assignment.c"],
    "pursuit/intercept_test.c": ["src/resident/pursuit_intercept.c", "src/resident/police_assignment.c"],
    "pursuit/roadblock_test.c": ["src/resident/pursuit_roadblock.c"],
    "law/crime_search_test.c": ["src/resident/crime_search.c"],
    "law/crime_traffic_test.c": ["src/resident/crime_traffic.c"],
    "law/crime_reports_test.c": ["src/resident/crime_reports.c"],
    "law/law_dispatch_test.c": ["src/resident/law_dispatch.c"],
    "law/duty_music_test.c": ["src/resident/duty_music.c"],
    "scene/scene_test.c": ["src/resident/mod_callouts.c", "src/resident/duty_evidence.c"],
    "dispatch/callouts_test.c": ["src/resident/duty_evidence.c", "src/resident/duty_dispatch.c"],
    "field/field_test.c": ["src/resident/duty_dispatch.c", "src/resident/duty_evidence.c"],
    "evidence/evidence_test.c": ["src/resident/duty_evidence.c"],
    "arrest/arrest_test.c": ["src/resident/police_assignment.c"],
    "law/law_test.c": ["src/resident/law_dispatch.c", "src/resident/police_assignment.c"],
    "vcpd/dispatch_radio_test.c": ["src/resident/dispatch_radio.c"],
}


def main():
    os.chdir(ROOT)
    cc = shlex.split(os.environ.get("HOST_CC", "clang"))
    files = sorted(Path("tests").glob("*/*_test.c"))
    if sys.argv[1:]:
        files = [p for p in files if p.parent.name in sys.argv[1:]]
    if not files:
        raise SystemExit("No matching tests")
    with tempfile.TemporaryDirectory(dir=ROOT / "build", prefix="test-") as tmp:
        for src in files:
            print(f"Testing {src}", flush=True)
            exe = Path(tmp) / (src.stem + (".exe" if os.name == "nt" else ""))
            flags = ["-std=c11", "-O1", "-UNDEBUG", "-Wall", "-Wextra", "-Wno-unused-parameter",
                     "-Wno-unused-function", "-ffunction-sections", "-fdata-sections",
                     "-Isrc/common", "-Isrc/loader", "-Isrc/resident", "-Isrc/radio"]
            if os.name == "posix":
                flags += ["-D_DEFAULT_SOURCE", "-Wl,--gc-sections", "-lm"]
            extra = EXTRA_SOURCES.get(src.relative_to("tests").as_posix(), ())
            subprocess.run([*cc, str(src), *extra, *flags, "-o", str(exe)], check=True)
            # Keep the simulated phone mailboxes private to this run, including after a failed assertion.
            cwd = ROOT
            if src.parent.name == "phonefiles":
                cwd = Path(tmp)
                (cwd / "build").mkdir(exist_ok=True)
            subprocess.run([str(exe)], check=True, cwd=cwd, timeout=20)
    print(f"PASS ({len(files)} test programs)")


if __name__ == "__main__":
    (ROOT / "build").mkdir(exist_ok=True)
    main()
