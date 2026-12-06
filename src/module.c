/* zf-burst.wlm v0.4:
 *  1. H+ (continuous H extended): 12-bit RAW at 14 / 15 / 16 fps (DS 0x0600040A = 0 only while in H+, 1 everywhere else;
 *     RW .data 0x0A02B71FD0 CH* 12-bit ms = stock 71/71/66, 66, or 62 ms).
 *  2. C15 / C30 high-speed frame capture (HSFC):
 *     - Follows camera Image quality (RAW, RAW+JPEG, RAW+HEIF, JPEG, HEIF; 12-bit sensor readout into 14-bit TicoRAW NEF,
 *       BitsPerSample 14 / black 1008; preserves 2-card Overflow, Backup, RAW-primary + JPEG-secondary, JPEG + JPEG;
 *       JPEG/HEIF grade & star follow the camera at L size; refuses RAW in HLG -> stock HEIF).
 *     - TicoRAW compression: Follow camera (0x06000409: HE 3.0, HE* 5.0, Lossless -> HE* 5.0) or 2.0..7.0 bpp override
 *       (greying out Photo "RAW recording" via [0x0A028EA920] only in modded C15/C30 when overridden).
 *     - Pre-capture: Stock (d3), Off (0 s), or On (0.1..1.0 s in 0.1 s steps); greys out d3 (Option A2), exposes
 *       Post-release in the module, syncs DS 0x02001945 for the LV/EVF badge and half-press gate, and scales frame counts
 *       to 15 / 20 / 25 / 30 fps via RW jump tables 0x0A02AE7498 / 0x0A02AE7478.
 *     - Speed: C15 -> 15 / 20 / 25 fps, C30 -> 30 / 25 / 20 fps (sensor fraction JT + stage-2 0x0A02AE777C), with live
 *       C20 / C25 text across all 29 languages and clean-room C20 / C25 72x36 / 64x32 / 68x36 PNG icons in core.memory.
 *     - Coexists with zf-topscreen (0x4127E000) and other modules: EL1 code in Caves A
 *       (0x4126D000) and B (0x41274000) only; explicit "Off (stock)" disarms first, waits on the 9-point HSFC busy guard,
 *       and restores every .text word, .data pointer, .data word, and d3 property to stock. */
#include "fenestra_sdk.h"
#include "fenestra_machine.h"
#include "fenestra_translation.h"
#include "fenestra_resources.h"

#include "payload/zf_c301.h"
#include "payload/zfb_state.h"
#include "icons_png.h"
#include "zf_burst_payload.h"

#define PROP_GET_ADDR   UINT64_C(0x403f6118)
#define PROP_SET_ADDR   UINT64_C(0x403f611c)
#define DS_RAW_AD_BITS  UINT32_C(0x0600040a)    /* 1 = 14-bit (stock), 0 = 12-bit (H+ only!) */
#define DS_PRE_BURST    UINT32_C(0x02001945)    /* d3 pre-release: 0 None, 1 0.3s, 2 0.5s, 3 1.0s */
#define DS_POST_BURST   UINT32_C(0x02001946)    /* d3 post-release: 0 1s, 1 2s, 2 3s, 3 Max */
#define NVRAM_INSN_VA   UINT64_C(0x40fdddF0)    /* 0x40FDDDBC: b.ne 0x40fdde50 (sz==0 -> no-op) */
#define NVRAM_INSN_VAL  UINT32_C(0x54000301)
#define NVRAM_DSID_VA   UINT64_C(0x0a02954210)  /* entry #74: dsid=0x0600040A, nv_off=0x92 */
#define NVRAM_DSID_VAL  UINT64_C(0x000000920600040a)
#define NVRAM_SZ_VA     UINT64_C(0x0a02954218)  /* entry #74 sz: 2 stock, 0 suppresses NVRAM write */
#define REL_A_VA        UINT64_C(0x0a03cd9188)  /* u32 key 0x2000 */
#define REL_B_VA        UINT64_C(0x0a03cd9190)  /* high u32 at 0x9194 = key 0x1F26 */
#define TABLE_VA        UINT64_C(0x0a02b71fd0)  /* H+ ms interval table */
#define CHX_VA(i)       (TABLE_VA + 8u + 16u * (uint64_t)(i))
#define NROWS           3u
#define NSPEED          3u
#define DRAM_MIN        UINT64_C(0x0a00000000)
#define DRAM_MAX        UINT64_C(0x0a40000000)
#define PA_MASK         UINT64_C(0x0000fffffffff000)
#define SEL_MAX         0xffffu
#define NPRE            8u
#define RM_ADDR         UINT64_C(0x402e6b78)
#define SEL_FILE        "zfbs.sel"
#define SEL_DIR         "A:\\FENESTRA\\"
#define PATH_BYTES      64u
#define LEG_OFF         32u
#define SEL_BUF_CAP     96u
#define UPLOAD_CHUNK    512u
#define POLL_EVERY      4u
#define QUIET_GAP_MS    200u
#define STOP_BUDGET_MS  1400u
#define CAVE_PAGES      3u

enum {
    UI_PAGE = 1u, UI_HMODE, UI_HSPEED, UI_CMOD, UI_C15, UI_C30,
    UI_RAWCOMP, UI_PRECAP, UI_PRE_DEC, UI_PRE_INC, UI_POST, UI_STATUS,
    UI_LAST = UI_STATUS
};

static const uint32_t k_stock[NROWS][2] = { { 71u, 89u }, { 71u, 89u }, { 66u, 120u } };
static const uint32_t k_speed_ms[NSPEED] = { 0u, 66u, 62u };
static const char k_speed_label[NSPEED][28] = { "14 fps (stock)", "15 fps (66 ms)", "16 fps (62 ms)" };
static const uint32_t k_legacy_ms[4] = { 58u, 55u, 52u, 50u };

static const char k_cmod_label[2][28] = { "Off (stock)", "On (RAW, speed, precap)" };
static const char k_c15_label[3][28]  = { "15 fps (stock)", "20 fps (C20)", "25 fps (C25)" };
static const char k_c30_label[3][28]  = { "30 fps (stock)", "25 fps (C25)", "20 fps (C20)" };
static const uint32_t k_c15_fps[3]    = { 15u, 20u, 25u };
static const uint32_t k_c30_fps[3]    = { 30u, 25u, 20u };
static const char k_rc_label[7][28]   = {
    "Follow camera", "2.0 bpp", "HE 3.0 bpp", "4.0 bpp", "HE* 5.0 bpp", "6.0 bpp", "7.0 bpp"
};
static const char k_pre_label[3][28]  = { "Stock (d3)", "Off (0 s)", "On (0.1-1.0 s)" };
static const char k_post_label[5][28] = { "Camera d3", "Max", "1 s", "2 s", "3 s" };
static const uint32_t k_post_ds[5]    = { 3u, 3u, 0u, 1u, 2u };

static const uint64_t k_pre_va[NPRE] = {
    UINT64_C(0x403f6118), UINT64_C(0x403f611c), UINT64_C(0x40fa2af8), UINT64_C(0x40fa2afc),
    UINT64_C(0x40fa30ec), UINT64_C(0x40fa30f0), UINT64_C(0x402e6b78), UINT64_C(0x402e6ba0)
};
static const uint32_t k_pre_val[NPRE] = {
    0x1432af0fu, 0x1432afd0u, 0xd2923108u, 0xf2a079a8u,
    0xd2923295u, 0xb9400268u, 0xf81e0ff4u, 0x941799b8u
};

#define NBUSY 8u
static const uint64_t k_busy_va[NBUSY] = {
    ZF_BUSY_FSM, ZF_BUSY_FRAMES, ZF_BUSY_HISTORY, ZF_BUSY_SUBMIT,
    ZF_BUSY_DEV1, ZF_BUSY_DEV2, ZF_G_WRITER_JOB, ZF_BUSY_HALF
};
static const uint8_t k_busy_bytes[NBUSY] = { 4u, 4u, 4u, 4u, 4u, 4u, 8u, 4u };

#define NINFO 4u
static const uint64_t k_info_va[NINFO] = { ZF_DS_QUALITY, ZF_DS_SIZE, ZF_DS_AREA, ZF_DS_TONE };

static const uint32_t k_png_len[6] = {
    ZFB_PNG_C20_72_BYTES, ZFB_PNG_C25_72_BYTES, ZFB_PNG_C20_64_BYTES,
    ZFB_PNG_C25_64_BYTES, ZFB_PNG_C20_68_BYTES, ZFB_PNG_C25_68_BYTES
};
static const uint8_t *png_blob(uint32_t i) {
    if (i == 0u) return zfb_png_c20_72;
    if (i == 1u) return zfb_png_c25_72;
    if (i == 2u) return zfb_png_c20_64;
    if (i == 3u) return zfb_png_c25_64;
    if (i == 4u) return zfb_png_c20_68;
    return zfb_png_c25_68;
}

enum {
    ST_OPEN_MACH = 0, ST_PRE, ST_DECL_GET, ST_OPEN_GET, ST_DECL_SET, ST_OPEN_SET,
    ST_OPEN_TRANS, ST_XL, ST_XLW, ST_TAB_CHECK,
    ST_NV_INSN, ST_NV_DSID, ST_NV_XL, ST_NV_XLW, ST_NV_SZ_RD,
    ST_NV_HEAL_GET, ST_NV_HEAL_SET, ST_NV_MASK_W, ST_NV_MASK_C,
    /* HSFC preflight */
    ST_CA_XL, ST_CA_XLW, ST_CB_XL, ST_CB_XLW,
    ST_TH_XL, ST_TH_XLW, ST_TH_RD,
    ST_DP_XL, ST_DP_XLW, ST_DP_RD,
    ST_DW_XL, ST_DW_XLW, ST_DW_RD,
    ST_CAVE_HDR0, ST_CAVE_HDR1, ST_REUSE_CHK,
    /* Files & core.memory */
    ST_OPEN_FILES, ST_OPEN_MEM, ST_ALLOC_PATH, ST_PATH_MAIN, ST_DECL_RM, ST_OPEN_RM,
    ST_ALLOC_STATE, ST_COPY_PNG, ST_COPY_ICON, ST_WRITE_MAGIC, ST_CLEAN_STATE,
    ST_DECL_CA, ST_OPEN_CA, ST_UP_CA, ST_PATCH_CA_ST, ST_CLEAN_CA, ST_SYNC_CA,
    ST_DECL_CB, ST_OPEN_CB, ST_UP_CB, ST_CLEAN_CB, ST_SYNC_CB,
    ST_MAIN_OPEN, ST_MAIN_READ, ST_MAIN_CLOSE,
    ST_PROBE_OPEN, ST_PROBE_CLOSE, ST_SEL_OPEN, ST_SEL_READ, ST_SEL_CLOSE,
    /* HSFC install / update / restore */
    ST_READ_ORIG_D3, ST_READ_ORIG_POST,
    ST_CFG_WRITE, ST_CFG_CLEAN,
    ST_INST_DW_W, ST_INST_DW_C,
    ST_INST_DP_W, ST_INST_DP_C,
    ST_INST_TH_W, ST_INST_TH_C, ST_INST_TH_S,
    ST_ARM_BUSY_RD, ST_ARM_KEPT_RD, ST_ARM_WRITE, ST_ARM_CLEAN,
    ST_D3_ALT, ST_D3_SET, ST_POST_SET,
    /* Disarm / Off (stock) / STOP */
    ST_DISARM_W, ST_DISARM_C,
    ST_DIS_BUSY_RD, ST_DIS_KEPT_RD,
    ST_REST_DW_W, ST_REST_DW_C,
    ST_REST_DP_W, ST_REST_DP_C,
    ST_REST_TH_W, ST_REST_TH_C, ST_REST_TH_S,
    ST_REST_D3, ST_REST_POST,
    /* Poll & UI */
    ST_UI_QUERY, ST_UI_ITEM, ST_IDLE,
    ST_REL_A, ST_REL_B, ST_PHOTO_MOVIE, ST_INFO_RD, ST_STAT_NEF, ST_STAT_ERR, ST_GET_BITS, ST_SET_BITS, ST_TAB_R, ST_TAB_W, ST_TAB_C,
    ST_SAVE_RM, ST_SAVE_OPEN, ST_SAVE_WRITE, ST_SAVE_CLOSE, ST_LEG_PATH, ST_LEG_RM,
    ST_STOP_CLOSE_FILE, ST_STOP_SET, ST_STOP_NV_W, ST_STOP_NV_C, ST_STOP_TW, ST_STOP_TC, ST_DONE
};

static FxSdkClient client;
static uint32_t stage, stopping, stop_timed_out, pre_i, ui_caps, ui_i, idle, refresh_ui, save_pending, save_tries, save_ok;
static uint64_t get_h, set_h, mach_h, trans_h, files_h, file_h, page_pa;
static uint64_t mem_h, path_buf, path_addr, rm_h;
static uint64_t state_buf, state_addr, ca_h, cb_h, ca_pa, cb_pa, probe_pa;

/* Persistent user settings (zfbs.sel) */
static uint32_t on = 1u;          /* h: 1 = 12-bit RAW in H+ */
static uint32_t sp;               /* s: H+ speed 0..2 (14/15/16 fps) */
static uint32_t hm;               /* m: C15/C30 mod 0=Off, 1=On (RAW+JPEG, speed, pre-capture) */
static uint32_t c15;              /* c: C15 speed 0=15, 1=20, 2=25 */
static uint32_t c30;              /* k: C30 speed 0=30, 1=25, 2=20 */
static uint32_t rc;               /* b: RAW compression 0=Follow, 1..6=2.0..7.0 bpp */
static uint32_t pm;               /* p: Pre-capture 0=Stock(d3), 1=Off(0s), 2=On(0.1..1.0s) */
static uint32_t pt = 5u;          /* t: tenths 1..10 (default 5 = 0.5 s) */
static uint32_t pr;               /* r: Post-release 0=Camera d3, 1=Max, 2=1s, 3=2s, 4=3s */
static uint32_t orig_d3 = 9u;     /* d: saved stock 0x02001945 (0..3, 9=unset) */
static uint32_t orig_post = 9u;   /* o: saved stock 0x02001946 (0..3, 9=unset) */

static uint32_t rel_a = 0xffffffffu, rel_b = 0xffffffffu, photo_movie, bits = 0xffffffffu, set_count;
static uint32_t last_want_bits = 0xffffffffu, err_fatal, poll_read_err;
static uint32_t info_rd[NINFO] = { 3u, 0u, 0u, 0u };
static uint32_t stat_nef, stat_fail, shown_nef, shown_fail;
static int32_t stat_err, shown_err;
static uint64_t cur[NROWS];
static uint32_t tab_ok, row, pre_ok, hsfc_ok, caves_ready, reuse_state, have_main, leg_n;
static uint64_t nvram_pa;
static uint32_t nvram_ok, nvram_masked, nvram_cur;
static const char *err, *tab_err, *hsfc_err;
static uint32_t selk, selphase, sel_last1, sel_first_missing;

/* HSFC patch tracking */
static uint32_t idx, up_off, cfg_idx, cur_armed, hsfc_dirty = 1u, d3_dirty, d3_overridden, post_overridden;
static uint32_t quiet_passes, busy_acc;
static uint64_t last_quiet_ms, stop_deadline_ms, cave_hdr0;
static uint64_t text_pa[ZFB_TEXT_HOOK_COUNT];
static uint32_t text_cur[ZFB_TEXT_HOOK_COUNT];
static uint64_t ptr_pa[ZFB_DATA_PTR_COUNT];
static uint64_t ptr_cur[ZFB_DATA_PTR_COUNT];
static uint64_t dword_pa[ZFB_DATA_WORD_COUNT];
static uint32_t dword_cur[ZFB_DATA_WORD_COUNT];
static struct zfb_icon icon_stage[6];
static uint32_t png_off[6];

/* ---- small pure helpers */
static void zero(void *p, uint32_t n) { for (uint32_t i = 0u; i < n; ++i) ((uint8_t *)p)[i] = 0u; }
static void copy_str(char *d, uint32_t cap, const char *s) {
    uint32_t i = 0u;
    if (!cap) return;
    while (s && s[i] && i + 1u < cap) { d[i] = s[i]; ++i; }
    d[i] = '\0';
}
static uint32_t put_str(char *d, uint32_t p, uint32_t cap, const char *s) {
    while (s && *s && p + 1u < cap) d[p++] = *s++;
    if (p < cap) d[p] = '\0';
    return p;
}
static uint32_t put_u32(char *d, uint32_t p, uint32_t cap, uint32_t v) {
    char t[10]; uint32_t n = 0u;
    do { t[n++] = (char)('0' + v % 10u); v /= 10u; } while (v && n < sizeof(t));
    while (n && p + 1u < cap) d[p++] = t[--n];
    if (p < cap) d[p] = '\0';
    return p;
}
static uint32_t put_i32(char *d, uint32_t p, uint32_t cap, int32_t v) {
    uint32_t u;
    if (v < 0) {
        p = put_str(d, p, cap, "-");
        u = (uint32_t)(-(v + 1)) + 1u;
    } else {
        u = (uint32_t)v;
    }
    return put_u32(d, p, cap, u);
}
static uint32_t put_hex32(char *d, uint32_t p, uint32_t cap, uint32_t v) {
    static const char hex[] = "0123456789ABCDEF";
    char t[8]; uint32_t n = 0u;
    do { t[n++] = hex[v & 0xfu]; v >>= 4; } while (v && n < sizeof(t));
    while (n && p + 1u < cap) d[p++] = t[--n];
    if (p < cap) d[p] = '\0';
    return p;
}

static int in_hplus(void) { return photo_movie != 1u && rel_a == 1u && rel_b == 2u; }
static int in_hsfc(void)  { return photo_movie != 1u && rel_a == 1u && (rel_b == 3u || rel_b == 6u); }
/* Mandatory coexistence rule: DS 0x0600040A = 0 ONLY in H+ and ONLY when NVRAM write suppression is active! */
static uint32_t want_bits(void) { return (nvram_ok && nvram_masked && on && !stopping && in_hplus()) ? 0u : 1u; }

static uint32_t pre_frames_for(uint32_t fps, uint32_t tenths) {
    if (tenths < 1u || tenths > 10u) return 0u;
    return (fps * tenths + 9u) / 10u;
}
static uint32_t post_frames_for(uint32_t fps, uint32_t opt) {
    return opt < 3u ? (opt + 1u) * fps : 0x7fffffffu;
}
static uint32_t d3_step_for(uint32_t tenths) {
    if (tenths == 0u) return 0u;
    if (tenths <= 3u) return 1u;
    if (tenths <= 5u) return 2u;
    return 3u;
}

static uint64_t w64(uint32_t lo, uint32_t hi) { return (uint64_t)lo | ((uint64_t)hi << 32); }
static uint64_t stock_word(uint32_t i) { return w64(k_stock[i][0], k_stock[i][1]); }
static uint64_t want_word(uint32_t i) {
    const uint32_t ms = (stopping || sp >= NSPEED) ? 0u : k_speed_ms[sp];
    return w64(ms ? ms : k_stock[i][0], k_stock[i][1]);
}
static int word_ok(uint32_t i, uint64_t v) {
    const uint32_t lo = (uint32_t)v, hi = (uint32_t)(v >> 32);
    if (hi != k_stock[i][1]) return 0;
    if (lo == k_stock[i][0]) return 1;
    for (uint32_t k = 1u; k < NSPEED; ++k) if (lo == k_speed_ms[k]) return 1;
    for (uint32_t k = 0u; k < 4u; ++k) if (lo == k_legacy_ms[k]) return 1;
    return 0;
}
static int dword_accept(uint32_t i, uint32_t v) {
    if (v == zfb_dword_orig[i]) return 1;
    if (i == 0u) return v == 30u;
    if (i >= 1u && i <= 4u) return v == 0x7022u || v == 0x7023u;
    if (i == 5u) {
        const uint32_t lo = v & 0xffffu, hi = v >> 16;
        const int ok_lo = (lo == 0x0a59u || lo == 0x7022u || lo == 0x7023u);
        const int ok_hi = (hi == 0x0a52u || hi == 0x7022u || hi == 0x7023u);
        return ok_lo && ok_hi;
    }
    return 0;
}
static uint32_t tile64_id(uint32_t fps, uint32_t stock_id) {
    if (hm == 0u || stopping) return stock_id;
    if (fps == 20u) return 0x7022u;
    if (fps == 25u) return 0x7023u;
    return stock_id;
}
static uint32_t want_dword(uint32_t i) {
    if (hm == 0u || stopping) return zfb_dword_orig[i];
    const uint32_t f15 = k_c15_fps[c15], f30 = k_c30_fps[c30];
    const uint32_t t15 = tile64_id(f15, 0x0a59u), t30 = tile64_id(f30, 0x0a52u);
    if (i == 0u) return f15 != 15u ? 30u : 15u;
    if (i == 1u || i == 3u) return t15;
    if (i == 2u || i == 4u) return t30;
    return t15 | (t30 << 16);
}
static uint32_t cfg_word(uint32_t k) {
    if (k == 0u) return rc;
    if (k == 1u) return k_c15_fps[c15];
    if (k == 2u) return k_c30_fps[c30];
    if (k == 3u) return pm;
    if (k == 4u) return pt;
    return hm ? (ZFB_F_RAWMOD | ZFB_F_GRADE) : 0u;
}
static uint32_t hooks_live_count(void) {
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < ZFB_TEXT_HOOK_COUNT; ++i) n += (text_cur[i] == zfb_text_new[i]);
    return n;
}
static uint32_t ptrs_live_count(void) {
    uint32_t n = 0u;
    for (uint32_t i = 0u; i < ZFB_DATA_PTR_COUNT; ++i) n += (ptr_cur[i] == zfb_ptr_new[i]);
    return n;
}
static int any_hsfc_patched(void) {
    if (cur_armed) return 1;
    if (hooks_live_count() != 0u || ptrs_live_count() != 0u) return 1;
    for (uint32_t i = 0u; i < ZFB_DATA_WORD_COUNT; ++i)
        if (dword_cur[i] != zfb_dword_orig[i]) return 1;
    return 0;
}

static uint64_t row_pa(uint32_t i) { return page_pa | (CHX_VA(i) & UINT64_C(0xfff)); }
static int pa_of(const FxServiceReply *r, uint64_t va, uint64_t *out) {
    if (!r || r->result != FX_OK) return 0;
    const uint64_t par = r->value[0];
    if (par == UINT64_MAX || (par & 1u)) return 0;
    const uint64_t pa = (par & PA_MASK) | (va & UINT64_C(0xfff));
    if (pa < DRAM_MIN || pa >= DRAM_MAX - 0x1000u) return 0;
    *out = pa;
    return 1;
}

/* ---- SDK request wrappers */
static FxResult call2(const FxServiceModule *api, uint64_t h, uint64_t a0, uint64_t a1) {
    const uint64_t a[8] = { a0, a1, 0u, 0u, 0u, 0u, 0u, 0u };
    return fx_sdk_platform(&client, api, FX_BIND_CALL, h, 0u, 0u, a, sizeof(a));
}
static FxResult declare_fn(const FxServiceModule *api, const char *name, uint64_t addr) {
    FxBindingInfo b;
    zero(&b, sizeof(b));
    b.kind = FX_BIND_FUNCTION; b.abi = FX_CALL_U64_8; b.version = 1u;
    b.capabilities = FX_SDK_NATIVE; b.address = addr;
    copy_str(b.name, (uint32_t)sizeof(b.name), name);
    return fx_sdk_declare(&client, api, &b);
}
static FxResult declare_cave(const FxServiceModule *api, const char *name, uint64_t pa, uint32_t bytes) {
    FxBindingInfo b;
    zero(&b, sizeof(b));
    b.kind = FX_BIND_TABLE; b.abi = FX_CALL_BYTES; b.version = 1u;
    b.flags = FX_BIND_READ | FX_BIND_WRITE; b.capabilities = FX_SDK_NATIVE;
    b.bytes = bytes; b.address = pa;
    copy_str(b.name, (uint32_t)sizeof(b.name), name);
    return fx_sdk_declare(&client, api, &b);
}
static FxResult mach(const FxServiceModule *api, uint32_t op, uint64_t addr, uint64_t value, uint32_t bytes) {
    FxMachineRequest r = { .address = addr, .value = value, .bytes = bytes, .reserved = 0u };
    return fx_sdk_platform(&client, api, FX_BIND_CALL, mach_h, op, 0u, &r, sizeof(r));
}
static FxResult mach_read(const FxServiceModule *api, uint64_t va, uint32_t bytes) {
    return mach(api, FX_MACHINE_READ, va, 0u, bytes);
}
static FxResult translate(const FxServiceModule *api, uint64_t a, uint32_t kind) {
    const uint64_t args[8] = { a, kind, 0u, 0u, 0u, 0u, 0u, 0u };
    return fx_sdk_platform(&client, api, FX_BIND_CALL, trans_h, 0u, 0u, args, sizeof(args));
}
static FxResult file_op(const FxServiceModule *api, uint32_t op, uint32_t mode, const char *name, uint64_t handle,
                        uint32_t bytes, const void *tail, uint32_t tail_n) {
    uint8_t pkt[sizeof(FxFileRequest) + SEL_BUF_CAP];
    FxFileRequest fr;
    zero(&fr, sizeof(fr));
    fr.mode = mode; fr.handle = handle; fr.bytes = bytes;
    if (name) copy_str(fr.name, (uint32_t)sizeof(fr.name), name);
    if (tail_n > SEL_BUF_CAP) tail_n = SEL_BUF_CAP;
    for (uint32_t i = 0u; i < sizeof(fr); ++i) pkt[i] = ((const uint8_t *)&fr)[i];
    for (uint32_t i = 0u; i < tail_n; ++i) pkt[sizeof(fr) + i] = ((const uint8_t *)tail)[i];
    return fx_sdk_platform(&client, api, FX_BIND_CALL, files_h, op, 0u, pkt, (uint32_t)sizeof(fr) + tail_n);
}
static FxResult path_write(const FxServiceModule *api, uint32_t off, const char *t, uint32_t n) {
    uint8_t pkt[sizeof(FxMemoryRequest) + 32u];
    const FxMemoryRequest r = { .handle = path_buf, .bytes = n, .offset = off };
    for (uint32_t i = 0u; i < sizeof(r); ++i) pkt[i] = ((const uint8_t *)&r)[i];
    for (uint32_t i = 0u; i < n && i < 32u; ++i) pkt[sizeof(r) + i] = (uint8_t)t[i];
    return fx_sdk_platform(&client, api, FX_BIND_CALL, mem_h, FX_MEMORY_WRITE, 0u, pkt, (uint32_t)sizeof(r) + n);
}
static uint32_t sel_path(char *d, uint32_t cap, const char *name) {
    return put_str(d, put_str(d, 0u, cap, SEL_DIR), cap, name) + 1u;
}

/* ---- .sel persistence: backward-compatible with v0.1..v0.3 (`zf-burst h=1 s=0 ...`) */
static void sel_name(char *n, uint32_t s) {
    static const char hex[] = "0123456789abcdef";
    n[0] = 'z'; n[1] = 'f'; n[2] = 'b'; n[3] = 's';
    for (uint32_t i = 0u; i < 4u; ++i) n[4u + i] = hex[(s >> (12u - 4u * i)) & 0xfu];
    n[8] = '.'; n[9] = 's'; n[10] = 'e'; n[11] = 'l'; n[12] = '\0';
}
static int sel_probe_result(int exists) {
    if (exists) sel_last1 = selk + 1u; else sel_first_missing = selk;
    if (selphase == 0u) {
        if (exists) {
            const uint32_t nk = selk ? selk * 2u : 1u;
            if (nk <= SEL_MAX) { selk = nk; return 1; }
            sel_first_missing = SEL_MAX + 1u;
        }
        selphase = 1u;
    }
    if (sel_last1 == 0u) return 0;
    if (sel_first_missing - (sel_last1 - 1u) > 1u) { selk = ((sel_last1 - 1u) + sel_first_missing) / 2u; return 1; }
    return 0;
}
static void sel_parse(const uint8_t *b, uint32_t n) {
    /* Legacy v0.0 had `m=1 e=0` with no `h=`: ignore `m=` if `e=` is present on the line. */
    int has_legacy_e = 0;
    for (uint32_t i = 0u; i + 2u < n; ++i)
        if ((i == 0u || b[i - 1u] == ' ' || b[i - 1u] == '\n') && b[i] == 'e' && b[i + 1u] == '=')
            has_legacy_e = 1;

    for (uint32_t i = 0u; i + 2u < n; ++i) {
        if (!(i == 0u || b[i - 1u] == ' ' || b[i - 1u] == '\n') || b[i + 1u] != '=') continue;
        const uint8_t key = b[i];
        uint32_t p = i + 2u, val = 0u, digits = 0u;
        while (p < n && b[p] >= '0' && b[p] <= '9' && digits < 3u) {
            val = val * 10u + (uint32_t)(b[p] - '0');
            ++p; ++digits;
        }
        if (!digits) continue;
        if (key == 'h' && val <= 1u) on = val;
        else if (key == 's' && val <= 6u) sp = val < NSPEED ? val : NSPEED - 1u;
        else if (key == 'm' && !has_legacy_e && val <= 2u) hm = val ? 1u : 0u;
        else if (key == 'c' && val <= 2u) c15 = val;
        else if (key == 'k' && val <= 2u) c30 = val;
        else if (key == 'b' && val <= 6u) rc = val;
        else if (key == 'p' && val <= 2u) pm = val;
        else if (key == 't' && val >= 1u && val <= 10u) pt = val;
        else if (key == 'r' && val <= 4u) pr = val;
        else if (key == 'd' && (val <= 3u || val == 9u)) orig_d3 = val;
        else if (key == 'o' && (val <= 3u || val == 9u)) orig_post = val;
    }
}
static uint32_t sel_format(char *t, uint32_t cap) {
    uint32_t p = put_str(t, 0u, cap, "zf-burst h=");
    p = put_u32(t, p, cap, on);
    p = put_str(t, p, cap, " s="); p = put_u32(t, p, cap, sp);
    p = put_str(t, p, cap, " m="); p = put_u32(t, p, cap, hm);
    p = put_str(t, p, cap, " c="); p = put_u32(t, p, cap, c15);
    p = put_str(t, p, cap, " k="); p = put_u32(t, p, cap, c30);
    p = put_str(t, p, cap, " b="); p = put_u32(t, p, cap, rc);
    p = put_str(t, p, cap, " p="); p = put_u32(t, p, cap, pm);
    p = put_str(t, p, cap, " t="); p = put_u32(t, p, cap, pt);
    p = put_str(t, p, cap, " r="); p = put_u32(t, p, cap, pr);
    p = put_str(t, p, cap, " d="); p = put_u32(t, p, cap, orig_d3 <= 3u ? orig_d3 : 9u);
    p = put_str(t, p, cap, " o="); p = put_u32(t, p, cap, orig_post <= 3u ? orig_post : 9u);
    return put_str(t, p, cap, "\n");
}

/* ---- UI formatting (all strings <= 27 chars, zero CJK-forbidden glyphs: no $ & ' < = ? @ \ ^ _ ` j q { | } ~) */
static void precap_step_text(char *s, uint32_t cap) {
    if (pm == 0u) { copy_str(s, cap, "Using camera d3"); return; }
    if (pm == 1u) { copy_str(s, cap, "Off (0 frames)"); return; }
    const uint32_t f15 = pre_frames_for(k_c15_fps[c15], pt);
    const uint32_t f30 = pre_frames_for(k_c30_fps[c30], pt);
    uint32_t p = 0u;
    if (pt == 10u) p = put_str(s, p, cap, "1.0 s (");
    else { p = put_str(s, p, cap, "0."); p = put_u32(s, p, cap, pt); p = put_str(s, p, cap, " s ("); }
    p = put_u32(s, p, cap, f15);
    p = put_str(s, p, cap, "f / ");
    p = put_u32(s, p, cap, f30);
    put_str(s, p, cap, "f)");
}

static void post_step_text(char *s, uint32_t cap) {
    if (pr == 0u) { copy_str(s, cap, "Burst limit when d3 off"); return; }
    if (pr == 1u) { copy_str(s, cap, "Max frames"); return; }
    const uint32_t opt = k_post_ds[pr];
    const uint32_t f15 = post_frames_for(k_c15_fps[c15], opt);
    const uint32_t f30 = post_frames_for(k_c30_fps[c30], opt);
    uint32_t p = put_u32(s, 0u, cap, opt + 1u);
    p = put_str(s, p, cap, " s (");
    p = put_u32(s, p, cap, f15);
    p = put_str(s, p, cap, "f / ");
    p = put_u32(s, p, cap, f30);
    put_str(s, p, cap, "f)");
}

static void format_counter_status(char *s, uint32_t cap, uint32_t n_nef, uint32_t n_fail, int32_t last_err) {
    const uint32_t lim = cap < 28u ? cap : 28u;
    if (n_fail > 0u) {
        const uint32_t nf = n_nef > 9999u ? 9999u : n_nef;
        const uint32_t fl = n_fail > 9999u ? 9999u : n_fail;
        if (last_err >= -999 && last_err <= 999 && nf <= 999u && fl <= 999u) {
            uint32_t p = put_str(s, 0u, lim, "Err ");
            p = put_i32(s, p, lim, last_err);
            p = put_str(s, p, lim, ": ");
            p = put_u32(s, p, lim, nf);
            p = put_str(s, p, lim, " NEF, ");
            p = put_u32(s, p, lim, fl);
            put_str(s, p, lim, " fail");
        } else if (last_err >= -9999 && last_err <= 9999) {
            uint32_t p = put_str(s, 0u, lim, "Err ");
            p = put_i32(s, p, lim, last_err);
            p = put_str(s, p, lim, ": ");
            p = put_u32(s, p, lim, nf);
            p = put_str(s, p, lim, "N ");
            p = put_u32(s, p, lim, fl);
            put_str(s, p, lim, "F");
        } else {
            uint32_t p = put_str(s, 0u, lim, "Err 0x");
            p = put_hex32(s, p, lim, (uint32_t)last_err);
            p = put_str(s, p, lim, ": ");
            p = put_u32(s, p, lim, nf);
            p = put_str(s, p, lim, "N ");
            p = put_u32(s, p, lim, fl);
            put_str(s, p, lim, "F");
        }
    } else {
        uint32_t p = put_str(s, 0u, lim, "Live: ");
        p = put_u32(s, p, lim, n_nef > 999999u ? 999999u : n_nef);
        put_str(s, p, lim, " NEF, 0 err");
    }
}

static void status_text(char *s, uint32_t cap) {
    if (err) { copy_str(s, cap, err); return; }
    if (in_hplus()) {
        uint32_t p = put_str(s, 0u, cap, "H+, ");
        p = put_str(s, p, cap, bits == 0u ? "12-bit" : bits == 1u ? "14-bit" : "--");
        if (tab_err) { put_str(s, p, cap, ", table --"); return; }
        if (!tab_ok) return;
        p = put_str(s, p, cap, ", ");
        p = put_u32(s, p, cap, (uint32_t)cur[0]);
        put_str(s, p, cap, " ms");
        return;
    }
    if (hm != 0u) {
        if (!hsfc_ok) { copy_str(s, cap, hsfc_err ? hsfc_err : "HSFC guard (stock)"); return; }
        if (cur_armed && stat_fail > 0u) {
            format_counter_status(s, cap, stat_nef, stat_fail, stat_err);
            return;
        }
        const uint32_t qual = info_rd[0], sz = info_rd[1], area = info_rd[2], tone = info_rd[3];
        if (in_hsfc()) {
            if (tone == 1u && qual <= 1u) { copy_str(s, cap, "HLG: RAW off, HEIF only"); return; }
            if (area == 4u || area == 8u) { copy_str(s, cap, "16:9/1:1 off in C15/C30"); return; }
            if (qual != 1u && sz != 0u)   { copy_str(s, cap, "C15/C30: JPG/HEIF is L"); return; }
            if (cur_armed && stat_nef > 0u) {
                format_counter_status(s, cap, stat_nef, 0u, 0);
                return;
            }
            const uint32_t fps = rel_b == 6u ? k_c15_fps[c15] : k_c30_fps[c30];
            uint32_t p = put_str(s, 0u, cap, "C");
            p = put_u32(s, p, cap, fps);
            p = put_str(s, p, cap, qual == 1u ? " RAW" : qual == 0u ? " RAW+JPG" : " JPG L");
            if (pm == 2u) {
                p = put_str(s, p, cap, " ");
                p = put_u32(s, p, cap, pre_frames_for(fps, pt));
                p = put_str(s, p, cap, "f");
            } else if (pm == 1u) {
                p = put_str(s, p, cap, " 0f");
            }
            put_str(s, p, cap, cur_armed ? " live" : " wait");
            return;
        }
        if (cur_armed && stat_nef > 0u) {
            format_counter_status(s, cap, stat_nef, 0u, 0);
            return;
        }
        copy_str(s, cap, cur_armed ? "HSFC hooks live" : "HSFC arming");
        return;
    }
    uint32_t p = put_str(s, 0u, cap, "not H+");
    p = put_str(s, p, cap, bits == 0u ? ", 12-bit" : bits == 1u ? ", 14-bit" : ", --");
    if (tab_err) { put_str(s, p, cap, ", table --"); return; }
    if (!tab_ok) return;
    p = put_str(s, p, cap, ", ");
    p = put_u32(s, p, cap, (uint32_t)cur[0]);
    put_str(s, p, cap, " ms");
}

static FxResult ui_item(const FxServiceModule *api, uint32_t id) {
    FxUiControl c = { .abi = FX_PLATFORM_ABI, .bytes = (uint32_t)sizeof(c), .id = id, .flags = FX_UI_VISIBLE | FX_UI_ENABLED };
    if (id == UI_PAGE) {
        c.kind = FX_UI_PAGE;
        if (ui_caps & FX_UI_CAP_ROOT) c.flags |= FX_UI_ROOT;
        copy_str(c.label, sizeof(c.label), "Burst + Pre-capture");
        copy_str(c.text, sizeof(c.text), "H+ 14-16 fps, C15/C30 RAW");
    } else if (id == UI_HMODE) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = 2u; c.value = on;
        copy_str(c.label, sizeof(c.label), "H+ RAW 12-bit");
        copy_str(c.text, sizeof(c.text), "12-bit RAW only in H+");
        copy_str(c.options[0], sizeof(c.options[0]), "Off (14-bit, 11 fps)");
        copy_str(c.options[1], sizeof(c.options[1]), "On (12-bit, 14 fps)");
    } else if (id == UI_HSPEED) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = NSPEED; c.value = sp;
        if (!tab_ok) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "H+ speed");
        copy_str(c.text, sizeof(c.text), "12-bit H+ rate");
        for (uint32_t k = 0u; k < NSPEED; ++k) copy_str(c.options[k], sizeof(c.options[k]), k_speed_label[k]);
    } else if (id == UI_CMOD) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = 2u; c.value = hm;
        if (!hsfc_ok) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "C15 + C30 mod");
        copy_str(c.text, sizeof(c.text), "RAW + JPG, speed, precap");
        for (uint32_t k = 0u; k < 2u; ++k) copy_str(c.options[k], sizeof(c.options[k]), k_cmod_label[k]);
    } else if (id == UI_C15) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = 3u; c.value = c15;
        if (!hsfc_ok) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "C15 speed");
        copy_str(c.text, sizeof(c.text), "C15 slot frame rate");
        for (uint32_t k = 0u; k < 3u; ++k) copy_str(c.options[k], sizeof(c.options[k]), k_c15_label[k]);
    } else if (id == UI_C30) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = 3u; c.value = c30;
        if (!hsfc_ok) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "C30 speed");
        copy_str(c.text, sizeof(c.text), "C30 slot frame rate");
        for (uint32_t k = 0u; k < 3u; ++k) copy_str(c.options[k], sizeof(c.options[k]), k_c30_label[k]);
    } else if (id == UI_RAWCOMP) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = 7u; c.value = rc;
        if (!hsfc_ok) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "RAW compression");
        copy_str(c.text, sizeof(c.text), "C15/C30 TicoRAW bitrate");
        for (uint32_t k = 0u; k < 7u; ++k) copy_str(c.options[k], sizeof(c.options[k]), k_rc_label[k]);
    } else if (id == UI_PRECAP) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = 3u; c.value = pm;
        if (!hsfc_ok) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "Pre-capture");
        copy_str(c.text, sizeof(c.text), "Pre-release buffer mode");
        for (uint32_t k = 0u; k < 3u; ++k) copy_str(c.options[k], sizeof(c.options[k]), k_pre_label[k]);
    } else if (id == UI_PRE_DEC) {
        c.parent = UI_PAGE; c.kind = FX_UI_ACTION;
        if (!hsfc_ok || pm != 2u) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "Pre-cap -0.1 s");
        precap_step_text(c.text, sizeof(c.text));
    } else if (id == UI_PRE_INC) {
        c.parent = UI_PAGE; c.kind = FX_UI_ACTION;
        if (!hsfc_ok || pm != 2u) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "Pre-cap +0.1 s");
        copy_str(c.text, sizeof(c.text), "Step 0.1 to 1.0 s");
    } else if (id == UI_POST) {
        c.parent = UI_PAGE; c.kind = FX_UI_CHOICE; c.option_count = 5u; c.value = pr;
        if (!hsfc_ok) c.flags &= ~(uint32_t)FX_UI_ENABLED;
        copy_str(c.label, sizeof(c.label), "Post-release");
        post_step_text(c.text, sizeof(c.text));
        for (uint32_t k = 0u; k < 5u; ++k) copy_str(c.options[k], sizeof(c.options[k]), k_post_label[k]);
    } else {
        c.parent = UI_PAGE; c.kind = FX_UI_ACTION;
        copy_str(c.label, sizeof(c.label), "Now");
        status_text(c.text, sizeof(c.text));
    }
    return fx_sdk_ui(&client, api, &c);
}

/* ---- HSFC install / restore navigation helpers */
static void build_icon_stage(void) {
    uint32_t off = 0u;
    for (uint32_t i = 0u; i < 6u; ++i) {
        png_off[i] = off;
        icon_stage[i].flags = 0x0100u;
        icon_stage[i].pad = 0u;
        icon_stage[i].bytes = k_png_len[i];
        icon_stage[i].va = state_addr + (uint64_t)offsetof(struct zfb_state, png) + off;
        off = (off + k_png_len[i] + 7u) & ~7u;
    }
}

static uint32_t target_d3_val(void) {
    if (pm == 1u) return 0u;
    if (pm == 2u) return d3_step_for(pt);
    return orig_d3 <= 3u ? orig_d3 : 0u;
}

static uint32_t alt_d3_val(uint32_t target) {
    return target == 0u ? 1u : (target == 3u ? 2u : 3u);
}

static uint32_t shown_sig = 0xffffffffu;
static void end_pass(void) {
    const uint32_t sig = (rel_a & 0xfu) | ((rel_b & 0xfu) << 4) | ((bits & 0x3u) << 8) |
                         (((uint32_t)cur[0] & 0x7fu) << 10) | ((info_rd[0] & 3u) << 17) |
                         ((info_rd[1] & 3u) << 19) | ((info_rd[2] & 0xfu) << 21) |
                         ((info_rd[3] & 1u) << 25) | ((cur_armed & 1u) << 26) |
                         ((hm & 1u) << 27) | ((hsfc_ok & 1u) << 28) |
                         (err ? 1u << 29 : 0u) | (tab_ok ? 1u << 30 : 0u) |
                         (photo_movie == 1u ? 1u << 31 : 0u);
    if (ui_i == 0u) {
        shown_sig = sig; shown_nef = stat_nef; shown_fail = stat_fail; shown_err = stat_err;
        stage = ST_UI_QUERY; return;
    }
    if (sig != shown_sig || stat_nef != shown_nef || stat_fail != shown_fail || stat_err != shown_err) {
        shown_sig = sig; shown_nef = stat_nef; shown_fail = stat_fail; shown_err = stat_err;
        refresh_ui = 1u;
    }
    stage = ST_IDLE;
}

static void after_armed_sync(void) {
    if (d3_dirty && set_h && orig_d3 <= 3u && (pm != 0u || d3_overridden)) {
        d3_overridden = 1u;
        stage = ST_D3_ALT;
        return;
    }
    d3_dirty = 0u;
    if (pr != 0u && set_h && orig_post <= 3u) { post_overridden = 1u; stage = ST_POST_SET; return; }
    if (post_overridden && pr == 0u && set_h && orig_post <= 3u) { stage = ST_REST_POST; return; }
    hsfc_dirty = 0u;
    end_pass();
}

static void next_inst_dw(void) {
    while (idx < ZFB_DATA_WORD_COUNT && dword_cur[idx] == want_dword(idx)) ++idx;
    if (idx < ZFB_DATA_WORD_COUNT) { stage = ST_INST_DW_W; return; }
    idx = 0u;
    while (idx < ZFB_DATA_PTR_COUNT && ptr_cur[idx] == zfb_ptr_new[idx]) ++idx;
    if (idx < ZFB_DATA_PTR_COUNT) { stage = ST_INST_DP_W; return; }
    idx = 0u;
    while (idx < ZFB_TEXT_HOOK_COUNT && text_cur[idx] == zfb_text_new[idx]) ++idx;
    if (idx < ZFB_TEXT_HOOK_COUNT) { stage = ST_INST_TH_W; return; }
    if (!cur_armed) { idx = 0u; busy_acc = 0u; stage = ST_ARM_BUSY_RD; return; }
    after_armed_sync();
}

static void next_inst_dp(void) {
    while (idx < ZFB_DATA_PTR_COUNT && ptr_cur[idx] == zfb_ptr_new[idx]) ++idx;
    if (idx < ZFB_DATA_PTR_COUNT) { stage = ST_INST_DP_W; return; }
    idx = 0u;
    while (idx < ZFB_TEXT_HOOK_COUNT && text_cur[idx] == zfb_text_new[idx]) ++idx;
    if (idx < ZFB_TEXT_HOOK_COUNT) { stage = ST_INST_TH_W; return; }
    if (!cur_armed) { idx = 0u; busy_acc = 0u; stage = ST_ARM_BUSY_RD; return; }
    after_armed_sync();
}

static void next_inst_th(void) {
    while (idx < ZFB_TEXT_HOOK_COUNT && text_cur[idx] == zfb_text_new[idx]) ++idx;
    if (idx < ZFB_TEXT_HOOK_COUNT) { stage = ST_INST_TH_W; return; }
    if (!cur_armed) { idx = 0u; busy_acc = 0u; stage = ST_ARM_BUSY_RD; return; }
    after_armed_sync();
}

static void finish_disarm_props(void);
static void next_rest_dw(void) {
    while (idx < ZFB_DATA_WORD_COUNT && dword_cur[idx] == zfb_dword_orig[idx]) ++idx;
    if (idx < ZFB_DATA_WORD_COUNT) { stage = ST_REST_DW_W; return; }
    idx = ZFB_DATA_PTR_COUNT;
    while (idx > 0u && ptr_cur[idx - 1u] == zfb_ptr_orig[idx - 1u]) --idx;
    if (idx > 0u) { stage = ST_REST_DP_W; return; }
    idx = ZFB_TEXT_HOOK_COUNT;
    while (idx > 0u && text_cur[idx - 1u] == zfb_text_orig[idx - 1u]) --idx;
    if (idx > 0u) { stage = ST_REST_TH_W; return; }
    finish_disarm_props();
}

static void next_rest_dp(void) {
    while (idx > 0u && ptr_cur[idx - 1u] == zfb_ptr_orig[idx - 1u]) --idx;
    if (idx > 0u) { stage = ST_REST_DP_W; return; }
    idx = ZFB_TEXT_HOOK_COUNT;
    while (idx > 0u && text_cur[idx - 1u] == zfb_text_orig[idx - 1u]) --idx;
    if (idx > 0u) { stage = ST_REST_TH_W; return; }
    finish_disarm_props();
}

static void next_rest_th(void) {
    while (idx > 0u && text_cur[idx - 1u] == zfb_text_orig[idx - 1u]) --idx;
    if (idx > 0u) { stage = ST_REST_TH_W; return; }
    finish_disarm_props();
}

static void stop_next_hplus(void) {
    while (row < NROWS && (!tab_ok || cur[row] == stock_word(row))) ++row;
    stage = row < NROWS ? ST_STOP_TW : ST_DONE;
}
static void stop_after_set(void) {
    if (nvram_ok && nvram_masked && nvram_pa) { stage = ST_STOP_NV_W; return; }
    row = 0u; stop_next_hplus();
}

static void finish_disarm_props(void) {
    hsfc_dirty = 0u;
    if (d3_overridden && set_h && orig_d3 <= 3u) { stage = ST_REST_D3; return; }
    d3_overridden = 0u;
    if (post_overridden && set_h && orig_post <= 3u) { stage = ST_REST_POST; return; }
    post_overridden = 0u;
    if (stopping) {
        if (set_h) stage = ST_STOP_SET;
        else stop_after_set();
        return;
    }
    refresh_ui = 1u;
    end_pass();
}

static void begin_hsfc_sync(void) {
    if (!hsfc_ok || !caves_ready) { hsfc_dirty = 0u; end_pass(); return; }
    if (hm == 0u || stopping) {
        if (!any_hsfc_patched()) { quiet_passes = 0u; last_quiet_ms = 0u; finish_disarm_props(); return; }
        if (cur_armed) { quiet_passes = 0u; last_quiet_ms = 0u; stage = ST_DISARM_W; return; }
        idx = 0u; busy_acc = 0u; stage = ST_DIS_BUSY_RD;
        return;
    }
    quiet_passes = 0u;
    last_quiet_ms = 0u;
    if (pm != 0u && orig_d3 > 3u && get_h) { stage = ST_READ_ORIG_D3; return; }
    if (pr != 0u && orig_post > 3u && get_h) { stage = ST_READ_ORIG_POST; return; }
    cfg_idx = 0u;
    stage = ST_CFG_WRITE;
}

static void tab_next(void) {
    while (row < NROWS && cur[row] == want_word(row)) ++row;
    if (row < NROWS) stage = ST_TAB_W;
    else if (hsfc_dirty) begin_hsfc_sync();
    else end_pass();
}
static void tab_fail(const char *why) { tab_ok = 0u; tab_err = why; }
static void hsfc_fail(const char *why) { hsfc_ok = 0u; caves_ready = 0u; hsfc_err = why; }
static void hsfc_runtime_fail(const char *why) { hsfc_ok = 0u; hsfc_err = why; hsfc_dirty = 0u; }
static void after_bits(void) {
    if (tab_ok) { row = 0u; stage = ST_TAB_R; }
    else if (hsfc_dirty) begin_hsfc_sync();
    else end_pass();
}
static void to_poll(void) {
    idle = 0u;
    poll_read_err = 0u;
    if (mach_h && get_h) { stage = ST_REL_A; return; }
    if (tab_ok) { row = 0u; stage = ST_TAB_R; return; }
    if (hsfc_dirty) { begin_hsfc_sync(); return; }
    stage = ui_i == 0u ? ST_UI_QUERY : ST_IDLE;
}
static void load_done(void) {
    if (!have_main && sel_last1) save_pending = 1u;
    leg_n = rm_h ? sel_last1 : 0u;
    d3_overridden = (orig_d3 <= 3u);
    post_overridden = (orig_post <= 3u);
    hsfc_dirty = 1u;
    d3_dirty = (hm != 0u && (pm != 0u || d3_overridden));
    to_poll();
}
static void hsfc_init_abort(const char *why) {
    hsfc_fail(why);
    if (files_h) stage = ST_MAIN_OPEN; else to_poll();
}
static void enter_caves_or_load(void) {
    if (!hsfc_ok) {
        if (files_h) stage = ST_MAIN_OPEN; else to_poll();
        return;
    }
    const int hooks_live = (cur_armed || hooks_live_count() != 0u || ptrs_live_count() != 0u);
    /* Never overwrite Cave A/B while hooks are live on a module restart. */
    if (hooks_live) {
        if (reuse_state) {
            caves_ready = 1u;
            if (files_h) stage = ST_MAIN_OPEN; else load_done();
        } else {
            hsfc_init_abort("Live hooks: reboot");
        }
        return;
    }
    stage = reuse_state ? ST_DECL_CA : ST_ALLOC_STATE;
}
static void after_probe(void) { if (sel_last1 && !have_main) stage = ST_SEL_OPEN; else load_done(); }

static void to_stop(uint64_t now_ms) {
    if (!stop_deadline_ms) stop_deadline_ms = now_ms + STOP_BUDGET_MS;
    if (file_h && files_h) { stage = ST_STOP_CLOSE_FILE; return; }
    if (caves_ready && (any_hsfc_patched() || d3_overridden || post_overridden)) {
        quiet_passes = 0u; last_quiet_ms = 0u;
        if (cur_armed) stage = ST_DISARM_W;
        else { idx = 0u; busy_acc = 0u; stage = ST_DIS_BUSY_RD; }
        return;
    }
    if (set_h) { stage = ST_STOP_SET; return; }
    stop_after_set();
}

static int in_stop_flow(uint32_t st) {
    return st == ST_STOP_CLOSE_FILE || st == ST_DISARM_W || st == ST_DISARM_C ||
           st == ST_DIS_BUSY_RD || st == ST_DIS_KEPT_RD ||
           st == ST_REST_DW_W || st == ST_REST_DW_C ||
           st == ST_REST_DP_W || st == ST_REST_DP_C ||
           st == ST_REST_TH_W || st == ST_REST_TH_C || st == ST_REST_TH_S ||
           st == ST_REST_D3 || st == ST_REST_POST ||
           st == ST_STOP_SET || st == ST_STOP_NV_W || st == ST_STOP_NV_C ||
           st == ST_STOP_TW || st == ST_STOP_TC || st == ST_DONE;
}

static void advance(const FxServiceReply *rp, uint64_t now_ms) {
    const FxResult res = rp->result;
    uint64_t pa = 0u;
    switch (stage) {
    case ST_OPEN_MACH:
        if (res == FX_OK && rp->value[0]) { mach_h = rp->value[0]; pre_i = 0u; stage = ST_PRE; }
        else { err = "no core.machine"; err_fatal = 1u; stage = ST_OPEN_FILES; }
        break;
    case ST_PRE:
        if (res != FX_OK || (uint32_t)rp->value[0] != k_pre_val[pre_i]) {
            err = "Wrong firmware, inactive"; err_fatal = 1u; stage = ST_OPEN_FILES; break;
        }
        if (++pre_i < NPRE) break;
        pre_ok = 1u; stage = ST_DECL_GET;
        break;
    case ST_DECL_GET: stage = ST_OPEN_GET; break;
    case ST_OPEN_GET:
        if (res == FX_OK && rp->value[0]) get_h = rp->value[0]; else { err = "no DS get"; err_fatal = 1u; }
        stage = ST_DECL_SET;
        break;
    case ST_DECL_SET: stage = ST_OPEN_SET; break;
    case ST_OPEN_SET:
        if (res == FX_OK && rp->value[0]) set_h = rp->value[0]; else { err = "no DS set"; err_fatal = 1u; }
        stage = ST_OPEN_TRANS;
        break;
    case ST_OPEN_TRANS:
        if (res == FX_OK && rp->value[0]) { trans_h = rp->value[0]; stage = ST_XL; }
        else { tab_err = "no core.translation"; hsfc_fail("no core.translation"); stage = ST_OPEN_FILES; }
        break;
    case ST_XL:
        if (!pa_of(rp, TABLE_VA, &pa)) { tab_err = "table translate"; stage = ST_NV_INSN; break; }
        page_pa = pa & ~UINT64_C(0xfff);
        stage = ST_XLW;
        break;
    case ST_XLW:
        if (!pa_of(rp, page_pa, &pa) || pa != page_pa) { tab_err = "table RO"; page_pa = 0u; stage = ST_NV_INSN; break; }
        row = 0u; stage = ST_TAB_CHECK;
        break;
    case ST_TAB_CHECK:
        if (res != FX_OK || !word_ok(row, rp->value[0])) { tab_err = "table foreign"; stage = ST_NV_INSN; break; }
        cur[row] = rp->value[0];
        if (++row >= NROWS) { tab_ok = 1u; stage = ST_NV_INSN; }
        break;

    /* ---- NVRAM-write suppression preflight for DS 0x0600040A (RawAdBits) */
    case ST_NV_INSN:
        if (res != FX_OK || (uint32_t)rp->value[0] != NVRAM_INSN_VAL) { nvram_ok = 0u; idx = 0u; stage = ST_CA_XL; break; }
        stage = ST_NV_DSID;
        break;
    case ST_NV_DSID:
        if (res != FX_OK || rp->value[0] != NVRAM_DSID_VAL) { nvram_ok = 0u; idx = 0u; stage = ST_CA_XL; break; }
        stage = ST_NV_XL;
        break;
    case ST_NV_XL:
        if (!pa_of(rp, NVRAM_SZ_VA, &pa)) { nvram_ok = 0u; idx = 0u; stage = ST_CA_XL; break; }
        nvram_pa = pa;
        stage = ST_NV_XLW;
        break;
    case ST_NV_XLW:
        if (!pa_of(rp, nvram_pa, &pa) || pa != nvram_pa) { nvram_ok = 0u; nvram_pa = 0u; idx = 0u; stage = ST_CA_XL; break; }
        stage = ST_NV_SZ_RD;
        break;
    case ST_NV_SZ_RD: {
        const uint32_t sz = (uint32_t)rp->value[0];
        if (res != FX_OK || (sz != 2u && sz != 0u)) { nvram_ok = 0u; nvram_pa = 0u; idx = 0u; stage = ST_CA_XL; break; }
        nvram_cur = sz;
        nvram_ok = 1u;
        if (sz == 0u) { nvram_masked = 1u; idx = 0u; stage = ST_CA_XL; break; }
        if (get_h && set_h) { stage = ST_NV_HEAL_GET; break; }
        nvram_ok = 0u; idx = 0u; stage = ST_CA_XL;
        break;
    }
    case ST_NV_HEAL_GET:
        if (res != FX_OK) { nvram_ok = 0u; idx = 0u; stage = ST_CA_XL; break; }
        bits = (uint32_t)rp->value[0];
        stage = (bits == 0u) ? ST_NV_HEAL_SET : ST_NV_MASK_W;
        break;
    case ST_NV_HEAL_SET:
        if (res != FX_OK) { nvram_ok = 0u; idx = 0u; stage = ST_CA_XL; break; }
        bits = 1u;
        stage = ST_NV_MASK_W;
        break;
    case ST_NV_MASK_W:
        if (res != FX_OK) { nvram_ok = 0u; idx = 0u; stage = ST_CA_XL; break; }
        stage = ST_NV_MASK_C;
        break;
    case ST_NV_MASK_C:
        if (res != FX_OK) { nvram_ok = 0u; idx = 0u; stage = ST_CA_XL; break; }
        nvram_cur = 0u;
        nvram_masked = 1u;
        idx = 0u;
        stage = ST_CA_XL;
        break;

    /* ---- HSFC preflight: Cave A, Cave B, 17 .text hooks, 17 .data ptrs, 6 .data words */
    case ST_CA_XL:
        if (!pa_of(rp, ZFB_CAVE_A_VA + (uint64_t)idx * 0x1000u, &probe_pa)) { hsfc_fail("cave A xlate"); stage = ST_OPEN_FILES; break; }
        if (idx == 0u) ca_pa = probe_pa;
        else if (probe_pa != ca_pa + (uint64_t)idx * 0x1000u) { hsfc_fail("cave A non-contig"); stage = ST_OPEN_FILES; break; }
        stage = ST_CA_XLW;
        break;
    case ST_CA_XLW:
        if (!pa_of(rp, probe_pa, &pa) || pa != probe_pa) { hsfc_fail("cave A RO"); stage = ST_OPEN_FILES; break; }
        if (++idx < CAVE_PAGES) stage = ST_CA_XL; else { idx = 0u; stage = ST_CB_XL; }
        break;
    case ST_CB_XL:
        if (!pa_of(rp, ZFB_CAVE_B_VA + (uint64_t)idx * 0x1000u, &probe_pa)) { hsfc_fail("cave B xlate"); stage = ST_OPEN_FILES; break; }
        if (idx == 0u) cb_pa = probe_pa;
        else if (probe_pa != cb_pa + (uint64_t)idx * 0x1000u) { hsfc_fail("cave B non-contig"); stage = ST_OPEN_FILES; break; }
        stage = ST_CB_XLW;
        break;
    case ST_CB_XLW:
        if (!pa_of(rp, probe_pa, &pa) || pa != probe_pa) { hsfc_fail("cave B RO"); stage = ST_OPEN_FILES; break; }
        if (++idx < CAVE_PAGES) stage = ST_CB_XL; else { idx = 0u; stage = ST_TH_XL; }
        break;
    case ST_TH_XL:
        if (!pa_of(rp, zfb_text_va[idx], &text_pa[idx])) { hsfc_fail("hook xlate"); stage = ST_OPEN_FILES; break; }
        stage = ST_TH_XLW;
        break;
    case ST_TH_XLW:
        if (!pa_of(rp, text_pa[idx], &pa) || pa != text_pa[idx]) { hsfc_fail("hook PA RO"); stage = ST_OPEN_FILES; break; }
        stage = ST_TH_RD;
        break;
    case ST_TH_RD: {
        const uint32_t w = (uint32_t)rp->value[0];
        if (res != FX_OK || (w != zfb_text_orig[idx] && w != zfb_text_new[idx])) {
            hsfc_fail("hook word foreign"); stage = ST_OPEN_FILES; break;
        }
        text_cur[idx] = w;
        if (++idx < ZFB_TEXT_HOOK_COUNT) stage = ST_TH_XL; else { idx = 0u; stage = ST_DP_XL; }
        break;
    }
    case ST_DP_XL:
        if (!pa_of(rp, zfb_ptr_va[idx], &ptr_pa[idx])) { hsfc_fail("ptr xlate"); stage = ST_OPEN_FILES; break; }
        stage = ST_DP_XLW;
        break;
    case ST_DP_XLW:
        if (!pa_of(rp, ptr_pa[idx], &pa) || pa != ptr_pa[idx]) { hsfc_fail("ptr PA RO"); stage = ST_OPEN_FILES; break; }
        stage = ST_DP_RD;
        break;
    case ST_DP_RD: {
        const uint64_t v = rp->value[0];
        if (res != FX_OK || (v != zfb_ptr_orig[idx] && v != zfb_ptr_new[idx])) {
            hsfc_fail("ptr foreign"); stage = ST_OPEN_FILES; break;
        }
        ptr_cur[idx] = v;
        if (++idx < ZFB_DATA_PTR_COUNT) stage = ST_DP_XL; else { idx = 0u; stage = ST_DW_XL; }
        break;
    }
    case ST_DW_XL:
        if (!pa_of(rp, zfb_dword_va[idx], &dword_pa[idx])) { hsfc_fail("dword xlate"); stage = ST_OPEN_FILES; break; }
        stage = ST_DW_XLW;
        break;
    case ST_DW_XLW:
        if (!pa_of(rp, dword_pa[idx], &pa) || pa != dword_pa[idx]) { hsfc_fail("dword PA RO"); stage = ST_OPEN_FILES; break; }
        stage = ST_DW_RD;
        break;
    case ST_DW_RD: {
        const uint32_t w = (uint32_t)rp->value[0];
        if (res != FX_OK || !dword_accept(idx, w)) { hsfc_fail("dword foreign"); stage = ST_OPEN_FILES; break; }
        dword_cur[idx] = w;
        if (++idx < ZFB_DATA_WORD_COUNT) stage = ST_DW_XL;
        else { hsfc_ok = 1u; stage = ST_CAVE_HDR0; }
        break;
    }
    case ST_CAVE_HDR0:
        cave_hdr0 = res == FX_OK ? rp->value[0] : 0u;
        stage = ST_CAVE_HDR1;
        break;
    case ST_CAVE_HDR1: {
        const uint64_t exp0 = (uint64_t)ZFB_CAVE_MAGIC | ((uint64_t)ZFB_PAYLOAD_VERSION << 32);
        const uint64_t cand = res == FX_OK ? rp->value[0] : 0u;
        if (cave_hdr0 == exp0 && cand >= DRAM_MIN && cand < DRAM_MAX - ZFB_STATE_BYTES && (cand & 7u) == 0u) {
            state_addr = cand;
            stage = ST_REUSE_CHK;
        } else {
            stage = ST_OPEN_FILES;
        }
        break;
    }
    case ST_REUSE_CHK:
        if (res == FX_OK && (uint32_t)rp->value[0] == ZFB_STATE_MAGIC) {
            reuse_state = 1u;
            cur_armed = (uint32_t)(rp->value[0] >> 32);
        } else {
            state_addr = 0u;
        }
        stage = ST_OPEN_FILES;
        break;

    /* ---- Files, core.memory & cave upload */
    case ST_OPEN_FILES:
        if (res == FX_OK && rp->value[0]) files_h = rp->value[0];
        if (pre_ok) stage = ST_OPEN_MEM;
        else if (files_h) stage = ST_MAIN_OPEN;
        else to_poll();
        break;
    case ST_OPEN_MEM:
        if (res == FX_OK && rp->value[0]) {
            mem_h = rp->value[0];
            if (files_h) stage = ST_ALLOC_PATH;
            else enter_caves_or_load();
        } else {
            hsfc_init_abort("no core.memory");
        }
        break;
    case ST_ALLOC_PATH:
        if (res == FX_OK && rp->value[0] && rp->value[1]) {
            path_buf = rp->value[0]; path_addr = rp->value[1]; stage = ST_PATH_MAIN;
        } else {
            enter_caves_or_load();
        }
        break;
    case ST_PATH_MAIN:
        if (res == FX_OK) stage = ST_DECL_RM;
        else enter_caves_or_load();
        break;
    case ST_DECL_RM:   stage = ST_OPEN_RM; break;
    case ST_OPEN_RM:
        if (res == FX_OK && rp->value[0]) rm_h = rp->value[0];
        enter_caves_or_load();
        break;
    case ST_ALLOC_STATE:
        if (res == FX_OK && rp->value[0] && rp->value[1]) {
            state_buf = rp->value[0]; state_addr = rp->value[1];
            build_icon_stage();
            idx = 0u; stage = ST_COPY_PNG;
        } else {
            hsfc_init_abort("state alloc failed");
        }
        break;
    case ST_COPY_PNG:
        if (res != FX_OK) { hsfc_init_abort("PNG stage failed"); break; }
        if (++idx < 6u) break;
        stage = ST_COPY_ICON;
        break;
    case ST_COPY_ICON:
        if (res != FX_OK) { hsfc_init_abort("icon desc failed"); break; }
        stage = ST_WRITE_MAGIC;
        break;
    case ST_WRITE_MAGIC:
        if (res != FX_OK) { hsfc_init_abort("state magic failed"); break; }
        stage = ST_CLEAN_STATE;
        break;
    case ST_CLEAN_STATE:
        if (res != FX_OK) { hsfc_init_abort("state clean failed"); break; }
        stage = ST_DECL_CA;
        break;
    case ST_DECL_CA:
        if (res == FX_OK || res == FX_STATE) stage = ST_OPEN_CA;
        else hsfc_init_abort("cave A decl");
        break;
    case ST_OPEN_CA:
        if (res == FX_OK && rp->value[0]) { ca_h = rp->value[0]; up_off = 0u; stage = ST_UP_CA; }
        else hsfc_init_abort("cave A open");
        break;
    case ST_UP_CA: {
        if (res != FX_OK) { hsfc_init_abort("cave A upload"); break; }
        const uint32_t step = ZFB_CAVE_A_BYTES - up_off > UPLOAD_CHUNK ? UPLOAD_CHUNK : ZFB_CAVE_A_BYTES - up_off;
        up_off += step;
        if (up_off >= ZFB_CAVE_A_BYTES) stage = ST_PATCH_CA_ST;
        break;
    }
    case ST_PATCH_CA_ST:
        if (res != FX_OK) { hsfc_init_abort("cave A ptr"); break; }
        stage = ST_CLEAN_CA;
        break;
    case ST_CLEAN_CA:
        if (res != FX_OK) { hsfc_init_abort("cave A clean"); break; }
        stage = ST_SYNC_CA;
        break;
    case ST_SYNC_CA:
        if (res != FX_OK) { hsfc_init_abort("cave A isync"); break; }
        stage = ST_DECL_CB;
        break;
    case ST_DECL_CB:
        if (res == FX_OK || res == FX_STATE) stage = ST_OPEN_CB;
        else hsfc_init_abort("cave B decl");
        break;
    case ST_OPEN_CB:
        if (res == FX_OK && rp->value[0]) { cb_h = rp->value[0]; up_off = 0u; stage = ST_UP_CB; }
        else hsfc_init_abort("cave B open");
        break;
    case ST_UP_CB: {
        if (res != FX_OK) { hsfc_init_abort("cave B upload"); break; }
        const uint32_t step = ZFB_CAVE_B_BYTES - up_off > UPLOAD_CHUNK ? UPLOAD_CHUNK : ZFB_CAVE_B_BYTES - up_off;
        up_off += step;
        if (up_off >= ZFB_CAVE_B_BYTES) stage = ST_CLEAN_CB;
        break;
    }
    case ST_CLEAN_CB:
        if (res != FX_OK) { hsfc_init_abort("cave B clean"); break; }
        stage = ST_SYNC_CB;
        break;
    case ST_SYNC_CB:
        if (res != FX_OK) { hsfc_init_abort("cave B isync"); break; }
        caves_ready = 1u;
        if (files_h) stage = ST_MAIN_OPEN; else load_done();
        break;

    /* ---- .sel loading */
    case ST_MAIN_OPEN:
        if (res == FX_OK && rp->value[0]) { file_h = rp->value[0]; stage = ST_MAIN_READ; }
        else { selk = 0u; stage = ST_PROBE_OPEN; }
        break;
    case ST_MAIN_READ:
        if (res == FX_OK && rp->bytes > 0u) sel_parse(rp->data, rp->bytes);
        stage = ST_MAIN_CLOSE;
        break;
    case ST_MAIN_CLOSE: file_h = 0u; have_main = 1u; selk = 0u; stage = ST_PROBE_OPEN; break;
    case ST_PROBE_OPEN:
        if (res == FX_OK && rp->value[0]) { file_h = rp->value[0]; stage = ST_PROBE_CLOSE; }
        else if (sel_probe_result(0)) stage = ST_PROBE_OPEN;
        else after_probe();
        break;
    case ST_PROBE_CLOSE:
        file_h = 0u;
        if (sel_probe_result(1)) stage = ST_PROBE_OPEN; else after_probe();
        break;
    case ST_SEL_OPEN:
        if (res == FX_OK && rp->value[0]) { file_h = rp->value[0]; stage = ST_SEL_READ; } else load_done();
        break;
    case ST_SEL_READ:
        if (res == FX_OK && rp->bytes > 0u) sel_parse(rp->data, rp->bytes);
        stage = ST_SEL_CLOSE;
        break;
    case ST_SEL_CLOSE: file_h = 0u; load_done(); break;

    /* ---- HSFC install / update */
    case ST_READ_ORIG_D3:
        if (res == FX_OK && (uint32_t)rp->value[0] <= 3u) { orig_d3 = (uint32_t)rp->value[0]; save_pending = files_h != 0u; }
        if (pr != 0u && orig_post > 3u && get_h) stage = ST_READ_ORIG_POST;
        else { cfg_idx = 0u; stage = ST_CFG_WRITE; }
        break;
    case ST_READ_ORIG_POST:
        if (res == FX_OK && (uint32_t)rp->value[0] <= 3u) { orig_post = (uint32_t)rp->value[0]; save_pending = files_h != 0u; }
        cfg_idx = 0u; stage = ST_CFG_WRITE;
        break;
    case ST_CFG_WRITE:
        if (res != FX_OK) { hsfc_runtime_fail("cfg write"); end_pass(); break; }
        if (++cfg_idx < 6u) break;
        stage = ST_CFG_CLEAN;
        break;
    case ST_CFG_CLEAN:
        idx = 0u; next_inst_dw();
        break;
    case ST_INST_DW_W:
        if (res != FX_OK) { hsfc_runtime_fail("dword write"); end_pass(); break; }
        dword_cur[idx] = want_dword(idx);
        stage = ST_INST_DW_C;
        break;
    case ST_INST_DW_C:
        ++idx; next_inst_dw();
        break;
    case ST_INST_DP_W:
        if (res != FX_OK) { hsfc_runtime_fail("ptr write"); end_pass(); break; }
        ptr_cur[idx] = zfb_ptr_new[idx];
        stage = ST_INST_DP_C;
        break;
    case ST_INST_DP_C:
        ++idx; next_inst_dp();
        break;
    case ST_INST_TH_W:
        if (res != FX_OK) { hsfc_runtime_fail("hook write"); end_pass(); break; }
        text_cur[idx] = zfb_text_new[idx];
        stage = ST_INST_TH_C;
        break;
    case ST_INST_TH_C:
        stage = ST_INST_TH_S;
        break;
    case ST_INST_TH_S:
        ++idx; next_inst_th();
        break;
    case ST_ARM_BUSY_RD:
        if (res != FX_OK) busy_acc = 1u;
        else if (idx == 7u) busy_acc |= ((uint32_t)rp->value[0] >> 24) != 0u;
        else busy_acc |= rp->value[0] != 0u;
        if (++idx < NBUSY) break;
        stage = ST_ARM_KEPT_RD;
        break;
    case ST_ARM_KEPT_RD:
        if (res != FX_OK || rp->value[0] != 0u) busy_acc = 1u;
        if (busy_acc) { end_pass(); break; } /* retry next poll while camera is shooting */
        stage = ST_ARM_WRITE;
        break;
    case ST_ARM_WRITE:
        if (res != FX_OK) { end_pass(); break; } /* keep hsfc_dirty=1u to retry arming */
        cur_armed = 1u;
        stage = ST_ARM_CLEAN;
        break;
    case ST_ARM_CLEAN:
        refresh_ui = 1u;
        after_armed_sync();
        break;
    case ST_D3_ALT:
        stage = ST_D3_SET;
        break;
    case ST_D3_SET:
        if (res != FX_OK) { end_pass(); break; } /* keep d3_overridden/orig_d3 intact; retry next poll */
        d3_dirty = 0u;
        if (pm == 0u) { d3_overridden = 0u; orig_d3 = 9u; save_pending = files_h != 0u; }
        else d3_overridden = 1u;
        if (pr != 0u && set_h && orig_post <= 3u) { post_overridden = 1u; stage = ST_POST_SET; break; }
        if (post_overridden && pr == 0u && set_h && orig_post <= 3u) { stage = ST_REST_POST; break; }
        hsfc_dirty = 0u;
        end_pass();
        break;
    case ST_POST_SET:
        post_overridden = 1u;
        hsfc_dirty = 0u;
        end_pass();
        break;

    /* ---- Disarm & gated restore to stock */
    case ST_DISARM_W:
        if (res == FX_OK) {
            cur_armed = 0u; stat_nef = 0u; stat_fail = 0u; stat_err = 0;
            stage = ST_DISARM_C;
        } else if (stopping) {
            if (now_ms >= stop_deadline_ms) {
                /* Cannot confirm armed == 0; leave hooks intact rather than unpatching live hooks. */
                stop_timed_out = 1u;
                finish_disarm_props();
            } else {
                stage = ST_DISARM_W;
            }
        } else {
            end_pass(); /* keep hsfc_dirty=1u & cur_armed=1u; retry next poll */
        }
        break;
    case ST_DISARM_C:
        idx = 0u; busy_acc = 0u; stage = ST_DIS_BUSY_RD;
        break;
    case ST_DIS_BUSY_RD:
        if (res != FX_OK) busy_acc = 1u;
        else if (idx == 7u) busy_acc |= ((uint32_t)rp->value[0] >> 24) != 0u;
        else busy_acc |= rp->value[0] != 0u;
        if (++idx < NBUSY) break;
        stage = ST_DIS_KEPT_RD;
        break;
    case ST_DIS_KEPT_RD:
        if (res != FX_OK || rp->value[0] != 0u) busy_acc = 1u;
        if (busy_acc) {
            quiet_passes = 0u;
            last_quiet_ms = 0u;
            if (stopping && now_ms >= stop_deadline_ms) {
                /* Never unpatch .text under a live burst; leave armed == 0 pass-through. */
                stop_timed_out = 1u;
                finish_disarm_props();
                break;
            }
            if (stopping) { idx = 0u; busy_acc = 0u; stage = ST_DIS_BUSY_RD; }
            else end_pass();
            break;
        }
        if (quiet_passes == 0u) {
            quiet_passes = 1u;
            last_quiet_ms = now_ms;
            if (stopping) { idx = 0u; busy_acc = 0u; stage = ST_DIS_BUSY_RD; }
            else end_pass();
            break;
        }
        if (now_ms >= last_quiet_ms && now_ms - last_quiet_ms < QUIET_GAP_MS) {
            if (stopping) {
                if (now_ms >= stop_deadline_ms) {
                    quiet_passes = 0u; last_quiet_ms = 0u;
                    idx = 0u; next_rest_dw();
                } else {
                    idx = 0u; busy_acc = 0u; stage = ST_DIS_BUSY_RD;
                }
            } else {
                end_pass(); /* wait >= 200 ms between the two quiet checks when interactive */
            }
            break;
        }
        quiet_passes = 0u;
        last_quiet_ms = 0u;
        idx = 0u; next_rest_dw();
        break;
    case ST_REST_DW_W:
        if (res == FX_OK) dword_cur[idx] = zfb_dword_orig[idx];
        stage = ST_REST_DW_C;
        break;
    case ST_REST_DW_C:
        ++idx; next_rest_dw();
        break;
    case ST_REST_DP_W:
        if (res == FX_OK) ptr_cur[idx - 1u] = zfb_ptr_orig[idx - 1u];
        stage = ST_REST_DP_C;
        break;
    case ST_REST_DP_C:
        --idx; next_rest_dp();
        break;
    case ST_REST_TH_W:
        if (res == FX_OK) text_cur[idx - 1u] = zfb_text_orig[idx - 1u];
        stage = ST_REST_TH_C;
        break;
    case ST_REST_TH_C:
        stage = ST_REST_TH_S;
        break;
    case ST_REST_TH_S:
        --idx; next_rest_th();
        break;
    case ST_REST_D3:
        if (res == FX_OK || stopping) {
            d3_overridden = 0u;
            orig_d3 = 9u;
            if (!stopping) save_pending = files_h != 0u;
        }
        if (post_overridden && set_h && orig_post <= 3u && (hm == 0u || stopping)) { stage = ST_REST_POST; break; }
        finish_disarm_props();
        break;
    case ST_REST_POST:
        if (res == FX_OK || stopping) {
            post_overridden = 0u;
            orig_post = 9u;
            if (!stopping) save_pending = files_h != 0u;
        }
        if (stopping && !stop_timed_out && (cur_armed || hooks_live_count() != 0u || ptrs_live_count() != 0u)) {
            to_stop(now_ms);
        } else if (hm == 0u || stopping) {
            finish_disarm_props();
        } else {
            hsfc_dirty = 0u; end_pass();
        }
        break;

    /* ---- Periodic poll & H+ logic */
    case ST_REL_A:
        if (res == FX_OK) { rel_a = (uint32_t)rp->value[0]; stage = ST_REL_B; }
        else { rel_a = 0xffffffffu; poll_read_err = 1u; err = "mode read failed"; stage = ST_GET_BITS; }
        break;
    case ST_REL_B:
        if (res == FX_OK) rel_b = (uint32_t)(rp->value[0] >> 32);
        else { rel_b = 0xffffffffu; poll_read_err = 1u; err = "mode read failed"; }
        stage = ST_PHOTO_MOVIE;
        break;
    case ST_PHOTO_MOVIE:
        if (res == FX_OK) photo_movie = (uint32_t)rp->value[0];
        else { photo_movie = 1u; poll_read_err = 1u; err = "mode read failed"; }
        idx = 0u; stage = ST_INFO_RD;
        break;
    case ST_INFO_RD:
        if (res == FX_OK) info_rd[idx] = (uint32_t)rp->value[0];
        if (++idx < NINFO) break;
        stage = (cur_armed && state_addr != 0u) ? ST_STAT_NEF : ST_GET_BITS;
        break;
    case ST_STAT_NEF:
        if (res == FX_OK) stat_nef = (uint32_t)rp->value[0];
        stage = ST_STAT_ERR;
        break;
    case ST_STAT_ERR:
        if (res == FX_OK) {
            stat_fail = (uint32_t)rp->value[0];
            stat_err = (int32_t)(uint32_t)(rp->value[0] >> 32);
        }
        stage = ST_GET_BITS;
        break;
    case ST_GET_BITS: {
        const uint32_t wb = want_bits();
        if (wb != last_want_bits) { set_count = 0u; last_want_bits = wb; }
        if (res == FX_OK) bits = (uint32_t)rp->value[0];
        if (res == FX_OK && bits == wb) {
            set_count = 0u;
            if (!err_fatal && !poll_read_err) err = 0;
            after_bits();
        } else if (res == FX_OK && set_h && bits != wb) {
            stage = ST_SET_BITS;
        } else {
            after_bits();
        }
        break;
    }
    case ST_SET_BITS:
        if (res != FX_OK) { err = "DS set failed"; after_bits(); break; }
        ++set_count;
        stage = ST_GET_BITS;
        if (set_count > 64u) { err = "RawAdBits does not stick"; after_bits(); }
        break;
    case ST_TAB_R:
        if (res != FX_OK || !word_ok(row, rp->value[0])) { tab_fail("table foreign"); if (hsfc_dirty) begin_hsfc_sync(); else end_pass(); break; }
        cur[row] = rp->value[0];
        if (++row >= NROWS) { row = 0u; tab_next(); }
        break;
    case ST_TAB_W:
        if (res != FX_OK) { tab_fail("table write failed"); if (hsfc_dirty) begin_hsfc_sync(); else end_pass(); break; }
        stage = ST_TAB_C;
        break;
    case ST_TAB_C:
        if (res != FX_OK) { tab_fail("table clean failed"); if (hsfc_dirty) begin_hsfc_sync(); else end_pass(); break; }
        cur[row] = want_word(row); ++row;
        tab_next();
        break;

    /* ---- UI & events */
    case ST_UI_QUERY:
        if (res == FX_OK && rp->bytes == sizeof(FxUiInfo)) {
            FxUiInfo info;
            for (uint32_t i = 0u; i < sizeof(info); ++i) ((uint8_t *)&info)[i] = rp->data[i];
            if (info.abi == 1u && info.bytes == sizeof(info)) ui_caps = info.capabilities;
        }
        ui_i = UI_PAGE; stage = ST_UI_ITEM;
        break;
    case ST_UI_ITEM:
        if (ui_i < UI_LAST) ++ui_i; else stage = ST_IDLE;
        break;
    case ST_IDLE:
        if (res == FX_OK && rp->bytes == sizeof(FxUiEvent)) {
            FxUiEvent ev;
            for (uint32_t i = 0u; i < sizeof(ev); ++i) ((uint8_t *)&ev)[i] = rp->data[i];
            int changed = 0;
            if (ev.event == FX_INPUT_CHANGE) {
                if (ev.control == UI_HMODE && ev.value <= 1u && ev.value != on) { on = ev.value; changed = 1; }
                else if (ev.control == UI_HSPEED && ev.value < NSPEED && ev.value != sp && tab_ok) { sp = ev.value; changed = 1; }
                else if (ev.control == UI_CMOD && ev.value <= 1u && ev.value != hm && hsfc_ok) {
                    hm = ev.value; hsfc_dirty = 1u; d3_dirty = (hm != 0u);
                    quiet_passes = 0u; last_quiet_ms = 0u; changed = 1;
                }
                else if (ev.control == UI_C15 && ev.value <= 2u && ev.value != c15 && hsfc_ok) { c15 = ev.value; hsfc_dirty = 1u; d3_dirty = (hm != 0u); changed = 1; }
                else if (ev.control == UI_C30 && ev.value <= 2u && ev.value != c30 && hsfc_ok) { c30 = ev.value; hsfc_dirty = 1u; d3_dirty = (hm != 0u); changed = 1; }
                else if (ev.control == UI_RAWCOMP && ev.value <= 6u && ev.value != rc && hsfc_ok) { rc = ev.value; hsfc_dirty = 1u; changed = 1; }
                else if (ev.control == UI_PRECAP && ev.value <= 2u && ev.value != pm && hsfc_ok) { pm = ev.value; hsfc_dirty = 1u; d3_dirty = (hm != 0u); changed = 1; }
                else if (ev.control == UI_POST && ev.value <= 4u && ev.value != pr && hsfc_ok) { pr = ev.value; hsfc_dirty = 1u; changed = 1; }
            } else if (ev.event == FX_INPUT_ACTIVATE) {
                if (ev.control == UI_PRE_DEC && hsfc_ok && pm == 2u && pt > 1u) { --pt; hsfc_dirty = 1u; d3_dirty = (hm != 0u); changed = 1; }
                else if (ev.control == UI_PRE_INC && hsfc_ok && pm == 2u && pt < 10u) { ++pt; hsfc_dirty = 1u; d3_dirty = (hm != 0u); changed = 1; }
                else if (ev.control == UI_STATUS) { refresh_ui = 1u; }
            }
            if (changed) {
                save_pending = files_h != 0u;
                refresh_ui = 1u;
                to_poll();
                break;
            }
        }
        if (++idle >= POLL_EVERY) to_poll();
        break;

    /* ---- .sel saving & legacy cleanup */
    case ST_SAVE_RM: stage = ST_SAVE_OPEN; break;
    case ST_SAVE_OPEN:
        if (res == FX_OK && rp->value[0]) { file_h = rp->value[0]; save_ok = 0u; stage = ST_SAVE_WRITE; }
        else if (rm_h && ++save_tries < 3u) stage = ST_SAVE_RM;
        else { have_main = 0u; save_pending = 0u; stage = ST_IDLE; }
        break;
    case ST_SAVE_WRITE:
        save_ok = (res == FX_OK);
        stage = ST_SAVE_CLOSE;
        break;
    case ST_SAVE_CLOSE:
        file_h = 0u;
        if (save_ok) {
            have_main = 1u;
            save_pending = 0u;
        } else {
            have_main = 0u;
            if (rm_h && ++save_tries < 3u) { stage = ST_SAVE_RM; break; }
            save_pending = 0u;
        }
        stage = ST_IDLE;
        break;
    case ST_LEG_PATH:
        if (res == FX_OK) stage = ST_LEG_RM; else { leg_n = 0u; stage = ST_IDLE; }
        break;
    case ST_LEG_RM: --leg_n; stage = ST_IDLE; break;

    /* ---- STOP tail */
    case ST_STOP_CLOSE_FILE:
        file_h = 0u;
        to_stop(now_ms);
        break;
    case ST_STOP_SET: stop_after_set(); break;
    case ST_STOP_NV_W:
        if (res != FX_OK) { row = 0u; stop_next_hplus(); break; }
        stage = ST_STOP_NV_C;
        break;
    case ST_STOP_NV_C:
        if (res == FX_OK) { nvram_cur = 2u; nvram_masked = 0u; }
        row = 0u;
        stop_next_hplus();
        break;
    case ST_STOP_TW:
        if (res != FX_OK) { stage = ST_DONE; break; }
        stage = ST_STOP_TC;
        break;
    case ST_STOP_TC: cur[row] = stock_word(row); ++row; stop_next_hplus(); break;
    default: stage = ST_DONE; break;
    }
}

static void submit(const FxServiceModule *api) {
    char nm[16];
    switch (stage) {
    case ST_OPEN_MACH:  (void)fx_sdk_open(&client, api, "core.machine", 1u); break;
    case ST_PRE:        (void)mach_read(api, k_pre_va[pre_i], 4u); break;
    case ST_DECL_GET:   (void)declare_fn(api, "zf.burst.dsget", PROP_GET_ADDR); break;
    case ST_OPEN_GET:   (void)fx_sdk_open(&client, api, "zf.burst.dsget", 1u); break;
    case ST_DECL_SET:   (void)declare_fn(api, "zf.burst.dsset", PROP_SET_ADDR); break;
    case ST_OPEN_SET:   (void)fx_sdk_open(&client, api, "zf.burst.dsset", 1u); break;
    case ST_OPEN_TRANS: (void)fx_sdk_open(&client, api, "core.translation", 1u); break;
    case ST_XL:         (void)translate(api, TABLE_VA, FX_TRANSLATE_EL1_READ); break;
    case ST_XLW:        (void)translate(api, page_pa, FX_TRANSLATE_EL1_WRITE); break;
    case ST_TAB_CHECK:
    case ST_TAB_R:      (void)mach_read(api, CHX_VA(row), 8u); break;
    case ST_NV_INSN:    (void)mach_read(api, NVRAM_INSN_VA, 4u); break;
    case ST_NV_DSID:    (void)mach_read(api, NVRAM_DSID_VA, 8u); break;
    case ST_NV_XL:      (void)translate(api, NVRAM_SZ_VA, FX_TRANSLATE_EL1_READ); break;
    case ST_NV_XLW:     (void)translate(api, nvram_pa, FX_TRANSLATE_EL1_WRITE); break;
    case ST_NV_SZ_RD:   (void)mach_read(api, NVRAM_SZ_VA, 4u); break;
    case ST_NV_HEAL_GET:(void)call2(api, get_h, DS_RAW_AD_BITS, 0u); break;
    case ST_NV_HEAL_SET:(void)call2(api, set_h, DS_RAW_AD_BITS, 1u); break;
    case ST_NV_MASK_W:  (void)mach(api, FX_MACHINE_WRITE, nvram_pa, 0u, 4u); break;
    case ST_NV_MASK_C:  (void)mach(api, FX_MACHINE_CLEAN, nvram_pa, 0u, 4u); break;
    case ST_TAB_W:      (void)mach(api, FX_MACHINE_WRITE, row_pa(row), want_word(row), 8u); break;
    case ST_TAB_C:
    case ST_STOP_TC:    (void)mach(api, FX_MACHINE_CLEAN, row_pa(row), 0u, 8u); break;
    case ST_STOP_TW:    (void)mach(api, FX_MACHINE_WRITE, row_pa(row), stock_word(row), 8u); break;

    case ST_CA_XL:      (void)translate(api, ZFB_CAVE_A_VA + (uint64_t)idx * 0x1000u, FX_TRANSLATE_EL1_READ); break;
    case ST_CA_XLW:     (void)translate(api, probe_pa, FX_TRANSLATE_EL1_WRITE); break;
    case ST_CB_XL:      (void)translate(api, ZFB_CAVE_B_VA + (uint64_t)idx * 0x1000u, FX_TRANSLATE_EL1_READ); break;
    case ST_CB_XLW:     (void)translate(api, probe_pa, FX_TRANSLATE_EL1_WRITE); break;
    case ST_TH_XL:      (void)translate(api, zfb_text_va[idx], FX_TRANSLATE_EL1_READ); break;
    case ST_TH_XLW:     (void)translate(api, text_pa[idx], FX_TRANSLATE_EL1_WRITE); break;
    case ST_TH_RD:      (void)mach_read(api, zfb_text_va[idx], 4u); break;
    case ST_DP_XL:      (void)translate(api, zfb_ptr_va[idx], FX_TRANSLATE_EL1_READ); break;
    case ST_DP_XLW:     (void)translate(api, ptr_pa[idx], FX_TRANSLATE_EL1_WRITE); break;
    case ST_DP_RD:      (void)mach_read(api, zfb_ptr_va[idx], 8u); break;
    case ST_DW_XL:      (void)translate(api, zfb_dword_va[idx], FX_TRANSLATE_EL1_READ); break;
    case ST_DW_XLW:     (void)translate(api, dword_pa[idx], FX_TRANSLATE_EL1_WRITE); break;
    case ST_DW_RD:      (void)mach_read(api, zfb_dword_va[idx], 4u); break;
    case ST_CAVE_HDR0:  (void)mach_read(api, ZFB_CAVE_A_VA, 8u); break;
    case ST_CAVE_HDR1:  (void)mach_read(api, ZFB_CAVE_A_VA + ZFB_CAVE_STATE_OFF, 8u); break;
    case ST_REUSE_CHK:  (void)mach_read(api, state_addr, 8u); break;

    case ST_OPEN_FILES: (void)fx_sdk_open(&client, api, "card.files", 1u); break;
    case ST_OPEN_MEM:   (void)fx_sdk_open(&client, api, "core.memory", 1u); break;
    case ST_ALLOC_PATH: (void)fx_sdk_memory_allocate(&client, api, mem_h, PATH_BYTES, 1u); break;
    case ST_PATH_MAIN:  { char t[32]; (void)path_write(api, 0u, t, sel_path(t, sizeof(t), SEL_FILE)); break; }
    case ST_LEG_PATH:   { char t[32]; sel_name(nm, leg_n - 1u); (void)path_write(api, LEG_OFF, t, sel_path(t, sizeof(t), nm)); break; }
    case ST_DECL_RM:    (void)declare_fn(api, "zf.burst.rm", RM_ADDR); break;
    case ST_OPEN_RM:    (void)fx_sdk_open(&client, api, "zf.burst.rm", 1u); break;
    case ST_SAVE_RM:    (void)call2(api, rm_h, path_addr, 0u); break;
    case ST_LEG_RM:     (void)call2(api, rm_h, path_addr + LEG_OFF, 0u); break;

    case ST_ALLOC_STATE:(void)fx_sdk_memory_allocate(&client, api, mem_h, ZFB_STATE_BYTES, 1u); break;
    case ST_COPY_PNG:
        (void)fx_sdk_memory_module(&client, api, mem_h, state_buf,
                                   (uint32_t)offsetof(struct zfb_state, png) + png_off[idx],
                                   (void *)(uintptr_t)png_blob(idx), k_png_len[idx], 0u);
        break;
    case ST_COPY_ICON:
        (void)fx_sdk_memory_module(&client, api, mem_h, state_buf,
                                   (uint32_t)offsetof(struct zfb_state, icon),
                                   icon_stage, (uint32_t)sizeof(icon_stage), 0u);
        break;
    case ST_WRITE_MAGIC:(void)mach(api, FX_MACHINE_WRITE, state_addr, ZFB_STATE_MAGIC, 4u); break;
    case ST_CLEAN_STATE:(void)mach(api, FX_MACHINE_CLEAN, state_addr, 0u, ZFB_PNG_INIT_END); break;

    case ST_DECL_CA:    (void)declare_cave(api, "zf.c301.burst.cavea", ca_pa, ZFB_CAVE_A_BYTES); break;
    case ST_OPEN_CA:    (void)fx_sdk_open(&client, api, "zf.c301.burst.cavea", 1u); break;
    case ST_UP_CA: {
        const uint32_t step = ZFB_CAVE_A_BYTES - up_off > UPLOAD_CHUNK ? UPLOAD_CHUNK : ZFB_CAVE_A_BYTES - up_off;
        (void)fx_sdk_platform(&client, api, FX_BIND_STORE, ca_h, up_off, step, zfb_cave_a + up_off, step);
        break;
    }
    case ST_PATCH_CA_ST:(void)mach(api, FX_MACHINE_WRITE, ca_pa + ZFB_CAVE_STATE_OFF, state_addr, 8u); break;
    case ST_CLEAN_CA:   (void)mach(api, FX_MACHINE_CLEAN, ca_pa, 0u, ZFB_CAVE_A_BYTES); break;
    case ST_SYNC_CA:    (void)mach(api, FX_MACHINE_INSTRUCTIONS, ZFB_CAVE_A_VA, 0u, ZFB_CAVE_A_BYTES); break;

    case ST_DECL_CB:    (void)declare_cave(api, "zf.c301.burst.caveb", cb_pa, ZFB_CAVE_B_BYTES); break;
    case ST_OPEN_CB:    (void)fx_sdk_open(&client, api, "zf.c301.burst.caveb", 1u); break;
    case ST_UP_CB: {
        const uint32_t step = ZFB_CAVE_B_BYTES - up_off > UPLOAD_CHUNK ? UPLOAD_CHUNK : ZFB_CAVE_B_BYTES - up_off;
        (void)fx_sdk_platform(&client, api, FX_BIND_STORE, cb_h, up_off, step, zfb_cave_b + up_off, step);
        break;
    }
    case ST_CLEAN_CB:   (void)mach(api, FX_MACHINE_CLEAN, cb_pa, 0u, ZFB_CAVE_B_BYTES); break;
    case ST_SYNC_CB:    (void)mach(api, FX_MACHINE_INSTRUCTIONS, ZFB_CAVE_B_VA, 0u, ZFB_CAVE_B_BYTES); break;

    case ST_MAIN_OPEN:  (void)file_op(api, FX_FILE_OPEN, FX_FILE_READ_ONLY, SEL_FILE, 0u, 0u, 0, 0u); break;
    case ST_SAVE_OPEN:  (void)file_op(api, FX_FILE_OPEN, FX_FILE_CREATE_EXCLUSIVE, SEL_FILE, 0u, 0u, 0, 0u); break;
    case ST_PROBE_OPEN:
    case ST_SEL_OPEN:
        sel_name(nm, stage == ST_PROBE_OPEN ? selk : sel_last1 - 1u);
        (void)file_op(api, FX_FILE_OPEN, FX_FILE_READ_ONLY, nm, 0u, 0u, 0, 0u);
        break;
    case ST_SEL_READ:
    case ST_MAIN_READ:  (void)file_op(api, FX_FILE_READ, 0u, 0, file_h, SEL_BUF_CAP, 0, 0u); break;
    case ST_PROBE_CLOSE:
    case ST_SEL_CLOSE:
    case ST_SAVE_CLOSE:
    case ST_MAIN_CLOSE:
    case ST_STOP_CLOSE_FILE:
        (void)file_op(api, FX_FILE_CLOSE, 0u, 0, file_h, 0u, 0, 0u);
        break;
    case ST_SAVE_WRITE: {
        char t[SEL_BUF_CAP];
        const uint32_t n = sel_format(t, sizeof(t));
        (void)file_op(api, FX_FILE_WRITE, 0u, 0, file_h, n, t, n);
        break;
    }

    case ST_READ_ORIG_D3:   (void)call2(api, get_h, DS_PRE_BURST, 0u); break;
    case ST_READ_ORIG_POST: (void)call2(api, get_h, DS_POST_BURST, 0u); break;
    case ST_CFG_WRITE:
        (void)mach(api, FX_MACHINE_WRITE, state_addr + 8u + 4u * (uint64_t)cfg_idx, cfg_word(cfg_idx), 4u);
        break;
    case ST_CFG_CLEAN:  (void)mach(api, FX_MACHINE_CLEAN, state_addr, 0u, 64u); break;
    case ST_INST_DW_W:  (void)mach(api, FX_MACHINE_WRITE, dword_pa[idx], want_dword(idx), 4u); break;
    case ST_INST_DW_C:  (void)mach(api, FX_MACHINE_CLEAN, dword_pa[idx], 0u, 4u); break;
    case ST_INST_DP_W:  (void)mach(api, FX_MACHINE_WRITE, ptr_pa[idx], zfb_ptr_new[idx], 8u); break;
    case ST_INST_DP_C:  (void)mach(api, FX_MACHINE_CLEAN, ptr_pa[idx], 0u, 8u); break;
    case ST_INST_TH_W:  (void)mach(api, FX_MACHINE_WRITE, text_pa[idx], zfb_text_new[idx], 4u); break;
    case ST_INST_TH_C:  (void)mach(api, FX_MACHINE_CLEAN, text_pa[idx], 0u, 4u); break;
    case ST_INST_TH_S:  (void)mach(api, FX_MACHINE_INSTRUCTIONS, zfb_text_va[idx], 0u, 4u); break;

    case ST_ARM_BUSY_RD:
    case ST_DIS_BUSY_RD:(void)mach_read(api, k_busy_va[idx], k_busy_bytes[idx]); break;
    case ST_ARM_KEPT_RD:
    case ST_DIS_KEPT_RD:(void)mach_read(api, state_addr + (uint64_t)offsetof(struct zfb_state, kept), 8u); break;
    case ST_ARM_WRITE:  (void)mach(api, FX_MACHINE_WRITE, state_addr + 4u, 1u, 4u); break;
    case ST_DISARM_W:   (void)mach(api, FX_MACHINE_WRITE, state_addr + 4u, 0u, 4u); break;
    case ST_ARM_CLEAN:
    case ST_DISARM_C:   (void)mach(api, FX_MACHINE_CLEAN, state_addr, 0u, 16u); break;

    case ST_D3_ALT:     (void)call2(api, set_h, DS_PRE_BURST, alt_d3_val(target_d3_val())); break;
    case ST_D3_SET:     (void)call2(api, set_h, DS_PRE_BURST, target_d3_val()); break;
    case ST_POST_SET:   (void)call2(api, set_h, DS_POST_BURST, k_post_ds[pr]); break;

    case ST_REST_DW_W:  (void)mach(api, FX_MACHINE_WRITE, dword_pa[idx], zfb_dword_orig[idx], 4u); break;
    case ST_REST_DW_C:  (void)mach(api, FX_MACHINE_CLEAN, dword_pa[idx], 0u, 4u); break;
    case ST_REST_DP_W:  (void)mach(api, FX_MACHINE_WRITE, ptr_pa[idx - 1u], zfb_ptr_orig[idx - 1u], 8u); break;
    case ST_REST_DP_C:  (void)mach(api, FX_MACHINE_CLEAN, ptr_pa[idx - 1u], 0u, 8u); break;
    case ST_REST_TH_W:  (void)mach(api, FX_MACHINE_WRITE, text_pa[idx - 1u], zfb_text_orig[idx - 1u], 4u); break;
    case ST_REST_TH_C:  (void)mach(api, FX_MACHINE_CLEAN, text_pa[idx - 1u], 0u, 4u); break;
    case ST_REST_TH_S:  (void)mach(api, FX_MACHINE_INSTRUCTIONS, zfb_text_va[idx - 1u], 0u, 4u); break;
    case ST_REST_D3:    (void)call2(api, set_h, DS_PRE_BURST, orig_d3 <= 3u ? orig_d3 : 0u); break;
    case ST_REST_POST:  (void)call2(api, set_h, DS_POST_BURST, orig_post <= 3u ? orig_post : 3u); break;

    case ST_REL_A:      (void)mach_read(api, REL_A_VA, 8u); break;
    case ST_REL_B:      (void)mach_read(api, REL_B_VA, 8u); break;
    case ST_PHOTO_MOVIE:(void)mach_read(api, ZF_PHOTO_MOVIE, 4u); break;
    case ST_INFO_RD:    (void)mach_read(api, k_info_va[idx], 4u); break;
    case ST_STAT_NEF:   (void)mach_read(api, state_addr + (uint64_t)offsetof(struct zfb_state, n_nef), 4u); break;
    case ST_STAT_ERR:   (void)mach_read(api, state_addr + (uint64_t)offsetof(struct zfb_state, n_fail), 8u); break;
    case ST_GET_BITS:   (void)call2(api, get_h, DS_RAW_AD_BITS, 0u); break;
    case ST_SET_BITS:   (void)call2(api, set_h, DS_RAW_AD_BITS, want_bits()); break;
    case ST_STOP_SET:   (void)call2(api, set_h, DS_RAW_AD_BITS, 1u); break;
    case ST_STOP_NV_W:  (void)mach(api, FX_MACHINE_WRITE, nvram_pa, 2u, 4u); break;
    case ST_STOP_NV_C:  (void)mach(api, FX_MACHINE_CLEAN, nvram_pa, 0u, 4u); break;
    case ST_UI_QUERY:   (void)fx_sdk_ui_query(&client, api, 0u); break;
    case ST_UI_ITEM:    (void)ui_item(api, ui_i); break;
    case ST_IDLE:
        if (refresh_ui) {
            refresh_ui = 0u;
            ui_i = UI_HSPEED;
            (void)ui_item(api, UI_HSPEED);
            stage = ST_UI_ITEM;
            break;
        }
        if (save_pending && files_h && (rm_h || !have_main)) {
            save_tries = 0u;
            stage = rm_h ? ST_SAVE_RM : ST_SAVE_OPEN;
            submit(api);
            break;
        }
        save_pending = 0u;
        if (leg_n && have_main && rm_h) { stage = ST_LEG_PATH; submit(api); break; }
        (void)fx_sdk_events(&client, api);
        break;
    default: break;
    }
}

int fenestra_module_entry(const FxModuleServices *base) {
    if (!base || base->bytes != sizeof(FxServiceModule)) return 1;
    const FxServiceModule *api = (const FxServiceModule *)base;
    if (api->service_abi != FX_SERVICE_ABI) return 2;
    const uint32_t req = FX_SDK_MENU | FX_SDK_BINDING | FX_SDK_NATIVE;
    if ((api->capabilities & req) != req) return 0;
    const uint64_t now_ms = api->time_ms;
    if (api->event == FX_EVENT_STOP && !stopping) {
        stopping = 1u;
        if (!stop_deadline_ms) stop_deadline_ms = now_ms + STOP_BUDGET_MS;
        if (!client.pending) { to_stop(now_ms); if (stage == ST_DONE) return 0; }
    }
    if (client.pending) {
        FxServiceReply reply;
        const FxResult taken = fx_sdk_take(&client, api, &reply);
        if (taken == FX_BUSY) return 0;
        if (taken != FX_OK) { stage = ST_DONE; return 0; }
        if (reply.result == FX_BUSY) {
            if (stopping && !in_stop_flow(stage)) to_stop(now_ms);
            return 0;
        }
        advance(&reply, now_ms);
        if (stopping && !in_stop_flow(stage)) to_stop(now_ms);
    }
    if (stopping && !client.pending && !in_stop_flow(stage)) to_stop(now_ms);
    if (stage == ST_DONE || client.pending) return 0;
    submit(api);
    return 0;
}
