/* zf-burst: NEF header for one HSFC RAW frame (see nef.h). Freestanding EL1 code:
 * no globals, no libc; every read of a camera buffer is bounds-checked. */
#include "nef.h"
#include "c7d5_zf.h"

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("no-tree-loop-distribute-patterns") /* no memcpy/memset calls */
#endif

#define T_BYTE 1u
#define T_ASCII 2u
#define T_SHORT 3u
#define T_LONG 4u
#define T_RATIONAL 5u
#define T_UNDEF 7u
#define TAG 12u
#define FHD_ENTRIES 8u
#define SUB_ENTRIES 19u
#define PV_ENTRIES 7u
#define MAX_ENTRIES 400u
#define SENSOR_W 6064u
#define SENSOR_H 4040u
#define BLACK_DEFAULT 1008u
#define INL 0xffffu

/* ---- bounded access ------------------------------------------------------ */

struct wr { uint8_t *b; uint32_t cap; };   /* the output */
struct rd { const uint8_t *b; uint32_t n; }; /* a camera buffer */

static void put8(const struct wr *w, uint32_t at, uint32_t v) { if (at < w->cap) w->b[at] = (uint8_t)v; }
static void put16(const struct wr *w, uint32_t at, uint32_t v) { put8(w, at, v); put8(w, at + 1u, v >> 8); }
static void put32(const struct wr *w, uint32_t at, uint32_t v) { put16(w, at, v); put16(w, at + 2u, v >> 16); }

static uint32_t r8(const struct rd *r, uint32_t at) { return at < r->n ? r->b[at] : 0u; }
static uint32_t r16(const struct rd *r, uint32_t at) { return r8(r, at) | r8(r, at + 1u) << 8; }
static uint32_t r32(const struct rd *r, uint32_t at) { return r16(r, at) | r16(r, at + 2u) << 16; }
static uint32_t rb16(const struct rd *r, uint32_t at) { return r8(r, at) << 8 | r8(r, at + 1u); }

/* out[at..at+n) = src[0..n) (src may be NULL for zeros) */
static void fill(const struct wr *w, uint32_t at, const uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        put8(w, at + i, src ? src[i] : 0u);
}

static void puts_(const struct wr *w, uint32_t at, const char *t, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        put8(w, at + i, (uint8_t)t[i]);
}

static void entry(const struct wr *w, uint32_t at, uint32_t tag, uint32_t type, uint32_t count, uint32_t value)
{
    put16(w, at, tag);
    put16(w, at + 2u, type);
    put32(w, at + 4u, count);
    put32(w, at + 8u, value);
}

static uint32_t align4(uint32_t n) { return (n + 3u) & ~3u; }

/* ---- Exif / MakerNote ---------------------------------------------------- */

/* entry position of `tag` in the IFD at `ifd` (offsets from `base`), 0 when absent */
static uint32_t find(const struct rd *x, uint32_t base, uint32_t ifd, uint32_t tag)
{
    uint32_t at = base + ifd, n = r16(x, at);
    if (ifd >= x->n || at < base || n > MAX_ENTRIES || at + 2u + n * TAG > x->n)
        return 0;
    for (uint32_t i = 0; i < n; i++)
        if (r16(x, at + 2u + i * TAG) == tag)
            return at + 2u + i * TAG;
    return 0;
}

static int tiff_ok(const struct rd *x, uint32_t base, uint32_t *first, uint32_t *n)
{
    if (r16(x, base) != 0x4949u || r16(x, base + 2u) != 42u)
        return 0;
    *first = r32(x, base + 4u);
    uint32_t at = base + *first;
    if (*first >= x->n || at < base || at + 2u > x->n)
        return 0;
    *n = r16(x, at);
    return *n && *n <= MAX_ENTRIES && at + 2u + *n * TAG + 4u <= x->n;
}

/* the TIFF block of the APP1 Exif segment */
static int find_exif(const struct nef_source *s, struct rd *x)
{
    struct rd j = { s->exif, s->exif_bytes };
    if (!j.b || r8(&j, 0) != 0xffu || r8(&j, 1) != 0xd8u)
        return -1;
    for (uint32_t at = 2; at + 4u <= j.n && r8(&j, at) == 0xffu;) {
        uint32_t m = r8(&j, at + 1u), len = rb16(&j, at + 2u);
        if (len < 2u || len > j.n - at - 2u || m == 0xdau || m == 0xd9u)
            return -1;
        if (m == 0xe1u && len >= 24u && r32(&j, at + 4u) == 0x66697845u && r16(&j, at + 8u) == 0u) {
            x->b = j.b + at + 10u;
            x->n = len - 8u;
            return 0;
        }
        at += 2u + len;
    }
    return -1;
}

/* MakerNote tags nef_build writes itself, in tag order; `off` into the value area */
struct mt { uint16_t tag, type, count, off; };
static const struct mt MT[9] = {
    { 0x0004, T_ASCII, 8, 0 },    /* quality "RAW    " */
    { 0x0011, T_LONG, 1, INL },   /* PreviewIFD */
    { 0x001b, T_SHORT, 7, 8 },    /* CropHiSpeed */
    { 0x003d, T_SHORT, 4, 24 },   /* BlackLevel */
    { 0x0044, T_SHORT, 1, INL },  /* 0 for TicoRAW */
    { 0x0045, T_SHORT, 4, 32 },   /* CropArea */
    { 0x0051, T_UNDEF, 24, 40 },  /* NEFInfo */
    { 0x0058, T_UNDEF, 12, 64 },  /* TicoRAW size */
    { 0x008c, T_UNDEF, 578, 76 }, /* kept from the JPEG when it has one */
};
#define MT_N 9u
#define MT_VALS 656u

/* JPEG-only MakerNote tags stripped from NEF output (ImageBoundary, HDRInfo2, ImageDataSize). */
static int mn_skip(uint32_t tag)
{
    return tag == 0x0016u || tag == 0x0035u || tag == 0x00a2u;
}

/* Writes (w != 0) or counts the merged MakerNote directory. */
static uint32_t mn_dir(const struct wr *w, uint32_t at, uint32_t vals, const struct rd *x, uint32_t base,
                       uint32_t first, uint32_t n, uint32_t pvd)
{
    uint32_t out = at + 2u, k = 0, cnt = 0;
    for (uint32_t i = 0; i <= n; i++) {
        uint32_t e = base + first + 2u + i * TAG, tag = i < n ? r16(x, e) : 0x10000u;
        for (; k < MT_N && MT[k].tag <= tag; k++, out += TAG, cnt++) {
            if (!w)
                continue;
            if (MT[k].tag == tag && tag == 0x8cu && r16(x, e + 2u) == T_UNDEF && r32(x, e + 4u) == 578u &&
                r32(x, e + 8u) < x->n && base + r32(x, e + 8u) + 578u <= x->n) {
                for (uint32_t b = 0; b < TAG; b++)
                    put8(w, out + b, r8(x, e + b));
                continue;
            }
            entry(w, out, MT[k].tag, MT[k].type, MT[k].count,
                  MT[k].off != INL ? vals + MT[k].off - base : MT[k].tag == 0x11u ? pvd - base : 0u);
        }
        if (i == n)
            break;
        if ((k && MT[k - 1u].tag == tag) || mn_skip(tag))
            continue; /* replaced or JPEG-only */
        if (w)
            for (uint32_t b = 0; b < TAG; b++)
                put8(w, out + b, r8(x, e + b));
        out += TAG;
        cnt++;
    }
    if (w) {
        put16(w, at, cnt);
        put32(w, out, r32(x, base + first + 2u + n * TAG));
    }
    return cnt;
}

/* ---- image areas --------------------------------------------------------- */

struct area { uint16_t area, code, sw, sh, ox, oy, mx, my; };
static const struct area AREAS[4] = {
    /* M+0x26C, MN 0x1B code, sub-window on the 6064x4040 sensor, its offset, active margin */
    { 0, 11, 6064, 4040, 0, 0, 8, 4 },     /* FX   -> crop (8, 4, 6048, 4032) */
    { 1, 2, 4000, 2672, 1032, 684, 8, 8 }, /* DX   -> (1040, 692, 3984, 2656) */
    { 4, 6, 6064, 3416, 0, 312, 8, 8 },    /* 16:9 -> (8, 320, 6048, 3400) */
    { 8, 17, 4048, 4040, 1008, 0, 8, 4 },  /* 1:1  -> (1016, 4, 4032, 4032) */
};

/* ---- C7D5 ---------------------------------------------------------------- */

/* CRC-16/CCITT-FALSE, stored LE in the last 2 bytes of a C7D5 field */
static void crc16(const struct wr *w, uint32_t at, uint32_t bytes)
{
    uint32_t crc = 0xffffu;
    for (uint32_t n = 0; n + 2u < bytes; n++) {
        crc ^= (uint32_t)w->b[at + n] << 8;
        for (int b = 0; b < 8; b++)
            crc = (crc & 0x8000u ? (crc << 1) ^ 0x1021u : crc << 1) & 0xffffu;
    }
    put16(w, at + bytes - 2u, crc);
}

struct frame {
    uint16_t crop[4], black[4];
    uint32_t comp, raw_bytes, kelvin;
    uint32_t wb; /* offset of MN 0x0C's 32 bytes in the Exif block, 0 if none */
    uint32_t cb; /* offset of MN 0x54's 20 bytes in the Exif block, 0 if none */
};

/* The fields patched per frame: offset in C7D5_TEMPLATE and length (checked by tests/test_nef.c). */
#define F08 0x09cu /* 24: "0100" + MN 0x54[4:20] + 0000 + CRC */
#define F09 0x0b4u /* 36: WB, 4 rationals + 0000 + CRC */
#define F0A 0x0d8u /* 14: "0100" + black[4] + CRC */
#define F0B 0x0e8u /* 14: "0100" + crop x, y, w, h + CRC */
#define F0D 0x104u /*  8: "0100" + NEFCompression + CRC */
#define F0F 0x10cu /* 14: "0100" + strip bytes + 1 + CRC */
#define F10 0x11cu /*  8: "0100" + kelvin + CRC */
#define C7D5_PATCHED_N 7u
static const uint16_t C7D5_PATCHED[C7D5_PATCHED_N][2] = {
    { F08, 24 }, { F09, 36 }, { F0A, 14 }, { F0B, 14 }, { F0D, 8 }, { F0F, 14 }, { F10, 8 },
};

/* the caller has checked at + C7D5_BYTES <= cap */
static void c7d5_block(const struct wr *w, uint32_t at, const struct frame *f, const struct rd *x)
{
    fill(w, at, C7D5_TEMPLATE, C7D5_BYTES);
    if (f->cb)
        for (uint32_t n = 0; n < 16u; n++)
            put8(w, at + F08 + 4u + n, r8(x, f->cb + 4u + n));
    if (f->wb)
        for (uint32_t n = 0; n < 32u; n++)
            put8(w, at + F09 + n, r8(x, f->wb + n));
    for (uint32_t n = 0; n < 4u; n++) {
        put16(w, at + F0A + 4u + n * 2u, f->black[n]);
        put16(w, at + F0B + 4u + n * 2u, f->crop[n]);
    }
    put16(w, at + F0D + 4u, f->comp);
    put32(w, at + F0F + 4u, f->raw_bytes);
    put32(w, at + F0F + 8u, 1u);
    put16(w, at + F10 + 4u, f->kelvin);
    for (uint32_t i = 0; i < C7D5_PATCHED_N; i++)
        crc16(w, at + C7D5_PATCHED[i][0], C7D5_PATCHED[i][1]);
}

/* ---- directories --------------------------------------------------------- */

/* A directory from a table; `var` k > 0 takes v[k] instead of `val`. The two
 * 300/1 rationals follow the next-IFD word; v[V_RES] must point at them. */
struct de { uint16_t tag, type, count, var; uint32_t val; };
enum { V_W = 1, V_H, V_STRIP, V_BYTES, V_RES, V_RES8, V_C7D5, V_JPEG, V_PVB, V_N };

static const struct de RAW_IFD[SUB_ENTRIES] = {
    { 0x00fe, T_LONG, 1, 0, 0 },
    { 0x0100, T_LONG, 1, V_W, 0 },
    { 0x0101, T_LONG, 1, V_H, 0 },
    { 0x0102, T_SHORT, 1, 0, 14 },          /* 14 for TicoRAW, also in 12-bit HSFC */
    { 0x0103, T_SHORT, 1, 0, 34713 },
    { 0x0106, T_SHORT, 1, 0, 32803 },
    { 0x0111, T_LONG, 1, V_STRIP, 0 },
    { 0x0115, T_SHORT, 1, 0, 1 },
    { 0x0116, T_LONG, 1, V_H, 0 },
    { 0x0117, T_LONG, 1, V_BYTES, 0 },
    { 0x011a, T_RATIONAL, 1, V_RES, 0 },
    { 0x011b, T_RATIONAL, 1, V_RES8, 0 },
    { 0x011c, T_SHORT, 1, 0, 1 },
    { 0x0128, T_SHORT, 1, 0, 2 },
    { 0x828d, T_SHORT, 2, 0, 0x00020002u }, /* CFA 2x2 */
    { 0x828e, T_BYTE, 4, 0, 0x02010100u },  /* R G G B */
    { 0x9217, T_SHORT, 1, 0, 2 },
    { 0xc7d5, T_UNDEF, C7D5_BYTES, V_C7D5, 0 },
    { 0xc7d6, T_BYTE, 1, 0, 1 },
};

static const struct de FHD_IFD[FHD_ENTRIES] = {
    { 0x00fe, T_LONG, 1, 0, 1 },
    { 0x0103, T_SHORT, 1, 0, 6 },
    { 0x011a, T_RATIONAL, 1, V_RES, 0 },
    { 0x011b, T_RATIONAL, 1, V_RES8, 0 },
    { 0x0128, T_SHORT, 1, 0, 2 },
    { 0x0201, T_LONG, 1, V_JPEG, 0 },
    { 0x0202, T_LONG, 1, V_PVB, 0 },
    { 0x0213, T_SHORT, 1, 0, 2 },
};

static const struct de PV_IFD[PV_ENTRIES] = {
    { 0x0103, T_SHORT, 1, 0, 6 },
    { 0x011a, T_RATIONAL, 1, V_RES, 0 },
    { 0x011b, T_RATIONAL, 1, V_RES8, 0 },
    { 0x0128, T_SHORT, 1, 0, 2 },
    { 0x0201, T_LONG, 1, V_JPEG, 0 },
    { 0x0202, T_LONG, 1, V_PVB, 0 },
    { 0x0213, T_SHORT, 1, 0, 2 },
};

static uint32_t dir_bytes(uint32_t n) { return 2u + n * TAG + 4u + 16u; }

static void dir(const struct wr *w, uint32_t at, const struct de *t, uint32_t n, const uint32_t *v)
{
    uint32_t e = at + 2u;
    put16(w, at, n);
    for (uint32_t i = 0; i < n; i++, e += TAG)
        entry(w, e, t[i].tag, t[i].type, t[i].count, t[i].var ? v[t[i].var] : t[i].val);
    put32(w, e, 0);
    put32(w, e + 4u, 300); put32(w, e + 8u, 1); put32(w, e + 12u, 300); put32(w, e + 16u, 1);
}

/* ---- the header ---------------------------------------------------------- */

int nef_build(uint8_t *out, uint32_t cap, const struct nef_source *s, struct nef_plan *p)
{
    if (!out || !s || !p || !s->raw_bytes || !s->width || !s->height || s->width > 0xffffu ||
        s->height > 0xffffu || cap > 0x7fffffffu)
        return -1;
    p->head_bytes = p->preview_at = p->preview_bytes = p->fhd_at = p->fhd_bytes =
        p->pad_bytes = p->strip_at = p->file_bytes = p->thumb_bytes = 0;

    /* image area -> crop on this strip */
    const struct area *a = 0;
    for (uint32_t i = 0; i < 4u; i++)
        if (AREAS[i].area == s->area)
            a = &AREAS[i];
    if (!a)
        return -1;
    uint32_t ox = a->ox, oy = a->oy;
    if (s->width == a->sw && s->height == a->sh)
        ox = oy = 0; /* the strip is the sub-window itself */
    else if (s->width < ox + a->sw || s->height < oy + a->sh)
        return -1;
    struct frame f;
    f.crop[0] = (uint16_t)(ox + a->mx);
    f.crop[1] = (uint16_t)(oy + a->my);
    f.crop[2] = (uint16_t)(a->sw - 2u * a->mx);
    f.crop[3] = (uint16_t)(a->sh - 2u * a->my);
    for (uint32_t i = 0; i < 4u; i++)
        f.black[i] = (uint16_t)(s->black[i] ? s->black[i] : BLACK_DEFAULT);
    f.raw_bytes = s->raw_bytes;
    f.comp = (uint64_t)s->raw_bytes <= 30ull * s->width * s->height / 80u ? 13u : 14u;

    /* Exif, IFD0, MakerNote */
    struct rd x;
    uint32_t ifd0, n0, mfirst, mn;
    if (find_exif(s, &x) || !tiff_ok(&x, 0, &ifd0, &n0))
        return -2;
    uint32_t ee = find(&x, 0, ifd0, 0x8769u), exif_ifd = ee ? r32(&x, ee + 8u) : 0u;
    uint32_t me = exif_ifd ? find(&x, 0, exif_ifd, 0x927cu) : 0u, mo = me ? r32(&x, me + 8u) : 0u;
    if (!mo || mo >= x.n || r32(&x, mo) != 0x6f6b694eu || r16(&x, mo + 4u) != 0x006eu ||
        !tiff_ok(&x, mo + 10u, &mfirst, &mn))
        return -2;
    uint32_t base = mo + 10u, t;
    t = find(&x, base, mfirst, 0x000cu);
    f.wb = t && r16(&x, t + 2u) == T_RATIONAL && r32(&x, t + 4u) == 4u && r32(&x, t + 8u) < x.n &&
           base + r32(&x, t + 8u) + 32u <= x.n ? base + r32(&x, t + 8u) : 0u;
    t = find(&x, base, mfirst, 0x004fu);
    f.kelvin = t && r16(&x, t + 2u) == T_SHORT ? r16(&x, t + 8u) : 0u;
    t = find(&x, base, mfirst, 0x0054u);
    f.cb = t && r16(&x, t + 2u) == T_UNDEF && r32(&x, t + 4u) >= 20u && r32(&x, t + 8u) < x.n &&
           base + r32(&x, t + 8u) + 20u <= x.n ? base + r32(&x, t + 8u) : 0u;

    /* IFD1 thumbnail, kept in the copied block */
    uint32_t ifd1 = r32(&x, ifd0 + 2u + n0 * TAG), te = ifd1 ? find(&x, 0, ifd1, 0x0201u) : 0u;
    uint32_t tl = ifd1 ? find(&x, 0, ifd1, 0x0202u) : 0u;
    uint32_t thumb = te && tl && r32(&x, te + 8u) < x.n && r32(&x, tl + 8u) <= x.n - r32(&x, te + 8u)
                         ? r32(&x, tl + 8u) : 0u;

    /* previews (zero-copy segments immediately following head_bytes: VGA, then optional FHD) */
    if (s->vga_bytes < 4u || s->vga_bytes > (4u << 20))
        return -3;
    if (s->fhd_bytes != 0u && (s->fhd_bytes < 4u || s->fhd_bytes > (16u << 20)))
        return -3;
    uint32_t pv_bytes = s->vga_bytes;
    uint32_t fhd_bytes = s->fhd_bytes;

    /* layout: Exif | IFD0 | [SubIFD[2] + FHD IFD] | RAW IFD | C7D5 | MN dir + values | PreviewIFD
     *         | (seg1: vga) | [seg2: fhd] | [seg: pad] | (seg: strip) */
    uint32_t n0s = 0;
    for (uint32_t i = 0; i < n0; i++)
        n0s += r16(&x, ifd0 + 2u + i * TAG) != 0x014au;
    uint32_t nmn = mn_dir(0, 0, 0, &x, base, mfirst, mn, 0);
    uint32_t d = align4(x.n);
    uint32_t nifd0 = d;          d += 2u + (n0s + 1u) * TAG + 4u;
    uint32_t sub_arr = 0, fhd_ifd = 0;
    if (fhd_bytes > 0u) {
        sub_arr = align4(d);     d = sub_arr + 8u;
        fhd_ifd = align4(d);     d = fhd_ifd + dir_bytes(FHD_ENTRIES);
    }
    uint32_t sub = align4(d);    d = sub + dir_bytes(SUB_ENTRIES);
    uint32_t c7d5 = align4(d);   d = c7d5 + C7D5_BYTES;
    uint32_t mnd = align4(d);    d = mnd + 2u + nmn * TAG + 4u;
    uint32_t vals = align4(d);   d = vals + MT_VALS;
    uint32_t pvd = align4(d);    d = pvd + dir_bytes(PV_ENTRIES);
    uint32_t head = align4(d);
    if (head > cap || pv_bytes > 0xffffffffu - 511u - head)
        return -4;
    uint32_t after_pv = head + pv_bytes;
    if (fhd_bytes > 0xffffffffu - 511u - after_pv)
        return -4;
    uint32_t data_end = after_pv + fhd_bytes;
    uint32_t strip = (data_end + 511u) & ~511u;
    if (s->raw_bytes > 0xffffffffu - strip)
        return -4;

    const struct wr w = { out, cap };
    fill(&w, 0, x.b, x.n);
    fill(&w, x.n, 0, head - x.n);
    put32(&w, 4, nifd0);

    /* IFD0: the JPEG's entries + SubIFDs (0x14A), ascending */
    put16(&w, nifd0, n0s + 1u);
    uint32_t e = nifd0 + 2u, done = 0;
    for (uint32_t i = 0; i <= n0; i++) {
        uint32_t from = ifd0 + 2u + i * TAG, tag = i < n0 ? r16(&x, from) : 0x10000u;
        if (!done && tag >= 0x014au) {
            if (fhd_bytes > 0u)
                entry(&w, e, 0x014a, T_LONG, 2, sub_arr);
            else
                entry(&w, e, 0x014a, T_LONG, 1, sub);
            e += TAG;
            done = 1;
        }
        if (i == n0)
            break;
        if (tag == 0x014au)
            continue;
        for (uint32_t b = 0; b < TAG; b++)
            put8(&w, e + b, r8(&x, from + b));
        e += TAG;
    }
    put32(&w, e, ifd1);

    uint32_t v[V_N];
    if (fhd_bytes > 0u) {
        put32(&w, sub_arr, fhd_ifd);
        put32(&w, sub_arr + 4u, sub);
        v[V_RES] = fhd_ifd + dir_bytes(FHD_ENTRIES) - 16u;
        v[V_RES8] = v[V_RES] + 8u;
        v[V_JPEG] = after_pv;
        v[V_PVB] = fhd_bytes;
        dir(&w, fhd_ifd, FHD_IFD, FHD_ENTRIES, v);
    }
    v[V_W] = s->width;
    v[V_H] = s->height;
    v[V_STRIP] = strip;
    v[V_BYTES] = s->raw_bytes;
    v[V_RES] = sub + dir_bytes(SUB_ENTRIES) - 16u;
    v[V_RES8] = v[V_RES] + 8u;
    v[V_C7D5] = c7d5;
    dir(&w, sub, RAW_IFD, SUB_ENTRIES, v);
    c7d5_block(&w, c7d5, &f, &x);

    /* MakerNote: update ExifIFD 0x927C byte count through VGA end, emit new directory, values, PreviewIFD */
    put32(&w, me + 4u, after_pv - mo);
    mn_dir(&w, mnd, vals, &x, base, mfirst, mn, pvd);
    put32(&w, base + 4u, mnd - base);
    puts_(&w, vals, "RAW    ", 8);
    put16(&w, vals + 8u, a->code);
    put16(&w, vals + 10u, SENSOR_W);
    put16(&w, vals + 12u, SENSOR_H);
    put16(&w, vals + 14u, a->sw);
    put16(&w, vals + 16u, a->sh);
    put16(&w, vals + 18u, a->ox);
    put16(&w, vals + 20u, a->oy);
    for (uint32_t i = 0; i < 4u; i++) {
        put16(&w, vals + 24u + i * 2u, f.black[i]);
        put16(&w, vals + 32u + i * 2u, f.crop[i]);
    }
    puts_(&w, vals + 40u, "01020501", 8);
    put16(&w, vals + 50u, f.comp);
    put8(&w, vals + 56u, 6);
    puts_(&w, vals + 64u, "0100", 4);
    put32(&w, vals + 68u, s->raw_bytes);
    put32(&w, vals + 72u, 1);
    puts_(&w, vals + 76u, "I0", 3);
    v[V_RES] = pvd + dir_bytes(PV_ENTRIES) - 16u - base; /* MakerNote offsets */
    v[V_RES8] = v[V_RES] + 8u;
    v[V_JPEG] = head - base;
    v[V_PVB] = pv_bytes;
    dir(&w, pvd, PV_IFD, PV_ENTRIES, v);

    p->head_bytes = head;
    p->preview_at = head;
    p->preview_bytes = pv_bytes;
    p->fhd_at = fhd_bytes > 0u ? after_pv : 0u;
    p->fhd_bytes = fhd_bytes;
    p->pad_bytes = strip - data_end;
    p->strip_at = strip;
    p->file_bytes = strip + s->raw_bytes;
    p->thumb_bytes = thumb;
    return 0;
}
