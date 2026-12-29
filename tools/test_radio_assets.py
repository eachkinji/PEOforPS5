"""Small synthetic fixtures for the Radio resource preflight. No game data needed."""
from pathlib import Path
import struct
import tempfile
import unittest
import zlib

if __package__:
    from . import check_radio_assets as check
else:
    import check_radio_assets as check


def database(*, flags=0x75, target=0x01002001, track_at=144, bad_cue=False):
    # Three track records, one blank cue, an empty string, no police metadata.
    body = bytearray(3 * 16)
    for ch in (1, 2, 3):
        body += struct.pack("<BBH5I", ch, 0, 2 if bad_cue else 1, 0, 500, 0, 0, 0xffffffff)
    body += bytes(20 + 4)
    return check.HEADER.pack(b"G6SB", 1, 96, flags, 96 + len(body), zlib.crc32(body),
                             target, b"PPSA38500", 0, 3, 96, 3, track_at, 1, 216,
                             0, 236, 236, 4, 4, 4, 0, 0) + body


class RadioAssetsTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.db = self.root / "subs.raw.bin"

    def test_channels(self):
        self.db.write_bytes(database())
        result = check.inspect_database(self.db)
        self.assertEqual(result["tracks"], {"radio": 1, "music": 1, "police": 1})
        self.assertEqual(result["script"], "hans")

    def test_failures(self):
        for cause, payload in [
            ("truncated", database()[:80]), ("size mismatch", database()[:-4]),
            ("CRC", database()[:-1] + b"1"), ("version", database(target=1)),
            ("compressed", database(flags=0x7d)), ("channel flags", database(flags=0x15)),
            ("overlapping", database(track_at=96)), ("invalid cue", database(bad_cue=True)),
        ]:
            with self.subTest(cause=cause):
                self.db.write_bytes(payload)
                with self.assertRaisesRegex(ValueError, cause):
                    check.inspect_database(self.db)

    def test_font_bounds(self):
        font = self.root / "font.otf"
        data = b"OTTO\x00\x03" + bytes(6) + b"".join(
            struct.pack(">4sIII", tag, 0, 60 + i * 4, 4)
            for i, tag in enumerate((b"head", b"cmap", b"maxp"))) + bytes(12)
        font.write_bytes(data)
        self.assertEqual(check.inspect_font(font), 72)
        font.write_bytes(data[:-4])
        with self.assertRaisesRegex(ValueError, "bounds"):
            check.inspect_font(font)

    def test_config_is_read_only(self):
        path = self.root / "config.ini"
        self.assertTrue(check.config_notes(path, "hans"))
        self.assertFalse(path.exists())
        for mode, normalized in (("zh_only", "zh"), ("src_only", "src")):
            text = f"[text]\nmode={mode}\nscript=hant\n[hdr]\noutput=hdr10\n"
            path.write_bytes(text.encode())
            notes = check.config_notes(path, "hans")
            self.assertEqual(len(notes), 3)
            self.assertIn(f"-> {normalized} ", notes[0])
            self.assertIn("-> hdr ", notes[1])
            self.assertIn("script", notes[2])
            self.assertEqual(path.read_bytes(), text.encode())
        path.write_text("[text]\nmode=zh\n[hdr]\noutput=hdr\n", encoding="utf-8")
        self.assertEqual(check.config_notes(path, "hans"), [])


if __name__ == "__main__":
    unittest.main()
