#!/bin/sh
# Build NOVA for the camera with the Chinese add-on.
#
#   sh cn/build-cn.sh              -> out/cn/cam/GX80LDR_nova.BIN  (firmware 1.2, release) + out/cn/cam/test/
#   FW=13 sh cn/build-cn.sh        -> out/cn/cam13/GX80LDR_nova.BIN (firmware 1.3, release) + out/cn/cam13/test/
#   FLAVOUR=test sh cn/build-cn.sh -> only the test flavour
#
# Upstream is not edited. The module list, the test symbols and the compiler flags are read out of ../build.sh so the
# two builds cannot drift apart, and the only difference is the substitution of three files for one:
#
#   src/i18n.c            -> cn/src/i18n_renamed.c   the same file, #included with its public symbols renamed to real_*
#                            cn/src/cn_hooks.c       the public tr()/i18n_*() over both implementations
#                            cn/src/cn.c             the Chinese engine
#
# FW=13 needs the rewritten tree that ../build.sh produces (tools/port13/mkv13.py relocates every firmware address, and
# needs the decrypted firmware images for it). This script generates it when it is missing, then compiles inside it with
# SDK=sdk13, because the v1.3 build must see the rewritten src/ and sdk13/gx80.h -- including through
# cn/src/i18n_renamed.c, which #includes ../../src/i18n.c by relative path. That is also why cn/ is copied into the tree.
#
# Only the SD-boot payload (a:\GX80LDR.BIN, linked at 0x800000) is produced. The other link base build.sh knows,
# 0x80c000, leaves _end at 0x908a00 -- 7.7 KB below the warm-restart journal -- and the add-on costs 12.8 KB, so that
# flavour does not link with Chinese in it. It is the same 7.7 KB that limits NOVALANG.BIN there, so translations were
# never roomy in it either; the payload has ~50 KB and is what the camera actually boots.
#
# No decrypted firmware is needed for FW=12, and nothing outside out/cn/ is written.
set -e
cd "$(dirname "$0")/.."
DEVDIR=$PWD; B=$DEVDIR/build.sh
FW=${FW:-12}; FLAVOUR=${FLAVOUR:-both}

if [ "$FW" = 13 ]; then
    SDK=sdk13; ROOT=$DEVDIR/out/v13/tree; OUT=$DEVDIR/out/cn/cam13
    if [ ! -f "$ROOT/src/i18n.c" ]; then
        echo "FW=13: no rewritten tree yet, generating it (this needs the decrypted firmware images)"
        PY=${PY:-py -3} GX80_ROOT=${GX80_ROOT:-$DEVDIR/../../gx85-prime/research} FW=13 sh $B
    fi
    rm -rf "$ROOT/cn"; cp -r "$DEVDIR/cn" "$ROOT/cn"     # so i18n_renamed.c picks up the rewritten src/i18n.c
else
    SDK=sdk; ROOT=$DEVDIR; OUT=$DEVDIR/out/cn/cam
fi
FWDEF="-DNOVA_FW=$FW"
mkdir -p "$OUT" "$OUT/test"

# clang/ld.lld/llvm-objcopy are not always on PATH (on Windows they usually are not)
for t in clang ld.lld llvm-objcopy llvm-nm; do
    command -v $t >/dev/null 2>&1 && continue
    for d in "/c/Program Files/LLVM/bin" "/usr/lib/llvm/bin" "/usr/local/opt/llvm/bin"; do
        [ -x "$d/$t.exe" ] && PATH="$d:$PATH" && export PATH && continue
        [ -x "$d/$t" ] && PATH="$d:$PATH" && export PATH && continue
    done
    command -v $t >/dev/null 2>&1 || { echo "$t not found (install LLVM or put it on PATH)"; exit 2; }
done

# everything below is read out of build.sh so that the two builds stay in step
LIST=$(sed -n 's/.*LIST="\(.*\)"$/\1/p' $B | head -1)
S9MODS=$(sed -n 's/.*LIST="\$LIST \(.*\)".*/\1/p' $B | head -1)          # the S9 modules build.sh appends
LIST="$LIST $(echo $S9MODS | sed 's/s9menu//')"   # b167: the S9 menu is gone for good -- s9menu.c is not compiled and
                                                   # the four files that used to route to it get -DNOVA_NO_S9, so they see
                                                   # the no-op stubs in s9menu.h instead. natmenu stays in the list because
                                                   # cn.c calls nm_language(); --gc-sections keeps that one function and
                                                   # drops the rest of the module, so it costs bytes, not 4.2 KB.
LIST=$(echo "$LIST" | tr -s ' ' '\n' | grep -vx theme2 | tr '\n' ' ')
                                                   # b168: theme2 is dead -- "Camera menu theme" went away in b157 and
                                                   # cfg_parse() forces cam_accent = 0, so p_theme() was only ever called
                                                   # with 0. Dropping it frees 4,360 .text + 14,612 .bss + its 120 KiB
                                                   # pool in the FAR region.
TESTSYMS=$(sed -n 's/^TESTSYMS="\(.*\)"$/\1/p' $B)
CF=$(sed -n 's/^CF="\(.*\)"$/\1/p' $B)
[ -n "$LIST" ] && [ -n "$CF" ] || { echo "cannot read LIST/CF out of $B"; exit 2; }
eval "CF=\"$CF\""                                  # expand $SDK / $FWDEF inside the copied flags
LIST=$(echo "$LIST" | sed 's/ i18n//')             # src/i18n.c is compiled through cn/src/i18n_renamed.c instead
CN="cn/src/cn.c cn/src/cn_hooks.c cn/src/i18n_renamed.c"

cd "$ROOT"
one() {   # $1 = flavour (release|test), $2 = output dir
    T=$(mktemp -d -p .); FX=""; LU=""
    if [ "$1" = test ]; then FX="-DNOVA_TEST"; for s in $TESTSYMS; do LU="$LU -u $s"; done; fi
    for f in $LIST; do X=""; case $f in natmenu) X="-Os";; fw|menu|pages|feat) X="-DNOVA_NO_S9";; splash|shutsnd) X="-DNOVA_NO_THEME2";; esac
        clang $CF $FX $X -c src/$f.c -o $T/$f.o & done
    for f in $CN;    do clang $CF $FX -Os -c $f -o $T/$(basename $f .c).o & done
    wait
    clang $CF $FX -c src/tramp.S -o $T/tramp.o
    clang $CF $FX -DNOVA_NO_S9 -DNOVA_PAYLOAD -c src/fw.c -o $T/fw.o   # b167: also without the S9 menu
    ld.lld -T nova_payload.ld --gc-sections -Map=$OUT/novap.map $LU $T/*.o -o $T/novap.elf
    if llvm-nm -u $T/novap.elf | grep -q .; then echo "UNDEFINED SYMBOLS ($1):"; llvm-nm -u $T/novap.elf; rm -rf $T; exit 1; fi
    llvm-objcopy -O binary $T/novap.elf $2/GX80LDR_nova.BIN; llvm-nm $T/novap.elf | sort > $2/nova_payload.sym
    rm -rf $T
    END=$(grep ' _end$' $2/nova_payload.sym | cut -c1-8)
    FREE=$((0x90a800 - 0x$END))
    echo "fw$FW $1: $(stat -c %s $2/GX80LDR_nova.BIN) B GX80LDR_nova.BIN; _end 0x$END, $FREE B of free RAM for the glyph cache"
    [ "$FREE" -ge 20480 ] || echo "     WARNING: only $FREE B free; the engine wants ~20 KB of glyph arena to stay quiet"
}

[ "$FLAVOUR" = test ] || one release "$OUT"
[ "$FLAVOUR" = release ] || one test "$OUT/test"
