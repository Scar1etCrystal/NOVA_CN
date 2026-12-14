#!/bin/sh
# Build the emulator image of mod/src/hud.c (the integrated HUD, linked at 0x880000) with the exact NOVA compiler flags.
# Adapted from tmp/dayHUD/test/build.sh.  Then: ../../../.venv/bin/python emu_hud.py
set -e; cd "$(dirname "$0")"; SDK=${SDK:-../../sdk}; T=$(mktemp -d -p .)
CF="--target=armv7a-none-eabi -mthumb -mcpu=cortex-a7 -mfloat-abi=soft -O3 -ffreestanding -fno-builtin -nostdlib -fno-unwind-tables -fno-asynchronous-unwind-tables -fno-pic -mno-unaligned-access -ffunction-sections -fdata-sections -I$SDK -I../../src -Wall -Wno-misleading-indentation -Wno-parentheses -Wno-unused-function"
clang $CF -c ../../src/hud.c -o $T/hud.o; clang $CF -c ../../src/disp.c -o $T/disp.o; clang $CF -c stub.c -o $T/stub.o   # night 4: + disp.c (swap funnel)
printf 'ENTRY(test_entry)\nSECTIONS { . = 0x880000; .text : { *(.text.entry) *(.text*) *(.rodata*) } .data : { *(.data*) } .bss : { __bss_start = .; *(.bss*) *(COMMON) __bss_end = .; } }\n' > $T/t.ld
ld.lld -T $T/t.ld $T/hud.o $T/disp.o $T/stub.o -o hudtest.elf
llvm-objcopy -O binary hudtest.elf hudtest.bin; llvm-nm hudtest.elf | sort > hudtest.sym; rm -rf $T
if llvm-nm -u hudtest.elf | grep -q .; then echo UNDEFINED; llvm-nm -u hudtest.elf; exit 1; fi
ls -l hudtest.bin | awk '{print $5" bytes"}'
