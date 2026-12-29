"""Exercise the packaging tool on inert test bytes, with no SDK or console."""
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

if __package__:
    from . import package_phone, phone_bundle as bundle
else:
    import package_phone
    import phone_bundle as bundle


VERSION = "v1.5.34"
SLUGS = ["vcpd911", "didihit", "peofpv", "peobodycam", "peoradio"]
ELF = b"\x7fELF\x02\x01\x01".ljust(18, b"\0") + b"\x3e\0".ljust(46, b"\0")


class BundleTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        root = Path(tmp.name)
        override = patch.object(bundle, "ROOT", root)
        override.start()
        self.addCleanup(override.stop)
        self.parts = {}
        for index, (slug, name) in enumerate(bundle.APPS):
            folder = root / "phone" / slug / "build"
            folder.mkdir(parents=True)
            fields = dict(name=name, slug=slug, author="eachkinji", version=VERSION.lstrip("v"), sdk=bundle.SDK,
                          fruitbasket=bundle.SDK, game=bundle.GAME)
            parts = {
                "manifest": json.dumps(fields, ensure_ascii=False).encode(),
                "icon": bytes([index + 1]) * 16384,
                "program": ELF + f"/data/fruitbasket/apps/{slug}/".encode() +
                           b"\0".join(s.encode() for s in fields.values()) + b"\0",
            }
            for kind, file in zip(parts, ("app.json", "icon.bc7", slug + ".elf")):
                (folder / file).write_bytes(parts[kind])
                self.parts[f"peo_{slug}_{kind}"] = parts[kind]
            (folder / f"install-{slug}.elf").write_bytes(b"UNUSED")
        self.folder = root / "phone/didihit/build"

    def test_build_list(self):
        names = subprocess.check_output([sys.executable, bundle.__file__, "--list"], text=True).split()
        self.assertEqual(names, SLUGS)
        self.assertEqual(dict(bundle.APPS)["peofpv"], "FPV 无人机")
        self.assertEqual(dict(bundle.APPS)["peobodycam"], "执法记录仪")
        self.assertEqual(dict(bundle.APPS)["peoradio"], "Radio")

    def test_roundtrip_and_missing_part(self):
        path = bundle.generate(VERSION)
        data = path.read_text("ascii")
        self.assertIn('#include "phone_install.h"', data)
        self.assertIn("static const PeoPhonePackage peo_apps[]", data)
        self.assertEqual(re.findall(r'\.slug = "([^"]+)"', data), SLUGS)
        self.assertEqual(data.count('.version = "1.5.34"'), len(SLUGS))
        arrays = re.findall(r"unsigned char (\w+)\[\] = \{([^}]+)\}", data)
        decoded = {k: bytes(map(int, re.findall("[0-9]+", v))) for k, v in arrays}
        self.assertEqual(decoded, self.parts)
        package = ELF + b"".join(decoded.values())
        bundle.verify_bundle(package, VERSION)
        for key, part in decoded.items():
            with self.subTest(key=key), self.assertRaises(ValueError):
                bundle.verify_bundle(package.replace(part, b"broken"), VERSION)

    def test_incremental_and_failed_generation(self):
        path = bundle.generate(VERSION)
        os.utime(path, (1_600_000_000, 1_600_000_000))
        modified = path.stat().st_mtime_ns
        bundle.generate(VERSION)
        self.assertEqual(path.stat().st_mtime_ns, modified)
        icon = self.folder / "icon.bc7"
        icon.write_bytes(b"B" * 16384)
        bundle.generate(VERSION)
        self.assertNotEqual(path.stat().st_mtime_ns, modified)
        original = path.read_bytes()
        icon.write_bytes(b"truncated")
        with self.assertRaisesRegex(ValueError, "icon"):
            bundle.generate(VERSION)
        self.assertEqual(path.read_bytes(), original)

    def test_invalid_manifest_and_encoding(self):
        path = self.folder / "app.json"
        initial = json.loads(path.read_bytes())
        for key in ("name", "slug", "author", "version", "sdk", "fruitbasket", "game", "kind"):
            path.write_text(json.dumps({**initial, key: "wrong"}, ensure_ascii=False), "utf-8")
            with self.subTest(key=key), self.assertRaises(ValueError):
                bundle.generate(VERSION)
        path.write_text(json.dumps(initial, ensure_ascii=True), "utf-8")
        with self.assertRaisesRegex(ValueError, "UTF-8"):
            bundle.generate(VERSION)

    def test_bad_elf_and_swapped_apps(self):
        path = self.folder / "didihit.elf"
        good = path.read_bytes()
        for bad in (good[:32], good.replace(b"\x3e\0", b"\xb7\0"), good + b".fruitbasket\0",
                    self.parts["peo_vcpd911_program"], good.replace(b"1.5.34", b"1.5.340")):
            path.write_bytes(bad)
            with self.assertRaises(ValueError):
                bundle.generate(VERSION)

    def test_camera_packages_are_independent(self):
        for app, other in (("peofpv", "peobodycam"), ("peobodycam", "peofpv")):
            folder = bundle.ROOT / "phone" / app / "build"
            for part, file in (("manifest", "app.json"), ("program", app + ".elf")):
                path = folder / file
                path.write_bytes(self.parts[f"peo_{other}_{part}"])
                with self.subTest(app=app, part=part), self.assertRaisesRegex(ValueError, app):
                    bundle.generate(VERSION)
                path.write_bytes(self.parts[f"peo_{app}_{part}"])

    def test_vcpd_name_and_legacy_slug(self):
        folder = bundle.ROOT / "phone" / "vcpd911" / "build"
        manifest = folder / "app.json"
        info = json.loads(manifest.read_bytes())
        self.assertEqual((info["name"], info["slug"]), ("VCPD", "vcpd911"))
        manifest.write_text(json.dumps({**info, "name": "VCPD 911"}), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "expected name"):
            bundle.generate(VERSION)
        manifest.write_bytes(self.parts["peo_vcpd911_manifest"])
        program = self.parts["peo_vcpd911_program"]
        (folder / "vcpd911.elf").write_bytes(program.replace(b"VCPD\0", b"VCPD 911\0"))
        with self.assertRaisesRegex(ValueError, "application marker"):
            bundle.generate(VERSION)

    def test_release_only_stages_the_complete_program(self):
        build = bundle.ROOT / "build"
        build.mkdir()
        program = build / f"PEO_PS5_{VERSION}.elf"
        resident = ELF + b"resident"
        (build / "peo_resident.elf").write_bytes(resident)
        target = build / f"PEOforPS5_{VERSION}.elf"
        with patch.multiple(package_phone, BUILD=build, VERSION=VERSION):
            program.write_bytes(ELF + resident)
            with self.assertRaisesRegex(ValueError, "missing or stale"):
                package_phone.main()
            self.assertFalse(target.exists())

            program.write_bytes(ELF + resident + b"".join(self.parts.values()))
            before = set(build.iterdir())
            # Inert fixture bytes do not contain a symbol table. Check the
            # staging boundary on both outcomes of the real ELF inspection.
            with patch.object(package_phone, "check_hud_assets", side_effect=ValueError("HUD packs")):
                with self.assertRaisesRegex(ValueError, "HUD packs"):
                    package_phone.main()
            self.assertFalse(target.exists())
            with patch("builtins.print"), patch.object(package_phone, "check_hud_assets") as check:
                package_phone.main()
                check.assert_called_once_with(program.read_bytes())
            self.assertEqual(set(build.iterdir()) - before, {target})
            self.assertEqual(target.read_bytes(), program.read_bytes())

            (build / "peo_resident.elf").write_bytes(ELF + b"other")
            with self.assertRaisesRegex(ValueError, "resident"):
                package_phone.main()
            self.assertEqual(target.read_bytes(), program.read_bytes())


if __name__ == "__main__":
    unittest.main()
