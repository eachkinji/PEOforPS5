"""Exercise the resident image budget without compiling or running game code."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

if __package__:
    from .resident_budget import LIMIT, PAGE_SIZE, require_budget
else:
    from resident_budget import LIMIT, PAGE_SIZE, require_budget


def segment(addr, memsz, *, filesz=0, offset=0, align=1, tag=1):
    return struct.pack("<IIQQQQQQ", tag, 4, offset, addr, addr, filesz, memsz, align)


def image(*segments):
    return struct.pack("<16sHHIQQQIHHHHHH", b"\x7fELF\x02\x01\x01\x09", 3, 62, 1,
                       0, 64, 0, 0, 64, 56, len(segments), 64, 0, 0) + b"".join(segments)


class ResidentBudgetTest(unittest.TestCase):
    def test_maximum_end_counts_bss_and_gaps_not_file_size(self):
        data = image(segment(32768, 1, align=4096), segment(0, 16384, filesz=64),
                     segment(0, 3000000, tag=2))
        self.assertEqual(require_budget(data), 49152)
        self.assertEqual(require_budget(data + bytes(LIMIT)), 49152)

    def test_page_rounding_and_exact_fit(self):
        self.assertEqual((PAGE_SIZE, LIMIT), (16384, 2097152))
        for span, expected in [(1, 16384), (16384, 16384), (16385, 32768),
                               (LIMIT - 1, LIMIT), (LIMIT, LIMIT)]:
            with self.subTest(span=span):
                self.assertEqual(require_budget(image(segment(0, span))), expected)

    def test_oversize_includes_alignment(self):
        with self.assertRaisesRegex(ValueError, "2113536.*2097152.*16384 bytes"):
            require_budget(image(segment(0, LIMIT + 1)))
        with self.assertRaisesRegex(ValueError, "over by 16384 bytes"):
            require_budget(image(segment(0, 4096), segment(LIMIT + 1, 0)))
        # v1.45.1 had only 244 bytes on disk in its last loadable segment.
        data = image(segment(1929216, 455684, filesz=244)) + bytes(244)
        with self.assertRaisesRegex(ValueError, "2392064.*2097152.*294912 bytes"):
            require_budget(data)

    def test_bad_inputs(self):
        valid = image(segment(0, 1000))
        for label, data in [
            ("truncated header", valid[:63]),
            ("wrong endian", valid[:5] + b"\x02" + valid[6:]),
            ("truncated table", valid[:-1]),
            ("empty table", image()),
            ("no loadable content", image(segment(0, 1, tag=2))),
            ("empty segment", image(segment(0, 0))),
            ("file larger than memory", image(segment(0, 3, filesz=4))),
            ("truncated payload", image(segment(0, 10, filesz=10, offset=120))),
            ("overflow", image(segment((1 << 64) - 2, 4))),
            ("misaligned", image(segment(1, 100, align=4096))),
            ("invalid alignment", image(segment(0, 100, align=3))),
        ]:
            with self.subTest(label=label), self.assertRaises(ValueError):
                require_budget(data)

    def test_embedding_rejects_oversize_before_opening_output(self):
        script = Path(__file__).with_name("embed_elf.py")
        with tempfile.TemporaryDirectory() as tmp:
            source, header = Path(tmp) / "input.elf", Path(tmp) / "output.h"
            command = [sys.executable, "-B", str(script), str(source), str(header)]
            source.write_bytes(image(segment(0, 4096)))
            subprocess.run(command, check=True, capture_output=True)
            previous = header.read_bytes()
            self.assertIn(b"g_peo_resident_elf_size = 120U", previous)
            source.write_bytes(image(segment(0, LIMIT + 1)))
            result = subprocess.run(command, capture_output=True)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(b"over by 16384 bytes", result.stderr)
            self.assertEqual(header.read_bytes(), previous)


if __name__ == "__main__":
    unittest.main()
