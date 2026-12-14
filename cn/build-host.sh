#!/bin/sh
# Build the NOVA PC simulator (host/sim.c) with the Chinese add-on, for screenshots and frame-time benchmarks.
#
#   sh cn/build-host.sh          -> out/cn/sim(.exe)
#   out/cn/sim out/cn "%60 !home"
#
# Two differences from the plain simulator build (developer/DEVELOPERS.md):
#   * src/feat.c has ARM inline asm ("dmb ish"); the copy built here has those lines removed (upstream untouched).
#   * the camera-only modules (fw.c, g9_*.c, expo.c) are replaced by cn/host/stubs.c.
set -e
cd "$(dirname "$0")/.."
OUT=out/cn; mkdir -p "$OUT"
CC=${CC:-clang}
command -v "$CC" >/dev/null 2>&1 || CC="/c/Program Files/LLVM/bin/clang"
[ -x "$CC" ] || CC="/c/Program Files/LLVM/bin/clang.exe"
[ -x "$CC" ] || { echo "clang not found (set CC=...)"; exit 2; }

# 1. feat.c without the ARM barrier (the host has no dmb)
sed 's/__asm volatile("dmb ish" ::: "memory");//' src/feat.c > "$OUT/feat_host.c"

# 2. the Chinese add-on: cn/src/i18n_renamed.c replaces src/i18n.c (it #includes it under other names), and
#    cn/src/cn_hooks.c defines the public tr()/i18n_*() over it. Without the add-on the plain simulator builds too.
CN=""; I18N=src/i18n.c
if [ -f cn/src/cn.c ]; then
    CN="-DCN_HOST cn/src/cn.c cn/src/cn_hooks.c cn/src/i18n_renamed.c cn/host/pfile.c"; I18N=""
fi

"$CC" -O2 -w -DCUBE_HOST -Icn/src -Isrc -o "$OUT/sim" \
    host/sim.c host/nm_mock.c src/gfx.c src/menu.c src/pages.c "$OUT/feat_host.c" \
    src/looks.c src/assets.c src/lut3d.c src/cube.c src/opengate.c src/ui.c src/can.c \
    src/filmdb.c src/lutc.c src/g9menu.c src/s9menu.c $I18N \
    cn/host/stubs.c $CN
echo "built $OUT/sim  (run: $OUT/sim out/cn \"%60 !home\")"
