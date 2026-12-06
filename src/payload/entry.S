/* zf-burst v0.4 EL1 payload: cave header, hook thunks and the two stackless stubs.
 *
 * Rules every thunk follows:
 *  - call thunks (a BL / B site or a function pointer replaced by a C function): x1..x17 and NZCV are preserved, x0 is the
 *    result. The firmware may have been built with inter-procedural register allocation, so a caller may rely on more than
 *    AAPCS guarantees; only x0 changes.
 *  - pre thunks (function entry, then stock): x0..x17 and NZCV preserved, the C hook returns nothing, the displaced first
 *    instruction (PC-independent) runs after the restore, then a direct branch to the next stock instruction.
 *  - the C code is built with -ffixed-x18.
 * Continuation and stock addresses come from tools/generate_payload.py through --defsym. */
        .section .text.head, "ax"
        .global zfb_head
zfb_head:
        .word   0x4342465A              /* "ZFBC" */
        .word   ZFB_PAYLOAD_VERSION
        .quad   0                       /* +8: state block address, patched by the module before upload */

        .text

.macro CALL_THUNK name, fn
        .global \name
        .type \name, %function
\name:
        sub     sp, sp, #0xa0
        stp     x29, x30, [sp, #0x00]
        stp     x1, x2, [sp, #0x10]
        stp     x3, x4, [sp, #0x20]
        stp     x5, x6, [sp, #0x30]
        stp     x7, x8, [sp, #0x40]
        stp     x9, x10, [sp, #0x50]
        stp     x11, x12, [sp, #0x60]
        stp     x13, x14, [sp, #0x70]
        stp     x15, x16, [sp, #0x80]
        mrs     x9, nzcv
        stp     x17, x9, [sp, #0x90]
        ldr     x9, [sp, #0x50]
        bl      \fn
        ldp     x17, x9, [sp, #0x90]
        msr     nzcv, x9
        ldp     x15, x16, [sp, #0x80]
        ldp     x13, x14, [sp, #0x70]
        ldp     x11, x12, [sp, #0x60]
        ldp     x9, x10, [sp, #0x50]
        ldp     x7, x8, [sp, #0x40]
        ldp     x5, x6, [sp, #0x30]
        ldp     x3, x4, [sp, #0x20]
        ldp     x1, x2, [sp, #0x10]
        ldp     x29, x30, [sp, #0x00]
        add     sp, sp, #0xa0
        ret
        .size \name, . - \name
.endm

.macro SAVE_ALL
        sub     sp, sp, #0xb0
        stp     x29, x30, [sp, #0x00]
        stp     x0, x1, [sp, #0x10]
        stp     x2, x3, [sp, #0x20]
        stp     x4, x5, [sp, #0x30]
        stp     x6, x7, [sp, #0x40]
        stp     x8, x9, [sp, #0x50]
        stp     x10, x11, [sp, #0x60]
        stp     x12, x13, [sp, #0x70]
        stp     x14, x15, [sp, #0x80]
        mrs     x9, nzcv
        stp     x16, x17, [sp, #0x90]
        str     x9, [sp, #0xa0]
        ldr     x9, [sp, #0x58]
.endm

.macro RESTORE_ALL_BUT_X8
        ldr     x9, [sp, #0xa0]
        msr     nzcv, x9
        ldp     x16, x17, [sp, #0x90]
        ldp     x14, x15, [sp, #0x80]
        ldp     x12, x13, [sp, #0x70]
        ldp     x10, x11, [sp, #0x60]
        ldr     x9, [sp, #0x58]
        ldp     x6, x7, [sp, #0x40]
        ldp     x4, x5, [sp, #0x30]
        ldp     x2, x3, [sp, #0x20]
        ldp     x0, x1, [sp, #0x10]
        ldp     x29, x30, [sp, #0x00]
        add     sp, sp, #0xb0
.endm

.macro RESTORE_ALL
        ldr     x8, [sp, #0x50]
        RESTORE_ALL_BUT_X8
.endm

.macro PRE_THUNK name, fn, displaced, cont
        .global \name
        .type \name, %function
\name:
        SAVE_ALL
        bl      \fn
        RESTORE_ALL
        .inst   \displaced
        b       \cont
        .size \name, . - \name
.endm

/* ---- call thunks */
        CALL_THUNK t_hook_e,       hook_e          /* BL 0x410183FC: ring slot alloc */
        CALL_THUNK t_hook_d,       hook_d          /* BL 0x40E6D648: ring TDEC start */
        CALL_THUNK t_hook_r,       hook_r          /* BL 0x40F5E5B8: ready-gate margin */
        CALL_THUNK t_hook_write,   hook_write      /* BL 0x40E67CB4: Sink 0 write */
        CALL_THUNK t_hook_d3rule,  hook_d3rule     /* BL 0x405230B0: d3 row rule */
        CALL_THUNK t_hook_buf_pub, hook_buf_pub    /* BL 0x40F60C64: HSFC rXX publish */
        CALL_THUNK t_hook_expand,  hook_expand     /* BL 0x4087355C: DCF expand (HSFC RAW remaining shots) */
        CALL_THUNK t_hook_s,       hook_s          /* B  0x41018448: ring slot size getter (replaced) */
        CALL_THUNK t_pre_c30,      pre_count_c30   /* .data 0x0A02AE7498 */
        CALL_THUNK t_pre_c15,      pre_count_c15   /* .data 0x0A02AE74B0 */
        CALL_THUNK t_post_c30,     post_count_c30  /* .data 0x0A02AE7478 */
        CALL_THUNK t_post_c15,     post_count_c15  /* .data 0x0A02AE7490 */
        CALL_THUNK t_d3_slot3,     d3_slot3        /* .data 0x0A028EE430 */
        CALL_THUNK t_rawrec_slot3, rawrec_slot3    /* .data 0x0A028EA920 */
        CALL_THUNK t_cb_qcode,     cb_qcode        /* .data rec[112, 113]+0x30 */
        CALL_THUNK t_cb_ocode,     cb_ocode        /* .data rec[114, 115]+0x30 */
        CALL_THUNK t_cb_qstar,     cb_qstar        /* .data rec[116]+0x30 */
        CALL_THUNK t_cb_ostar,     cb_ostar        /* .data rec[117]+0x30 */
        CALL_THUNK t_cb_mode,      cb_mode         /* .data rec[93, 129, 130]+0x30 */
        CALL_THUNK t_icon_index,   icon_index      /* B  0x40338A1C (replaced) */
        CALL_THUNK t_icon_value,   icon_value      /* B  0x40338AEC (replaced) */

/* ---- BL 0x40E6D6C8: ring slot free after decode; passes (x0=E, x1=x23=R), preserves x1..x17 + NZCV */
        .global t_hook_hold
        .type t_hook_hold, %function
t_hook_hold:
        sub     sp, sp, #0xa0
        stp     x29, x30, [sp, #0x00]
        stp     x1, x2, [sp, #0x10]
        stp     x3, x4, [sp, #0x20]
        stp     x5, x6, [sp, #0x30]
        stp     x7, x8, [sp, #0x40]
        stp     x9, x10, [sp, #0x50]
        stp     x11, x12, [sp, #0x60]
        stp     x13, x14, [sp, #0x70]
        stp     x15, x16, [sp, #0x80]
        mrs     x9, nzcv
        stp     x17, x9, [sp, #0x90]
        ldr     x9, [sp, #0x50]
        mov     x1, x23                 /* R verified in x23 at 0x40E6D6C4 */
        bl      hook_hold
        ldp     x17, x9, [sp, #0x90]
        msr     nzcv, x9
        ldp     x15, x16, [sp, #0x80]
        ldp     x13, x14, [sp, #0x70]
        ldp     x11, x12, [sp, #0x60]
        ldp     x9, x10, [sp, #0x50]
        ldp     x7, x8, [sp, #0x40]
        ldp     x5, x6, [sp, #0x30]
        ldp     x3, x4, [sp, #0x20]
        ldp     x1, x2, [sp, #0x10]
        ldp     x29, x30, [sp, #0x00]
        add     sp, sp, #0xa0
        ret
        .size t_hook_hold, . - t_hook_hold

/* ---- BL 0x403B5828: is_hsfc_photo_active prop_get(0x1F26); passes (w0=dsid, x1=caller_lr from [old_sp,#0x18]) */
        .global t_hook_g
        .type t_hook_g, %function
t_hook_g:
        sub     sp, sp, #0xa0
        stp     x29, x30, [sp, #0x00]
        stp     x1, x2, [sp, #0x10]
        stp     x3, x4, [sp, #0x20]
        stp     x5, x6, [sp, #0x30]
        stp     x7, x8, [sp, #0x40]
        stp     x9, x10, [sp, #0x50]
        stp     x11, x12, [sp, #0x60]
        stp     x13, x14, [sp, #0x70]
        stp     x15, x16, [sp, #0x80]
        mrs     x9, nzcv
        stp     x17, x9, [sp, #0x90]
        ldr     x9, [sp, #0x50]
        ldr     x1, [sp, #0xb8]         /* caller LR at [old_sp, #0x18] in 0x403B5810 frame */
        bl      hook_g
        ldp     x17, x9, [sp, #0x90]
        msr     nzcv, x9
        ldp     x15, x16, [sp, #0x80]
        ldp     x13, x14, [sp, #0x70]
        ldp     x11, x12, [sp, #0x60]
        ldp     x9, x10, [sp, #0x50]
        ldp     x7, x8, [sp, #0x40]
        ldp     x5, x6, [sp, #0x30]
        ldp     x3, x4, [sp, #0x20]
        ldp     x1, x2, [sp, #0x10]
        ldp     x29, x30, [sp, #0x00]
        add     sp, sp, #0xa0
        ret
        .size t_hook_g, . - t_hook_g

/* ---- pre thunks */
        PRE_THUNK p_submit,   submit_pre,   0xD101C3FF, CONT_SUBMIT     /* 0x40F5AA70 sub sp,sp,#0x70 */
        PRE_THUNK p_teardown, teardown_pre, 0xF81D0FF6, CONT_TEARDOWN   /* 0x40E68920 str x22,[sp,#-0x30]! */
        PRE_THUNK p_cap,      cap_pre,      0xA9BA6FFC, CONT_CAP        /* 0x40FDB278 stp x28,x27,[sp,#-0x60]! */

/* ---- 0x40E51D4C `mov w8, #2` in the TENC request builder: w8 = rate index; every other register kept */
        .global p_rate
        .type p_rate, %function
p_rate:
        SAVE_ALL
        mov     x0, x20                 /* G_REQ (+0 lane) */
        bl      t_rate
        mov     w8, w0
        RESTORE_ALL_BUT_X8
        b       CONT_RATE
        .size p_rate, . - p_rate

/* ---- 0x404F76A4 `str w8, [x21]` in the i-menu tile release-mode kind setter: unlock Image quality tile in C15/C30 */
        .global p_imenu_kind
        .type p_imenu_kind, %function
p_imenu_kind:
        SAVE_ALL
        mov     w0, w8
        bl      imenu_kind
        mov     w8, w0
        RESTORE_ALL_BUT_X8
        .inst   0xB90002A8              /* str w8, [x21] */
        b       CONT_IMENU
        .size p_imenu_kind, . - p_imenu_kind

/* ---- sensor fraction jump-table entries (type 8 / type 17), reached by br x8 from 0x41136D74 (x8, x9 dead):
 * frac_want() returns num << 32 | den to store at [x4], or 0 for the stock entry with all argument registers intact. */
.macro FRAC_THUNK name, stock
        .global \name
        .type \name, %function
\name:
        SAVE_ALL
        bl      frac_want
        mov     x8, x0
        str     x8, [sp, #0x50]
        RESTORE_ALL
        cbz     x8, 1f
        lsr     x9, x8, #32
        str     w9, [x4]
        str     w8, [x4, #4]
        ret
1:      b       \stock
        .size \name, . - \name
.endm
        FRAC_THUNK f_frac8,  STOCK_FRAC8
        FRAC_THUNK f_frac17, STOCK_FRAC17

/* ---- 0x40338F48 `str x8,[x2]` at the end of camera.menu.text.get (x8 = UTF-16LE text, w9 = bytes, w1 = text id).
 * "C15" (0x0837, Arabic has a U+202B prefix) / "C30" (0x0656) -> "C20" / "C25" while the slot runs at 20 / 25 fps.
 * Fast path touches nothing; the slow path keeps x11..x14 on the stack and uses x10. */
        .global s_text
        .type s_text, %function
s_text:
        cmp     w1, #0x837
        b.eq    1f
        cmp     w1, #0x656
        b.eq    1f
0:      str     x8, [x2]
        str     w9, [x3]
        ret
1:      stp     x11, x12, [sp, #-32]!
        stp     x13, x14, [sp, #16]
        ldr     x10, =(ZFB_CAVE_A + 8)
        ldr     x10, [x10]
        cbz     x10, 9f
        ldr     w11, [x10]
        ldr     w12, =0x5346425A
        cmp     w11, w12
        b.ne    9f
        ldr     w11, [x10, #4]          /* armed */
        cbz     w11, 9f
        cmp     w1, #0x837
        b.ne    2f
        ldr     w11, [x10, #0x0c]       /* c15_fps */
        add     x12, x10, #0x80
        b       3f
2:      ldr     w11, [x10, #0x10]       /* c30_fps */
        add     x12, x10, #0x90
3:      cmp     w11, #20
        b.eq    4f
        cmp     w11, #25
        b.ne    9f
        mov     w13, #0x35              /* '5' */
        b       5f
4:      mov     w13, #0x30              /* '0' */
5:      cmp     w9, #6
        b.lo    9f
        cmp     w9, #16
        b.hi    9f
        tbnz    w9, #0, 9f
        mov     w14, #0
6:      ldrh    w11, [x8, x14]
        strh    w11, [x12, x14]
        add     w14, w14, #2
        cmp     w14, w9
        b.lo    6b
        mov     w14, #0
7:      ldrh    w11, [x12, x14]
        cmp     w11, #0x43              /* 'C' */
        b.eq    8f
        add     w14, w14, #2
        add     w11, w14, #6
        cmp     w11, w9
        b.ls    7b
        b       9f
8:      add     x14, x12, x14
        mov     w11, #0x32              /* '2' */
        strh    w11, [x14, #2]
        strh    w13, [x14, #4]
        mov     x8, x12
9:      ldp     x13, x14, [sp, #16]
        ldp     x11, x12, [sp], #32
        b       0b
        .ltorg
        .size s_text, . - s_text

/* ---- 0x40428C98 `b 0x4042AD8C` in the Live View release-mode OSD slot (w3 = 64x32 fill id, w4 = 68x36 outline id;
 * x30 already popped). x8..x10 only, no calls. */
        .global s_lvosd
        .type s_lvosd, %function
s_lvosd:
        ldr     x9, =(ZFB_CAVE_A + 8)
        ldr     x9, [x9]
        cbz     x9, 9f
        ldr     w10, [x9]
        ldr     w8, =0x5346425A
        cmp     w10, w8
        b.ne    9f
        ldr     w10, [x9, #4]           /* armed */
        cbz     w10, 9f
        mov     w8, #0x0a59             /* C15 fill */
        cmp     w3, w8
        b.ne    1f
        ldr     w10, [x9, #0x0c]
        b       2f
1:      mov     w8, #0x0a52             /* C30 fill */
        cmp     w3, w8
        b.ne    9f
        ldr     w10, [x9, #0x10]
2:      cmp     w10, #20
        b.eq    3f
        cmp     w10, #25
        b.ne    9f
        mov     w3, #0x7023
        b       4f
3:      mov     w3, #0x7022
4:      add     w4, w3, #2              /* 0x7024 / 0x7025 outline */
9:      b       CONT_LVOSD
        .ltorg
        .size s_lvosd, . - s_lvosd
