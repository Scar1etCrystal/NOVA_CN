# AGENTS.md — AI Coding Agent Onboarding Guide for NOVA_CN

This repository contains the **Lumix GX85 / GX80 NOVA Chinese Custom Firmware** payload source code (excluding the camera flasher/installer and excluding copyrighted Panasonic decrypted firmware binaries). Follow the rules, build commands, and hardware invariants below when modifying or extending this codebase.

---

## 1. Critical Build Rules (Read First)

1. **Always use `cn/build-map.sh`, NEVER `cn/build-cn.sh`** for Chinese firmware builds:
   - `cn/build-map.sh` strips legacy `s9menu` and `theme2` modules and passes `-DNOVA_NO_S9` and `-DNOVA_NO_THEME2`.
   - Passing `-DNOVA_NO_THEME2` is **mandatory**: it frees 120 KiB in `.far` (`0x7dd300..0x800000`) for `shutsnd_pcm` (86 KiB in `src/shutsnd.c`) and `splash_buf` (38 KiB in `src/splash.c`).
   - Compiling with `cn/build-cn.sh` (which omits `-DNOVA_NO_THEME2` and includes `s9menu`/`theme2`) will overflow `_end` past `0x90a800` and fail `ld.lld` link assertions.
2. **Release build commands (v1.2 & v1.3)**:
   ```bash
   # v1.2 payload -> out/cn/cam/GX80LDR_nova.BIN (deploy as a:\NOVA12.BIN)
   FLAVOUR=release sh cn/build-map.sh

   # v1.3 payload -> out/cn/cam13/GX80LDR_nova.BIN (deploy as a:\NOVA13.BIN)
   # Requires GX80_ROOT pointing to a directory containing decrypted_v12/program.plaintext.bin
   # and decrypted_v13/program.plaintext.bin (plus decrypted_v12loader/).
   GX80_ROOT=/path/to/decrypted_root FW=13 FLAVOUR=release sh cn/build-map.sh
   ```
3. **`src/unhook_tab.inc` encoding trap (Windows/PowerShell)**:
   - Always regenerate `src/unhook_tab.inc` cleanly in **UTF-8/ASCII LF** (never PowerShell `>` redirection, which writes UTF-16LE BOM and fails `clang`):
   ```bash
   python3 -c "import subprocess; open('src/unhook_tab.inc','wb').write(subprocess.check_output(['python3','tools/mksites.py','.']).replace(b'\r\n',b'\n'))"
   ```
   - After editing firmware addresses or hook sites, ALWAYS regenerate `src/unhook_tab.inc` and run `tools/port13/mkv13.py` (via `GX80_ROOT=... FW=13 sh cn/build-map.sh`) to confirm **0 unresolved literals**.
4. **Card dispatcher (`src/fwdisp.c` -> `GX80LDR.BIN`)**:
   ```bash
   clang --target=armv7a-none-eabi -mthumb -mcpu=cortex-a7 -mfloat-abi=soft -Oz \
     -fomit-frame-pointer -ffreestanding -fno-builtin -nostdlib -fno-unwind-tables \
     -fno-asynchronous-unwind-tables -fno-pic -mno-unaligned-access \
     -ffunction-sections -fdata-sections -Isdk -Isrc \
     -Wall -Wno-misleading-indentation -Wno-parentheses -Wno-unused-function -Werror \
     -c src/fwdisp.c -o out/card/fwdisp.o
   ld.lld -T fwdisp.ld --gc-sections out/card/fwdisp.o -o out/card/fwdisp.elf
   llvm-objcopy -O binary out/card/fwdisp.elf out/card/GX80LDR.BIN
   ```
5. **Chinese language & 1-bit stride font pack (`NOVAZH.BIN` & `NOVAZH2.BIN`)**:
   - Edit translations in `cn/lang/zh.txt`.
   - Rebuild v1 pack (`mkzh.py`) then 1-bit stride pack (`mkzh3.py`):
     ```bash
     python3 cn/tools/mkzh.py -o out/cn/NOVAZH.BIN
     python3 cn/tools/mkzh3.py out/cn/NOVAZH.BIN out/NOVAZH2.BIN
     ```
   - Note: `cn/tools/mkzh.py` uses a 3-tier glyph source: bundled `cn/fonts/dream-han-sans-cn-*-subset.ttf`, optional `--donor NOVAZH.BIN`, and Windows DengXian (`Deng.ttf` / `Dengb.ttf`) fallback with `'平'` baseline alignment. If running on Linux without `C:/Windows/Fonts/Deng*.ttf`, pass `--donor` or install CJK fallback fonts if adding characters absent from the subset TTFs.
   - `cn/tools/mkzh3.py` is standalone in this repo (adjusted from `installer/mkzh3.py`) and enforces non-empty bitmap/header checks across all 7 fonts (`F_XS`, `F_SM`, `F_MD`, `F_MDB`, `F_LG`, `F_ROW`, `F_S9L`).

---

## 2. Hard Binary & Memory Invariants

Every firmware build MUST satisfy all of the following (`nova_payload.ld` / `fwdisp.ld`):

| Invariant | Limit | Why |
| --- | --- | --- |
| `__far_end <= 0x00800000` | `.far` starts at `0x7dd300` (~142.6 KiB) | Overlaps SD monitor above `0x800000` |
| `_end <= 0x0090a800` | Must leave `>= 20,480 B` before `0x90a800` | Overlaps warm-restart unhook journal & starves `cn.c` glyph arena |
| `GX80LDR.BIN <= 2048 B` | Fits first 2 KiB dispatcher page | `nova_payload.ld` reserves `0x800` bytes before payload text |
| Payload size `<= 1 MiB` | Loader v6 limit (`0x100000`) | Loader v6 reads at most 1 MiB |
| `mkv13.py` | **0 unresolved literals** | Any hardcoded v1.2 address missed in `addrmap_v12_v13.tsv` will corrupt/crash v1.3 bodies |
| `NOVAZH2.BIN` | **0 broken/blank glyphs** (`7 * ncp`) | Missing codepoints render as `?` on camera |

---

## 3. Custom Module Architecture (`src/`)

- **Persistent config**: User settings for custom modules are wired via `EXTRA_ITEMS(X)` in `src/feat.c`, persisted to `a:\NOVA.CFG` (via `NOVA.NEW` safe write), reset in `feat_reset_all()`, and restored at boot in `feat_boot_apply()`.
- **`src/shutsnd.c` / `src/shutsnd.h`**:
  - Hooks `0x00249a20` (v1.2 shutter sound select) and `0x00125a92` (v1.2 burst loop start) + edits firmware audio table slot 20 (`0x00513240 + 20*20`).
  - Hardware audio DMA strictly expects **48 kHz 16-bit signed mono PCM**. Loader parses 48/24 kHz 16-bit signed or 8-bit unsigned WAV (mono/stereo) into `shutsnd_pcm[SHUTSND_PCM_MAX]` (`86 KiB` in `.far` under `NOVA_NO_THEME2`, ~917 ms max).
  - Supports `SHUTTER1.WAV..SHUTTER5.WAV` (slot 1 falls back to `SHUTTER.WAV`), 4 loudness levels (`VOLS[4] = { 0x4848, 0x3030, 0x2020, 0x0808 }` — smaller attenuator word = louder!), and immediate test playback.
- **`src/splash.c` / `src/splash.h` + `tools/mk_splash.py`**:
  - Replaces power-off LUMIX logo using `a:\SPLASH.BIN` (`SPLASH_BUF_MAX = 38,912 B` in `.far`, Panasonic type-7 palette RLE), with configurable extra hold time.
- **`src/level.c` / `src/level.h`**:
  - Hooks PB1 electronic level drawer `LEVEL_SITE = 0x009e3878` (`LEVEL_ORIG = { 0x2d, 0xe9, 0xf0, 0x4f }`).
  - `level_cfg_size` (`0=Stock`, `1=Compact`, `2=Mini`, `0` default) and `level_cfg_nobg` (`0=Keep backdrop`, `1=Hide backdrop`, `0` default).
  - When `level_cfg_size == 0 && level_cfg_nobg == 0`, `level_apply()` unhooks (`level_remove()`) so the camera runs 100% unmodified factory level gauge.
  - Uses `FN_LVL_DRAW(y0, y1, x0, x1, col, 1u)` half-open rects `[x0,x1) x [y0,y1)` on logical Plane A canvas (`360x240` LCD / `640x360` EVF), `LVL_COS[46]` constant-length wings, and `PAL[230]` (`230u`) translucent pitch backdrops when `!level_cfg_nobg`.
- **`src/peaking.c` / `src/peaking.h`**:
  - Patches VOU peaking edge detection registers & colour table (zero CPU cost): sensitivity boost modes, ISO-raise suppression, and 6 custom highlight colours.
- **`src/g9grain.c` / `src/g9grain.h`**:
  - Hooks still JPEG blend worker (`SITE = 0x000e3b52`, `bl 0xe31d2`) after `FW_BLEND(rq)`. Provides switchable Authentic Film vs Classic G9 grain, particle size, auto chroma dye clouds (skipping B&W images via `probe_bw_chroma`), **True 2D Cinema Film Halation (`g9g_cfg_hal` / `g9g_halation_band`, persisted as `NOVA.CFG` key `halation`)**, and b254-spec amber date stamp (`7-segment` / `Dot matrix`).
  - `g_work` union reuses the `13,238 B` grain line-ring BSS slot (`gr` vs `hal` `160×66` inner + `80×33` outer coarse grids = `13,200 B`), plus `s_hal_prev[6][160]` (`960 B`) for cross-band seam continuity (`cont_top`). When `s_is_bw` is set, halation runs luma-only (no red tint).
  - Disassembly/runtime note for future post-shot JPEG effects: `full = rq - (0x13c / 4)` holds full-frame metadata (`full[1]=W`, `full[2]=H`, `full[5]=src_Y` buffer) prior to band processing on `tid == 58`; band-local `A`/`Ac`/`D`/`Dc` pointers cover safe CPU-aliased segments.
- **`src/ui.c`, `src/menu.c`, `src/feat.c`, `src/fw.c`**:
  - Touch scroll fix via `ui_hits_relist()` and list/sheet hit syncing (prevents stale tap hits after dragging).
  - Non-spring list/page scroll animations removed while keeping switch `knob[i]` & filmstrip `sh_pos` springs.
  - Compact-peek fast-scroll stutter fixed via burst debounce (`LOOK_BURST_MS`) and deferred `grain_apply()`.

---

## 4. Known Hardware Pitfalls (Do Not Re-attempt)

1. **Level Gauge Opacity via CLUT Slots `135..137` -> BROKEN (solid magenta)**:
   - Even after patching `PAL_SRC` and 5 `PB1` CLUTs, slots `135..137` render solid high-saturation magenta/purple on real GX85 hardware. Do NOT try to add translucent line opacity via CLUT tricks. Only stock `230u` backdrop fill behaves translucently as expected.
2. **8-bit WAV Does Not Extend Playback Duration**:
   - Converting PCM to 8-bit reduces SD card file size only; the codec DMA hardware only consumes 48 kHz 16-bit mono PCM, so runtime memory budget stays determined by `SHUTSND_PCM_MAX` bytes at 96 KB/s (`~917 ms` at `86 KiB`).
3. **Never touch `.git` global proxy without restoring user preferences**:
   - Local `.git/config` clears `http.proxy ""` and `https.proxy ""` if the host has a broken global default proxy configured. Respect the repo-local proxy setting when pushing/pulling.
4. **Never commit decrypted Panasonic ROM images (`decrypted_*`), `tools/port13/cache/fwreloc.pkl` (~47.5 MB), `*.bak*`, or personal SD media binaries.**
