#!/usr/bin/env python3
"""Generate src/zf_burst_payload.h for zf-burst.wlm (Nikon Zf C 3.01).

Compiles and links src/payload/{entry.S, hsfc.c, nef.c} into two DRAM .text caves:
  - Cave A: 0x4126D000..0x4126FFFF (12 KiB, entry.S + hsfc.c)
  - Cave B: 0x41274000..0x41276FFF (12 KiB, nef.c)

When --eg <path> is given (your own decrypted Zf C 3.01 EG payload), verifies:
  - every .text hook site's stock instruction word and continuation word;
  - every .data function-pointer and scalar word;
  - every firmware target function's entry word;
  - both cave ranges 0x4126D000..0x4126FFFF and 0x41274000..0x41276FFF are all-zero;
  - zero overlap with zf-topscreen (0x4127E000, 0x40FE1698, 0x408851E8) and Fenestra link81.
"""
from __future__ import annotations

import argparse
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

PAYLOAD_VERSION = 1
TEXT_BASE = 0x40160000
DATA_VMA = 0x0A02808000
DATA_OFF = 0x04777000

CAVE_A_VA = 0x4126D000
CAVE_B_VA = 0x41274000
CAVE_MAX = 0x3000  # 12 KiB each

DEFAULTS = {
    "ZFB_PAYLOAD_VERSION": PAYLOAD_VERSION,
    "ZFB_CAVE_A": CAVE_A_VA,
    "CONT_SUBMIT": 0x40F5AA74,
    "CONT_TEARDOWN": 0x40E68924,
    "CONT_CAP": 0x40FDB27C,
    "CONT_RATE": 0x40E51D50,
    "CONT_IMENU": 0x404F76A8,
    "CONT_LVOSD": 0x4042AD8C,
    "STOCK_FRAC8": 0x41136EA8,
    "STOCK_FRAC17": 0x41136E60,
}

# Ordered 0..18 (19 hooks): install 0 -> 18 (readers/teardown/hold/writer before producers/submit);
# restore 18 -> 0 (submit/producers before readers/teardown).
TEXT_HOOKS = [
    ("icon_index",   0x40338A1C, 0xD284CF09, "B",  "t_icon_index"),
    ("icon_value",   0x40338AEC, 0xD284CF08, "B",  "t_icon_value"),
    ("menu_text",    0x40338F48, 0xF9000048, "B",  "s_text"),
    ("lv_osd",       0x40428C98, 0x1400083D, "B",  "s_lvosd"),
    ("d3_rule",      0x405230B0, 0x97FA112B, "BL", "t_hook_d3rule"),
    ("pred_0x2f",    0x403B5828, 0x9401023C, "BL", "t_hook_g"),
    ("cap_update",   0x40FDB278, 0xA9BA6FFC, "B",  "p_cap"),
    ("imenu_kind",   0x404F76A4, 0xB90002A8, "B",  "p_imenu_kind"),
    ("tenc_rate",    0x40E51D4C, 0x321F03E8, "B",  "p_rate"),
    ("ring_alloc",   0x410183FC, 0x97FFE38E, "BL", "t_hook_e"),
    ("ring_size",    0x41018448, 0x7100041F, "B",  "t_hook_s"),
    ("tdec_start",   0x40E6D648, 0x97FF7F24, "BL", "t_hook_d"),
    ("ready_margin", 0x40F5E5B8, 0x97FC1FFD, "BL", "t_hook_r"),
    ("buf_pub",      0x40F60C64, 0x9400017E, "BL", "t_hook_buf_pub"),
    ("dcf_expand",   0x4087355C, 0x94002BF2, "BL", "t_hook_expand"),
    ("r_teardown",   0x40E68920, 0xF81D0FF6, "B",  "p_teardown"),
    ("ring_hold",    0x40E6D6C8, 0x9406AB5F, "BL", "t_hook_hold"),
    ("sink0_write",  0x40E67CB4, 0x97E18B45, "BL", "t_hook_write"),
    ("hsfc_submit",  0x40F5AA70, 0xD101C3FF, "B",  "p_submit"),
]

DATA_PTRS = [
    ("d3_slot3",      0x0A028EE430, 0x40523328, "t_d3_slot3"),
    ("rawrec_slot3",  0x0A028EA920, 0x405E7FF8, "t_rawrec_slot3"),
    ("pre_c30",       0x0A02AE7498, 0x40F61C30, "t_pre_c30"),
    ("pre_c15",       0x0A02AE74B0, 0x40F61C78, "t_pre_c15"),
    ("post_c30",      0x0A02AE7478, 0x40F5DEA0, "t_post_c30"),
    ("post_c15",      0x0A02AE7490, 0x40F5DED0, "t_post_c15"),
    ("frac_type8",    0x0A02BAFD38, 0x41136EA8, "f_frac8"),
    ("frac_type17",   0x0A02BAFD80, 0x41136E60, "f_frac17"),
    ("rec93_mode",    0x0A029596B0, 0x406A7B0C, "t_cb_mode"),
    ("rec112_qcode",  0x0A02959E68, 0x406A735C, "t_cb_qcode"),
    ("rec113_qkind",  0x0A02959ED0, 0x406A735C, "t_cb_qcode"),
    ("rec114_ograde", 0x0A02959F38, 0x406A7438, "t_cb_ocode"),
    ("rec115_otype",  0x0A02959FA0, 0x406A7438, "t_cb_ocode"),
    ("rec116_qstar",  0x0A0295A008, 0x406A7514, "t_cb_qstar"),
    ("rec117_ostar",  0x0A0295A070, 0x406A7514, "t_cb_ostar"),
    ("rec129_photo",  0x0A0295A550, 0x406A7B0C, "t_cb_mode"),
    ("rec130_rel",    0x0A0295A5B8, 0x406A7B0C, "t_cb_mode"),
]

DATA_WORDS = [
    ("c15_target_fps", 0x0A02AE777C, 0x0000000F),
    ("imenu12_c15",    0x0A02877558, 0x00000A59),
    ("imenu12_c30",    0x0A02877570, 0x00000A52),
    ("imenu7_c15",     0x0A028854D8, 0x00000A59),
    ("imenu7_c30",     0x0A028854F0, 0x00000A52),
    ("dial_c15_c30",   0x0A028B7488, 0x0A520A59),
]

CALLEE_PREFLIGHT = [
    (0x403F6118, 0x1432AF0F),  # prop_get
    (0x403F611C, 0x1432AFD0),  # prop_set
    (0x41011234, 0xA9BE53F5),  # alloc_slot
    (0x40E4D2D8, 0xD100C3FF),  # TDEC_START
    (0x41018444, 0x17FFE419),  # RING_FREE
    (0x40E665AC, 0x17FFC20B),  # READY_MARGIN
    (0x406CA9C8, 0xF81E0FF4),  # WRITE_ENTRY
    (0x403A755C, 0xA9BC63F9),  # RULE
    (0x40523328, 0xF81F0FFE),  # D3_SLOT3
    (0x405E7FF8, 0xF81F0FFE),  # RAWREC_SLOT3
    (0x4039E8D4, 0xA9BF7BF3),  # PRED7
    (0x4039E65C, 0xA9BF7BF3),  # SUB_39E65C
    (0x404B7A8C, 0xD28D6F08),  # IMENU_TILE
    (0x41146EC4, 0xD28B5D08),  # PA_TO_VA
    (0x40D30DEC, 0xA9BE53F5),  # DCACHE_INV_EX
    (0x40D30E74, 0xA9BE53F5),  # DCACHE_CLEAN_EX
    (0x4088445C, 0xA9BD5BF7),  # LOCK
    (0x408844DC, 0xA9BF7BF3),  # UNLOCK
    (0x4086EEF0, 0xF81C0FF8),  # DB_ADD
    (0x40869878, 0xD100C3FF),  # DB_CANCEL
    (0x408734CC, 0xF81B0FFC),  # DB_REMAIN
    (0x40869504, 0xA9BF7BF3),  # DCF_GET
    (0x408696A0, 0xA9BF7BF3),  # DCF_PUT
    (0x40F6125C, 0xD102C3FF),  # BUF_PUBLISH
    (0x406A5774, 0xD2907781),  # GUI_PROP_GET
    (0x406A56E4, 0x14156AEF),  # EVENT_SET
    (0x406A735C, 0xF81D0FF6),  # CB_QCODE
    (0x406A7438, 0xA9BD5BF7),  # CB_OCODE
    (0x406A7514, 0xB9404428),  # CB_STAR
    (0x406A7B0C, 0xA9BD5BF7),  # CB_MODE
    (0x4087E524, 0xA9BE53F5),  # EXPAND
]

ROOT = Path(__file__).resolve().parents[1]
PAYLOAD_DIR = ROOT / "src" / "payload"
OUT_HDR = ROOT / "src" / "zf_burst_payload.h"


def enc_branch(src: int, dst: int, link: bool) -> int:
    diff = dst - src
    assert diff % 4 == 0, f"unaligned branch {src:#x} -> {dst:#x}"
    imm = diff // 4
    assert -(1 << 25) <= imm < (1 << 25), f"branch out of range {src:#x} -> {dst:#x}"
    op = 0x94000000 if link else 0x14000000
    return op | (imm & 0x03FFFFFF)


LINKER_SCRIPT = f"""
MEMORY {{
    CAVE_A (rx) : ORIGIN = {CAVE_A_VA:#x}, LENGTH = {CAVE_MAX:#x}
    CAVE_B (rx) : ORIGIN = {CAVE_B_VA:#x}, LENGTH = {CAVE_MAX:#x}
}}
SECTIONS {{
    .cave_a {CAVE_A_VA:#x} : ALIGN(8) {{
        KEEP(*(.text.head))
        entry.o(.text .text.* .rodata .rodata.*)
        hsfc.o(.text .text.* .rodata .rodata.*)
        . = ALIGN(8);
    }} > CAVE_A

    .cave_b {CAVE_B_VA:#x} : ALIGN(8) {{
        nef.o(.text .text.* .rodata .rodata.*)
        *(.cave_b .cave_b.*)
        . = ALIGN(8);
    }} > CAVE_B

    .bad_rw (NOLOAD) : {{
        *(.data .data.* .bss .bss.* COMMON .got .got.* .plt .plt.* .iplt .igot.plt .rela.*)
    }}
    ASSERT(SIZEOF(.bad_rw) == 0, "writable or dynamic sections forbidden in EL1 caves")

    /DISCARD/ : {{
        *(.comment .comment.* .note.* .eh_frame* .ARM.attributes)
    }}
}}
"""


def build_caves(gcc: str, prefix: str) -> tuple[bytes, bytes, dict[str, int]]:
    cflags = [
        gcc, "-std=c11", "-Os", "-Wall", "-Wextra", "-Werror", "-Wconversion", "-Wshadow",
        "-ffreestanding", "-fno-builtin", "-mgeneral-regs-only", "-ffixed-x18", "-mstrict-align",
        "-mno-outline-atomics", "-fno-stack-protector", "-fno-unwind-tables", "-fno-asynchronous-unwind-tables",
        "-fno-pic", "-fno-pie", "-ffunction-sections", "-fdata-sections",
        "-I", str(PAYLOAD_DIR),
    ]
    with tempfile.TemporaryDirectory() as td:
        t = Path(td)
        entry_o, hsfc_o, nef_o = t / "entry.o", t / "hsfc.o", t / "nef.o"
        ld_path, elf_path = t / "caves.ld", t / "caves.elf"
        bin_a, bin_b = t / "cave_a.bin", t / "cave_b.bin"

        as_defs = [f"--defsym={k}={DEFAULTS[k]:#x}" for k in ("ZFB_PAYLOAD_VERSION", "ZFB_CAVE_A")]
        subprocess.run([f"{prefix}as", *as_defs, "-o", str(entry_o), str(PAYLOAD_DIR / "entry.S")], check=True)
        subprocess.run([*cflags, "-c", str(PAYLOAD_DIR / "hsfc.c"), "-o", str(hsfc_o)], check=True)
        subprocess.run([*cflags, "-c", str(PAYLOAD_DIR / "nef.c"), "-o", str(nef_o)], check=True)

        ld_path.write_text(LINKER_SCRIPT, encoding="utf-8")
        ld_defs = [f"--defsym={k}={v:#x}" for k, v in DEFAULTS.items()]
        ld_roots = sorted({sym for *_, sym in TEXT_HOOKS} | {sym for *_, sym in DATA_PTRS})
        ld_undefs = [f"--undefined={sym}" for sym in ld_roots]
        subprocess.run(
            [f"{prefix}ld", "-m", "aarch64elf", "--gc-sections", "--orphan-handling=error",
             "-T", str(ld_path), *ld_defs, *ld_undefs, "-e", "zfb_head",
             "entry.o", "hsfc.o", "nef.o", "-o", str(elf_path)],
            cwd=t, check=True,
        )
        subprocess.run([f"{prefix}objcopy", "-O", "binary", "-j", ".cave_a", str(elf_path), str(bin_a)], check=True)
        subprocess.run([f"{prefix}objcopy", "-O", "binary", "-j", ".cave_b", str(elf_path), str(bin_b)], check=True)

        nm_out = subprocess.check_output([f"{prefix}nm", "-n", str(elf_path)], text=True)
        syms: dict[str, int] = {}
        for line in nm_out.splitlines():
            parts = line.split()
            if len(parts) == 3:
                syms[parts[2]] = int(parts[0], 16)

        cave_a = bin_a.read_bytes()
        cave_b = bin_b.read_bytes()
        assert 16 <= len(cave_a) <= CAVE_MAX and len(cave_a) % 8 == 0, f"bad cave A size {len(cave_a)}"
        assert 16 <= len(cave_b) <= CAVE_MAX and len(cave_b) % 8 == 0, f"bad cave B size {len(cave_b)}"
        return cave_a, cave_b, syms


def verify_eg(eg_path: Path) -> None:
    eg = eg_path.read_bytes()
    r_text = lambda va: struct.unpack_from("<I", eg, va - TEXT_BASE)[0]
    r_data64 = lambda va: struct.unpack_from("<Q", eg, DATA_OFF + (va - DATA_VMA))[0]
    r_data32 = lambda va: struct.unpack_from("<I", eg, DATA_OFF + (va - DATA_VMA))[0]

    for name, va, orig, _, _ in TEXT_HOOKS:
        got = r_text(va)
        assert got == orig, f"{eg_path.name}: {name} @ {va:#x}: got {got:#010x}, expected {orig:#010x}"

    for name, va, orig, _ in DATA_PTRS:
        assert (va & 7) == 0, f"unaligned .data ptr {name} {va:#x}"
        got = r_data64(va)
        assert got == orig, f"{eg_path.name}: {name} @ {va:#x}: got {got:#018x}, expected {orig:#018x}"

    for name, va, orig in DATA_WORDS:
        assert (va & 3) == 0, f"unaligned .data word {name} {va:#x}"
        got = r_data32(va)
        assert got == orig, f"{eg_path.name}: {name} @ {va:#x}: got {got:#010x}, expected {orig:#010x}"

    for va, orig in CALLEE_PREFLIGHT:
        got = r_text(va)
        assert got == orig, f"{eg_path.name}: callee @ {va:#x}: got {got:#010x}, expected {orig:#010x}"

    assert eg[CAVE_A_VA - TEXT_BASE : CAVE_A_VA - TEXT_BASE + CAVE_MAX] == bytes(CAVE_MAX), f"{eg_path.name}: cave A non-zero"
    assert eg[CAVE_B_VA - TEXT_BASE : CAVE_B_VA - TEXT_BASE + CAVE_MAX] == bytes(CAVE_MAX), f"{eg_path.name}: cave B non-zero"

    # Explicit collision guard against zf-topscreen & Fenestra link81
    hook_vas = {va for _, va, _, _, _ in TEXT_HOOKS}
    assert hook_vas.isdisjoint({0x40FE1698, 0x408851E8, 0x40338EE8, 0x40338EF8}), "hook collision"


def format_bytes(name: str, data: bytes) -> str:
    lines = [f"static const uint8_t {name}[{len(data)}u] __attribute__((aligned(8))) = {{"]
    for off in range(0, len(data), 16):
        chunk = ", ".join(f"0x{b:02x}u" for b in data[off : off + 16])
        lines.append(f"    {chunk},")
    lines.append("};")
    return "\n".join(lines)


def render_header(cave_a: bytes, cave_b: bytes, syms: dict[str, int]) -> tuple[str, list[dict]]:
    text_new = []
    spec_rows = []
    for name, va, orig, kind, sym in TEXT_HOOKS:
        dst = syms[sym]
        patched = enc_branch(va, dst, kind == "BL")
        text_new.append((name, va, orig, patched, kind, sym, dst))
        spec_rows.append({
            "name": f"text.{name}", "va": f"0x{va:08x}", "size": 4,
            "orig": f"0x{orig:08x}", "new": f"0x{patched:08x}",
        })

    ptr_new = []
    for name, va, orig, sym in DATA_PTRS:
        dst = syms[sym]
        ptr_new.append((name, va, orig, dst, sym))
        spec_rows.append({
            "name": f"ptr.{name}", "va": f"0x{va:010x}", "size": 8,
            "orig": f"0x{orig:016x}", "new": f"0x{dst:016x}",
        })

    out = [
        "/* Auto-generated by tools/generate_payload.py -- DO NOT EDIT. */",
        "#ifndef ZF_BURST_PAYLOAD_H",
        "#define ZF_BURST_PAYLOAD_H",
        "#include <stdint.h>",
        "",
        f"#define ZFB_PAYLOAD_VERSION   {PAYLOAD_VERSION}u",
        f"#define ZFB_CAVE_A_VA         UINT64_C(0x{CAVE_A_VA:x})",
        f"#define ZFB_CAVE_B_VA         UINT64_C(0x{CAVE_B_VA:x})",
        f"#define ZFB_CAVE_A_BYTES      {len(cave_a)}u",
        f"#define ZFB_CAVE_B_BYTES      {len(cave_b)}u",
        f"#define ZFB_TEXT_HOOK_COUNT   {len(TEXT_HOOKS)}u",
        f"#define ZFB_DATA_PTR_COUNT    {len(DATA_PTRS)}u",
        f"#define ZFB_DATA_WORD_COUNT   {len(DATA_WORDS)}u",
        "",
        "/* Install 0 -> ZFB_TEXT_HOOK_COUNT - 1; restore in reverse order. */",
        "static const uint64_t zfb_text_va[ZFB_TEXT_HOOK_COUNT] = {",
    ]
    for name, va, _, _, _, _, _ in text_new:
        out.append(f"    UINT64_C(0x{va:08x}), /* {name} */")
    out.append("};")

    out.append("static const uint32_t zfb_text_orig[ZFB_TEXT_HOOK_COUNT] = {")
    for name, _, orig, _, _, _, _ in text_new:
        out.append(f"    UINT32_C(0x{orig:08x}), /* {name} */")
    out.append("};")

    out.append("static const uint32_t zfb_text_new[ZFB_TEXT_HOOK_COUNT] = {")
    for name, _, _, patched, kind, sym, dst in text_new:
        out.append(f"    UINT32_C(0x{patched:08x}), /* {name}: {kind.lower()} {sym} @ 0x{dst:x} */")
    out.append("};")

    out.append("")
    out.append("static const uint64_t zfb_ptr_va[ZFB_DATA_PTR_COUNT] = {")
    for name, va, _, _, _ in ptr_new:
        out.append(f"    UINT64_C(0x{va:010x}), /* {name} */")
    out.append("};")

    out.append("static const uint64_t zfb_ptr_orig[ZFB_DATA_PTR_COUNT] = {")
    for name, _, orig, _, _ in ptr_new:
        out.append(f"    UINT64_C(0x{orig:08x}), /* {name} */")
    out.append("};")

    out.append("static const uint64_t zfb_ptr_new[ZFB_DATA_PTR_COUNT] = {")
    for name, _, _, dst, sym in ptr_new:
        out.append(f"    UINT64_C(0x{dst:08x}), /* {name}: {sym} */")
    out.append("};")

    out.append("")
    out.append("static const uint64_t zfb_dword_va[ZFB_DATA_WORD_COUNT] = {")
    for name, va, _ in DATA_WORDS:
        out.append(f"    UINT64_C(0x{va:010x}), /* {name} */")
    out.append("};")

    out.append("static const uint32_t zfb_dword_orig[ZFB_DATA_WORD_COUNT] = {")
    for name, _, orig in DATA_WORDS:
        out.append(f"    UINT32_C(0x{orig:08x}), /* {name} */")
    out.append("};")

    out.append("")
    out.append(format_bytes("zfb_cave_a", cave_a))
    out.append("")
    out.append(format_bytes("zfb_cave_b", cave_b))
    out.append("")
    out.append("#endif")
    out.append("")
    return "\n".join(out), spec_rows


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--eg", action="append", default=[], type=Path,
                    help="decrypted Zf C 3.01 EG payload to verify against (repeatable)")
    ap.add_argument("--gcc", default="aarch64-linux-gnu-gcc", help="AArch64 GCC compiler")
    ap.add_argument("--binutils-prefix", default="aarch64-linux-gnu-", help="prefix for as/ld/objcopy/nm")
    ap.add_argument("--check", action="store_true", help="fail if src/zf_burst_payload.h would change")
    ap.add_argument("--dump-spec", "--hooks-json", dest="dump_spec", type=Path,
                    help="optional JSON path to dump hook/ptr table")
    args = ap.parse_args()

    for eg_path in args.eg:
        verify_eg(eg_path)

    cave_a, cave_b, syms = build_caves(args.gcc, args.binutils_prefix)
    hdr, spec_rows = render_header(cave_a, cave_b, syms)

    if args.dump_spec:
        args.dump_spec.parent.mkdir(parents=True, exist_ok=True)
        args.dump_spec.write_text(json.dumps(spec_rows, indent=2) + "\n", encoding="utf-8")

    if args.check:
        if not OUT_HDR.exists() or OUT_HDR.read_text(encoding="utf-8") != hdr:
            sys.stderr.write("error: src/zf_burst_payload.h is out of date\n")
            return 1
        print(f"ok: Cave A {len(cave_a)} B, Cave B {len(cave_b)} B")
        return 0

    OUT_HDR.write_text(hdr, encoding="utf-8")
    print(f"generated {OUT_HDR.relative_to(ROOT)}: Cave A {len(cave_a)} / {CAVE_MAX} B, Cave B {len(cave_b)} / {CAVE_MAX} B")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
