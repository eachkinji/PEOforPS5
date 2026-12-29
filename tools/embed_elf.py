#!/usr/bin/env python3
"""将编译好的驻留模块 peo_resident.elf 转换为 C 字节数组头文件供宿主 Loader 嵌入。"""
from pathlib import Path
import sys

if __package__:
    from .resident_budget import LIMIT, require_budget
else:
    from resident_budget import LIMIT, require_budget

def main():
    if len(sys.argv) != 3:
        print('Usage: embed_elf.py <input.elf> <output.h>')
        sys.exit(1)
    inp, outp = sys.argv[1], sys.argv[2]
    try:
        data = Path(inp).read_bytes()
        used = require_budget(data)
    except (OSError, ValueError) as exc:
        sys.exit(f"{inp}: {exc}")
    print(f"Resident image {used}/{LIMIT} bytes ({LIMIT - used} bytes free)")
    Path(outp).parent.mkdir(parents=True, exist_ok=True)
    with open(outp, 'w', encoding='utf-8', newline='\n') as f:
        f.write('/* 自动生成：内嵌驻留模块二进制 */\n#pragma once\n#include <stdint.h>\n#include <stddef.h>\n\n')
        f.write(f'static const size_t g_peo_resident_elf_size = {len(data)}U;\n')
        f.write('static const uint8_t g_peo_resident_elf[] __attribute__((aligned(16))) = {\n')
        for i in range(0, len(data), 16):
            chunk = data[i:i+16]
            f.write('  ' + ', '.join(f'0x{b:02x}' for b in chunk) + ',\n')
        f.write('};\n')
    print(f'Embedded {inp} ({len(data)} bytes) -> {outp}')

if __name__ == '__main__':
    main()
