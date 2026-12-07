<p align="right"><a href="README.md">English</a> | <b>简体中文</b></p>

# zf-burst — 尼康 Zf 的 H+ 14–17 fps RAW 与 C15/C20/C25/C30 RAW + 预拍模块

> [!NOTE]
> **11 模块统一发布仓库：** 本模块现已收录于统一仓库 **[QHXWL/zf-mods](https://github.com/QHXWL/zf-mods)**（`v0.1.0`+），与 N-RAW / Open Gate、ProRes RAW、ProRes 422、Log3G10 / S-Log3、变形宽银幕反挤压及全部尼康 Zf C 3.01 Fenestra 模块同包发布。

一个用于 **尼康 Zf（固件 C 3.01）** 的 [Fenestra](https://github.com/WonderLantern/Fenestra) `.wlm` 模块
（模块文件 `zf-burst.wlm`，模块 id `zf-burst`）。

`zf-burst` 在尼康 Zf 上解锁两套高速 RAW 连拍功能，同时不影响其他任何释放模式：

| 释放模式 | 尼康 Zf 原厂 | 装有 `zf-burst` |
|---|---|---|
| **C15 / C30**（开启 *C15 + C30 mod*） | 15 / 30 幅/秒，**仅 JPEG / HEIF**，d3 `0.3 / 0.5 / 1.0 s` | **15 / 20 / 25 / 30 幅/秒**（`C20` / `C25` 图标），**NEF (RAW) / NEF + 精细★ JPEG / JPEG**，**0.1–1.0 秒**预拍（或关闭），FX + DX，全部 4 种双卡角色，最高 **225 张** RAW 环形缓冲 |
| **H+**（机械快门 / 电子前帘快门） | 11 幅/秒，14 位 NEF | **14 幅/秒**（用 *H+ speed* 可选 **15 / 16 / 17 幅/秒**），12 位 NEF |
| **H+**（电子快门 / 静音模式） | 8.3 幅/秒，14 位 NEF | 12 位 NEF；速度未实测（JPEG：15 幅/秒） |
| **S、CL、CH、自拍** | 原厂，14 位 NEF | **完全不变**，14 位 NEF |

> [!WARNING]
> 固件模块在相机固件内部以完全权限运行。故障可能导致相机死机或崩溃、损坏存储卡，或需要取出电池。
> 使用风险由你自行承担；参见[免责声明](#免责声明)。

---

## 核心功能

### 1. C15 / C30 RAW、RAW + 精细★ JPEG 与自定义预拍（*C15 + C30 mod*，默认关闭）

在菜单中开启 **C15 + C30 mod → `On (RAW, speed, precap)`**，即可在尼康高速画面捕捉模式下直接拍摄兼容原厂的 `.NEF`：

- **最高 30 fps 实时 `.NEF`（RAW）与 `RAW + JPEG`：** 文件组合跟随相机自身的 *图像品质* 设置（仅 RAW、RAW + JPEG 或仅 JPEG），伴生 JPEG 精细度与 `★` 跟随相机（L 尺寸）。主图、VGA（`640×424`）与 FHD（`1620×1080`）缓冲区均在编码前按目标画质分配，精细★ JPEG 完整无溢出。
- **自定义帧率（`15 / 20 / 25 / 30 fps`）与实时 `C20` / `C25` 界面：** 可将 C15 槽位设为 **15 / 20 / 25 fps**、C30 槽位设为 **30 / 25 / 20 fps**，并在实时取景、EVF、i 菜单与释放模式拨盘同步显示 `C20` / `C25` 文字及原创图标。
- **精细预拍窗口（`0.1–1.0 s` 或关闭）：** 支持原厂 `d3`、**关闭预拍（`0 s`）**直接全按连拍 RAW，或按 **0.1 秒步进**设置 `0.1 s`–`1.0 s` 预拍时长；同时提供随当前帧率自动换算的**后拍上限**（`Camera d3`、`Max`、`1 s`、`2 s`、`3 s`）。
- **完整支持全部 4 种双卡角色：**

  | 相机双卡角色 | RAW + JPEG | 仅 RAW |
  |---|---|---|
  | **溢出**（单卡写入） | 主卡 `.NEF` + `.JPG` | 主卡 `.NEF` |
  | **备份** | 双卡均写 `.NEF` + `.JPG` | 双卡均写 `.NEF` |
  | **主卡 RAW + 副卡 JPEG** | 卡 1 `.NEF`，卡 2 `.JPG` | 卡 1 `.NEF`，自动跳过卡 2 |
  | **主卡 JPEG + 副卡 JPEG** | 卡 1 `.NEF` + `.JPG`，卡 2 `.JPG` | 卡 1 `.NEF`，自动跳过卡 2 |

- **可选 TicoRAW 压缩码率与超大缓冲：** 支持 `Follow camera` 跟随相机，或手动锁定 6 档固定码率：

  | *RAW compression* | 实际码率 | 单张 NEF 约大小（FX） | Pool `0x3E` 环形缓冲容量 |
  |---|---|---|---|
  | `Follow camera`（默认） | 高效率 → 3.0 bpp；高效率★ / 无损 → 5.0 bpp | ~9.4 MB / ~15.4 MB | 225 / 112 张 |
  | `2.0 bpp` | 2.0 bpp | ~6.4 MB | 225 张 |
  | `HE 3.0 bpp` | 3.0 bpp（尼康高效率） | ~9.4 MB | 225 张 |
  | `4.0 bpp` | 4.0 bpp | ~12.4 MB | 150 张 |
  | `HE* 5.0 bpp` | 5.0 bpp（尼康高效率★） | ~15.4 MB | 112 张 |
  | `6.0 bpp` | 6.0 bpp | ~18.4 MB | 112 张 |
  | `7.0 bpp` | 7.0 bpp | ~21.4 MB | 90 张 |

- **FX / DX 支持、准确剩余可拍张数、平滑 `rXX` 与实时计数：** 支持 FX（`6048×4032`）和 DX（`3984×2656`），按 `.NEF` / `RAW + JPEG` 体积更新相机 DCF 剩余张数计数，启用期间平滑 EVF/LCD 剩余缓冲计数 `rXX`，在 Fenestra 菜单 `Now` 行实时显示 NEF 写入/错误计数，切回 `Off (stock)` 时完整还原全部固件挂钩与 `d3` 设置。

### 2. H+ 12 位 RAW 14 / 15 / 16 / 17 fps（默认开启）

- **机械快门 / 电子前帘快门 14 fps 拍 RAW（默认开启）：** 仅在选中 H+ 时把隐藏的 `RawAdBits`（`0x0600040A`）切为 12 位（其他所有模式保持 14 位），让 RAW 与 RAW + JPEG/HEIF 达到与 JPEG 相同的连拍速度。
- **可选 15 fps（`66 ms`）、16 fps（`62 ms`）与 17 fps（`58 ms`）*H+ speed*：** 同时作用于 H+ 下的机械快门、电子前帘快门（最高受限于 EFCS 1/2000 秒快门上限）与电子快门，以及 H+ 下的 JPEG / HEIF。

在尼康 Zf 真机上实测（H+，机械快门，12 位 NEF，关闭*照片闪烁消减*，按文件亚秒级 EXIF 拍摄时间计算）：

| *H+ speed* | 1/500 秒 | 1/1000 秒 | 1/2000 秒 |
|---|---|---|---|
| 14 fps（原厂，71 ms） | 13.8–14.0 幅/秒 | — | 14.2 幅/秒 |
| 15 fps（66 ms） | 15.0–15.2 幅/秒 | — | — |
| 16 fps（62 ms） | 16.0–16.2 幅/秒 | 16.0 幅/秒 | 16.0 幅/秒 |
| 17 fps（58 ms） | 16.2–16.5 幅/秒 | 16.5–16.8 幅/秒 | 16.8 幅/秒 |

机械快门 H+ 的实测硬上限为 **`~58.5 ms + 曝光时间`**（1/500 秒约 16.4–16.5 幅/秒，1/1000–1/2000 秒最高 16.8 幅/秒）。实测更短间隔（`55 / 52 / 50 ms`）乃至跳过 H+ 节拍等待（`0x40F0B5E4`）在 1/1000 秒下均停在同一个 `~59.5 ms`（`16.81 幅/秒`）上限——剩余时间是相机自身的 12 位读出与机械/实时取景管线周期。因此 `17 fps (58 ms)` 已吃满机械 H+ 上限，不再提供更快档位。较慢的快门速度会降低所有档位的实际帧率（如 1/125 秒时各档均约为 13 幅/秒）。

> [!TIP]
> **要在 H+ 下跑满 16–17 fps，请关闭“照片闪烁消减”：** 在 50/60 Hz 室内交流灯光下，尼康的*照片闪烁消减*会把机械快门与电子前帘快门的每次释放对齐到交流光亮度峰值（60 Hz 电网为 120 Hz = 8.33 ms，50 Hz 电网为 100 Hz = 10 ms）。这会把 62 ms（16 fps）与 58 ms（17 fps）量化为 60 Hz 下的 `8 × 8.33 ms = 66.7 ms`（**15.0 fps**）或 50 Hz 下的 `7 × 10 ms = 70 ms`（**14.3 fps**），同时把 14 fps 降至约 13.3 / 12.5 fps、14 位 11 fps 降至约 10.9 fps。关闭*照片闪烁消减*即可立即恢复完整的 14–17 fps 节奏。

### 代价与限制

- **H+ 12 位与机械快门超频：** H+ 下拍摄的 NEF 为 12 位而非 14 位（暗部色阶略少，其他模式保持 14 位）。15、16 与 17 幅/秒使机械快门高于尼康标称的 14 幅/秒（快门磨损更多）。
- **C15/C30 12 位读出封装于 14 位 TicoRAW NEF：** Zf 高速传感器通道以 12 位（`6064×4040`）读出并送入 TicoRAW 编码器；输出 `.NEF` 写入尼康 14 位 TicoRAW 容器（`BitsPerSample = 14`、黑电平 `1008`、`Compression = 34713`），确保曝光与色彩表现与原厂 TicoRAW `.NEF` 一致。
- **高速通道不支持物理无损压缩：** *Follow camera* 模式下，相机设为 *无损压缩* 时自动映射为 **高效率★（5.0 bpp）**。
- **C15/C30 下的 JPEG 尺寸、影像区域与 HLG：** 伴生 JPEG 尺寸固定为 **L**；**16:9** 与 **1:1** 在 C15/C30 下仍不可选；静止图像色调模式为 **HLG** 时自动跳过 RAW 路径并回退为原厂 `.HIF`。

---

## 工作原理

- **H+（[docs/h-plus-raw.zh-CN.md](docs/h-plus-raw.zh-CN.md)）：** 首次加载时先无条件将 `RawAdBits`（`0x0600040A`）重置为 14 位（同步重置内存与 NVRAM），随后在校验 `0x40FDDDF0` 与条目 `0x0A02954210` 后将其 NVRAM 序列化大小字（`0x0A02954218`）由 `2` 置为 `0` 以抑制 NVRAM 写入。运行期间仅在选中 H+ 时把内存中的 `0x0600040A` 设为 12 位（其他所有模式保持 14 位，C15/C30 中绝不写 0），并将内存中的 12 位 CH 扩展帧间隔表（`0x0A02B71FD0`）改为 66 ms（15 fps）、62 ms（16 fps）或 58 ms（17 fps）。停用（`FX_EVENT_STOP`）时恢复 `0x0600040A = 1`、`0x0A02954218 = 2` 与原厂间隔表。
- **C15 / C30（[docs/hsfc-precapture.zh-CN.md](docs/hsfc-precapture.zh-CN.md)）：** 原厂 C15/C30 本就会先把每帧以 TicoRAW 写入 DRAM Pool `0x3E` 再生成 JPEG。开启 *C15 + C30 mod* 后，`zf-burst` 将 EL1 载荷加载到两块 12 KiB DRAM 代码洞（`0x4126D000` 和 `0x41274000`，状态块位于 `core.memory`），在 `Y_ALLOC` 前写入 JPEG 画质与 `★`，保留 TicoRAW 槽位至写卡完成，以零拷贝方式封装兼容原厂的 `.NEF` 头、独立 VGA `PreviewIFD` 与 FHD `SubIFD[0]` 预览，通过相机自身的 DCF API 写入单卡或双卡，并应用自定义帧率、预拍/后拍帧数、`C20` / `C25` 图标以及未取整的 `rXX` 缓冲显示。选择 **`Off (stock)`** 会立即解除激活，等待 9 点 HSFC 忙碌保护连续两次空闲（间隔 ≥ 200 ms），然后把全部 `.text` 指令、`.data` 指针、`.data` 字和 `d3` 设置完整还原为原厂。

## 要求

- 固件为 **C 3.01** 的尼康 Zf。
- 来自 [WonderLantern/Fenestra](https://github.com/WonderLantern/Fenestra) 的 Fenestra，版本
  `v0.1.0-2-g67ca45f`（提交 [`67ca45f`](https://github.com/WonderLantern/Fenestra/commit/67ca45f4a6d49a095ddf7ddb1dccd5954a56c780)），目标 `zf-c301`。
- 一张 exFAT 格式、带有 Fenestra 使用的 `FENESTRA` 文件夹的存储卡。

模块在做任何改动前都会逐项校验固件预检字（8 个核心字、H+ 间隔表、`0x0600040A` NVRAM 抑制保护位 `0x40FDDDF0` / `0x0A02954210..18`，以及 HSFC 所需的 Cave A/B 映射和全部 19 条 `.text` 挂钩字、17 个 `.data` 指针和 6 个 `.data` 字）；任何一项不符，对应子系统都保持未激活状态且不改动相机（若 NVRAM 保护预检失败，H+ 保持 14 位，绝不向 NVRAM 泄漏 12 位设置）。

**模块共存：** Cave A（`0x4126D000`）和 Cave B（`0x41274000`）使用未使用的全零 DRAM 代码页，与 [zf-topscreen](https://github.com/QHXWL/zf-topscreen)（`0x4127E000`）完全不重叠。`zf-topscreen` v0.4.0+ 可在 *Burst speed* 模式显示 `zf-burst` 设定的 H+ 帧率（`14`、`15`、`16`、`17`），v0.5.1+ 在半按缓冲超过 99 张时会在肩屏闪烁显示 `99`，v0.5.2+ 还会在*照片闪烁消减*开启时把机械/前帘 H+ 的显示速率封顶为 `15`。

## 安装

1. 从 [Releases](../../releases) 页面下载 `zf-burst.wlm`（或按下文自行编译）。
2. 把它复制到存储卡上的 `FENESTRA/zf-burst.wlm`。
   在 macOS 上复制时不要带扩展属性，并删除 AppleDouble 文件——Fenestra 会把
   `._zf-burst.wlm` 当作模块，只要存在这种文件就拒绝加载模块：
   ```sh
   COPYFILE_DISABLE=1 cp -X zf-burst.wlm "/Volumes/<card>/FENESTRA/"
   find "/Volumes/<card>/FENESTRA" -name '._*' -delete
   ```
3. 照常在相机上启动 Fenestra。H+ 12 位 RAW 默认开启；*C15 + C30 mod* 默认处于 **Off (stock)**，需在菜单中手动开启。

如需停用模块，请先在菜单中把 *C15 + C30 mod* 切回 `Off (stock)`，再将文件改名为 `zf-burst.wlm.disabled` 或使用 Fenestra 模块管理器。

## 菜单

Fenestra 菜单中的 **Burst + Pre-capture** 页面（相机上的菜单文字为英文）：

| 菜单项 | 选项与说明 |
|---|---|
| **H+ RAW 12-bit** | `On (12-bit, 14 fps)`（默认）或 `Off (14-bit, 11 fps)` |
| **H+ speed** | `14 fps (stock)`（默认）、`15 fps (66 ms)`、`16 fps (62 ms)` 或 `17 fps (58 ms)`（作用于 12 位 H+；交流灯光下要跑满 16–17 fps 请关闭*照片闪烁消减*） |
| **C15 + C30 mod** | `Off (stock)`（默认）或 `On (RAW, speed, precap)`——同时启用 RAW/RAW+JPEG、C20/C25 帧率与自定义预拍/后拍；选 `Off (stock)` 安全停用并还原全部挂钩与 `d3` |
| **C15 speed** | `15 fps (stock)`（默认）、`20 fps (C20)` 或 `25 fps (C25)` |
| **C30 speed** | `30 fps (stock)`（默认）、`25 fps (C25)` 或 `20 fps (C20)` |
| **RAW compression** | `Follow camera`（默认）或固定档位 `2.0 bpp`、`HE 3.0 bpp`、`4.0 bpp`、`HE* 5.0 bpp`、`6.0 bpp`、`7.0 bpp`（固定档位时 C15/C30 下 *RAW 录制* 置灰） |
| **Pre-capture** | `Stock (d3)`（默认）、`Off (0 s)` 或 `On (0.1-1.0 s)`（非 `Stock` 时 `d3` 置灰并同步实时取景/EVF 预拍图标） |
| **Pre-cap -0.1 s / +0.1 s** | 以 0.1 秒步进调整 `0.1 s`–`1.0 s` 预拍时长，并实时显示两个槽位的帧数（例如 `0.5 s (10f / 15f)`） |
| **Post-release** | `Camera d3`（默认）、`Max`、`1 s`、`2 s` 或 `3 s`（在 `d3` 置灰期间按当前帧率缩放） |
| **Now** | 实时状态：当前模式、H+ 位深/间隔、实时 NEF/错误计数（如 `Live: 42 NEF, 0 err`），或回退提示（`HLG: RAW off, HEIF only`、`16:9/1:1 off in C15/C30`、`C15/C30: JPG/HEIF is L`） |

所有选项保存在单个小文件 `FENESTRA/zfbs.sel` 中，向后兼容 v0.1–v0.4：

```text
zf-burst h=1 s=0 m=0 c=0 k=0 b=0 p=0 t=5 r=0 d=9 o=9
```

（`h` H+ 12 位，`s` H+ 速度，`m` C15+C30 改装，`c` C15 速度，`k` C30 速度，`b` RAW 压缩，`p` 预拍模式，`t` 十分之一秒 1..10，`r` 后拍，`d`/`o` 保存的原厂 `d3` 预拍/后拍值 `0..3` 或未设置 `9`）。旧版本的 `zfbsNNNN.sel` 会自动迁移并清理。

**NVRAM 安全与在 H+ 下关机：** `zf-burst` 在首次加载时会无条件将 `RawAdBits`（`0x0600040A`）重置为 14 位，并在运行期间抑制 `0x0600040A` 的 NVRAM 写入。无论在 H+ 下直接关机、拔电池、卸载模块，还是在不加载 `zf-burst.wlm` 的情况下开机，相机在所有模式下都会自动回到原厂 14 位 RAW。

## 编译与测试

使用上述版本的 Fenestra、AArch64 GCC 13 与 AArch64 GNU binutils 2.42+ 编译。

```sh
# 1. 校验原创 C20/C25 PNG 图标与 EL1 载荷头文件（已提交在仓库中；--eg 可用你自己的 EG 镜像校验挂钩点）
python3 tools/generate_icons.py --check
python3 tools/generate_payload.py --check --eg /path/to/zf-c301.eg.bin

# 2. 在 Fenestra 检出目录中编译 zf-burst.wlm
mkdir -p modules/zf-burst && cp -R /path/to/zf-burst/src modules/zf-burst/src
python3 host/build_sdk_module.py modules/zf-burst/src/module.c \
    --id zf-burst --target zf-c301 --optimize s --output-dir build/zf-burst
```

`--eg` 接收你从自己的固件中提取并解密的 Zf C 3.01 EG 载荷；本仓库不包含任何尼康固件。

主机单元测试（无需相机或模拟器）：

```sh
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I src -I /path/to/Fenestra/include -o test_logic tests/test_logic.c && ./test_logic
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I src/payload -o test_nef tests/test_nef.c && ./test_nef
python3 tests/test_icons.py
```

## 测试状态

| 检查项 | 结果 |
|---|---|
| 预检字、`0x0600040A` NVRAM 保护位（`0x40FDDDF0` / `0x0A02954210..18`）、全部 19 条 `.text` 挂钩、17 个 `.data` 指针、6 个 `.data` 字以及清零的 Cave A/B（`8,920 B` / `9,104 B`）在原厂 C 3.01 EG 中逐字核对 | 通过 |
| `zf-c301` 的 `.wlm` 包校验（`relocations = 0`、`entry_abi = 1`） | 通过 |
| 主机单元测试 `tests/test_logic.c`（ASan/UBSan 下 168 项）：H+（14/15/16/17 fps）与 HSFC 逻辑、首次加载无条件重置 14 位与 NVRAM 写入抑制（`0x0A02954218` `2 → 0 → 2`，异版字拒绝写入）、视频模式与 IPC 故障保护、对齐与代码洞不重叠、15/20/25/30 fps 预拍/后拍帧数、双卡 `two_lists` / 角色 0–3 分发、`zfbs.sel` 往返、冷启动重载与旧版迁移、实时 NEF/错误计数显示与全语言安全 UI 校验、完整模拟 IPC 启动/启用/忙碌保持/200 ms 静默窗口还原/中途停止/活挂钩重启拒写/异版固件拒绝 | 通过 |
| 主机单元测试 `tests/test_nef.c`（ASan/UBSan 下 3,425 项）：严格 `0x927C` MakerNote 边界校验、零拷贝 VGA `PreviewIFD` + FHD `SubIFD[0]` 分段布局、去镜头硬编码 `0xC7D5` + 逐帧 `f08` 白平衡与 `f10` 自动白平衡、FX/DX/16:9/1:1 裁剪、1.0–7.0 bpp TicoRAW 档位、C7D5 CRC、MakerNote 合并、截断与随机破坏模糊测试 | 通过 |
| 主机单元测试 `tests/test_icons.py`（4/4）：原创 72×36、64×32、68×36 8 位灰度 PNG 结构与可复现性 | 通过 |
| `zf-qemu` + `zf-topscreen` 共存测试（5/5 阶段）：`boot` → `activate`（`m=0`，Cave A/B 就位，`armed=0`，36 处挂钩 + 6 个 `.data` 字保持原厂，`zf-topscreen` 生效）→ `cmod_on` + `c15_c20`（全部 36 处挂钩生效，`armed=1`，`0x0A02AE777C = 30`，`0x7022` 图标）→ `cmod_off`（全部 36 处挂钩 + 6 个 `.data` 字完整还原，`zf-topscreen` 完好，`ZFBS.SEL` 持久化，串口 0 异常） | 通过 |
| 尼康 Zf C 3.01 真机 —— H+ 12 位 RAW 14 / 15 / 16 / 17 幅/秒（机械快门；关闭*照片闪烁消减*实测 `14.00 / 15.00–15.09 / 16.00–16.16` 及最高 `16.81 fps`（1/1000 秒 `59.47 ms`，1/500 秒 `60.8–61.1 ms`，152 张连拍），开启时验证 60 Hz 灯光下量化为 `15.00 fps`） | 通过（v0.2–v0.4.2） |
| 尼康 Zf C 3.01 真机 —— C15 / C20 / C25 / C30 实时 `.NEF` + 精细★ `.JPG`、0.5 秒预拍、98 张连续 RAW 连拍、双卡角色 2（307/307 `.NEF` 解码通过、140/140 精细★ `.JPG` 及 VGA/FHD 预览完整）与 `ZFBS.SEL` 持久化 | 通过（v0.4.0） |

尚未在真机上实测：首次加载 14 位重置与 H+ 下关机的 `0x0600040A` NVRAM 写入抑制、HSFC Hook X 剩余张数与 `SubIFD[0]` FHD 缩放实测、H+ 电子快门速度、电子前帘快门下的 15 / 16 幅/秒、HSFC 下的 DX/16:9/1:1 裁剪以及 HE★ / 6.0 / 7.0 bpp 码率档位（均已通过主机单元测试与 `zf-qemu` 验证）。

## 免责声明

这是一个非官方的独立项目，**与尼康株式会社（Nikon Corporation）以及 Fenestra / WonderLantern
的作者均无关联，也未获得其授权或认可**。"Nikon" 和 "Zf" 是其各自所有者的商标，此处仅用于说明兼容性。

本仓库不包含尼康固件、解密或修改过的固件镜像，也不包含尼康代码；只包含原创源代码、
校验挂钩位置所需的最小指令字和地址、用于 NEF 解码器兼容的最小 `0xC7D5` 元数据结构模板，以及文档。相机和固件需由你自行提供。

本软件**按"原样"提供，不附带任何形式的担保**。改变相机固件的行为可能使保修失效、损坏数据
或导致相机故障。任何使用后果由你自行负责。请不要在无法承受故障风险的相机上使用。

## 许可证

[CC BY-NC-SA 4.0](LICENSE)，与 Fenestra 相同，并附带 Fenestra 同样适用的
[商业摄影许可](EXCEPTIONS.md)：你可以用自己的相机将本模块用于有偿的拍照和视频工作，
但不得出售本模块，也不得收费为他人安装。参见 [NOTICE.md](NOTICE.md)。

中英文版本如有出入，以英文版本为准；许可证和法律条款以 `LICENSE`、`EXCEPTIONS.md` 和
`NOTICE.md` 的英文原文为准。
