"""Local cross-build using Zig 0.13's Clang/LLD, without needing WSL or Make.

Use the SDK directories from the documented Linux build, unpacked locally.
No downloads, console connection or execution of PS5 output.
"""
import argparse
from pathlib import Path
import os
import re
import subprocess
import sys

if __package__:
    from .phone_bundle import APPS, generate
else:
    from phone_bundle import APPS, generate

ROOT = Path(__file__).resolve().parents[1]
BUILD = ROOT / "build"
MAKE = (ROOT / "Makefile").read_text("utf-8").replace("\\\n", " ")
VERSION = re.search(r"PEO_VERSION\s+\?= ([^\s]+)", MAKE)[1]


def run(*args, cwd=ROOT):
    subprocess.run([str(x) for x in args], cwd=cwd, check=True)


def sources(group):
    return re.search(r"^" + group + r"_SRCS\s*:=\s*([^\n]+)", MAKE, re.M)[1].split()


def compile_set(out, srcs, flags):
    out.mkdir(parents=True, exist_ok=True)
    objects = []
    for src in srcs:
        obj = out / (Path(src).stem + ".o")
        if obj in objects:
            raise ValueError(f"object name collision: {obj}")
        cxx = (re.search(r"^RADIO_CXXFLAGS\s*:=\s*([^\n]+)", MAKE, re.M)[1].split()
               if Path(src).suffix == ".cpp" else [])
        run(zig, "clang", "-O2", "-Wall", "-Wno-unused-parameter", *flags, *cxx, "-c", src, "-o", obj)
        objects.append(obj)
    return objects


def ps5_elf(output, srcs, cflags, ldflags):
    # Mirrors SDK v0.50 bin/prospero-clang and bin/prospero-lld.
    lib = sdk / "target/lib"
    objs = compile_set(output.parent / (output.stem + "-obj"), srcs, [
        "-target", "x86_64-sie-ps5", "-fvisibility-nodllstorageclass=default",
        "-isysroot", sdk, "-isystem", sdk / "target/include", "-isystem", clang_headers,
        "-fno-stack-protector", "-fno-plt", "-femulated-tls", *cflags])
    run(zig, "ld.lld", "-m", "elf_x86_64", "-pie", "-T", sdk / "ldscripts/elf_x86_64.x",
        "--eh-frame-hdr", "-z", "max-page-size=0x4000", "-mllvm", "-emulated-tls",
        "--hash-style=gnu", "--no-undefined", "-L", lib, "-lc", *objs, *ldflags,
        lib / "crt1.o", *([] if "-lkernel_sys" in ldflags else ["-lkernel_web"]),
        "-lSceLibcInternal", "-lSceNet", "-o", output)
    print(output, output.stat().st_size, flush=True)


def build_peo():
    common = [f'-DPEO_VERSION_STR="{VERSION}"', "-Isrc/common", "-Wextra"]
    resident = BUILD / "peo_resident.elf"
    objs = compile_set(BUILD / "cross-resident", sources("RES"), [
        "-target", "x86_64-unknown-freebsd11", "-isystem", clang_headers,
        "-fPIC", "-fvisibility=hidden", "-ffreestanding", "-fno-builtin", "-fno-stack-protector",
        "-fno-exceptions", "-fno-asynchronous-unwind-tables", "-mno-red-zone",
        "-Isrc/resident", *common])
    run(zig, "ld.lld", "-shared", "-Bsymbolic", "--pack-dyn-relocs=relr",
        "--no-undefined", "-z", "max-page-size=0x1000", "-T", "src/resident/resident.ld",
        *objs, "-o", resident)
    run(sys.executable, "tools/embed_elf.py", resident, BUILD / "peo_resident_embed.h")
    output = BUILD / f"PEO_PS5_{VERSION}.elf"
    ps5_elf(output, sources("LOADER") + sources("RADIO_CXX"),
            [*common, "-Isrc/loader", "-Ibuild"], ["-lpthread", "-lkernel_sys"])
    run(sys.executable, "tools/package_phone.py")


def build_app(name, fb):
    path = ROOT / "phone" / name
    out = path / "build"
    rt = fb / "sdk/runtime"
    os.environ["FRUITBASKET_DIR"] = str(fb)
    os.environ["PEO_VERSION"] = VERSION
    os.environ["PYTHONUTF8"] = "1"
    run(sys.executable, "layout.py", "build", cwd=path)
    cflags = ["-I", rt, "-I", out, "-Iphone/common", "-Isrc/resident", "-Isrc/common",
              "-Wno-unused-function"]
    wraps = (fb / "sdk/kwrap.mk").read_text("utf-8").replace("\\\n", " ")
    funcs = re.search(r"^FB_KWRAP_FNS\s*:=\s*(.+)", wraps, re.M)[1].split()
    lflags = ["--build-id=sha1", *("--wrap=" + f for f in funcs),
              "-lSceSystemService", "-lSceUserService", "-lpthread"]
    ps5_elf(out / (name + ".elf"), [rt / "client.c", rt / "kwrap.c",
            path / "app.c", "phone/common/peo_client.c"], cflags, lflags)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--zig", required=True, type=Path, help="Zig 0.13.0 executable")
    parser.add_argument("--sdk", required=True, type=Path, help="PS5 payload SDK v0.50")
    parser.add_argument("--fruitbasket", required=True, type=Path, help="FruitBasket v0.3.7 repository root")
    parser.add_argument("--phone-only", action="store_true", help="Stop after building all apps and their bundle header")
    args = parser.parse_args()
    zig, sdk = args.zig.resolve(), args.sdk.resolve()
    clang_headers = zig.parent / "lib/include"
    for slug, _ in APPS:
        build_app(slug, args.fruitbasket.resolve())
    print("FruitBasket apps:", generate(VERSION), flush=True)
    if not args.phone_only:
        build_peo()
