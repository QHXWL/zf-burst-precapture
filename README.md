<p align="right"><b>English</b> | <a href="README.zh-CN.md">简体中文</a></p>

# zf-burst — 14–17 fps H+ RAW and C15/C20/C25/C30 RAW + Pre-Capture on the Nikon Zf

> [!NOTE]
> **Unified 11-module suite:** This module is now also included in the unified **[QHXWL/zf-mods](https://github.com/QHXWL/zf-mods)** repository (`v0.1.0`+), alongside N-RAW / Open Gate, ProRes RAW, ProRes 422, Log3G10 / S-Log3, Anamorphic Desqueeze, and all other Nikon Zf C 3.01 Fenestra modules in one combined release.

A [Fenestra](https://github.com/WonderLantern/Fenestra) `.wlm` module for the **Nikon Zf, firmware C 3.01**
(module file `zf-burst.wlm`, module id `zf-burst`).

`zf-burst` unlocks two high-speed RAW shooting systems on the Nikon Zf without affecting any other release mode:

| Release mode | Stock Nikon Zf | With `zf-burst` |
|---|---|---|
| **C15 / C30** (*C15 + C30 mod* on) | 15 / 30 fps, **JPEG / HEIF only**, d3 `0.3 / 0.5 / 1.0 s` | **15 / 20 / 25 / 30 fps** (`C20` / `C25` icons), **NEF (RAW) / NEF + Fine★ JPEG / JPEG**, **0.1–1.0 s** pre-capture (or **Off**), FX + DX, all 4 two-card roles, up to **225-frame** RAW buffer |
| **H+** (mechanical / EFCS) | 11 fps, 14-bit NEF | **14 fps** (or **15 / 16 / 17 fps** with *H+ speed*), 12-bit NEF |
| **H+** (electronic / silent) | 8.3 fps, 14-bit NEF | 12-bit NEF; rate not measured (JPEG: 15 fps) |
| **S, CL, CH, Self-timer** | Stock, 14-bit NEF | **Unchanged**, 14-bit NEF |

> [!WARNING]
> Firmware modules run with full privileges inside the camera firmware. A fault can freeze or
> crash the camera, corrupt a memory card, or require removing the battery. You use it at your
> own risk; see [Disclaimer](#disclaimer).

---

## Features

### 1. C15 / C30 RAW, RAW + Fine★ JPEG & Pre-Capture (*C15 + C30 mod*, off by default)

Enable **C15 + C30 mod → `On (RAW, speed, precap)`** to unlock native-compatible `.NEF` capture directly in Nikon's high-speed electronic burst modes:

- **True `.NEF` (RAW) and `RAW + JPEG` at up to 30 fps:** follows the camera's own *Image quality* setting (RAW only, RAW + JPEG, or JPEG only) and companion JPEG grade (Fine / Normal / Basic and `★`, L size). Main JPEG, VGA (`640×424`), and FHD (`1620×1080`) buffers are sized ahead of encoding so Fine★ JPEGs write cleanly with zero overflow.
- **Custom speeds (`15 / 20 / 25 / 30 fps`) with live `C20` / `C25` UI:** remap the C15 slot to **15, 20, or 25 fps** and the C30 slot to **30, 25, or 20 fps**, complete with `C20` / `C25` labels and custom icons in Live View, EVF, i-menu, and release-mode dial.
- **Fine-grained Pre-Release Capture (`0.1–1.0 s` or `Off`):** choose stock `d3`, turn pre-capture **Off (`0 s`)** for straight full-press RAW bursts without waiting on a half-press ring, or set **On** in **0.1 s steps** from `0.1 s` to `1.0 s` — plus matching **Post-release** limits (`Camera d3`, `Max`, `1 s`, `2 s`, `3 s`) scaled automatically to the active frame rate.
- **All 4 two-card roles supported:**

  | Camera two-card role | RAW + JPEG | RAW only |
  |---|---|---|
  | **Overflow** (1 active card) | `.NEF` + `.JPG` on primary | `.NEF` on primary |
  | **Backup** | `.NEF` + `.JPG` on both cards | `.NEF` on both cards |
  | **RAW primary + JPEG secondary** | `.NEF` on Card 1, `.JPG` on Card 2 | `.NEF` on Card 1, Card 2 skipped |
  | **JPEG primary + JPEG secondary** | `.NEF` + `.JPG` on Card 1, `.JPG` on Card 2 | `.NEF` on Card 1, Card 2 skipped |

- **Selectable TicoRAW compression & deep buffer:** choose `Follow camera` or lock any of six fixed TicoRAW bitrates:

  | *RAW compression* | Effective bitrate | Approx. NEF size (FX) | Pool `0x3E` ring capacity |
  |---|---|---|---|
  | `Follow camera` (default) | HE → 3.0 bpp; HE★ / Lossless → 5.0 bpp | ~9.4 MB / ~15.4 MB | 225 / 112 frames |
  | `2.0 bpp` | 2.0 bpp | ~6.4 MB | 225 frames |
  | `HE 3.0 bpp` | 3.0 bpp (Nikon HE) | ~9.4 MB | 225 frames |
  | `4.0 bpp` | 4.0 bpp | ~12.4 MB | 150 frames |
  | `HE* 5.0 bpp` | 5.0 bpp (Nikon HE★) | ~15.4 MB | 112 frames |
  | `6.0 bpp` | 6.0 bpp | ~18.4 MB | 112 frames |
  | `7.0 bpp` | 7.0 bpp | ~21.4 MB | 90 frames |

- **FX & DX support, accurate remaining shots, smooth `rXX`, and live diagnostics:** supports FX (`6048×4032`) and DX (`3984×2656`), updates the camera's DCF remaining-shots counter for `.NEF` / `RAW + JPEG` size, smooths the EVF/LCD `rXX` buffer counter while armed, reports live NEF/error counters on the Fenestra `Now` status row, and restores every firmware hook and `d3` setting cleanly when switched back to `Off (stock)`.

### 2. H+ 12-Bit RAW at 14 / 15 / 16 / 17 fps (on by default)

- **14 fps NEF with mechanical / EFCS shutter (on by default):** switches the Zf's hidden `RawAdBits` setting (`0x0600040A`) to 12-bit only while H+ is selected (restoring 14-bit everywhere else), unlocking the full JPEG burst rate for RAW and RAW + JPEG/HEIF.
- **Optional 15 fps (`66 ms`), 16 fps (`62 ms`), and 17 fps (`58 ms`) *H+ speed*:** applies across Mechanical, EFCS (up to EFCS's `1/2000 s` shutter limit), and Electronic shutter in H+ (and also applies to JPEG / HEIF in H+).

Measured on a real Nikon Zf (H+, mechanical shutter, 12-bit NEF, *Photo flicker reduction* Off, from sub-second EXIF capture times):

| *H+ speed* | 1/500 s | 1/1000 s | 1/2000 s |
|---|---|---|---|
| 14 fps (stock, 71 ms) | 13.8–14.0 fps | — | 14.2 fps |
| 15 fps (66 ms) | 15.0–15.2 fps | — | — |
| 16 fps (62 ms) | 16.0–16.2 fps | 16.0 fps | 16.0 fps |
| 17 fps (58 ms) | 16.2–16.5 fps | 16.5–16.8 fps | 16.8 fps |

The mechanical H+ ceiling is **`~58.5 ms + exposure`** (~16.4–16.5 fps at 1/500 s, up to 16.8 fps at 1/1000–1/2000 s). Testing shorter intervals (`55 / 52 / 50 ms`) and even bypassing the H+ pacing sleep (`0x40F0B5E4`) all hit the exact same `~59.5 ms` (`16.81 fps`) floor at 1/1000 s — the remaining cycle time is the camera's own 12-bit readout plus mechanical/Live View pipeline floor. `17 fps (58 ms)` therefore already saturates mechanical H+, so faster intervals are not offered. Slower shutter speeds reduce every rate because exposure adds to each frame (e.g. ~13 fps at 1/125 s).

> [!TIP]
> **Turn *Photo flicker reduction* Off for full 16–17 fps in H+:** under 50/60 Hz indoor lighting, Nikon's *Photo flicker reduction* synchronizes mechanical and EFCS releases to AC brightness peaks (120 Hz = 8.33 ms at 60 Hz mains; 100 Hz = 10 ms at 50 Hz). That quantizes 62 ms (16 fps) and 58 ms (17 fps) to `8 × 8.33 ms = 66.7 ms` (**15.0 fps**) at 60 Hz or `7 × 10 ms = 70 ms` (**14.3 fps**) at 50 Hz (and lowers 14 fps to ~13.3 / 12.5 fps and 14-bit 11 fps to ~10.9 fps). Turning *Photo flicker reduction* **Off** immediately restores full unquantized 14–17 fps bursts.

### Trade-offs & limits

- **H+ 12-bit & mechanical overclock:** H+ NEFs are 12-bit instead of 14-bit (slightly less deep-shadow latitude; all other modes stay 14-bit). Running 15, 16, or 17 fps drives the mechanical shutter faster than Nikon's rated 14 fps (more shutter wear).
- **C15/C30 12-bit readout in a 14-bit TicoRAW NEF:** the Zf's high-speed sensor lane reads out at 12-bit (`6064×4040`) into Nikon's TicoRAW encoder. Output `.NEF`s use Nikon's 14-bit TicoRAW container (`BitsPerSample = 14`, black level `1008`, `Compression = 34713`) so exposure and colour rendering match native Zf TicoRAW `.NEF`s.
- **No physical Lossless RAW on the HSFC lane:** in *Follow camera* mode, camera *Lossless* maps to **HE★ (5.0 bpp)**.
- **JPEG size, image area, and HLG in C15/C30:** companion JPEG size is fixed at **L**; **16:9** and **1:1** remain unavailable in C15/C30; in **HLG** tone mode (`Still tone mode = HLG`), the RAW path is skipped and stock `.HIF` is written.

---

## How it works

- **H+ ([docs/h-plus-raw.md](docs/h-plus-raw.md)):** on first load, resets `RawAdBits` (`0x0600040A`) unconditionally to 14-bit (RAM + NVRAM) and then suppresses NVRAM writes for `0x0600040A` by zeroing its NVRAM serializer size word (`0x0A02954218`, `2 → 0`) after verifying `0x40FDDDF0` and entry `0x0A02954210`. While running, it flips RAM `0x0600040A` to 12-bit strictly in H+ (and back to 14-bit everywhere else — never 0 in C15/C30), and patches the 12-bit CH-extended interval words in RAM (`0x0A02B71FD0`) to 66 ms (15 fps), 62 ms (16 fps), or 58 ms (17 fps). On clean stop (`FX_EVENT_STOP`), it restores RAM `0x0600040A = 1`, `0x0A02954218 = 2`, and the stock interval table.
- **C15 / C30 ([docs/hsfc-precapture.md](docs/hsfc-precapture.md)):** stock C15/C30 already encodes every frame into DRAM Pool `0x3E` as TicoRAW before JPEG generation. When *C15 + C30 mod* is enabled, `zf-burst` stages its EL1 payload into two 12 KiB DRAM caves (`0x4126D000` and `0x41274000`, state block in `core.memory`), applies JPEG grade/★ before `Y_ALLOC`, holds the TicoRAW slot until write time, assembles a zero-copy native-compatible `.NEF` with standalone VGA `PreviewIFD` and FHD `SubIFD[0]` preview via the camera's own DCF API on one or two cards, and applies the selected fps, pre-/post-capture counts, `C20` / `C25` icons, and unrounded `rXX` publish. Selecting **`Off (stock)`** disarms immediately, waits for two quiet polls (≥ 200 ms apart) on the 9-point HSFC busy guard, and restores every `.text` word, `.data` pointer, `.data` word, and `d3` setting back to stock.

## Requirements

- Nikon Zf with firmware **C 3.01**.
- Fenestra from [WonderLantern/Fenestra](https://github.com/WonderLantern/Fenestra), version
  `v0.1.0-2-g67ca45f` (commit [`67ca45f`](https://github.com/WonderLantern/Fenestra/commit/67ca45f4a6d49a095ddf7ddb1dccd5954a56c780)), target `zf-c301`.
- An exFAT memory card with the `FENESTRA` folder Fenestra uses.

Before modifying anything, the module verifies every firmware preflight word (8 core words, the H+ interval table, the `0x0600040A` NVRAM-serializer guard at `0x40FDDDF0` / `0x0A02954210..18`, and — for HSFC — Cave A/B translations and all 19 `.text` hook words, 17 `.data` pointers, and 6 `.data` words). Any mismatch leaves the affected subsystem inactive and untouched (and if the NVRAM guard preflight fails, H+ stays 14-bit so 12-bit can never leak into NVRAM).

**Coexistence:** Caves A (`0x4126D000`) and B (`0x41274000`) use unused, zero-filled DRAM code pages and are disjoint from [zf-topscreen](https://github.com/QHXWL/zf-topscreen) (`0x4127E000`). `zf-topscreen` v0.4.0+ shows `zf-burst`'s H+ rate (`14`, `15`, `16`, `17`) in *Burst speed* mode, v0.5.1+ flashes `99` on the top LCD while the HSFC buffer exceeds 99 frames, and v0.5.2+ accounts for *Photo flicker reduction* capping mechanical/EFCS H+ at `15`.

## Install

1. Download `zf-burst.wlm` from the [Releases](../../releases) page (or build it, below).
2. Copy it to `FENESTRA/zf-burst.wlm` on the card.
   On macOS copy without extended attributes and remove AppleDouble files. Fenestra treats a
   `._zf-burst.wlm` file as a module and refuses to load modules if one is present:
   ```sh
   COPYFILE_DISABLE=1 cp -X zf-burst.wlm "/Volumes/<card>/FENESTRA/"
   find "/Volumes/<card>/FENESTRA" -name '._*' -delete
   ```
3. Start Fenestra on the camera as usual. H+ 12-bit RAW is enabled by default; *C15 + C30 mod* starts **Off (stock)** until you enable it in the menu.

To disable the module completely, first switch *C15 + C30 mod* to `Off (stock)`, then rename the file to `zf-burst.wlm.disabled` or use Fenestra's module manager.

## Menu

Page **Burst + Pre-capture** in the Fenestra menu (camera menu text is in English):

| Item | Options & behaviour |
|---|---|
| **H+ RAW 12-bit** | `On (12-bit, 14 fps)` (default) or `Off (14-bit, 11 fps)` |
| **H+ speed** | `14 fps (stock)` (default), `15 fps (66 ms)`, `16 fps (62 ms)`, or `17 fps (58 ms)` for 12-bit H+ (turn *Photo flicker reduction* Off for full 16–17 fps under AC lighting) |
| **C15 + C30 mod** | `Off (stock)` (default) or `On (RAW, speed, precap)` — enables RAW/RAW+JPEG, C20/C25 pacing, and custom pre-/post-capture together; `Off (stock)` cleanly disarms and restores all hooks and `d3` |
| **C15 speed** | `15 fps (stock)` (default), `20 fps (C20)`, or `25 fps (C25)` |
| **C30 speed** | `30 fps (stock)` (default), `25 fps (C25)`, or `20 fps (C20)` |
| **RAW compression** | `Follow camera` (default) or fixed `2.0 bpp`, `HE 3.0 bpp`, `4.0 bpp`, `HE* 5.0 bpp`, `6.0 bpp`, `7.0 bpp` (greys out *RAW recording* in C15/C30 when overridden) |
| **Pre-capture** | `Stock (d3)` (default), `Off (0 s)`, or `On (0.1-1.0 s)` (greys out `d3` and syncs the Live View/EVF badge when not `Stock`) |
| **Pre-cap -0.1 s / +0.1 s** | Steps the pre-capture window between `0.1 s` and `1.0 s` and shows live frame counts for both slots (e.g. `0.5 s (10f / 15f)`) |
| **Post-release** | `Camera d3` (default), `Max`, `1 s`, `2 s`, or `3 s` (scaled to active fps while `d3` is greyed out) |
| **Now** | Live status: active mode, H+ bit depth/interval, live NEF/error counts (`Live: 42 NEF, 0 err`), or active guard notices (`HLG: RAW off, HEIF only`, `16:9/1:1 off in C15/C30`, `C15/C30: JPG/HEIF is L`) |

Settings persist across power-off in one small file, `FENESTRA/zfbs.sel`, backward-compatible with v0.1–v0.4:

```text
zf-burst h=1 s=0 m=0 c=0 k=0 b=0 p=0 t=5 r=0 d=9 o=9
```

(`h` H+ 12-bit, `s` H+ speed, `m` C15+C30 mod, `c` C15 speed, `k` C30 speed, `b` RAW compression, `p` pre-capture mode, `t` tenths 1..10, `r` post-release, `d`/`o` saved stock `d3` pre-/post-release values `0..3` or `9` unset). Legacy `zfbsNNNN.sel` files from v0.1–v0.2 are automatically migrated and removed.

**NVRAM safety & power-off in H+:** `zf-burst` unconditionally resets `RawAdBits` (`0x0600040A`) to 14-bit on first load and suppresses NVRAM writes for `0x0600040A` while running. Powering off in H+, removing the battery, unloading the module, or booting without `zf-burst.wlm` always returns the camera to stock 14-bit RAW in every mode.

## Build & test

Build with the Fenestra version above, GCC 13 for AArch64, and GNU binutils 2.42+ for AArch64.

```sh
# 1. Verify or regenerate the C20/C25 PNG icons & EL1 payload header (committed; --eg checks hook sites against your own EG)
python3 tools/generate_icons.py --check
python3 tools/generate_payload.py --check --eg /path/to/zf-c301.eg.bin

# 2. Build zf-burst.wlm inside the Fenestra checkout
mkdir -p modules/zf-burst && cp -R /path/to/zf-burst/src modules/zf-burst/src
python3 host/build_sdk_module.py modules/zf-burst/src/module.c \
    --id zf-burst --target zf-c301 --optimize s --output-dir build/zf-burst
```

`--eg` takes a decrypted Zf C 3.01 EG payload that you extracted from your own firmware; no Nikon firmware is included here.

Host unit tests (no camera or emulator required):

```sh
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I src -I /path/to/Fenestra/include -o test_logic tests/test_logic.c && ./test_logic
cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -I src/payload -o test_nef tests/test_nef.c && ./test_nef
python3 tests/test_icons.py
```

## Test status

| Check | Result |
|---|---|
| Preflight, `0x0600040A` NVRAM-guard site (`0x40FDDDF0` / `0x0A02954210..18`), all 19 `.text` hook words, 17 `.data` pointers, 6 `.data` words, and zeroed Caves A/B (`8,920 B` / `9,104 B`) verified against stock C 3.01 EG | passed |
| `.wlm` package validation for `zf-c301` (`relocations = 0`, `entry_abi = 1`) | passed |
| Host unit test `tests/test_logic.c` (168 checks under ASan/UBSan): H+ (14/15/16/17 fps) & HSFC logic, unconditional first-load 14-bit reset & NVRAM-write suppression (`0x0A02954218` `2 → 0 → 2`, fail-closed on foreign word), Movie-mode & IPC fail-safes, alignment & cave disjointness, 15/20/25/30 fps pre/post counts, dual-card `two_lists` / Role 0–3 dispatch, `zfbs.sel` round-trip, cold-boot reload & legacy migration, live NEF/error counter formatting & CJK-safe UI validation, full simulated IPC boot/arm/busy-holdoff/200 ms quiet-gap restore/stop-mid-flow/live-hook fail-closed restart/foreign-word rejection | passed |
| Host unit test `tests/test_nef.c` (3,425 checks under ASan/UBSan): strict `0x927C` MakerNote bounds, zero-copy VGA `PreviewIFD` + FHD `SubIFD[0]` segment layout, lens-agnostic `0xC7D5` + per-frame `f08` AWB & `f10` Auto WB, FX/DX/16:9/1:1 crops, 1.0–7.0 bpp TicoRAW tiers, C7D5 CRCs, MakerNote merge, truncation & corruption fuzzing | passed |
| Host unit test `tests/test_icons.py` (4/4): analytic-geometry 72×36, 64×32, 68×36 8-bit grayscale PNG structure & reproducibility | passed |
| `zf-qemu` + `zf-topscreen` coexistence (5/5 phases): `boot` → `activate` (`m=0`, Cave A/B staged, `armed=0`, all 36 hook sites + 6 `.data` words stock, `zf-topscreen` live) → `cmod_on` + `c15_c20` (all 36 sites patched, `armed=1`, `0x0A02AE777C = 30`, `0x7022` icon) → `cmod_off` (all 36 sites + 6 `.data` words restored, `zf-topscreen` intact, `ZFBS.SEL` persisted, 0 serial faults) | passed |
| Nikon Zf C 3.01 real camera — H+ 12-bit RAW at 14 / 15 / 16 / 17 fps (mechanical shutter; verified `14.00 / 15.00–15.09 / 16.00–16.16` and up to `16.81 fps` (`59.47 ms` at 1/1000 s, `60.8–61.1 ms` at 1/500 s) across 152 frames with *Photo flicker reduction* Off, and `15.00 fps` AC peak quantization with it On) | passed (v0.2–v0.4.2) |
| Nikon Zf C 3.01 real camera — C15 / C20 / C25 / C30 live `.NEF` + Fine★ `.JPG`, 0.5 s pre-capture, 98-frame continuous RAW burst, 2-card Role 2 (307/307 `.NEF` decoded, 140/140 Fine★ `.JPG` + VGA/FHD valid), and `ZFBS.SEL` persistence | passed (v0.4.0) |

Not yet measured on a real camera: first-load 14-bit reset & `0x0600040A` NVRAM-write suppression across H+ power-off, HSFC Hook X remaining-shots & `SubIFD[0]` FHD zoom on-camera, H+ rate with the electronic shutter, 15 / 16 fps with EFCS, DX/16:9/1:1 crops in HSFC, and HE★ / 6.0 / 7.0 bpp tiers on-camera (all verified in host tests and `zf-qemu`).

## Disclaimer

This is an unofficial, independent project. It is **not affiliated with, authorised, or endorsed
by Nikon Corporation** or by the Fenestra / WonderLantern authors. "Nikon" and "Zf" are trademarks
of their owners and are used only to describe compatibility.

This repository contains no Nikon firmware, no decrypted or modified firmware images, and no
Nikon code; it contains only original source code, the minimal instruction words and addresses
needed to verify the hook sites, a minimal `0xC7D5` NEF metadata template, and documentation. You
must supply your own camera and firmware.

The software is provided **as is, without warranty of any kind**. Modifying camera firmware
behaviour can void your warranty, damage data, or make the camera malfunction. You are solely
responsible for any use. Do not use it on a camera you cannot afford to have fail.

## License

[CC BY-NC-SA 4.0](LICENSE), the same license as Fenestra, with the
[commercial photography permission](EXCEPTIONS.md) that Fenestra also applies: you may use the module
for paid photo and video work with your own cameras, but you may not sell it or charge for
installing it. See [NOTICE.md](NOTICE.md).
