<p align="right"><a href="hsfc-precapture.md">English</a> | <b>简体中文</b></p>

# 尼康 Zf C 3.01：zf-burst v0.4 的 C15/C30 RAW、预拍与 C20/C25 实现笔记

`zf-burst` v0.4（模块 id `zf-burst`）中 C15 / C30 高速画面捕捉（HSFC）功能的技术说明。
地址均为 C 3.01 EG 镜像（加载基址 `0x40160000`）中的 EXPEED 虚拟地址，下列所有 `.text` 和
`.data` 地址在原厂 C 3.01 与 Fenestra `link81` 核心中完全一致。

## 管线概览

尼康 Zf 原厂的 C15 和 C30 已经会把传感器的每一帧直接编码进内存的 TicoRAW 环形缓冲
（Pool `0x3E`，450 个粒度 × `0x470400` 字节 = 2.09 GB），再解码为 YUV 编码全尺寸 L
JPEG/HEIF 和 640×424 / 1620×1080 预览图，然后直接释放 TicoRAW 槽位，不写出 `.NEF`。

`zf-burst` 使用两块 12 KiB EL1 DRAM 代码洞——**Cave A**（`0x4126D000..0x4126FFFF`，
`entry.S` + 热路径 HSFC 挂钩）与 **Cave B**（`0x41274000..0x41276FFF`，`nef.c` + Sink 0 NEF/DCF
写入器 + Hook X `dcf_expand`）——以及一块从 `core.memory` 分配的可变状态块（`0x38000` 字节，指针存放在
`0x4126D008`）接入该管线：

1. **传感器读出与位深：** HSFC 始终使用传感器 10 号通道（`6064×4040`，12 位 ADC 直连
   TENC）。`zf-burst` **绝不**在 C15/C30 下把 `RawAdBits`（`0x0600040A`）设为 `0`——那样
   既无必要，也会与 H+ 12 位逻辑冲突。由于尼康 TicoRAW 环形描述符处于 14 位采样域
   （`BitsPerSample = 14`，黑电平 `1008`），所有生成的 NEF 均写入 `BitsPerSample = 14`
   与黑电平 `1008`（若写 `12` 会过曝 2 档）。
2. **TicoRAW 码率与 Pool `0x3E` 环形缓冲：**
   - 挂钩 T（`0x40E51D4C`）、E（`0x410183FC`）、S（`0x41018448`）、D（`0x40E6D648`）与
     R（`0x40F5E5B8`，就绪余量 `12 → 4`）。
   - 槽位大小按 `payload(idx) + 0x1DA00` 计算，使原厂 HE（`0x8E0800`）保持 2 粒度（225 帧）。
     按粒度记录编码档位（`gran_rate[450]`），确保在途帧始终按编码时的档位解码。
   - 10 号通道物理上无法输出真无损 RAW（无 Bayer DMA 落内存，且 8 粒度槽位无法通过就绪检查）。
     在 *Follow camera* 模式下（`0x06000409`）：`HE` → 3.0 bpp（225 帧）、`HE★` → 5.0 bpp
     （112 帧）、`Lossless` → 映射为 `HE★`（5.0 bpp）。模块菜单另提供 `2.0`、`3.0` (HE)、
     `4.0`、`5.0` (HE★)、`6.0`（112 帧，与 HE★ 同占 4 粒度）和 `7.0` bpp（90 帧，5 粒度）。
3. **NEF 封装与双卡 DCF 写入：**
   - 单一提交挂钩（`0x40F5AA70`）同时覆盖预拍历史帧与全按实时帧，因此关闭预拍时也能在
     C15/C20/C25/C30 下全按连拍 12 位 RAW / RAW+JPEG。
   - 释放挂钩（`0x40E6D6C8`）在解码后保留 Pool `0x3E` 槽位；销毁兜底（`0x40E68920`）防止
     异常中止或写卡出错时泄漏；仅拦截 Sink 0（`0x40E67CB4`，不拦截 `"P:"` PTP/SnapBridge
     的 Sink 1），每帧在 Cave B 构建一次 NEF 头（`nef_build`），以 `WRITE_ENTRY(..., fmt=3)`
     显式分段写出头 + TicoRAW 条带，通过 `DB_ADD` / `DB_CANCEL` / 加锁 `DB_REMAIN(1)` 维护
     DCF 目录，并在最后一张卡写完（`[job+0xBC] == 1`）时释放槽位。
   - 完整支持 SD + microSD 四种双卡角色：**溢出**、**备份**、**主卡 RAW + 副卡 JPEG**、
     **JPEG + JPEG**。
   - **影像区域与 HLG：** 支持 FX（`6048×4032`）和 DX（从 `6064×4040` 条带以 `(1040, 692)`
     裁剪出 `3984×2656`）。`16:9` 与 `1:1` 在 HSFC 中保持不可选。静止图像色调模式为 **HLG**
     （`0x06000F22 == 1`）时拒绝 RAW 路径，回退为原厂 `.HIF`。
   - **JPEG 画质、尺寸与剩余可拍张数：** 文件类型（`RAW`、`RAW+JPEG`、`JPEG`）、JPEG 精细度
     （`Fine`、`Normal`、`Basic`）与画质优先 `★` 跟随相机（`0x403B5828` 排除调用方 `0x403A75D8`、
     `0x40FDB278`、`0x404F76A4`、`hook_hold` `0x40E6D6C8` 及 `REC_TABLE` 回调）。HSFC 下的伴生
     JPEG 尺寸固定为 **L**。Hook X（`0x4087355C` → `0x4087E524`）按 `.NEF` / `RAW + JPEG` 实际体积
     更新 DCF 剩余可拍张数计划。
4. **预拍（`0.1–1.0 s`）与菜单置灰：**
   - 可写跳转表 `0x0A02AE7498` / `0x0A02AE74B0`（预拍）和 `0x0A02AE7478` / `0x0A02AE7490`
     （后拍）按 15 / 20 / 25 / 30 fps 计算 `pre(fps, N) = (fps * N + 9) / 10` 与
     `post(fps, opt) = (opt + 1) * fps`。
   - 当 *Pre-capture* 设为 `Off (0 s)` 或 `On (0.1-1.0 s)` 时，仅在 UI 层将自定义设定 `d3`
     置灰（`0x405230B0` 与 `[0x0A028EE430]`），同时同步 `0x02001945` 让取景器/屏幕图标和半按
     待机门控保持一致。
   - 照片拍摄菜单 → *RAW 录制*（`[0x0A028EA920]`）在开启改装后的 C15/C30 中：若 *RAW compression*
     为 `Follow camera` 则解除置灰，若选择了固定码率覆盖则仅在改装后的 C15/C30 中置灰。
5. **C15/C30 帧率（`15 / 20 / 25 / 30 fps`）、文字与图标：**
   - 传感器分数跳转表项 `0x0A02BAFD38`（type 8）与 `0x0A02BAFD80`（type 17）仅在照片连拍
     C15/C30（`req_class != 5`）下返回 `{20000, 1001}`（19.98 fps）或 `{25000, 1001}`
     （24.98 fps）。当 C15 运行在 20 或 25 fps 时，第二级抽帧目标 `0x0A02AE777C` 从 `15`
     提高到 `30`（步长 1）。
   - 文字挂钩 `0x40338F48` 在全部 29 种语言下将 `"C15"`（`0x0837`，保留阿拉伯语 `U+202B`）与
     `"C30"`（`0x0656`）改写为 `"C20"` / `"C25"`。
   - 图标挂钩 `0x40338A1C`、`0x40338AEC`、`0x40428C98` 与 6 处可写图块槽位
     （`0x0A02877558`/`70`、`0x0A028854D8`/`F0`、`0x0A028B7488`）从 `core.memory` 提供 6 张
     原创 8 位灰度 PNG（`0x7020..0x7025`，由 `tools/generate_icons.py` 生成）。合成 ID 在检查
     `armed` 之前解析，保证关闭改装后仍缓存着旧 ID 的界面控件不会出错。

## 安全机制、关闭还原与共存

- **默认关闭：** `C15 + C30 mod` 默认值为 `Off (stock)`（`m=0`）。激活时若 `m=0`，仅预先上传
  Cave A/B 并建立 `armed = 0` 的状态块，全部 19 处 `.text`、17 处 `.data` 指针和 6 处 `.data`
  标量均保持原厂未动。
- **9 点 HSFC 忙碌保护：** 启用与停用前均检查固件 8 处 HSFC 状态字（`0x0A03CCB9F0`、
  `0x0A03CCBA18`、`0x0A03CCAE48`、`0x0A03CCE90C`、`0x0A03CCF264`、`0x0A03CCF270`、
  `0x0A03C967F8`、`0x0A0341C9EC` 高字节）及模块自身的 `kept | tracked` 计数。
- **显式 `Off (stock)` 还原：** 由于当前 Fenestra `link81` 核心不会派发 `FX_EVENT_STOP`，选择
  `Off (stock)` 会先立即写 `armed = 0`，等待忙碌保护连续两次空闲（间隔 ≥ 200 ms），再按逆序
  将全部 6 个 `.data` 字、17 个 `.data` 指针、19 条 `.text` 指令和保存的 `d3` 属性完整还原为原厂。
- **代码洞共存：** Cave A（`0x4126D000..0x4126FFFF`）与 Cave B（`0x41274000..0x41276FFF`）
  使用未使用的全零 DRAM 代码页，与 [zf-topscreen](https://github.com/QHXWL/zf-topscreen)
  （`0x4127E000`）完全不重叠，挂钩点与 Fenestra `link81` 及 `zf-topscreen` 零冲突。
