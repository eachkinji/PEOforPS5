"""Check the PEO resident ELF's in-memory footprint before packaging."""
import argparse
from pathlib import Path
import struct

PAGE_SIZE = 16 * 1024
LIMIT = 2 * 1024 * 1024
ELF64 = struct.Struct("<16sHHIQQQIHHHHHH")
PHDR = struct.Struct("<IIQQQQQQ")
PT_LOAD = 1


def require_budget(data: bytes) -> int:
    """Return the page-rounded end of the zero-based resident image, including BSS."""
    if len(data) < ELF64.size:
        raise ValueError("Truncated ELF header")
    ident, kind, machine, version, _, table, _, _, size, stride, count, *_ = ELF64.unpack_from(data)
    if (not ident.startswith(b"\x7fELF\x02\x01\x01") or (kind, machine, version) != (3, 62, 1)
            or size != ELF64.size):
        raise ValueError("Expected a little-endian x86-64 ELF64 shared object")
    if (stride != PHDR.size or not 0 < count < 0xffff or table < size
            or table + count * stride > len(data)):
        raise ValueError("Invalid ELF program header table")

    end = 0
    has_content = False
    for i in range(count):
        tag, _, offset, addr, _, filesz, memsz, align = PHDR.unpack_from(data, table + i * stride)
        if tag != PT_LOAD:
            continue
        if filesz > memsz or offset + filesz > len(data) or addr + memsz >= 1 << 64:
            raise ValueError(f"Invalid PT_LOAD bounds at segment {i}")
        if align > 1 and (align & (align - 1) or (addr - offset) % align):
            raise ValueError(f"Invalid PT_LOAD alignment at segment {i}")
        # Gaps occupy space. File padding and non-loadable sections do not.
        end = max(end, addr + memsz)
        has_content |= memsz > 0
    if not has_content:
        raise ValueError("Missing nonempty PT_LOAD segment")
    used = (end + PAGE_SIZE - 1) // PAGE_SIZE * PAGE_SIZE
    if used > LIMIT:
        raise ValueError(f"Resident budget exceeded: {used} bytes after 16 KiB alignment "
                         f"(end {end}, limit {LIMIT}, over by {used - LIMIT} bytes)")
    return used


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    args = parser.parse_args()
    try:
        used = require_budget(args.elf.read_bytes())
    except (OSError, ValueError) as exc:
        parser.error(str(exc))
    print(f"Resident image {used}/{LIMIT} bytes ({LIMIT - used} bytes free)")
