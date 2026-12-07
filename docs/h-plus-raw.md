<p align="right"><b>English</b> | <a href="h-plus-raw.zh-CN.md">简体中文</a></p>

# Nikon Zf C 3.01: why NEF in H+ is 11 fps, and what zf-burst changes

Notes behind the **H+** part of `zf-burst` (module id `zf-burst`). For the v0.4 C15 / C30 RAW,
pre-capture, and C20 / C25 notes see [hsfc-precapture.md](hsfc-precapture.md). Addresses are EXPEED
virtual addresses in the C 3.01 EG image (load base `0x40160000`). They were found by static
disassembly and checked with memory reads in the zf-qemu emulator. The stock EG and the Fenestra
cores are identical at every address below.

## Stock rates

Nikon's Zf manual gives continuous H (extended), H+, as 14 fps for JPEG/HEIF and 11 fps for NEF (RAW) and NEF + JPEG/HEIF
with the mechanical or electronic front-curtain shutter. With the electronic shutter (silent mode) it gives 15 fps for JPEG
and 8.3 fps for NEF.

## The CH / CH* interval table

The firmware has a table of frame intervals in milliseconds in writable `.data` at `0x0A02B71FD0`: 3 rows (shutter: mechanical,
electronic front-curtain, electronic) × {CH, CH extended} × {12-bit, 14-bit}, `u32`:

| Row | CH 12-bit | CH 14-bit | CH ext. 12-bit | CH ext. 14-bit |
|---|---|---|---|---|
| mechanical | 128 | 144 | 71 | 89 |
| EFCS | 106 | 121 | 71 | 89 |
| electronic | 100 | 152 | 66 | 120 |

These are exactly the manual's rates (71 ms = 14 fps, 89 ms = 11.2 fps, …). It is read by `0x40F07EE0` / `0x40F07FE0` (column =
the capture bit-depth flag, row = derived key `0x1FE6`); the capture set-up `0x40F53D80` stores `1,000,000 / ms` at `+0x390`.

What changing it does, measured on a real camera (mechanical shutter, rate from the NEF sub-second capture times):

- **14-bit:** setting the 14-bit CH-extended entry to 71 ms left NEF at 11 fps. The 14-bit readout (about 52 ms for a full
  frame) plus the shutter cycle is longer than 71 ms, so the camera is readout-bound.
- **12-bit:** with the bit depth at 12 bit (below), the 12-bit entry sets the pace: 71 ms → 14.0 fps, 66 ms → 15.0–15.2 fps,
  62 ms → 16.0–16.2 fps, and 58 ms → 16.2–16.5 fps at 1/500 s (`60.8–61.5 ms`) and 16.5–16.8 fps at 1/1000–1/2000 s
  (`59.5–60.5 ms`). Entries of 55, 52 and 50 ms — and even bypassing the H+ pacing sleep (`0x40F0B5E4`) — all hit the exact
  same `~58.5 ms + exposure` floor (`59.47 ms` = `16.81 fps` at 1/1000 s across 152 mechanical-shutter 12-bit NEFs): the
  camera's own 12-bit sensor readout (`27.87 ms`, IMX410 Still Type 7) plus the mechanical shutter and Live View cycle floor.
  For that reason `17 fps (58 ms)` is the fastest *H+ speed* option offered.
- **Slow shutter speeds:** at 1/125 s every setting gave about 13 fps; the exposure adds to every frame.
- **Photo flicker reduction:** `eDSID_Setting_StillFlickerReduction` (`0x0600042F`, descriptor `#193`, RAM `0x0A03E4AC98`,
  `0 = Off`, `1 = On`; effective derived key `0x1F6E`, descriptor `#2445`, RAM `0x0A03E5C378`; live detected flag `0x266C`,
  descriptor `#3015`, RAM `0x0A03E5CE24`). Under 50/60 Hz AC lighting, the mechanical/EFCS release loop delays each shutter
  release to the next brightness peak (`0x40F0B5D8..0x40F0B620`, skipped by Electronic Shutter). Every frame interval therefore
  rounds up to a multiple of the flicker half-cycle (`8.333 ms` at 60 Hz / 120 Hz peaks; `10.0 ms` at 50 Hz / 100 Hz peaks):
  on a real Zf under 60 Hz indoor lighting, `62 ms` (16 fps) and even `50 ms` both quantized to `8 × 8.333 ms = 66.67 ms`
  (`15.00 fps`), and 14-bit `89 ms` quantized to `11 × 8.333 ms = 91.67 ms` (`10.91 fps`). Turning *Photo flicker reduction*
  **Off** immediately restored unquantized pacing (`14.00 / 15.00–15.09 / 16.09–16.16 fps`).

## The bit-depth setting

- `eDSID_Setting_RawAdBits`, Data Store ID `0x0600040A`, default `1` = 14-bit, `0` = 12-bit. The Zf has no menu item for it,
  so stock NEF is always 14-bit.
- The capture uses a derived copy: key `0x1F16` (built in `0x40E9A28C`), cached by the status task at `0x0A03CD91A8`
  (handler `0x40FA2F78`). That cached value is the column the interval lookup reads, so it shows which depth the next capture
  uses.
- In zf-qemu, setting `0x0600040A` to `0` from the module's task changes `0x0A03CD91A8` from 1 to 0 within the first
  observation (< 10 s), and it stays there.

Settings access (as in Fenestra's photo-tools module), called through Fenestra native function bindings:

| Function | Address | Code at the address |
|---|---|---|
| `uint32_t prop_get(uint32_t id)` | `0x403F6118` | `b 0x410A1D54` |
| `uint32_t prop_set(uint32_t id, uint32_t value)` | `0x403F611C` | `b 0x410A205C` |

## Release mode

The status task (`0x40FA09D8`…`0x40FA0A38`) keeps the inputs of the interval lookup in RAM:

| Word | Source | Values |
|---|---|---|
| `0x0A03CD9188` | derived key `0x2000`, written at `0x40FA2B08` (code `0x40FA2AF8: mov x8,#0x9188; movk x8,#0x3cd,lsl 16`) | `1` = continuous |
| `0x0A03CD9194` | derived key `0x1F26`, written at `0x40FA3110` (code `0x40FA30EC: mov x21,#0x9194; ldr w8,[x19]`) | `0` = CL, `1` = CH, `2` = CH extended (H+) |
| `0x0A03CD91A8` | derived key `0x1F16` | capture bit depth, `1` = 14-bit, `0` = 12-bit |

The interval lookup treats `1 / 2` as CH extended (`0x40F07EE0`: `w0 == 1 && w1 == 2`). C15 and C30 have other values in the
second word.

## The module

1. Opens `core.machine` and checks six instruction words (preflight; 4-byte reads, because `core.machine` only accepts
   naturally aligned reads):

   | Address | Expected `u32` | Code |
   |---|---|---|
   | `0x403F6118` | `0x1432af0f` | `b 0x410A1D54` |
   | `0x403F611C` | `0x1432afd0` | `b 0x410A205C` |
   | `0x40FA2AF8` | `0xd2923108` | `mov x8,#0x9188` |
   | `0x40FA2AFC` | `0xf2a079a8` | `movk x8,#0x3cd,lsl 16` |
   | `0x40FA30EC` | `0xd2923295` | `mov x21,#0x9194` |
   | `0x40FA30F0` | `0xb9400268` | `ldr w8,[x19]` |

   Any difference: status "Wrong firmware, inactive", nothing is declared, read or set.
2. Declares `prop_get` / `prop_set` as native bindings (`zf.burst.dsget`, `zf.burst.dsset`).
3. Opens `core.translation`, translates the table page (read, then write access) and reads the three CH-extended words
   (`0x0A02B71FD8`, `…FE8`, `…FF8`, 8 bytes each: 12-bit ms low, 14-bit ms high). Each must have the stock 14-bit half and a
   12-bit half that is stock or a value the module writes (66, 62, 58; 55–50 from test builds), otherwise "table foreign" and the
   table is never written.
4. Opens `card.files`, allocates a 64-byte `core.memory` buffer for file paths, declares the camera's card delete function
   `remove(path)` (`0x402E6B78`, the serialized wrapper next to the rename Fenestra uses; its first word and its call
   `bl 0x408CD280` at `0x402E6BA0` are part of the preflight), reads `zfbs.sel`, builds the page. Saving: `remove`, then
   create `zfbs.sel` with `card.files`. Numbered `zfbsNNNN.sel` files from earlier versions are found by an exponential +
   binary search; if `zfbs.sel` is missing the newest is applied and saved as `zfbs.sel`, then all of them are deleted.
5. While idle, every few calls: reads the two release-mode words (`FX_MACHINE_READ`, 8 bytes at `0x0A03CD9188` and
   `0x0A03CD9190`), reads `0x0600040A`, and if it differs from the wanted value (`0` in H+ with the option on, else `1`) calls
   `prop_set` and reads it back; then reads the three table words and writes (`FX_MACHINE_WRITE` to the physical address, then
   `FX_MACHINE_CLEAN`) each whose 12-bit half differs from the chosen speed. The status row is redrawn only when its text changed.
6. On STOP (or `Off (stock)` for C15/C30): `prop_set(0x0600040A, 1)`, then the stock table words
   (and HSFC hooks/pointers/words are disarmed and restored via the busy guard; see
   [hsfc-precapture.md](hsfc-precapture.md)).

Resources (H+ path): Fenestra services `core.machine`, `core.translation` (optional: without it
*H+ speed* and HSFC are off), `card.files` (optional: without it settings are not remembered), and
`core.memory` (a 64-byte path buffer, plus the `0x38000`-byte HSFC state block and Caves A/B
`0x4126D000` / `0x41274000` when the HSFC preflight passes). Note that `0x0600040A` is **never**
set to `0` in C15 or C30: HSFC lane 10 is already 12-bit, and `want_bits()` keeps `0x0600040A = 1`
outside H+.
