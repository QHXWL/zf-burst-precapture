<p align="right"><b>English</b> | <a href="hsfc-precapture.zh-CN.md">简体中文</a></p>

# Nikon Zf C 3.01: C15/C30 RAW, pre-capture, and C20/C25 in zf-burst v0.4

Technical notes behind the C15 / C30 high-speed frame capture (HSFC) features of `zf-burst` v0.4
(module id `zf-burst`). Addresses are EXPEED virtual addresses in the C 3.01 EG image (load base
`0x40160000`). Every `.text` and `.data` address below is identical in stock C 3.01 and the
Fenestra `link81` cores.

## Pipeline overview

Stock C15 and C30 on the Nikon Zf already encode every frame from the sensor into a TicoRAW ring
buffer in DRAM (Pool `0x3E`, 450 granules × `0x470400` B = 2.09 GB), decode it back to YUV,
encode the full-size L JPEG/HEIF and 640×424 / 1620×1080 previews, and then free the TicoRAW slot
without writing a `.NEF`.

`zf-burst` intercepts that stock pipeline cleanly from two 12 KiB EL1 DRAM caves — **Cave A**
(`0x4126D000..0x4126FFFF`, `entry.S` + hot HSFC hooks) and **Cave B** (`0x41274000..0x41276FFF`,
`nef.c` + Sink 0 NEF/DCF writer + Hook X `dcf_expand`) — plus a single mutable state block
allocated from `core.memory` (`0x38000` B, pointer stored at `0x4126D008`):

1. **Sensor readout & bit depth:** HSFC always runs on sensor lane 10 (`6064×4040`, 12-bit ADC
   direct stream into TENC). `zf-burst` **never** sets `RawAdBits` (`0x0600040A`) to `0` in C15 or
   C30 — doing so is unnecessary and would conflict with the H+ 12-bit guard. Because Nikon's TicoRAW
   ring descriptor uses the 14-bit sample domain (`BitsPerSample = 14`, black level `1008`), every
   emitted NEF carries `BitsPerSample = 14` and black level `1008` (writing `12` overexposes by 2 EV).
2. **TicoRAW bitrate & Pool `0x3E` ring:**
   - Hook T (`0x40E51D4C`), Hook E (`0x410183FC`), Hook S (`0x41018448`), Hook D (`0x40E6D648`),
     and Hook R (`0x40F5E5B8`, ready-gate margin `12 → 4`).
   - Slot sizing uses `payload(idx) + 0x1DA00` slack so stock HE (`0x8E0800`) stays at 2 granules
     (225 frames). Per-granule rate tagging (`gran_rate[450]`) lets in-flight slots decode at the
     rate they were encoded with, even if the user changes bitrate between bursts.
   - True Lossless RAW is not physically available on lane 10 (no Bayer DMA to DRAM, and 8-granule
     slots fail the ready gate). In *Follow camera* mode (`0x06000409`), `HE` → 3.0 bpp (idx 2, 225
     frames), `HE★` → 5.0 bpp (idx 4, 112 frames), and `Lossless` → `HE★` (5.0 bpp). Explicit module
     overrides offer `2.0`, `3.0` (HE), `4.0`, `5.0` (HE★), `6.0` (112 frames, same 4 granules as
     HE★), and `7.0` bpp (90 frames, 5 granules).
3. **NEF header builder & 2-card DCF writer:**
   - One submit hook (`0x40F5AA70`) handles both pre-release history frames and live full-press
     frames, so full-press 12-bit RAW / RAW+JPEG bursts also work with pre-capture turned off.
   - Ring hold (`0x40E6D6C8`) retains the Pool `0x3E` slot after TDEC decode; a teardown safety net
     (`0x40E68920`) frees retained slots on abort or card error; Sink 0 (`0x40E67CB4`, never Sink 1
     `"P:"` PTP/SnapBridge) builds the NEF header once per frame in Cave B (`nef_build`), writes it
     plus the TicoRAW strip via `WRITE_ENTRY(..., fmt=3)` explicit segments, registers/cancels DCF
     entries with `DB_ADD` / `DB_CANCEL` / locked `DB_REMAIN(1)`, and frees the slot when the last
     card entry finishes (`[job+0xBC] == 1`).
   - All four two-card roles are supported on SD + microSD: **Overflow**, **Backup**, **RAW primary
     + JPEG secondary**, and **JPEG + JPEG**.
   - **Image area & HLG:** FX (`6048×4032`) and DX (`3984×2656`, cropped from the `6064×4040` strip
     with origin `(1040, 692)`) are supported. `16:9` and `1:1` remain unavailable in HSFC. When
     Still tone mode is **HLG** (`0x06000F22 == 1`), the RAW path is refused and stock `.HIF` is
     written.
   - **JPEG quality, size & remaining shots:** Image quality (`RAW`, `RAW+JPEG`, `JPEG`), JPEG grade
     (`Fine`, `Normal`, `Basic`), and optimal-quality `★` follow the camera (`0x403B5828` scoped away
     from `0x403A75D8`, `0x40FDB278`, `0x404F76A4`, `hook_hold` `0x40E6D6C8`, and `REC_TABLE`
     callbacks). Companion JPEG size is fixed at **L** in HSFC. Hook X (`0x4087355C` → `0x4087E524`)
     adjusts the DCF remaining-shots plan to reflect `.NEF` / `RAW + JPEG` file sizes.
4. **Pre-capture (`0.1–1.0 s`) & menu grey-out:**
   - RW jump tables `0x0A02AE7498` / `0x0A02AE74B0` (pre-release) and `0x0A02AE7478` / `0x0A02AE7490`
     (post-release) compute `pre(fps, N) = (fps * N + 9) / 10` and `post(fps, opt) = (opt + 1) * fps`
     for 15, 20, 25, and 30 fps.
   - When *Pre-capture* is set to `Off (0 s)` or `On (0.1-1.0 s)`, Custom Setting `d3` is greyed out
     in the UI layer only (`0x405230B0` and `[0x0A028EE430]`), while `0x02001945` is synced (with a
     change-nudge) so the Live View / EVF badge and half-press standby gate match.
   - Photo Shooting → *RAW recording* (`[0x0A028EA920]`) is un-greyed in modded C15/C30 when
     *RAW compression* is `Follow camera`, and greyed out (only in modded C15/C30) when an explicit
     bitrate override is selected.
5. **C15/C30 speed (`15 / 20 / 25 / 30 fps`), labels, and icons:**
   - Sensor fraction RW jump-table entries `0x0A02BAFD38` (type 8) and `0x0A02BAFD80` (type 17)
     deliver `{20000, 1001}` (19.98 fps) or `{25000, 1001}` (24.98 fps) only in Photo Continuous
     C15/C30 (`req_class != 5`). When C15 runs at 20 or 25 fps, stage-2 decimation target
     `0x0A02AE777C` is raised from `15` to `30` (stride 1).
   - Text hook `0x40338F48` rewrites `"C15"` (`0x0837`, preserving Arabic `U+202B`) and `"C30"`
     (`0x0656`) to `"C20"` / `"C25"` across all 29 languages.
   - Icon hooks `0x40338A1C`, `0x40338AEC`, and `0x40428C98` plus the 6 RW tile slots
     (`0x0A02877558`/`70`, `0x0A028854D8`/`F0`, `0x0A028B7488`) serve six clean-room 8-bit grayscale
     PNGs (`0x7020..0x7025`, generated by `tools/generate_icons.py`) from `core.memory`. Synthetic
     IDs `0x7020..0x7025` resolve before the `armed` check so cached widgets keep working after Off.

## Safety, disarm, and coexistence

- **Default off:** `C15 + C30 mod` defaults to `Off (stock)` (`m=0`). On activation with `m=0`,
  Caves A & B and the `core.memory` state block are staged with `armed = 0`, while all 19 `.text`
  sites, 17 `.data` pointers, and 6 `.data` words remain untouched stock.
- **9-point HSFC busy guard:** Arming and disarming check all 8 firmware HSFC busy locations
  (`0x0A03CCB9F0`, `0x0A03CCBA18`, `0x0A03CCAE48`, `0x0A03CCE90C`, `0x0A03CCF264`, `0x0A03CCF270`,
  `0x0A03C967F8`, top byte of `0x0A0341C9EC`) plus the module's own `kept | tracked` counters.
- **Explicit `Off (stock)` restore:** Because current Fenestra `link81` builds do not deliver
  `FX_EVENT_STOP`, selecting `Off (stock)` clears `armed = 0` immediately, waits for two quiet
  polls ≥ 200 ms apart on the busy guard, and restores all 6 `.data` words, 17 `.data` pointers
  (reverse order), 19 `.text` instructions (reverse order), and saved `d3` properties to stock.
- **Cave coexistence:** Cave A (`0x4126D000..0x4126FFFF`) and Cave B (`0x41274000..0x41276FFF`)
  occupy unused, zero-filled pages of DRAM-backed code and are disjoint from
  [zf-topscreen](https://github.com/QHXWL/zf-topscreen) (`0x4127E000`). No hook site overlaps
  Fenestra `link81` or `zf-topscreen`.
