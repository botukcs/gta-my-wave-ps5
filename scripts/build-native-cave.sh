#!/bin/sh
set -eu
cd "$(dirname "$0")/../src/radioinject"
gcc -Os -ffreestanding -fpie -fvisibility=hidden -mno-red-zone -fno-asynchronous-unwind-tables -fno-stack-protector -fno-builtin -fno-jump-tables -fno-tree-vectorize -mno-avx -fcf-protection=none -c ri.c -o native.o
ld -T native.ld -o native.elf native.o
objcopy -O binary -j .text native.elf native.bin
python3 -c 'from pathlib import Path; b=Path("native.bin").read_bytes(); Path("../player/native_cave.h").write_text("/* Generated from radioinject/ri.c, VI-Patch authors. */\nstatic const unsigned char native_cave[] = {"+",".join(str(x) for x in b)+"};\n")'
