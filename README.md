# NOVA_CN — Lumix GX85 / GX80 中文自定义固件源码

基于开源 [NOVA](https://github.com/frxncyyy/nova)（Panasonic Lumix GX85 / GX80 机身固件 `v1.2` / `v1.3`）扩展的中文定制固件仓库。

> **仓库范围说明**：本仓库仅包含 **NOVA SD 卡载荷本体与中文语言包源码**（对应卡根目录 `GX80LDR.BIN`、`NOVA12.BIN`、`NOVA13.BIN`、`NOVAZH2.BIN`），**不包含官方写机安装器（`installer/`）及任何解密后的 Panasonic 原厂固件镜像（`decrypted_*`）**。
> 纯原厂未打补丁机身需自行使用原项目安装器配合官方固件完成首次加载器写入。

---

## 本定制版主要特性

1. **自定义快门声（`src/shutsnd.c`）**
   - 独立开关：开启后**机械快门与电子快门均播放自定义音效**；关闭完全恢复原厂行为。
   - 支持 **5 个预设槽位**（SD 卡根目录 `SHUTTER1.WAV` ~ `SHUTTER5.WAV`，槽位 1 兼容 `SHUTTER.WAV`）。
   - 支持 **48 kHz / 24 kHz**、**16-bit signed / 8-bit unsigned PCM WAV**（单声道或立体声，载入时统一转码至硬件 DMA 所需的 48 kHz 16-bit 单声道）。
   - 利用空出的 `.far` 空间将 PCM 缓冲区扩展至 **86 KB（88,064 B，约 917 ms）**，提供 **4 档响度**（低 / 中 / 高 / 极高）与菜单内**当场试听**。

2. **自定义关机画面（`src/splash.c` + `tools/mk_splash.py`）**
   - 从 SD 卡根目录独立读取 `SPLASH.BIN`（上限 **38 KB = 38,912 B**，原厂 type=7 调色板 RLE），替换关机瞬间的原厂 LUMIX 徽标，可调额外停留时间（默认 / 0.5 s / 1.0 s / 1.5 s / 2.0 s）。
   - `tools/mk_splash.py` 支持 JPG / PNG / GIF 尾帧转码、`--crop-alpha` 自动裁切与 `--keep-alpha --crisp-alpha` 二值透明边缘。

3. **真实胶片颗粒、日期水印与电影卷光晕（`src/g9grain.c`）**
   - 支持 **Authentic Film（真实胶片）** 与 **Classic G9** 切换，含三档颗粒尺寸（细腻 / 中等 / 粗糙）、彩色染料颗粒开关及黑白画面识别。
   - **日期水印（兼容 b254 规格）**：在 JPEG 右下角印制琥珀色机身日期（关 / 七段数码 / 点阵，RAW 原文件不受影响）。
   - **真·2D 电影卷光晕（`g9g_halation_band`）**：关 / 低 / 标准 / 高（默认关闭）；利用与颗粒共享的 `13.2 KB` 联合工作缓存将高光与红橙霓虹降采样至 `160×120` 并完成双半径可分离滤波，在单张 JPEG 上叠加 CineStill 风格红橙光晕（可独立于颗粒开启，黑白照片自动仅保留纯亮度光晕，RAW 原文件不受影响）。

4. **硬件 VOU 峰值对焦增强（`src/peaking.c`）**
   - 直接调整硬件 VOU 边缘检测寄存器与高亮色彩查表（零 CPU 性能开销）：支持 5 档灵敏度提升、抑制高 ISO 抬高阈值及 6 种自定义描边配色。

5. **电子水平仪定制（`src/level.c`）**
   - 支持 **原厂 / 紧凑 / 迷你** 三档尺寸（基于 `LVL_COS[46]` 保持横竖拍四向旋转等长，移除冗余中心方框）。
   - 独立开关 **「去除水平仪黑底」**（默认关闭；全默认状态下自动 unhook `LEVEL_SITE`，100% 保持原厂水平仪行为）。

6. **触控交互、流畅度与字库修复（`src/ui.c` / `src/menu.c` / `src/feat.c` / `cn/`）**
   - 修复列表与选择器触摸滑动停止后误触上方条目（`ui_hits_relist` 与每帧命中区间同步）。
   - 移除菜单冗余翻页/回弹动画，保留开关/滑块与胶片架滚动弹簧；优化折叠预览模式下快速切换胶片与 Live LUT 的防抖节流。
   - 修复 `cn/tools/mkzh.py` 与 `cn/tools/mkzh3.py` 缺失生僻字/回退字形链路，消除「七、管、都、阵」等字符显示为 `?` 的问题。

---

## 目录结构

| 路径 | 说明 |
| --- | --- |
| `src/` | 固件补丁与 UI 核心 C / Thumb-2 汇编源码（含 `level.c`、`peaking.c`、`shutsnd.c`、`splash.c`、`g9grain.c` 等） |
| `cn/` | 中文引擎（`cn.c` / `cn_hooks.c`）、翻译表 `cn/lang/zh.txt`、精简构建脚本 `cn/build-map.sh`、子集字体与打包工具 `cn/tools/` |
| `sdk/` | 机身固件函数与状态符号头文件（`gx80.h`、`gx80_state.h` 等） |
| `tools/` | `mksites.py`（生成 `unhook_tab.inc`）、`mk_splash.py`、以及 `port13/`（`v1.2 -> v1.3` 地址重定位工具） |
| `gen/` | 资产、字库与胶片 LUT / 查找表生成脚本与源素材 |
| `host/` / `test/` / `emu.py` | PC 端 GUI 模拟器、Unicorn 仿真与测试脚本 |
| `docs/` | 工程笔记与开发文档（含 `docs/USER_GUIDE_CN.txt` 中文部署/制作用法说明） |

---

## 构建说明

### 编译依赖

- Linux / WSL 环境：`clang`、`ld.lld`、`llvm-objcopy`、`llvm-nm`（ARMv7-A / Cortex-A7 Thumb-2）
- Python 3（Windows 或 Linux）：`pillow`、`numpy`、`fonttools`

### 1. 编译中文版主固件（v1.2 与 v1.3）及调度器

> 务必使用 **`cn/build-map.sh`**（精简掉旧版 `theme2` 与 `s9menu`，释放 `.far` 与 `.bss` 空间给 86 KB 快门声缓冲与中文字库缓存），不要直接使用旧的 `cn/build-cn.sh`。

```bash
# 编译固件 v1.2 中文主载荷 -> out/cn/cam/GX80LDR_nova.BIN
FLAVOUR=release sh cn/build-map.sh

# 编译调度器 out/card/GX80LDR.BIN (<= 2048 B)
mkdir -p out/card
clang --target=armv7a-none-eabi -mthumb -mcpu=cortex-a7 -mfloat-abi=soft -Oz \
  -fomit-frame-pointer -ffreestanding -fno-builtin -nostdlib -fno-unwind-tables \
  -fno-asynchronous-unwind-tables -fno-pic -mno-unaligned-access \
  -ffunction-sections -fdata-sections -Isdk -Isrc \
  -Wall -Wno-misleading-indentation -Wno-parentheses -Wno-unused-function -Werror \
  -c src/fwdisp.c -o out/card/fwdisp.o
ld.lld -T fwdisp.ld --gc-sections out/card/fwdisp.o -o out/card/fwdisp.elf
llvm-objcopy -O binary out/card/fwdisp.elf out/card/GX80LDR.BIN
```

若需要同时重定位并编译 **v1.3（`NOVA13.BIN`）**，需将自行提取的 `decrypted_v12/`、`decrypted_v13/`、`decrypted_v12loader/` 放在仓库同级目录下，通过 `GX80_ROOT` 传入：

```bash
python3 tools/mksites.py . > src/unhook_tab.inc   # 注意输出必须为 UTF-8/ASCII，不可用 UTF-16LE
GX80_ROOT=/path/to/decrypted_root FW=13 FLAVOUR=release sh cn/build-map.sh
```

### 2. 重新打包中文字库（`NOVAZH.BIN` & `NOVAZH2.BIN`）

```bash
python3 cn/tools/mkzh.py -o out/cn/NOVAZH.BIN
python3 cn/tools/mkzh3.py out/cn/NOVAZH.BIN out/NOVAZH2.BIN
```

SD 卡实际运行时将 `out/card/GX80LDR.BIN`、`out/cn/cam/GX80LDR_nova.BIN`（重命名为 `NOVA12.BIN`）、`out/cn/cam13/GX80LDR_nova.BIN`（重命名为 `NOVA13.BIN`）和 `NOVAZH2.BIN` 放入 FAT32 SD 卡根目录。详见 [`docs/USER_GUIDE_CN.txt`](docs/USER_GUIDE_CN.txt) 与协作开发指南 [`AGENTS.md`](AGENTS.md)。
