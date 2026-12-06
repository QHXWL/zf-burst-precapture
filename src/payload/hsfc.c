/* zf-burst v0.4: EL1 hooks for C15/C30 RAW + RAW+JPEG/HEIF, TicoRAW bitrate selection, 2-card DCF writer,
 * C20/C25 sensor pacing + icons, 0.1-1.0 s pre-capture counts, menu grey-out / unlock, and JPEG grade / star.
 *
 * Freestanding: no libc, no writable globals (.data / .bss forbidden). Shared mutable state lives in core.memory,
 * pointed to by *(struct zfb_state **)(ZF_CAVE_A + ZFB_CAVE_STATE_OFF). */
#pragma GCC optimize("no-tree-loop-distribute-patterns")

#include "zf_c301.h"
#include "zfb_state.h"
#include "nef.h"

#define ZFB_CAVE_B(name) __attribute__((section(".cave_b." #name)))

/* ---- memory helpers */
static inline uint64_t r64(uint64_t a) { return *(volatile uint64_t *)(uintptr_t)a; }
static inline uint32_t r32(uint64_t a) { return *(volatile uint32_t *)(uintptr_t)a; }
static inline uint16_t r16(uint64_t a) { return *(volatile uint16_t *)(uintptr_t)a; }
static inline uint8_t  r8(uint64_t a)  { return *(volatile uint8_t *)(uintptr_t)a; }
static inline void w64(uint64_t a, uint64_t v) { *(volatile uint64_t *)(uintptr_t)a = v; }
static inline void w32(uint64_t a, uint32_t v) { *(volatile uint32_t *)(uintptr_t)a = v; }
static inline void w16(uint64_t a, uint16_t v) { *(volatile uint16_t *)(uintptr_t)a = v; }
static inline void w8(uint64_t a, uint8_t v)   { *(volatile uint8_t *)(uintptr_t)a = v; }

static void zero_mem(void *p, uint32_t n) {
    volatile uint8_t *d = (volatile uint8_t *)p;
    for (uint32_t i = 0u; i < n; ++i) d[i] = 0u;
}

static struct zfb_state *zfb_st(void) {
    uint64_t p = r64(ZF_CAVE_A + ZFB_CAVE_STATE_OFF);
    if (!p) return 0;
    struct zfb_state *st = (struct zfb_state *)(uintptr_t)p;
    return st->magic == ZFB_STATE_MAGIC ? st : 0;
}

/* ---- firmware function pointers */
typedef uint32_t (*fn_u32_u32_t)(uint32_t);
typedef uint64_t (*fn_alloc_t)(uint32_t, uint32_t, uint32_t);
typedef uint64_t (*fn_tdec_t)(uint64_t, uint64_t);
typedef uint64_t (*fn_free_t)(uint64_t);
typedef uint32_t (*fn_void_u32_t)(void);
typedef uint32_t (*fn_write_t)(uint32_t, uint32_t, uint64_t);
typedef uint32_t (*fn_rule_t)(uint32_t, uint64_t);
typedef uint32_t (*fn_slot3_t)(uint64_t);
typedef uint64_t (*fn_xlate_t)(uint64_t);
typedef void     (*fn_dcache_ex_t)(const void *, uint32_t, uint32_t);
typedef uint32_t (*fn_lock_t)(uint64_t, uint32_t, uint32_t);
typedef void     (*fn_unlock_t)(uint64_t);
typedef uint32_t (*fn_db_add_t)(uint64_t, uint32_t, const void *);
typedef void     (*fn_db_cancel_t)(uint32_t);
typedef void     (*fn_db_remain_t)(uint32_t);
typedef uint64_t (*fn_dcf_get_t)(uint32_t);
typedef uint32_t (*fn_dcf_put_t)(uint64_t);
typedef uint32_t (*fn_gui_cb_t)(uint32_t, uint64_t);
typedef void     (*fn_ev_set_t)(uint64_t, uint32_t);
typedef uint64_t (*fn_buf_pub_t)(uint32_t, uint32_t);
typedef void     (*fn_expand_t)(uint64_t, uint64_t);

#define FN_PROP_GET      ((fn_u32_u32_t)(uintptr_t)ZF_FN_PROP_GET)
#define FN_ALLOC_SLOT    ((fn_alloc_t)(uintptr_t)ZF_FN_ALLOC_SLOT)
#define FN_TDEC_START    ((fn_tdec_t)(uintptr_t)ZF_FN_TDEC_START)
#define FN_RING_FREE     ((fn_free_t)(uintptr_t)ZF_FN_RING_FREE)
#define FN_READY_MARGIN  ((fn_void_u32_t)(uintptr_t)ZF_FN_READY_MARGIN)
#define FN_WRITE_ENTRY   ((fn_write_t)(uintptr_t)ZF_FN_WRITE_ENTRY)
#define FN_RULE          ((fn_rule_t)(uintptr_t)ZF_FN_RULE)
#define FN_D3_SLOT3      ((fn_slot3_t)(uintptr_t)ZF_FN_D3_SLOT3)
#define FN_RAWREC_SLOT3  ((fn_slot3_t)(uintptr_t)ZF_FN_RAWREC_SLOT3)
#define FN_PRED7         ((fn_void_u32_t)(uintptr_t)ZF_FN_PRED7)
#define FN_SUB_39E65C    ((fn_void_u32_t)(uintptr_t)ZF_FN_SUB_39E65C)
#define FN_IMENU_TILE    ((fn_void_u32_t)(uintptr_t)ZF_FN_IMENU_TILE)
#define FN_PA_TO_VA        ((fn_xlate_t)(uintptr_t)ZF_FN_PA_TO_VA)
#define FN_DCACHE_INV_EX   ((fn_dcache_ex_t)(uintptr_t)ZF_FN_DCACHE_INV_EX)
#define FN_DCACHE_CLEAN_EX ((fn_dcache_ex_t)(uintptr_t)ZF_FN_DCACHE_CLEAN_EX)
#define FN_LOCK            ((fn_lock_t)(uintptr_t)ZF_FN_LOCK)
#define FN_UNLOCK        ((fn_unlock_t)(uintptr_t)ZF_FN_UNLOCK)
#define FN_DB_ADD        ((fn_db_add_t)(uintptr_t)ZF_FN_DB_ADD)
#define FN_DB_CANCEL     ((fn_db_cancel_t)(uintptr_t)ZF_FN_DB_CANCEL)
#define FN_DB_REMAIN     ((fn_db_remain_t)(uintptr_t)ZF_FN_DB_REMAIN)
#define FN_DCF_GET       ((fn_dcf_get_t)(uintptr_t)ZF_FN_DCF_GET)
#define FN_DCF_PUT       ((fn_dcf_put_t)(uintptr_t)ZF_FN_DCF_PUT)
#define FN_GUI_PROP_GET  ((fn_u32_u32_t)(uintptr_t)ZF_FN_GUI_PROP_GET)
#define FN_EVENT_SET     ((fn_ev_set_t)(uintptr_t)ZF_FN_EVENT_SET)
#define FN_CB_QCODE      ((fn_gui_cb_t)(uintptr_t)ZF_FN_CB_QCODE)
#define FN_CB_OCODE      ((fn_gui_cb_t)(uintptr_t)ZF_FN_CB_OCODE)
#define FN_CB_STAR       ((fn_gui_cb_t)(uintptr_t)ZF_FN_CB_STAR)
#define FN_CB_MODE       ((fn_gui_cb_t)(uintptr_t)ZF_FN_CB_MODE)
#define FN_BUF_PUBLISH   ((fn_buf_pub_t)(uintptr_t)ZF_FN_BUF_PUBLISH)
#define FN_EXPAND        ((fn_expand_t)(uintptr_t)ZF_FN_EXPAND)

/* ---- TicoRAW bitrate & Pool 0x3E granule sizing */
static const uint8_t k_rate_tenths[9] = { 10u, 20u, 30u, 40u, 50u, 60u, 70u, 15u, 25u };

static uint32_t payload_for(uint32_t idx, uint32_t w, uint32_t h) {
    if (idx >= 9u) idx = 2u;
    return (uint32_t)(((uint64_t)k_rate_tenths[idx] * w * h / 80ull) & ~511ull);
}

static uint32_t slot_for(uint32_t idx, uint32_t stock_bytes, uint32_t w, uint32_t h) {
    if (idx >= 9u) return stock_bytes;
    if (idx == 2u && stock_bytes == ZF_SLOT_FX_HE && w == ZF_RAW_W && h == ZF_RAW_H)
        return ZF_SLOT_FX_HE;
    return payload_for(idx, w, h) + ZF_SLOT_SLACK;
}

static int raw_mod_on(const struct zfb_state *st) {
    return st && st->armed && (st->flags & ZFB_F_RAWMOD) != 0u;
}

static int in_modded_hsfc(const struct zfb_state *st) {
    return raw_mod_on(st) && r32(ZF_DS_TONE) == 0u && r32(ZF_PHOTO_MOVIE) != 1u &&
           r32(ZF_REL_CONT) == 1u && (r32(ZF_DS_SUBMODE) - 3u) <= 3u;
}

static uint32_t desired_rate_idx(const struct zfb_state *st) {
    if (!raw_mod_on(st)) return 2u;
    if (r32(ZF_DS_QUALITY) > 1u || r32(ZF_DS_TONE) != 0u) return 2u;
    if (st->rate_mode >= 1u && st->rate_mode <= 6u) return st->rate_mode;
    /* rate_mode == 0: follow camera 0x06000409 (4 = HE 3.0, 3 = HE* 5.0, 1 = Lossless -> HE* 5.0) */
    return r32(ZF_DS_RAWCOMP) == 4u ? 2u : 4u;
}

uint32_t t_rate(uint64_t g_req) {
    if (!g_req || r32(g_req) != 10u) return 2u;
    return desired_rate_idx(zfb_st());
}

uint64_t hook_e(uint32_t frame, uint32_t pool, uint32_t stock_bytes) {
    struct zfb_state *st = zfb_st();
    uint32_t bytes = stock_bytes;
    uint32_t latched = 2u;
    if (pool == 0x3Eu) {
        latched = r32(ZF_G_REQ + 0xB8u);
        if (raw_mod_on(st) && latched < 9u)
            bytes = slot_for(latched, stock_bytes, ZF_RAW_W, ZF_RAW_H);
        else
            latched = 2u;
    }
    uint64_t e = FN_ALLOC_SLOT(frame, pool, bytes);
    if (e && st && pool == 0x3Eu && latched < 9u) {
        uint64_t inner = r64(e + 8u);
        uint64_t base = inner ? r64(inner) : 0u;
        if (base >= ZF_POOL_BASE) {
            uint64_t g = (base - ZF_POOL_BASE) / ZF_POOL_GRAN;
            if (g < ZF_POOL_GRANULES)
                st->gran_rate[g] = (uint8_t)(latched + 1u);
        }
    }
    return e;
}

uint32_t hook_s(uint32_t w0, uint32_t w1) {
    if (w0 != 1u || (w1 - 3u) > 3u) return 1u;
    uint32_t stock = r32(ZF_SLOT_TABLE + (uint64_t)(w1 - 3u) * 4ull);
    const struct zfb_state *st = zfb_st();
    if (!raw_mod_on(st)) return stock;
    uint32_t rate_idx = desired_rate_idx(st);
    if (st->kept > 0u && r32(ZF_G_REQ) == 10u) {
        uint32_t latched = r32(ZF_G_REQ + 0xB8u);
        if (latched < 9u) rate_idx = latched;
    }
    return slot_for(rate_idx, stock, ZF_RAW_W, ZF_RAW_H);
}

uint64_t hook_buf_pub(uint32_t disp, uint32_t arg1) {
    const struct zfb_state *st = zfb_st();
    if (in_modded_hsfc(st) && (r32(ZF_HSFC_MODE) - 3u) <= 3u && disp != 0u && arg1 == 0u) {
        uint32_t unrounded = r32(ZF_HSFC_BUF_UNROUNDED);
        w32(ZF_HSFC_BUF_DISP_RAW, unrounded);
        disp = unrounded;
    }
    return FN_BUF_PUBLISH(disp, arg1);
}

uint64_t hook_d(uint64_t cfg, uint64_t cb) {
    const struct zfb_state *st = zfb_st();
    if (st && cfg) {
        uint64_t pva = r64(cfg + 0x20u);
        if (pva >= ZF_POOL_BASE) {
            uint64_t g = (pva - ZF_POOL_BASE) / ZF_POOL_GRAN;
            if (g < ZF_POOL_GRANULES && st->gran_rate[g] != 0u)
                w32(cfg + 0x98u, (uint32_t)st->gran_rate[g] - 1u);
        }
    }
    return FN_TDEC_START(cfg, cb);
}

uint32_t hook_r(void) {
    uint32_t m = FN_READY_MARGIN();
    const struct zfb_state *st = zfb_st();
    if (raw_mod_on(st) && r32(ZF_DS_QUALITY) <= 1u && r32(ZF_DS_TONE) == 0u)
        return 4u;
    return m;
}

/* ---- C15 / C30 sensor fraction & frame counts */
uint64_t frac_want(uint32_t type, uint32_t rate_idx, uint32_t w2, uint32_t w3) {
    (void)w2;
    struct zfb_state *st = zfb_st();
    if (!st || !st->armed) return 0u;
    if ((type != 8u && type != 17u) || rate_idx != 6u || (w3 & 0xFFu) > 1u) return 0u;
    if (r32(ZF_SENSOR_REQ_CLASS) == 5u || r32(ZF_PHOTO_MOVIE) == 1u || r32(ZF_REL_CONT) != 1u)
        return 0u;
    uint32_t mode = r32(ZF_DS_SUBMODE);
    uint32_t fps = 0u;
    if (mode == 6u) {
        fps = st->c15_fps;
        st->applied_c15 = (fps == 20u || fps == 25u) ? fps : 0u;
    } else if (mode == 3u) {
        fps = st->c30_fps;
        st->applied_c30 = (fps == 20u || fps == 25u) ? fps : 0u;
    } else {
        return 0u;
    }
    if (fps == 20u) return (20000ull << 32) | 1001ull;
    if (fps == 25u) return (25000ull << 32) | 1001ull;
    return 0u;
}

static uint32_t slot_fps(const struct zfb_state *st, uint32_t is_c15) {
    uint32_t stock = is_c15 ? 15u : 30u;
    if (!st || !st->armed) return stock;
    uint32_t fps = is_c15 ? st->c15_fps : st->c30_fps;
    return (fps == 15u || fps == 20u || fps == 25u || fps == 30u) ? fps : stock;
}

static uint32_t pre_count_common(uint32_t opt, uint32_t is_c15) {
    const struct zfb_state *st = zfb_st();
    uint32_t fps = slot_fps(st, is_c15);
    if (st && st->armed) {
        if (st->pre_mode == 1u) return 0u;
        if (st->pre_mode == 2u) {
            uint32_t t = st->tenths;
            if (t >= 1u && t <= 10u) return (fps * t + 9u) / 10u;
        }
    }
    if (opt == 0u || opt > 3u) return 0u;
    uint32_t n = opt == 1u ? 3u : opt == 2u ? 5u : 10u;
    return (fps * n + 9u) / 10u;
}

uint32_t pre_count_c30(uint32_t opt) { return pre_count_common(opt, 0u); }
uint32_t pre_count_c15(uint32_t opt) { return pre_count_common(opt, 1u); }

static uint32_t post_count_common(uint32_t opt, uint32_t is_c15) {
    uint32_t fps = slot_fps(zfb_st(), is_c15);
    return opt < 3u ? (opt + 1u) * fps : 0x7FFFFFFFu;
}

uint32_t post_count_c30(uint32_t opt) { return post_count_common(opt, 0u); }
uint32_t post_count_c15(uint32_t opt) { return post_count_common(opt, 1u); }

/* ---- Menu grey-out, Image quality unlock & HUD badges */
uint32_t hook_d3rule(uint32_t grp, uint64_t page) {
    const struct zfb_state *st = zfb_st();
    if (st && st->armed && st->pre_mode != 0u) {
        w32(ZF_RULE_POPUP, 8u);
        return 1u;
    }
    return FN_RULE(grp, page);
}

uint32_t d3_slot3(uint64_t page) {
    const struct zfb_state *st = zfb_st();
    if (st && st->armed && st->pre_mode != 0u) {
        w32(ZF_RULE_POPUP, 8u);
        return 0u;
    }
    return FN_D3_SLOT3(page);
}

uint32_t rawrec_slot3(uint64_t page) {
    const struct zfb_state *st = zfb_st();
    if (!raw_mod_on(st) || r32(ZF_DS_TONE) != 0u || r32(ZF_HSFC_LOCK_FLAG) == 0u)
        return FN_RAWREC_SLOT3(page);
    if (st->rate_mode != 0u) {
        w32(ZF_RULE_POPUP, 8u);
        return 0u;
    }
    if (FN_PRED7() != 0u) {
        w32(ZF_RULE_POPUP, 7u);
        return 0u;
    }
    uint32_t qual = FN_PROP_GET(0x06000404u);
    if (qual > 1u || (FN_SUB_39E65C() != 0u && FN_PROP_GET(0x06000479u) == 1u)) {
        w32(ZF_RULE_POPUP, 9u);
        return 0u;
    }
    w32(ZF_RULE_POPUP, 0x183u);
    return 1u;
}

uint32_t hook_g(uint32_t dsid, uint64_t caller_lr) {
    uint32_t v = FN_PROP_GET(dsid);
    if (caller_lr == ZF_LR_PRED_0X2F) return v;
    const struct zfb_state *st = zfb_st();
    if (dsid == 0x1F26u && raw_mod_on(st) && r32(ZF_DS_TONE) == 0u && (v - 3u) <= 3u)
        return 0u;
    return v;
}

void cap_pre(uint64_t recs, uint32_t n) {
    const struct zfb_state *st = zfb_st();
    if (!in_modded_hsfc(st) || !recs || n > 0x200u) return;
    uint32_t qual = r32(ZF_DS_QUALITY);
    for (uint32_t k = 0u; k < n; ++k) {
        uint64_t r = r64(recs + 8ull * k);
        if (!r) continue;
        uint32_t id = r32(r);
        if ((id == 0x06000404u || id == 0x06000405u || id == 0x06000406u) && r32(r + 4u) == 1u)
            w32(r + 4u, 0u);
        else if (id == 0x06000409u && st->rate_mode == 0u && qual <= 1u && r32(r + 4u) == 1u)
            w32(r + 4u, 0u);
    }
}

uint32_t imenu_kind(uint32_t kind) {
    const struct zfb_state *st = zfb_st();
    if (in_modded_hsfc(st) && (kind - 3u) <= 4u) {
        uint32_t tile = FN_IMENU_TILE();
        if (tile == 0x0Fu || tile == 0x62u)
            return 0u;
    }
    return kind;
}

static int hn_display(const struct zfb_state *st) {
    if (!in_modded_hsfc(st)) return 0;
    uint32_t q = r32(ZF_DS_QUALITY);
    return q == 0u || q == 1u || q == 3u;
}

static uint32_t ocode(uint32_t t, uint32_t g, uint32_t old) {
    if (t == 0u) return g < 3u ? g : old;
    if (t == 1u) return 3u;
    if (t == 2u) return 4u;
    if (t == 3u) return g < 3u ? g + 5u : old;
    return old;
}

static void gui_requeue(uint32_t idx, uint32_t source) {
    uint64_t r = ZF_REC_TABLE + (uint64_t)idx * 0x68ull;
    w32(r + 0x10u, FN_GUI_PROP_GET(source));
    w8(r + 0x29u, 1u);
    /* Mark QFULL rather than writing QLIST[0..]: callbacks run while 0x406B8A4C iterates QLIST. */
    w8(ZF_GUI_QFULL, 1u);
    FN_EVENT_SET(ZF_GUI_EVENT, 4u);
}

uint32_t cb_qcode(uint32_t v, uint64_t rec) {
    const struct zfb_state *st = zfb_st();
    uint64_t p = rec ? r64(rec + 0x48u) : 0u;
    uint32_t changed = 0u;
    if (!hn_display(st) || !p) {
        changed = FN_CB_QCODE(v, rec);
    } else {
        uint32_t code = ocode(r32(ZF_DS_QUALITY), r32(ZF_DS_GRADE), r32(p));
        if (code != r32(p)) {
            w32(p, code);
            w8(rec + 0x58u, 1u);
            changed = 1u;
        }
    }
    if (changed && in_modded_hsfc(st) && FN_LOCK(ZF_G_CREATE_LOCK, 2u, 1u) == ZF_DB_OK) {
        FN_DB_REMAIN(1u);
        FN_UNLOCK(ZF_G_CREATE_LOCK);
    }
    return changed;
}

uint32_t cb_qstar(uint32_t v, uint64_t rec) {
    if (hn_display(zfb_st())) v = r32(ZF_DS_STAR);
    return FN_CB_STAR(v, rec);
}

uint32_t cb_ocode(uint32_t v, uint64_t rec) {
    uint32_t r = FN_CB_OCODE(v, rec);
    if (raw_mod_on(zfb_st())) gui_requeue(113u, 0x1F1Au);
    return r;
}

uint32_t cb_ostar(uint32_t v, uint64_t rec) {
    uint32_t r = FN_CB_STAR(v, rec);
    if (raw_mod_on(zfb_st())) gui_requeue(116u, 0x1F1Cu);
    return r;
}

uint32_t cb_mode(uint32_t v, uint64_t rec) {
    uint32_t r = FN_CB_MODE(v, rec);
    if (raw_mod_on(zfb_st())) {
        gui_requeue(113u, 0x1F1Au);
        gui_requeue(116u, 0x1F1Cu);
    }
    return r;
}

/* ---- C20 / C25 PNG icon hooks (synthetic 0x7020..0x7025 checked BEFORE armed) */
static uint32_t map_icon_id(const struct zfb_state *st, uint32_t id) {
    if (!st) return 0u;
    if ((id - 0x7020u) < 6u) return id;
    if (!st->armed) return 0u;
    uint32_t fps = 0u, fam = 0u;
    if (id == 0x1493u)      { fps = st->c15_fps; fam = 0u; }
    else if (id == 0x0A59u) { fps = st->c15_fps; fam = 2u; }
    else if (id == 0x0A98u) { fps = st->c15_fps; fam = 4u; }
    else if (id == 0x17D9u) { fps = st->c30_fps; fam = 0u; }
    else if (id == 0x0A52u) { fps = st->c30_fps; fam = 2u; }
    else if (id == 0x0A93u) { fps = st->c30_fps; fam = 4u; }
    else return 0u;
    if (fps == 20u) return 0x7020u + fam;
    if (fps == 25u) return 0x7021u + fam;
    return 0u;
}

uint32_t icon_index(uint64_t id_io, uint64_t out24) {
    uint32_t id = r32(id_io);
    const struct zfb_state *st = zfb_st();
    uint32_t syn = map_icon_id(st, id);
    if (syn != 0u && st->icon[syn - 0x7020u].va != 0u) {
        const struct zfb_icon *ic = &st->icon[syn - 0x7020u];
        w32(id_io, syn);
        w16(out24, ic->flags);
        w32(out24 + 4u, ic->bytes);
        w64(out24 + 0x10u, ic->va);
        return 0u;
    }
    int32_t cnt = (int32_t)r32(ZF_ICON_COUNT);
    if ((int32_t)id < 0 || (int32_t)id >= cnt) {
        id = 0u;
        w32(id_io, 0u);
    }
    uint64_t e = r64(ZF_ICON_TABLE) + (uint64_t)id * 24ull;
    w16(out24, r16(e));
    w32(out24 + 4u, r32(e + 4u));
    w64(out24 + 0x10u, r64(e + 0x10u));
    return 0u;
}

uint32_t icon_value(uint32_t id, uint64_t out_len, uint64_t out_va) {
    const struct zfb_state *st = zfb_st();
    uint32_t syn = map_icon_id(st, id);
    if (syn != 0u && st->icon[syn - 0x7020u].va != 0u) {
        const struct zfb_icon *ic = &st->icon[syn - 0x7020u];
        w32(out_len, ic->bytes);
        w64(out_va, ic->va);
        return 0u;
    }
    int32_t cnt = (int32_t)r32(ZF_ICON_COUNT);
    uint32_t idx = ((int32_t)id > 0 && (int32_t)id < cnt) ? id : 0u;
    uint64_t e = r64(ZF_ICON_TABLE) + (uint64_t)idx * 24ull;
    w32(out_len, r32(e + 4u));
    w64(out_va, r64(e + 0x10u));
    return 0u;
}

/* ---- HSFC submit, ring hold (with pre-Y_ALLOC grade/star), teardown & Sink 0 dual-card NEF/DCF writer */
static int stock_hsfc_m(uint64_t m) {
    if (!m) return 0;
    uint32_t a = r32(m + 0x26Cu);
    return r32(m) == 3u &&
           r32(m + 0x294u) == 3u &&
           r32(m + 0x2FCu) == 0u &&
           (a == 0u || a == 1u || a == 4u || a == 8u) &&
           r32(m + 0x290u) == 1u &&
           r32(m + 0x2A0u) == 0u;
}

void submit_pre(uint64_t r) {
    struct zfb_state *st = zfb_st();
    if (!raw_mod_on(st) || !r) return;
    uint32_t mode = r32(ZF_HSFC_MODE);
    if ((mode - 3u) > 3u) return;
    uint32_t qual = r32(ZF_DS_QUALITY);
    if (qual > 1u || r32(ZF_DS_TONE) != 0u) return; /* JPEG/HEIF-only, or HLG refused -> stock HEIF */
    uint64_t e = r64(r + 0x6C0u), m = r64(r + 0x710u);
    if (!e || !m || r32(e + 0x10u) != 62u) return;

    struct zfb_frame *slot = 0;
    for (uint32_t i = 0u; i < ZFB_FRAMES; ++i) {
        uint32_t idx = (st->seq + i) & (ZFB_FRAMES - 1u);
        struct zfb_frame *f = &st->frames[idx];
        uint32_t exp = ZFB_FR_FREE;
        if (__atomic_compare_exchange_n(&f->state, &exp, ZFB_FR_CLAIM, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            slot = f;
            break;
        }
    }
    if (!slot) {
        st->n_drop++;
        return;
    }
    uint32_t grade = r32(ZF_DS_GRADE), star = r32(ZF_DS_STAR);
    slot->r = r;
    slot->m = m;
    slot->e = e;
    slot->qual  = (uint8_t)qual;
    slot->role  = (uint8_t)r32(ZF_G_ROLE);
    slot->pri   = (uint8_t)r32(ZF_G_PRIMARY);
    slot->grade = grade <= 2u ? (uint8_t)grade : 0xFFu;
    slot->star  = star <= 1u ? (uint8_t)star : 0xFFu;
    slot->seq   = ++st->seq ? st->seq : ++st->seq;
    slot->result = 0;
    __atomic_add_fetch(&st->tracked, 1u, __ATOMIC_ACQ_REL);
    __atomic_store_n(&slot->state, ZFB_FR_TRACKED, __ATOMIC_RELEASE);
    st->n_submit++;
}

uint64_t hook_hold(uint64_t e, uint64_t r) {
    struct zfb_state *st = zfb_st();
    if (st && e) {
        for (uint32_t i = 0u; i < ZFB_FRAMES; ++i) {
            struct zfb_frame *f = &st->frames[i];
            if (f->e != e) continue;
            uint32_t exp = ZFB_FR_TRACKED;
            if (__atomic_compare_exchange_n(&f->state, &exp, ZFB_FR_HELD, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                /* Mutate M+0x290/M+0x2A0 BEFORE Stage 2 Y_ALLOC so Pool 0x3D sizes Main/FHD/VGA for Fine/Fine*.
                 * For RAW-only (qual == 1), keep stock Normal (1/0) to save 3x Pool 0x3D memory. */
                if (f->qual == 0u && (st->flags & ZFB_F_GRADE) &&
                    f->grade <= 2u && f->star <= 1u && stock_hsfc_m(f->m)) {
                    w32(f->m + 0x290u, f->grade);
                    w32(f->m + 0x2A0u, f->star);
                }
                __atomic_add_fetch(&st->kept, 1u, __ATOMIC_ACQ_REL);
                st->n_hold++;
                return 1u;
            }
        }
        /* JPEG/HEIF-only (not tracked in submit_pre): apply camera grade/star before Y_ALLOC. */
        if (raw_mod_on(st) && (st->flags & ZFB_F_GRADE) && r && r32(ZF_DS_TONE) == 0u) {
            uint64_t m = r64(r + 0x710u);
            uint32_t grade = r32(ZF_DS_GRADE), star = r32(ZF_DS_STAR);
            if (grade <= 2u && star <= 1u && stock_hsfc_m(m)) {
                w32(m + 0x290u, grade);
                w32(m + 0x2A0u, star);
            }
        }
    }
    return FN_RING_FREE(e);
}

static void release_frame(struct zfb_state *st, struct zfb_frame *f, int free_ring) {
    uint64_t e = f->e;
    f->r = 0u;
    f->m = 0u;
    f->e = 0u;
    if (free_ring && e) {
        (void)FN_RING_FREE(e);
        __atomic_sub_fetch(&st->kept, 1u, __ATOMIC_ACQ_REL);
    }
    __atomic_sub_fetch(&st->tracked, 1u, __ATOMIC_ACQ_REL);
    __atomic_store_n(&f->state, ZFB_FR_FREE, __ATOMIC_RELEASE);
}

static void release_held(struct zfb_state *st, struct zfb_frame *f) {
    uint32_t exp = ZFB_FR_HELD;
    if (__atomic_compare_exchange_n(&f->state, &exp, ZFB_FR_CLAIM, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        release_frame(st, f, 1);
}

void teardown_pre(uint64_t r) {
    struct zfb_state *st = zfb_st();
    if (!st || !r) return;
    for (uint32_t i = 0u; i < ZFB_FRAMES; ++i) {
        struct zfb_frame *f = &st->frames[i];
        uint32_t s = __atomic_load_n(&f->state, __ATOMIC_ACQUIRE);
        if ((s != ZFB_FR_TRACKED && s != ZFB_FR_HELD) || f->r != r) continue;
        if (__atomic_compare_exchange_n(&f->state, &s, ZFB_FR_CLAIM, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
            /* If TRACKED, 0x40E6D6CC has not zeroed [R+0x6C0] yet and 0x40E68920 frees it; if HELD, we own E. */
            release_frame(st, f, s == ZFB_FR_HELD);
        }
    }
}

ZFB_CAVE_B(jpeg_width)
static uint32_t jpeg_width(const uint8_t *p, uint32_t n) {
    uint32_t i = 2u;
    while (i < n) {
        if (p[i] != 0xFFu) break;
        while (i < n && p[i] == 0xFFu) ++i;
        if (i >= n) break;
        uint32_t mk = p[i++];
        if (mk == 0x00u || mk == 0xD9u || mk == 0xDAu) break;
        if (mk == 0x01u || (mk >= 0xD0u && mk <= 0xD8u)) continue;
        if (i + 2u > n) break;
        uint32_t len = ((uint32_t)p[i] << 8) | p[i + 1u];
        if (len < 2u || len > n - i) break;
        if (mk >= 0xC0u && mk <= 0xC2u) {
            if (len < 7u) break;
            return ((uint32_t)p[i + 5u] << 8) | p[i + 6u];
        }
        i += len;
    }
    return 0u;
}

ZFB_CAVE_B(find_previews)
static int find_previews(uint64_t entry, uint64_t *vga_pa_out, uint32_t *vga_len_out,
                         uint64_t *fhd_pa_out, uint32_t *fhd_len_out) {
    *vga_pa_out = 0u;
    *vga_len_out = 0u;
    *fhd_pa_out = 0u;
    *fhd_len_out = 0u;
    for (uint32_t k = 0u; k < 2u; ++k) {
        uint64_t desc = r64(entry + 0x08u + k * 8u);
        if (!desc) continue;
        uint64_t pa = r64(desc + 0x08u);
        uint32_t len = r32(desc + 0x10u);
        if (!pa || len < 16u || len > (16u << 20)) continue;
        const uint8_t *dv = (const uint8_t *)(uintptr_t)FN_PA_TO_VA(pa);
        if (!dv) continue;
        /* HW standalone JPEG emits SOI(2) + DQT(134) + DHT(420) + SOF0(19) = 575 B, so probe 1024 B. */
        uint32_t probe = len < 1024u ? len : 1024u;
        FN_DCACHE_INV_EX(dv, probe, 0u);
        if (dv[0] != 0xFFu || dv[1] != 0xD8u) continue;
        uint32_t w = jpeg_width(dv, probe);
        if (w >= 320u && w <= 640u && len <= (4u << 20) && *vga_len_out == 0u) {
            *vga_pa_out = pa;
            *vga_len_out = len;
        } else if (w >= 1000u && *fhd_len_out == 0u) {
            *fhd_pa_out = pa;
            *fhd_len_out = len;
        }
    }
    return *vga_len_out != 0u ? 0 : -1;
}

ZFB_CAVE_B(active_dims)
static void active_dims(uint32_t area, uint16_t *aw, uint16_t *ah) {
    if (area == 1u)      { *aw = 3984u; *ah = 2656u; }
    else if (area == 4u) { *aw = 6048u; *ah = 3400u; }
    else if (area == 8u) { *aw = 4032u; *ah = 4032u; }
    else                 { *aw = 6048u; *ah = 4032u; }
}

struct zfb_nef_io {
    uint64_t raw_addr;
    uint64_t vga_pa;
    uint64_t fhd_pa;
    uint32_t raw_bytes;
    uint32_t area;
    uint32_t head_bytes;
    uint32_t vga_len;
    uint32_t fhd_len;
    uint32_t pad_bytes;
    uint32_t file_bytes;
    uint32_t thumb_bytes;
};

ZFB_CAVE_B(prepare_nef)
static int prepare_nef(struct zfb_state *st, const struct zfb_frame *f, uint64_t j, struct zfb_nef_io *io) {
    uint64_t e = f->e, m = f->m;
    uint64_t raw_addr = r64(e + 0x40u);
    uint32_t w = r16(e + 0x38u), h = r16(e + 0x3Au);
    if (!raw_addr || !w || !h || w > 9000u || h > 9000u) return -10;

    uint32_t rate_idx = 2u;
    if (raw_addr >= ZF_POOL_BASE) {
        uint64_t g = (raw_addr - ZF_POOL_BASE) / ZF_POOL_GRAN;
        if (g < ZF_POOL_GRANULES && st->gran_rate[g] != 0u)
            rate_idx = (uint32_t)st->gran_rate[g] - 1u;
    }
    uint32_t raw_bytes = payload_for(rate_idx, w, h);

    uint32_t area = r32(m + 0x26Cu);
    if (area != 0u && area != 1u && area != 4u && area != 8u) area = 0u;

    uint64_t entry = r64(j + 0x10u), chunks = r64(j + 0x18u);
    if (!entry || !chunks || entry + 0x48u != j || chunks != entry + 0x2A0u) return -11;
    uint64_t hdr_pa = r64(chunks);
    uint32_t hdr_len = r32(chunks + 0x0Cu); /* C+0x0C = written length (C+0x08 is capacity!) */
    if (!hdr_pa || hdr_len < 64u || hdr_len > 0x20000u) return -12;
    const uint8_t *hdr_va = (const uint8_t *)(uintptr_t)FN_PA_TO_VA(hdr_pa);
    if (!hdr_va) return -13;
    FN_DCACHE_INV_EX(hdr_va, hdr_len, 0u);

    uint64_t vga_pa = 0u, fhd_pa = 0u;
    uint32_t vga_len = 0u, fhd_len = 0u;
    if (find_previews(entry, &vga_pa, &vga_len, &fhd_pa, &fhd_len) != 0) return -14;

    struct nef_source src;
    src.exif = hdr_va;     src.exif_bytes = hdr_len;
    src.vga_bytes = vga_len;
    src.fhd_bytes = fhd_len;
    src.raw_bytes = raw_bytes;
    src.width = w;         src.height = h;
    for (uint32_t k = 0u; k < 4u; ++k) src.black[k] = r16(m + 0x2B4u + 2u * k);
    src.area = area;

    struct nef_plan plan;
    int rc = nef_build(st->nef_out, ZFB_NEF_CAP - 512u, &src, &plan);
    if (rc < 0) return -20 + rc;
    FN_DCACHE_CLEAN_EX(st->nef_out, plan.head_bytes, 0u);
    if (plan.pad_bytes > 0u) {
        uint8_t *zero_pad = st->nef_out + (ZFB_NEF_CAP - 512u);
        zero_mem(zero_pad, plan.pad_bytes);
        FN_DCACHE_CLEAN_EX(zero_pad, plan.pad_bytes, 0u);
    }

    st->hdr_seq = f->seq;
    st->hdr_bytes = plan.head_bytes;
    st->hdr_file = plan.file_bytes;
    st->hdr_thumb = plan.thumb_bytes;

    io->raw_addr = raw_addr;
    io->vga_pa = vga_pa;
    io->fhd_pa = fhd_pa;
    io->raw_bytes = raw_bytes;
    io->area = area;
    io->head_bytes = plan.head_bytes;
    io->vga_len = vga_len;
    io->fhd_len = fhd_len;
    io->pad_bytes = plan.pad_bytes;
    io->file_bytes = plan.file_bytes;
    io->thumb_bytes = plan.thumb_bytes;
    return 0;
}

ZFB_CAVE_B(db_remain_locked)
static void db_remain_locked(void) {
    if (FN_LOCK(ZF_G_CREATE_LOCK, 0xC8u, 50u) != ZF_DB_OK) return;
    FN_DB_REMAIN(1u);
    FN_UNLOCK(ZF_G_CREATE_LOCK);
}

ZFB_CAVE_B(dcf_register_nef)
static uint32_t dcf_register_nef(uint32_t slot, uint32_t jid, uint64_t total_bytes) {
    if (slot > 1u) return 1u;
    uint64_t db = r64(ZF_G_DB + 8ull * slot);
    if (!db) return 2u;
    struct { uint32_t type, zero; uint64_t bytes; } ent = { 2u, 0u, total_bytes };
    if (FN_LOCK(ZF_G_CREATE_LOCK, 0xC8u, 50u) != ZF_DB_OK) return 3u;
    uint32_t rc = FN_DB_ADD(db, jid, &ent);
    FN_UNLOCK(ZF_G_CREATE_LOCK);
    return rc;
}

ZFB_CAVE_B(dcf_cancel_checked)
static int dcf_cancel_checked(uint32_t id) {
    FN_DB_CANCEL(id);
    uint64_t fo = FN_DCF_GET(id);
    if (!fo) return 1;
    uint32_t s = r32(fo + 0x70u);
    (void)FN_DCF_PUT(fo);
    return !(s == 2u || s == 3u || s == 8u);
}

ZFB_CAVE_B(write_nef_seg)
static uint32_t write_nef_seg(struct zfb_state *st, uint32_t nid, uint64_t m,
                              const struct zfb_nef_io *io, int raw_only) {
    uint8_t *jp = st->jreq, *at = st->attr, *dm = st->dims, *th = st->thumb;
    zero_mem(jp, ZFB_JREQ_BYTES);
    zero_mem(at, 0x20u);
    zero_mem(dm, 0x20u);
    zero_mem(th, 0x20u);

    uint16_t aw = 0u, ah = 0u;
    active_dims(io->area, &aw, &ah);
    w16((uint64_t)(uintptr_t)(dm + 8u), aw);
    w16((uint64_t)(uintptr_t)(dm + 10u), ah);
    w64((uint64_t)(uintptr_t)at, (uint64_t)(uintptr_t)dm);
    if (raw_only && io->thumb_bytes > 0u && io->thumb_bytes < 0x20000u) {
        w32((uint64_t)(uintptr_t)(th + 0x10u), io->thumb_bytes);
        w64((uint64_t)(uintptr_t)(at + 0x18u), (uint64_t)(uintptr_t)th);
    }

    uint64_t jp_va = (uint64_t)(uintptr_t)jp;
    w32(jp_va + 0x00u, nid);
    w64(jp_va + 0x08u, m);
    w64(jp_va + 0x10u, (uint64_t)(uintptr_t)at);
    w64(jp_va + 0x30u, (uint64_t)io->file_bytes);

    /* Explicit-segment table (fmt = 3):
     *   seg[0] = NEF header in st->nef_out (head_bytes, D-cache cleaned)
     *   seg[1] = standalone VGA preview in Pool 0x3D (zero-copy PA)
     *   seg[2] = optional standalone FHD preview in Pool 0x3D (zero-copy PA, omitted when fhd_len == 0)
     *   seg[pad] = zero pad to 512B boundary (omitted when pad_bytes == 0)
     *   seg[last] = TicoRAW strip in Pool 0x3E (zero-copy PA) */
    uint32_t nseg = 0u;
    w64(jp_va + 0x68u + 16ull * nseg, (uint64_t)(uintptr_t)st->nef_out);
    w32(jp_va + 0x70u + 16ull * nseg, io->head_bytes);
    ++nseg;

    w64(jp_va + 0x68u + 16ull * nseg, io->vga_pa);
    w32(jp_va + 0x70u + 16ull * nseg, io->vga_len);
    ++nseg;

    if (io->fhd_len > 0u) {
        w64(jp_va + 0x68u + 16ull * nseg, io->fhd_pa);
        w32(jp_va + 0x70u + 16ull * nseg, io->fhd_len);
        ++nseg;
    }

    if (io->pad_bytes > 0u) {
        uint8_t *zero_pad = st->nef_out + (ZFB_NEF_CAP - 512u);
        w64(jp_va + 0x68u + 16ull * nseg, (uint64_t)(uintptr_t)zero_pad);
        w32(jp_va + 0x70u + 16ull * nseg, io->pad_bytes);
        ++nseg;
    }

    w64(jp_va + 0x68u + 16ull * nseg, io->raw_addr);
    w32(jp_va + 0x70u + 16ull * nseg, io->raw_bytes);
    ++nseg;

    w16(jp_va + 0x218u, (uint16_t)nseg);

    return FN_WRITE_ENTRY(0u, 3u, jp_va);
}

ZFB_CAVE_B(two_lists)
static int two_lists(uint64_t r, uint32_t role, uint32_t pri) {
    if (!r) return 0;
    return zfb_two_lists_vals(role, pri, r32(r + 0x14u), r32(r + 0x18u), r32(r + 0x24u),
                              r32(r + 0x38u), r32(r + 0x1Cu), r32(r + 0x28u));
}

ZFB_CAVE_B(hook_write)
uint32_t hook_write(uint32_t sink, uint32_t fmt, uint64_t j) {
    if (sink != 0u || !j) return FN_WRITE_ENTRY(sink, fmt, j);
    struct zfb_state *st = zfb_st();
    if (!st) return FN_WRITE_ENTRY(sink, fmt, j);

    uint64_t m = r64(j + 8u);
    struct zfb_frame *f = 0;
    if (m) {
        for (uint32_t i = 0u; i < ZFB_FRAMES; ++i) {
            if (__atomic_load_n(&st->frames[i].state, __ATOMIC_ACQUIRE) == ZFB_FR_HELD &&
                st->frames[i].m == m) {
                f = &st->frames[i];
                break;
            }
        }
    }
    if (!f) return FN_WRITE_ENTRY(sink, fmt, j);

    uint64_t job = r64(ZF_G_WRITER_JOB);
    uint32_t rem = job ? r32(job + 0xBCu) : 1u;
    uint32_t jid = r32(j);
    uint32_t slot = (jid >> 29) & 3u;

    if (fmt != 0u || (jid & 0xFu) != 0u || slot > 1u || r32(m + 0x2FCu) != 0u) {
        uint32_t res = FN_WRITE_ENTRY(sink, fmt, j);
        if (rem <= 1u) release_held(st, f);
        return res;
    }

    int is_dual = two_lists(f->r, f->role, f->pri);
    int is_sec = is_dual && slot != (uint32_t)f->pri;
    uint32_t act = zfb_card_action(f->qual, f->role, is_dual, is_sec);
    uint32_t out_st = 0u;

    if (act == ZFB_ACT_JPG_ONLY) {
        out_st = FN_WRITE_ENTRY(0u, fmt, j);
    } else if (act == ZFB_ACT_CANCEL_ONLY) {
        if (dcf_cancel_checked(jid)) {
            db_remain_locked();
            out_st = 0u;
        } else {
            out_st = FN_WRITE_ENTRY(0u, fmt, j);
        }
    } else {
        struct zfb_nef_io io;
        int prep = prepare_nef(st, f, j, &io);
        if (prep < 0) {
            f->result = prep;
            st->last_err = prep;
            st->n_fail++;
            st->n_jpeg_fallback++;
            out_st = FN_WRITE_ENTRY(0u, fmt, j);
        } else {
            uint32_t nid = (jid & ~0xFu) | 2u;
            uint32_t reg = dcf_register_nef(slot, jid, io.file_bytes);
            if (reg != ZF_DB_OK) {
                f->result = -30;
                st->last_err = -30;
                st->n_fail++;
                st->n_jpeg_fallback++;
                out_st = FN_WRITE_ENTRY(0u, fmt, j);
            } else if (act == ZFB_ACT_BOTH) {
                /* RAW+JPEG: write JPEG first (sees NEF sibling -> combined playback & paired Delete), then NEF */
                out_st = FN_WRITE_ENTRY(0u, fmt, j);
                if (out_st != 0u) {
                    FN_DB_CANCEL(nid);
                    db_remain_locked();
                    f->result = (int32_t)out_st;
                    st->last_err = (int32_t)out_st;
                    st->n_fail++;
                } else {
                    uint32_t nst = write_nef_seg(st, nid, m, &io, 0);
                    if (nst == 0u) {
                        st->n_nef++;
                        db_remain_locked();
                    } else {
                        /* 0x406CBB9C -> 0x406CC014 already cancels nid on write failure. */
                        db_remain_locked();
                        f->result = (int32_t)nst;
                        st->last_err = (int32_t)nst;
                        st->n_fail++;
                        out_st = nst;
                    }
                }
            } else {
                /* ZFB_ACT_NEF_ONLY: write NEF first, then cancel this card's JPEG reservation */
                uint32_t nst = write_nef_seg(st, nid, m, &io, 1);
                if (nst == 0u && dcf_cancel_checked(jid)) {
                    st->n_nef++;
                    db_remain_locked();
                    out_st = 0u;
                } else {
                    /* If nst != 0, WRITE_ENTRY already cancelled nid. */
                    f->result = nst ? (int32_t)nst : -31;
                    st->last_err = f->result;
                    st->n_fail++;
                    st->n_jpeg_fallback++;
                    out_st = FN_WRITE_ENTRY(0u, fmt, j);
                }
            }
        }
    }

    if (rem <= 1u)
        release_held(st, f);
    return out_st;
}

/* ---- Hook X: DCF remaining-shots plan expansion (BL 0x4087355C -> 0x4087E524) */
ZFB_CAVE_B(hook_expand)
void hook_expand(uint64_t plan, uint64_t out) {
    const struct zfb_state *st = zfb_st();
    if (plan == ZF_G_PLAN && in_modded_hsfc(st)) {
        uint32_t qual = r32(ZF_DS_QUALITY);
        if (qual <= 1u && r32(plan) == 1u) {
            uint64_t cp[6];
            for (uint32_t i = 0u; i < 6u; ++i)
                cp[i] = r64(plan + 8ull * i);
            uint64_t cp_va = (uint64_t)(uintptr_t)cp;
            uint64_t nef_est = (uint64_t)payload_for(desired_rate_idx(st), ZF_RAW_W, ZF_RAW_H) + 0x100000ull;
            if (qual == 0u) {
                /* RAW+JPEG: keep file[0] as stock JPEG for Role 2 split check, add NEF as file[1] */
                w32(cp_va + 0x08u, 2u);
                w32(cp_va + 0x20u, 2u);
                w64(cp_va + 0x28u, nef_est);
            } else {
                /* RAW-only: single NEF file */
                w32(cp_va + 0x08u, 1u);
                w32(cp_va + 0x10u, 2u);
                w64(cp_va + 0x18u, nef_est);
            }
            FN_EXPAND(cp_va, out);
            return;
        }
    }
    FN_EXPAND(plan, out);
}
