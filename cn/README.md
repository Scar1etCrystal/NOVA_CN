# NOVA 中文外挂（NOVA-CN）

给 [NOVA](../DEVELOPERS.md) 增加中文界面，**不修改上游任何源码**。

| 首页 | S9 风格菜单 | 胶片架 |
|---|---|---|
| ![首页](docs/home.png) | ![S9 菜单](docs/s9-menu.png) | ![胶片架](docs/shelf.png) |

上游 `src/`、`gen/`、`build.sh` 一个字节都不动。接线方式：`cn/src/i18n_renamed.c` 把 `src/i18n.c` 整个
`#include` 进来，只在编译前把它的公开符号改名成 `real_tr()`、`real_i18n_glyph()`……；`cn/src/cn_hooks.c` 重新
定义这些常规名字，中文时转给本目录的引擎，否则转给 `real_*`。`gfx.c`、`menu.c`、`pages.c`、`s9menu.c`、
`feat.c` 照旧调用 `tr()` / `i18n_glyph()` / `i18n_tick()`，不需要知道外挂存在。升级上游时重跑一次构建即可。

## 目录

    cn/lang/zh.txt            中文翻译（上游 lang/<code>.txt 的格式，765 条，全部已译）
    cn/fonts/                 梦源黑体（Dream Han Sans CN）裁剪后的子集，OFL 1.1
    cn/tools/subset_font.py   字体裁剪：zh.txt 用到的字 + 固件文案用到的字，共 926 个，每字重 11 MB -> 261 KB
    cn/tools/mkzh.py          生成 a:\NOVAZH.BIN（字符串表 + 字形库 + 索引）
    cn/tools/zh_verify.py     按固件的方式读回 NOVAZH.BIN，逐字形与字体重新渲染比对
    cn/src/cn.c               运行时：翻译查表、字形按需读卡、字形缓存
    cn/src/cn_hooks.c         把 tr() / i18n_*() 接到中文引擎或上游实现
    cn/src/i18n_renamed.c     上游 src/i18n.c，符号改名后编译
    cn/host/pfile.c           PC 模拟器的读卡接口与统计输出
    cn/docs/                  截图（由 cn/build-host.sh 的模拟器生成）
    cn/build-host.sh          编译 PC 模拟器（带中文），用于截图和帧耗时基准
    cn/build-cn.sh            编译带中文外挂的固件（ARM）

## 为什么中文不能像其它语言那样放进 NOVALANG.BIN

上游把语言包整个读进 RAM（`src/i18n.c`，arena 到 `0x90a800`）。SD 卡启动用的 payload 在 0x800000，
`_end` 落在 0x8fde00 —— 只剩 **51712 B**；换 0x80c000 那个链接基址只剩 7.7 KB。而中文字形六个字号加起来约
900 KB，任何情况都放不下。

之前那版汉化卡顿，是因为**测量和绘制都要读卡**：`gfx.c` 的 `text16()` 对每一行文本都先调 `raw_w()` 量宽度，
逐字符走 `i18n_glyph()`；一帧上百字，每个字一次 SD 读，就是几百毫秒。

这里的做法：

1. **测量完全不读卡。** 这 926 个字（含全角标点）在**所有字号下都恰好 1 em 宽，`bx` 恒为 0**，所以
   `advance = px*16`，量宽度不需要字形。只有真正要画的那个字才去取。
2. **字符串常驻，字形按需。** 字符串表 + 译文池约 23.6 KB 常驻 RAM，`tr()` 就是一次二分查表加指针返回；
   字形第一次画到时读 8 字节索引 + 一段 RLE，之后一直留在缓存里。
3. **缓存要"装得下并且不抖"。** 这是最难的部分，三条缺一不可（细节见 `cn.c` 里的注释）：
   * 哈希必须混合：直接对乘积取低位，等于让 512 个槽被"相差 512 的码位"共享 —— 首页 90 个不同的字形
     因此变成 18870 次读卡、18 ms/帧。
   * 冲突不能让双方互相驱逐：改成线性探测的开放寻址，只有表满才会丢字。
   * 空间不够要压缩而不是清空：78 个活跃字形只占 11 KB，却因为"替换时新旧大小不匹配"的碎片塞满 36 KB，
     一清空就得整屏重读。改成按偏移打包压紧即可。

## 内存占用（实测）

    arena（_end 到 0x90a800）        51200 B      build-cn.sh 会打印真实值
      strtab    772 x 6             4632 B
      pool      译文（UTF-8）       19084 B
      cpfreq    码位表 926 x 2      1852 B
      slots     256 x 12            3072 B
      --------------------------------------
      字形 arena（含预读）          22528 B      约 85 个 24 px 字形，够一屏用

码位表按字数线性增长（每字 2 B），槽表是固定的 256 项。`cn_load()` 要求表头总量小于 arena 才肯加载，
`build-cn.sh` 在 `_end` 让剩余 RAM 低于 20480 B 时也会告警，两条线都还有余量。

槽表每项 12 B 而不是 8 B，是因为字形索引从 10 位放宽到了 16 位：`tg = tag << 16 | gi`。原来是
`tag << 10 | gi`，字库一超过 1024 字，gi 的最高位就溢进 tag，`probe()` 于是看到"另一个字体"、每帧重新读卡。
1 179 字那版正好踩中（多出来的字计数记 0、排在表尾，索引全都 ≥ 1024）。现在 926 字也远没到边界，但边界
本身不该存在。

预读只占 arena 的八分之一：它的作用是把"首帧要画 ~180 个字"从 180 次 open 变成每个字号一次连续读；
留太多会挤掉工作集，留太少首帧慢一点但很快回本。

## 为什么字库比译文多出 324 个字

`cn/lang/extra_chars.txt`。S9 菜单里有一部分行（`natmenu_table.inc` 里 `match == 2` 的 59 条，例如
`iHDR`、`iHandheld Night Shot`）故意不走翻译：`src/s9menu.c` 的 `row_label()` 只在 `match != 2` 时才查
`tr()`，其余直接用 `nm_title()` 拿固件自己的标题。机身语言设成中文时，那就是松下的中文 ——「智能HDR」
「智能手持夜景拍摄」「突出显示」「智能分辨率」「个人识别」。字库必须能画出这些字，否则显示成 `?`。

**这个集合是量出来的，不是猜的。** 固件那份文案不在任何能离线读到的镜像里：postboot5 只有
`<title id=...>` 那一部分（场景模式、预设），REC 菜单的文案是 UI 程序启动时在 RAM 里拼出来的
0x051dcd00..0x05204d00 那 160 KB UTF-16 块。所以 `cn/src/cn.c` 里带了个一次性诊断 `cn_dump_text()`：
卡上放一个空的 `a:\CNDUMP`，下次开机就把那块的字符位图写成 `a:\CNBITS.BIN`（8192 B，每比特一个码位）。
没有这个标记文件时它什么都不做，正常使用的卡不会被写。

2026-12-05 在 GX7MK2 v1.3、菜单语言中文下量得：那块用了 835 个不同汉字，其中 324 个 `zh.txt` 没用到，
就是 `extra_chars.txt` 里的这些。加上 `zh.txt` 的 602 个，字库 926 字 —— 与固件用字和译文用字的并集
**完全相等**，没有缺字，也没有一个多余的字。繁体和日文变体不在其中：只有把机身语言切成繁中/日文才会用到，
而这个外挂是简体中文。


## 实测性能（PC 模拟器，`%200`）

| 界面 | 英文 | 中文 | 200 帧读卡次数 |
|---|---|---|---|
| 首页 | 0.87 ms/帧 | 1.18 ms/帧 | 86 |
| S9 风格菜单（30 px） | — | 0.70 ms/帧 | 65 |

读卡次数是**整个 200 帧累计**，不是每帧 —— 一屏的字形装进缓存后就不再读卡。滚动、翻页同理。
预算紧到 43520 B（test flavour）时首页仍是 87 次读卡，不会掉下悬崖。

## 构建

    # 固件 1.2（release + test，输出 developer/out/cn/cam/）
    cd developer && sh cn/build-cn.sh

    # 固件 1.3（输出 developer/out/cn/cam13/）
    cd developer && FW=13 sh cn/build-cn.sh

    # PC 模拟器 + 基准
    cd developer && sh cn/build-host.sh
    NOVACN_LANG=6 ./out/cn/sim out/cn "%200"          # 6 = 相机语言设成中文；打印 ms/帧
    NOVACN_STATS=1 NOVACN_LANG=6 ./out/cn/sim out/cn "%200"   # 退出时打印缓存统计
    ./out/cn/sim out/cn "%20 !home"                   # 截图到 out/cn/home.ppm

`FW=13` 需要先有 `out/v13/tree`（`FW=13 sh build.sh` 的产物，`tools/port13/mkv13.py` 把每个固件地址重定位到
1.3，需要 `decrypted_v12/`、`decrypted_v13/` 和 `decrypted_v12loader/`）。`build-cn.sh` 缺树时会自己生成，
然后把 `cn/` 拷进树里、用 `SDK=sdk13` 编译 —— 因为 `cn/src/i18n_renamed.c` 是按相对路径 `#include
"../../src/i18n.c"` 的，必须让它看到重写后的源码。

`build-cn.sh` 只产出 SD 卡启动的 payload（`a:\GX80LDR.BIN`，0x800000）。0x80c000 那个链接基址只有 7.7 KB
空闲 RAM，装不下外挂 —— 同一处限制本来也让 `NOVALANG.BIN` 在那个 flavour 里放不下什么，而相机实际从卡上启动的
是 payload。

## 装到卡上

卡根目录需要两个文件：

| 文件 | 内容 |
|---|---|
| `NOVA13.BIN`（或 `NOVA12.BIN`） | `out/cn/cam13/GX80LDR_nova.BIN` —— 按相机固件版本二选一，`GX80LDR.BIN` 会挑 |
| `NOVAZH.BIN` | `out/NOVAZH.BIN` —— 字符串表 + 字形库，运行时按需读 |

`NOVAZH.BIN` 缺失或损坏时 `cn_load()` 失败，`tr()` 直接返回英文原文，画面退回英文，不会白屏或卡死。


## 语言槽位

中文占 `CN_LANG = 19`（`NOVA_LANG_MAX` 是 19，`cfg.lang` 因此够用），设置里的语言行会多出第 20 项"中文"。
`cfg.lang` 是 0（Auto）时，若相机语言字节是 6 或 7（两个中文变体）就自动切到中文。

![语言列表](docs/language.png)

## 许可

* 代码：与 NOVA 相同（MIT + Commons Clause）。
* 字体：梦源黑体 Dream Han Sans CN，SIL OFL 1.1（见 `fonts/LICENSE.txt`）。仓库里只放**裁剪后的子集**。
