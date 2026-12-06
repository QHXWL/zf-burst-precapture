/* Host unit test of src/payload/nef.c (no camera, no sample files: the inputs are built here).
 *
 *   cc -std=c11 -Wall -Wextra -Werror -fsanitize=address,undefined -I src/payload -o test_nef tests/test_nef.c && ./test_nef
 *
 * Builds a synthetic frame JPEG header chunk (APP1 Exif with IFD0, IFD1 thumbnail, Exif IFD and a
 * Nikon MakerNote shaped like a Zf JPEG's) plus VGA and optional FHD preview segments, runs nef_build
 * for every image area (FX, DX, 16:9, 1:1), every TicoRAW tier (1.0 .. 7.0 bpp) and MakerNote
 * variants, then parses the virtually-reassembled NEF as TIFF and checks every emitted field:
 *   - IFD0 + 2-SubIFD (FHD SubIFD[0] + RAW SubIFD[1]) and 1-SubIFD fallback (RAW only)
 *   - ExifIFD 0x927C MakerNote count slicing (Exiv2-style: ends at VGA end, not into FHD)
 *   - BitsPerSample 14, Compression 34713, strip offset / bytes, 512B alignment
 *   - C7D5 11-field template (f05..f07 lens opcodes & f0E omitted), patched f08 (from MN 0x54),
 *     f09, f0A, f0B, f0D, f0F, f10 (including Auto WB kelvin == 0), valid CRC-16 on all 11 fields
 *   - MN 0x04 0x11 0x1B 0x3D 0x44 0x45 0x51 0x58 0x8C, stripped JPEG-only 0x16 0x35 0xA2
 *   - PreviewIFD, 1:1 480x480 VGA + 1080x1080 FHD segments, IFD1 thumbnail, error & fuzz cases.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nef.c"

static int fails, checks;
static void ok(int c, const char *what, int k)
{
    ++checks;
    if (!c) {
        ++fails;
        printf("FAIL %s [case %d]\n", what, k);
    }
}

/* ---- little byte builder ------------------------------------------------- */

struct buf { uint8_t b[0x20000]; uint32_t n; };
static uint32_t add(struct buf *b, const void *p, uint32_t n)
{
    uint32_t at = b->n;
    if (p) memcpy(b->b + at, p, n); else memset(b->b + at, 0, n);
    b->n += n;
    return at;
}
static void w16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void w32(uint8_t *p, uint32_t v) { w16(p, v); w16(p + 2, v >> 16); }
static uint32_t g16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t g32(const uint8_t *p) { return g16(p) | g16(p + 2) << 16; }
static void pad4(struct buf *b) { while (b->n & 3u) b->b[b->n++] = 0; }
static void padb(struct buf *b, uint32_t base) { while ((b->n - base) & 3u) b->b[b->n++] = 0; }

/* IFD writer: entries are added in order; values > 4 bytes go to a later area */
struct ifdw { struct buf *b; uint32_t base, at, n, i; };
static void ifd_begin(struct ifdw *w, struct buf *b, uint32_t base, uint32_t n)
{
    w->b = b; w->base = base; w->n = n; w->i = 0;
    padb(b, base);
    w->at = add(b, 0, 2 + 12 * n + 4);
    w16(b->b + w->at, n);
}
static const uint32_t TSZ[11] = { 0, 1, 1, 2, 4, 8, 1, 1, 2, 4, 8 };
/* returns position of the value (inline or in the value area) */
static uint32_t ifd_add(struct ifdw *w, uint32_t tag, uint32_t type, uint32_t count, const void *val)
{
    uint8_t *e = w->b->b + w->at + 2 + 12 * w->i++;
    uint32_t sz = TSZ[type] * count;
    w16(e, tag); w16(e + 2, type); w32(e + 4, count);
    if (sz <= 4) { if (val) memcpy(e + 8, val, sz); return (uint32_t)(e + 8 - w->b->b); }
    padb(w->b, w->base);
    uint32_t at = add(w->b, val, sz);
    w32(w->b->b + w->at + 2 + 12 * (w->i - 1) + 8, at - w->base);
    return at;
}
static uint32_t ifd_next_pos(const struct ifdw *w) { return w->at + 2 + 12 * w->n; }

/* ---- the synthetic camera data ------------------------------------------- */

static const uint8_t WB[32] = { 0x50, 3, 0, 0, 0, 2, 0, 0, 0xef, 2, 0, 0, 0, 2, 0, 0,
                                0, 2, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0, 0, 2, 0, 0 };
static const uint8_t MN54[20] = { '0', '1', '0', '0',
                                  0x6f, 0xdf, 0xff, 0xff, 0x00, 0x01, 0x00, 0x00,
                                  0x7c, 0xe2, 0xff, 0xff, 0x00, 0x01, 0x00, 0x00 };
static const uint8_t F08_NEUTRAL[16] = { 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0 };
#define KELVIN_DEF 4700u
#define THUMB_BYTES 96u
#define MN8C_HEAD "I0\0\xff\x07\xfa"

struct src {
    struct buf chunk;          /* the JPEG header chunk */
    uint8_t thumb[THUMB_BYTES];
    uint8_t *pv; uint32_t pv_bytes;
};

static void make_chunk(struct src *s, int has58, int has8c, int has54, uint16_t kelvin, int has_stale)
{
    struct buf *c = &s->chunk;
    c->n = 0;
    static const uint8_t soi_app1[] = { 0xff, 0xd8, 0xff, 0xe1, 0, 0, 'E', 'x', 'i', 'f', 0, 0 };
    add(c, soi_app1, sizeof soi_app1);
    uint32_t t = c->n;                                     /* TIFF base */
    static const uint8_t hdr[] = { 'I', 'I', 42, 0, 8, 0, 0, 0 };
    add(c, hdr, 8);

    struct ifdw i0, i1, ex, mn;
    uint8_t v[4];
    ifd_begin(&i0, c, t, 4);
    ifd_add(&i0, 0x010f, 2, 18, "NIKON CORPORATION");
    ifd_add(&i0, 0x0110, 2, 10, "NIKON Z f");
    w16(v, 1); ifd_add(&i0, 0x0112, 3, 1, v);
    uint32_t exif_ptr = ifd_add(&i0, 0x8769, 4, 1, 0);

    ifd_begin(&i1, c, t, 3);
    w32(c->b + ifd_next_pos(&i0), i1.at - t);
    w16(v, 6); ifd_add(&i1, 0x0103, 3, 1, v);
    uint32_t th_ptr = ifd_add(&i1, 0x0201, 4, 1, 0);
    w32(v, THUMB_BYTES); ifd_add(&i1, 0x0202, 4, 1, v);
    pad4(c);
    uint32_t th = add(c, s->thumb, THUMB_BYTES);
    w32(c->b + th_ptr, th - t);

    ifd_begin(&ex, c, t, 2);
    w32(c->b + exif_ptr, ex.at - t);
    static const uint8_t et[8] = { 1, 0, 0, 0, 250, 0, 0, 0 };
    ifd_add(&ex, 0x829a, 5, 1, et);
    uint32_t mn_ent = ex.at + 2 + 12;
    ifd_add(&ex, 0x927c, 7, 4, 0);                         /* count/offset patched below */
    pad4(c);
    uint32_t mo = c->n;
    static const uint8_t nik[] = { 'N', 'i', 'k', 'o', 'n', 0, 2, 0x11, 0, 0, 'I', 'I', 42, 0, 8, 0, 0, 0 };
    add(c, nik, sizeof nik);
    uint32_t mb = mo + 10;
    uint32_t mn_n = 7u + (uint32_t)has54 + (uint32_t)has58 + (uint32_t)has8c + (has_stale ? 3u : 0u);
    ifd_begin(&mn, c, mb, mn_n);
    ifd_add(&mn, 0x0001, 7, 4, "0211");
    ifd_add(&mn, 0x0004, 2, 8, "FINE   ");
    ifd_add(&mn, 0x000c, 5, 4, WB);
    if (has_stale) {
        static const uint8_t bnd[8] = { 8, 0, 4, 0, 0xa8, 0x17, 0xc4, 0x0f };
        ifd_add(&mn, 0x0016, 3, 4, bnd);
    }
    static const uint16_t hs[7] = { 11, 6064, 4040, 6064, 4040, 0, 0 };
    uint8_t hsb[14];
    for (int i = 0; i < 7; i++) w16(hsb + 2 * i, hs[i]);
    ifd_add(&mn, 0x001b, 3, 7, hsb);
    if (has_stale) ifd_add(&mn, 0x0035, 7, 8, "0100\0\0\0");
    w16(v, 3); ifd_add(&mn, 0x0044, 3, 1, v);
    w16(v, kelvin); ifd_add(&mn, 0x004f, 3, 1, v);
    if (has54) ifd_add(&mn, 0x0054, 7, 20, MN54);
    if (has58) ifd_add(&mn, 0x0058, 7, 12, "0100\x11\x22\x33\x44\0\0\0");
    if (has8c) {
        uint8_t m8c[578] = { 0 };
        memcpy(m8c, MN8C_HEAD, 6);
        m8c[577] = 0x5a;
        ifd_add(&mn, 0x008c, 7, 578, m8c);
    }
    if (has_stale) {
        w32(v, 7812547u);
        ifd_add(&mn, 0x00a2, 4, 1, v);
    }
    ifd_add(&mn, 0x00b6, 7, 8, "\xea\x07\x0c\x04\x14\x1a\x10\x00");
    uint8_t *me = c->b + mn_ent;
    w32(me + 4, c->n - mo);
    w32(me + 8, mo - t);
    w16(c->b + 4, 0);                                      /* APP1 length, big endian */
    uint32_t app1 = c->n - 4;
    c->b[4] = (uint8_t)(app1 >> 8); c->b[5] = (uint8_t)app1;
    static const uint8_t dqt[] = { 0xff, 0xdb, 0, 4, 0, 0 };
    add(c, dqt, sizeof dqt);
    while (c->n & 511u) c->b[c->n++] = 0;                  /* the chunk is 512-aligned */
}

static uint8_t *make_jpeg_seg(uint32_t bytes, uint16_t w, uint16_t h, uint8_t seed)
{
    uint8_t *p = malloc(bytes);
    for (uint32_t i = 0; i < bytes; i++) p[i] = (uint8_t)(i * 7u + seed);
    uint8_t hdr[12] = { 0xff, 0xd8, 0xff, 0xc0, 0, 17, 8,
                        (uint8_t)(h >> 8), (uint8_t)h,
                        (uint8_t)(w >> 8), (uint8_t)w, 3 };
    memcpy(p, hdr, sizeof hdr);
    p[bytes - 2] = 0xff; p[bytes - 1] = 0xd9;
    return p;
}

static void make_preview(struct src *s)
{
    s->pv_bytes = 23456;
    s->pv = make_jpeg_seg(s->pv_bytes, 640, 424, 3);
    for (uint32_t i = 0; i < THUMB_BYTES; i++) s->thumb[i] = (uint8_t)(0xa0 + i);
    s->thumb[0] = 0xff; s->thumb[1] = 0xd8;
}

/* ---- TIFF reading of the output ------------------------------------------ */

struct ent { uint32_t type, count, val, pos; int found; };
static struct ent tag(const uint8_t *d, uint32_t lim, uint32_t base, uint32_t ifd, uint32_t t)
{
    struct ent e = { 0, 0, 0, 0, 0 };
    if (base + ifd + 2 > lim) return e;
    uint32_t n = g16(d + base + ifd);
    for (uint32_t i = 0; i < n && base + ifd + 2 + 12 * i + 12 <= lim; i++) {
        const uint8_t *p = d + base + ifd + 2 + 12 * i;
        if (g16(p) != t) continue;
        e.type = g16(p + 2); e.count = g32(p + 4); e.val = g32(p + 8); e.found = 1;
        uint32_t sz = TSZ[e.type < 11 ? e.type : 1] * e.count;
        e.pos = sz <= 4 ? (uint32_t)(p + 8 - d) : base + e.val;
    }
    return e;
}
/* tags strictly ascending, every out-of-line value inside [0, lim) */
static int ifd_sane(const uint8_t *d, uint32_t lim, uint32_t base, uint32_t ifd)
{
    if (base + ifd + 2 > lim) return 0;
    uint32_t n = g16(d + base + ifd), prev = 0;
    if (!n || base + ifd + 2 + 12 * n + 4 > lim) return 0;
    for (uint32_t i = 0; i < n; i++) {
        const uint8_t *p = d + base + ifd + 2 + 12 * i;
        uint32_t t = g16(p), ty = g16(p + 2), sz = TSZ[ty < 11 ? ty : 1] * g32(p + 4);
        if (i && t <= prev) return 0;
        if (sz > 4 && base + g32(p + 8) + sz > lim) return 0;
        prev = t;
    }
    return 1;
}
static uint32_t crc_ref(const uint8_t *p, uint32_t n)
{
    uint32_t r = 0xffff;
    for (uint32_t i = 0; i < n; i++) {
        r ^= (uint32_t)p[i] << 8;
        for (int b = 0; b < 8; b++) r = r & 0x8000 ? ((r << 1) ^ 0x1021) & 0xffff : (r << 1) & 0xffff;
    }
    return r;
}

/* ---- one case ------------------------------------------------------------ */

struct want_area { uint32_t area, w, h; uint16_t crop[4], hs[7], vga_w, vga_h, fhd_w, fhd_h; };
static const struct want_area AW[] = {
    { 0, 6064, 4040, { 8, 4, 6048, 4032 }, { 11, 6064, 4040, 6064, 4040, 0, 0 }, 640, 424, 1620, 1080 },
    { 1, 6064, 4040, { 1040, 692, 3984, 2656 }, { 2, 6064, 4040, 4000, 2672, 1032, 684 }, 640, 424, 1620, 1080 },
    { 4, 6064, 4040, { 8, 320, 6048, 3400 }, { 6, 6064, 4040, 6064, 3416, 0, 312 }, 640, 360, 1620, 912 },
    { 8, 6064, 4040, { 1016, 4, 4032, 4032 }, { 17, 6064, 4040, 4048, 4040, 1008, 0 }, 480, 480, 1080, 1080 },
    { 1, 4000, 2672, { 8, 8, 3984, 2656 }, { 2, 6064, 4040, 4000, 2672, 1032, 684 }, 640, 424, 1620, 1080 },
};
/* rate in 0.1 bpp, known f0F CRC bytes (0 = unknown) */
static const struct { uint32_t rate; uint8_t crc[2]; } TIERS[] = {
    { 10, { 0, 0 } }, { 15, { 0, 0 } }, { 20, { 0, 0 } }, { 25, { 0, 0 } }, { 30, { 0x97, 0x56 } },
    { 40, { 0xca, 0x23 } }, { 50, { 0x1c, 0xb3 } }, { 60, { 0x41, 0xd0 } }, { 70, { 0x74, 0x4b } },
};

static uint8_t out[NEF_OUT_CAP];
static uint8_t virt[0x100000];

static void run_case(int k, struct src *s, const struct want_area *a, uint32_t rate, const uint8_t *kcrc,
                     const uint16_t black_in[4], int has58, int has8c, int has54, uint16_t kelvin,
                     int has_stale, uint32_t pv_bytes, uint32_t fhd_bytes)
{
    make_chunk(s, has58, has8c, has54, kelvin, has_stale);
    uint32_t raw = (uint32_t)(((uint64_t)rate * a->w * a->h / 80u) & ~511ull);
    uint32_t comp = (uint64_t)raw <= 30ull * a->w * a->h / 80u ? 13 : 14;
    struct nef_source src = { s->chunk.b, s->chunk.n, pv_bytes, fhd_bytes, raw, a->w, a->h,
                              { black_in[0], black_in[1], black_in[2], black_in[3] }, a->area };
    uint16_t black[4];
    for (int i = 0; i < 4; i++) black[i] = black_in[i] ? black_in[i] : 1008;
    struct nef_plan p;
    memset(out, 0xee, sizeof out);
    int rc = nef_build(out, NEF_OUT_CAP - 512u, &src, &p);
    ok(rc == 0, "nef_build returns 0", k);
    if (rc) return;
    uint32_t H = p.head_bytes;
    uint32_t L = p.strip_at;
    ok(H % 4 == 0 && H <= NEF_OUT_CAP - 512u && p.preview_at == H && p.preview_bytes == pv_bytes,
       "plan: 4B-aligned header only, VGA follows head", k);
    if (fhd_bytes > 0u) {
        ok(p.fhd_at == H + pv_bytes && p.fhd_bytes == fhd_bytes, "plan: FHD follows VGA", k);
    } else {
        ok(p.fhd_at == 0u && p.fhd_bytes == 0u, "plan: no FHD -> fhd_at/fhd_bytes == 0", k);
    }
    ok(p.pad_bytes < 512u && H + pv_bytes + fhd_bytes + p.pad_bytes == L && L % 512 == 0 && p.file_bytes == L + raw,
       "plan: zero pad aligns strip_at to 512B, file_bytes = strip_at + raw", k);
    ok(p.thumb_bytes == THUMB_BYTES, "thumb_bytes = IFD1 thumbnail length", k);
    ok(out[H] == 0xee, "nothing written past head_bytes", k);

    /* Reassemble virtual NEF segments: seg0(header) + seg1(VGA) + [seg2(FHD)] + seg(zero_pad) */
    ok(L <= sizeof virt, "virtual NEF fits test buffer", k);
    if (L > sizeof virt) return;
    uint8_t *pv_buf = make_jpeg_seg(pv_bytes, a->vga_w, a->vga_h, 3);
    uint8_t *fhd_buf = fhd_bytes ? make_jpeg_seg(fhd_bytes, a->fhd_w, a->fhd_h, 19) : 0;
    memcpy(virt, out, H);
    memcpy(virt + H, pv_buf, pv_bytes);
    if (fhd_bytes) memcpy(virt + H + pv_bytes, fhd_buf, fhd_bytes);
    memset(virt + H + pv_bytes + fhd_bytes, 0, p.pad_bytes);
    ok(!memcmp(virt + p.preview_at, pv_buf, pv_bytes), "virtual NEF VGA segment intact", k);
    if (fhd_bytes)
        ok(!memcmp(virt + p.fhd_at, fhd_buf, fhd_bytes), "virtual NEF FHD segment intact", k);
    int padz = 1;
    for (uint32_t i = H + pv_bytes + fhd_bytes; i < L; i++) padz &= virt[i] == 0;
    ok(padz, "pad to strip is zero", k);

    /* TIFF + IFD0 */
    ok(!memcmp(virt, "II*\0", 4), "TIFF header II*", k);
    uint32_t i0 = g32(virt + 4);
    ok(ifd_sane(virt, L, 0, i0), "IFD0 ascending, values in bounds", k);
    ok(tag(virt, L, 0, i0, 0x010f).found && !memcmp(virt + tag(virt, L, 0, i0, 0x010f).pos, "NIKON CORPORATION", 18),
       "IFD0 Make kept", k);
    ok(tag(virt, L, 0, i0, 0x0110).found, "IFD0 Model kept", k);
    struct ent se = tag(virt, L, 0, i0, 0x014a);
    uint32_t sub = 0;
    if (fhd_bytes > 0u) {
        ok(se.found && se.type == 4 && se.count == 2 && se.pos + 8 <= H, "IFD0 SubIFDs count=2", k);
        uint32_t fhd_sub = g32(virt + se.pos);
        sub = g32(virt + se.pos + 4);
        ok(ifd_sane(virt, L, 0, fhd_sub) && g16(virt + fhd_sub) == 8, "SubIFD[0] FHD 8 entries ascending", k);
        ok(tag(virt, L, 0, fhd_sub, 0x00fe).val == 1, "SubIFD[0] NewSubfileType=1", k);
        ok(tag(virt, L, 0, fhd_sub, 0x0103).val == 6, "SubIFD[0] Compression=6", k);
        ok(tag(virt, L, 0, fhd_sub, 0x0201).val == p.fhd_at, "SubIFD[0] JpgFromRawStart=fhd_at", k);
        ok(tag(virt, L, 0, fhd_sub, 0x0202).val == fhd_bytes, "SubIFD[0] JpgFromRawLength=fhd_bytes", k);
        ok(tag(virt, L, 0, fhd_sub, 0x0213).val == 2, "SubIFD[0] YCbCrPositioning=2", k);
        struct ent fr1 = tag(virt, L, 0, fhd_sub, 0x011a);
        ok(fr1.found && g32(virt + fr1.pos) == 300 && g32(virt + fr1.pos + 4) == 1, "SubIFD[0] XResolution 300/1", k);
        ok(virt[p.fhd_at] == 0xff && virt[p.fhd_at + 1] == 0xd8 &&
           virt[p.fhd_at + fhd_bytes - 2] == 0xff && virt[p.fhd_at + fhd_bytes - 1] == 0xd9,
           "SubIFD[0] points to valid FHD JPEG", k);
    } else {
        ok(se.found && se.type == 4 && se.count == 1, "IFD0 SubIFDs count=1 fallback", k);
        sub = se.val;
    }
    uint32_t i1 = g32(virt + i0 + 2 + 12 * g16(virt + i0));
    struct ent t1 = tag(virt, L, 0, i1, 0x0201), t2 = tag(virt, L, 0, i1, 0x0202);
    ok(i1 && t1.found && t2.val == THUMB_BYTES && !memcmp(virt + t1.val, s->thumb, THUMB_BYTES), "IFD1 thumbnail intact", k);

    /* RAW SubIFD */
    ok(ifd_sane(virt, L, 0, sub) && g16(virt + sub) == 19, "RAW SubIFD 19 entries ascending", k);
    ok(tag(virt, L, 0, sub, 0x0100).val == a->w && tag(virt, L, 0, sub, 0x0101).val == a->h, "SubIFD width/height", k);
    ok(tag(virt, L, 0, sub, 0x0102).val == 14, "BitsPerSample 14", k);
    ok(tag(virt, L, 0, sub, 0x0103).val == 34713, "Compression 34713", k);
    ok(tag(virt, L, 0, sub, 0x0106).val == 32803, "Photometric CFA", k);
    ok(tag(virt, L, 0, sub, 0x0111).val == p.strip_at, "StripOffsets = strip_at", k);
    ok(tag(virt, L, 0, sub, 0x0116).val == a->h, "RowsPerStrip", k);
    ok(tag(virt, L, 0, sub, 0x0117).val == raw, "StripByteCounts = raw_bytes", k);
    struct ent r1 = tag(virt, L, 0, sub, 0x011a);
    ok(r1.found && g32(virt + r1.pos) == 300 && g32(virt + r1.pos + 4) == 1, "XResolution 300/1", k);
    struct ent cf = tag(virt, L, 0, sub, 0x828e);
    ok(cf.count == 4 && !memcmp(virt + cf.pos, "\0\1\1\2", 4), "CFA pattern RGGB", k);

    /* C7D5 (11 fields, 572 B, lens-specific f05..f07 & lossless f0E omitted) */
    struct ent ce = tag(virt, L, 0, sub, 0xc7d5);
    ok(ce.found && ce.count == C7D5_BYTES && ce.val + C7D5_BYTES <= H, "C7D5 572 B", k);
    const uint8_t *c7 = virt + ce.val;
    ok(!memcmp(c7, "Nikon\0", 6) && !memcmp(c7 + 10, "II*\0", 4), "C7D5 header", k);
    uint32_t cb = ce.val + 10, cf0 = g32(c7 + 14), nf = g16(virt + cb + cf0), allcrc = 1;
    ok(nf == 11 && ifd_sane(virt, ce.val + C7D5_BYTES, cb, cf0), "C7D5 11 fields ascending", k);
    for (uint32_t i = 0; i < nf; i++) {
        const uint8_t *e = virt + cb + cf0 + 2 + 12 * i;
        uint32_t c = g32(e + 4), v = cb + g32(e + 8);
        allcrc &= c > 4 && crc_ref(virt + v, c - 2) == g16(virt + v + c - 2);
    }
    ok(allcrc != 0, "C7D5 every field CRC-16 valid", k);
    ok(!tag(virt, L, cb, cf0, 0x05).found && !tag(virt, L, cb, cf0, 0x06).found &&
       !tag(virt, L, cb, cf0, 0x07).found, "C7D5 omits lens-specific f05..f07", k);
    struct ent f08 = tag(virt, L, cb, cf0, 0x08), f09 = tag(virt, L, cb, cf0, 0x09),
               f0a = tag(virt, L, cb, cf0, 0x0a), f0b = tag(virt, L, cb, cf0, 0x0b),
               f0d = tag(virt, L, cb, cf0, 0x0d), f0f = tag(virt, L, cb, cf0, 0x0f),
               f10 = tag(virt, L, cb, cf0, 0x10), f11 = tag(virt, L, cb, cf0, 0x11),
               f0e = tag(virt, L, cb, cf0, 0x0e);
    ok(f08.pos == ce.val + F08 && f09.pos == ce.val + F09 && f0a.pos == ce.val + F0A &&
       f0b.pos == ce.val + F0B && f0d.pos == ce.val + F0D && f0f.pos == ce.val + F0F &&
       f10.pos == ce.val + F10, "C7D5 patched-field offsets match the template", k);
    ok(f08.count == 24 && f09.count == 36 && f0a.count == 14 && f0b.count == 14 &&
       f0d.count == 8 && f0f.count == 14 && f10.count == 8, "C7D5 patched-field lengths", k);
    ok(!f0e.found, "C7D5 has no f0E (TicoRAW)", k);
    ok(!memcmp(virt + f08.pos, "0100", 4) &&
       !memcmp(virt + f08.pos + 4, has54 ? MN54 + 4 : F08_NEUTRAL, 16) &&
       g16(virt + f08.pos + 20) == 0,
       has54 ? "C7D5 f08 = MN 0x54[4:20]" : "C7D5 f08 neutral default", k);
    ok(!memcmp(virt + f09.pos, WB, 32), "C7D5 f09 = MN 0x0C WB", k);
    int bok = 1, cok = 1;
    for (int i = 0; i < 4; i++) {
        bok &= g16(virt + f0a.pos + 4 + 2 * i) == black[i];
        cok &= g16(virt + f0b.pos + 4 + 2 * i) == a->crop[i];
    }
    ok(bok, "C7D5 f0A black", k);
    ok(cok, "C7D5 f0B crop", k);
    ok(g16(virt + f0d.pos + 4) == comp, "C7D5 f0D NEFCompression 13/14", k);
    if (comp == 13) ok(!memcmp(virt + f0d.pos, "0100\x0d\x00\x33\x18", 8), "C7D5 f0D bytes (13)", k);
    else ok(!memcmp(virt + f0d.pos, "0100\x0e\x00\x60\x4d", 8), "C7D5 f0D bytes (14)", k);
    ok(g32(virt + f0f.pos + 4) == raw && g32(virt + f0f.pos + 8) == 1, "C7D5 f0F {raw_bytes, 1}", k);
    if ((kcrc[0] | kcrc[1]) && a->w == 6064 && a->h == 4040)
        ok(!memcmp(virt + f0f.pos + 12, kcrc, 2), "C7D5 f0F CRC = native FX value", k);
    if (a->w == 4000 && a->h == 2672 && rate == 30)
        ok(!memcmp(virt + f0f.pos + 12, "\xbe\x49", 2), "C7D5 f0F CRC = native DX HE value (be49)", k);
    if (a->w == 4000 && a->h == 2672 && rate == 50)
        ok(!memcmp(virt + f0f.pos + 12, "\xbb\x83", 2), "C7D5 f0F CRC = native DX HE* value (bb83)", k);
    ok(g16(virt + f10.pos + 4) == kelvin, "C7D5 f10 kelvin (incl. Auto WB == 0)", k);
    if (kelvin == 0u)
        ok(!memcmp(virt + f10.pos, "0100\x00\x00\x6f\x6e", 8), "C7D5 f10 Auto WB bytes + CRC", k);
    ok(!memcmp(virt + f11.pos, "0100\xc1\x0f\xc2\x28\xce\xf0\x54\x79", 12), "C7D5 f11 SDR", k);
    int same = 1;                                          /* everything else = template */
    for (uint32_t i = 0; i < C7D5_BYTES; i++) {
        int patched = 0;
        for (uint32_t j = 0; j < C7D5_PATCHED_N; j++)
            patched |= i >= C7D5_PATCHED[j][0] && i < (uint32_t)C7D5_PATCHED[j][0] + C7D5_PATCHED[j][1];
        if (!patched) same &= c7[i] == C7D5_TEMPLATE[i];
    }
    ok(same, "C7D5 unpatched bytes = template", k);

    /* MakerNote: strict Exiv2-style slicing by ExifIFD 0x927C mne.count! */
    struct ent xe = tag(virt, L, 0, i0, 0x8769);
    struct ent mne = tag(virt, L, 0, xe.val, 0x927c);
    ok(mne.found && !memcmp(virt + mne.pos, "Nikon\0", 6), "Exif IFD -> MakerNote", k);
    uint32_t mn_lim = mne.pos + mne.count;
    ok(mn_lim == p.preview_at + p.preview_bytes, "0x927C count spans exactly through VGA end (not FHD)", k);
    if (fhd_bytes > 0u)
        ok(mn_lim == p.fhd_at, "0x927C stops strictly before FHD segment", k);
    uint32_t mb = mne.pos + 10, mf = g32(virt + mb + 4);
    ok(ifd_sane(virt, mn_lim, mb, mf), "MakerNote ascending, unique, all values inside 0x927C slice", k);
    struct ent m;
    m = tag(virt, mn_lim, mb, mf, 0x0001); ok(m.found && !memcmp(virt + m.pos, "0211", 4), "MN 0x01 kept", k);
    m = tag(virt, mn_lim, mb, mf, 0x0004); ok(m.type == 2 && m.count == 8 && !memcmp(virt + m.pos, "RAW    \0", 8), "MN 0x04 RAW", k);
    m = tag(virt, mn_lim, mb, mf, 0x000c); ok(m.count == 4 && !memcmp(virt + m.pos, WB, 32), "MN 0x0C kept", k);
    ok(!tag(virt, mn_lim, mb, mf, 0x0016).found, "MN 0x16 JPEG-only stripped", k);
    m = tag(virt, mn_lim, mb, mf, 0x001b);
    int hok = m.type == 3 && m.count == 7;
    for (int i = 0; i < 7 && hok; i++) hok &= g16(virt + m.pos + 2 * i) == a->hs[i];
    ok(hok, "MN 0x1B CropHiSpeed", k);
    ok(!tag(virt, mn_lim, mb, mf, 0x0035).found, "MN 0x35 JPEG-only stripped", k);
    m = tag(virt, mn_lim, mb, mf, 0x003d);
    bok = m.type == 3 && m.count == 4;
    for (int i = 0; i < 4 && bok; i++) bok &= g16(virt + m.pos + 2 * i) == black[i];
    ok(bok, "MN 0x3D black", k);
    m = tag(virt, mn_lim, mb, mf, 0x0044); ok(m.found && m.type == 3 && m.count == 1 && (m.val & 0xffff) == 0, "MN 0x44 = 0", k);
    m = tag(virt, mn_lim, mb, mf, 0x0045);
    cok = m.type == 3 && m.count == 4;
    for (int i = 0; i < 4 && cok; i++) cok &= g16(virt + m.pos + 2 * i) == a->crop[i];
    ok(cok, "MN 0x45 crop", k);
    m = tag(virt, mn_lim, mb, mf, 0x004f); ok((m.val & 0xffff) == kelvin, "MN 0x4F kept", k);
    m = tag(virt, mn_lim, mb, mf, 0x0051);
    uint8_t n51[24] = { '0', '1', '0', '2', '0', '5', '0', '1', 0, 0, (uint8_t)comp, 0, 0, 0, 0, 0, 6 };
    ok(m.type == 7 && m.count == 24 && !memcmp(virt + m.pos, n51, 24), "MN 0x51 NEFInfo (NEFCompression)", k);
    m = tag(virt, mn_lim, mb, mf, 0x0058);
    ok(m.type == 7 && m.count == 12 && !memcmp(virt + m.pos, virt + f0f.pos, 12) && !memcmp(virt + m.pos, "0100", 4),
       has58 ? "MN 0x58 patched = f0F" : "MN 0x58 inserted = f0F", k);
    m = tag(virt, mn_lim, mb, mf, 0x008c);
    ok(m.type == 7 && m.count == 578 && !memcmp(virt + m.pos, has8c ? MN8C_HEAD : "I0\0", has8c ? 6 : 3) &&
       virt[m.pos + 577] == (has8c ? 0x5a : 0), has8c ? "MN 0x8C kept" : "MN 0x8C inserted", k);
    ok(!tag(virt, mn_lim, mb, mf, 0x00a2).found, "MN 0xA2 JPEG-only stripped", k);
    m = tag(virt, mn_lim, mb, mf, 0x00b6); ok(m.found && virt[m.pos] == 0xea, "MN 0xB6 kept", k);
    uint32_t nmn = g16(virt + mb + mf);
    ok(nmn == 13u + (uint32_t)has54, "MakerNote tag count (stale 16/35/A2 stripped)", k);

    /* PreviewIFD inside strict 0x927C slice */
    m = tag(virt, mn_lim, mb, mf, 0x0011);
    ok(m.found && m.type == 4 && ifd_sane(virt, mn_lim, mb, m.val) && g16(virt + mb + m.val) == 7, "MN 0x11 PreviewIFD", k);
    ok(tag(virt, mn_lim, mb, m.val, 0x0103).val == 6, "PreviewIFD Compression 6", k);
    uint32_t pv_off = mb + tag(virt, mn_lim, mb, m.val, 0x0201).val;
    uint32_t pv_len = tag(virt, mn_lim, mb, m.val, 0x0202).val;
    ok(pv_off == p.preview_at && pv_len == p.preview_bytes && pv_off + pv_len == mn_lim,
       "PreviewIFD -> zero-copy VGA preview inside 0x927C", k);
    free(pv_buf);
    free(fhd_buf);
}

int main(void)
{
    static struct src s;
    make_preview(&s);
    static const uint16_t B0[4] = { 0, 0, 0, 0 }, B1[4] = { 1000, 1001, 1002, 1003 };
    int k = 0;
    for (uint32_t ai = 0; ai < sizeof AW / sizeof AW[0]; ai++)
        for (uint32_t ti = 0; ti < sizeof TIERS / sizeof TIERS[0]; ti++) {
            uint32_t pv_len = (ti % 3 == 0) ? 144235u : (ti & 1) ? s.pv_bytes : 57475u; /* includes odd sizes */
            uint32_t fhd_len = (ti % 3 == 0) ? 0u : (ti & 1) ? 245679u : 180000u;       /* tests 1-SubIFD & 2-SubIFD */
            uint16_t kelvin = (ti % 3 == 0) ? 0u : KELVIN_DEF;                           /* tests Auto WB & fixed K */
            run_case(k++, &s, &AW[ai], TIERS[ti].rate, TIERS[ti].crc, (ti & 1) ? B1 : B0,
                     (int)(ti & 1), (int)(ti % 3 != 0), (int)(ti % 2 == 0), kelvin, 1, pv_len, fhd_len);
        }

    /* Dedicated 1:1 (area=8) test with 480x480 VGA + 1080x1080 FHD (both odd lengths) */
    run_case(k++, &s, &AW[3], 50u, TIERS[6].crc, B1, 1, 1, 1, 0u, 1, 48123u, 192345u);
    /* Dedicated 1:1 1-SubIFD fallback (fhd_bytes == 0) */
    run_case(k++, &s, &AW[3], 30u, TIERS[4].crc, B0, 0, 0, 0, KELVIN_DEF, 1, 48123u, 0u);

    /* Exact 512B alignment (pad_bytes == 0), both without and with FHD */
    {
        make_chunk(&s, 0, 1, 1, KELVIN_DEF, 1);
        struct nef_source g0 = { s.chunk.b, s.chunk.n, 512u, 0u, 9186816u, 6064u, 4040u, { 0, 0, 0, 0 }, 0u };
        struct nef_plan p0;
        ok(nef_build(out, NEF_OUT_CAP - 512u, &g0, &p0) == 0, "probe head_bytes for pad==0 test (1-SubIFD)", k);
        uint32_t exact_vga = 512u + (512u - (p0.head_bytes & 511u));
        if ((p0.head_bytes & 511u) == 0u) exact_vga = 512u;
        g0.vga_bytes = exact_vga;
        ok(nef_build(out, NEF_OUT_CAP - 512u, &g0, &p0) == 0 && p0.pad_bytes == 0u &&
           p0.head_bytes + exact_vga == p0.strip_at, "pad_bytes == 0 when head+vga is 512B-aligned", k);

        g0.vga_bytes = 500u;
        g0.fhd_bytes = 512u;
        ok(nef_build(out, NEF_OUT_CAP - 512u, &g0, &p0) == 0, "probe head_bytes for pad==0 test (2-SubIFD)", k);
        uint32_t rem = (p0.head_bytes + 500u) & 511u;
        uint32_t exact_fhd = 512u + (rem ? 512u - rem : 0u);
        g0.fhd_bytes = exact_fhd;
        ok(nef_build(out, NEF_OUT_CAP - 512u, &g0, &p0) == 0 && p0.pad_bytes == 0u &&
           p0.head_bytes + 500u + exact_fhd == p0.strip_at, "pad_bytes == 0 when head+vga+fhd is 512B-aligned", k);
    }

    /* errors */
    make_chunk(&s, 0, 1, 1, KELVIN_DEF, 1);
    struct nef_source g = { s.chunk.b, s.chunk.n, s.pv_bytes, 123456u, 9186816, 6064, 4040, { 0, 0, 0, 0 }, 0 };
    struct nef_source e;
    struct nef_plan p;
    ok(nef_build(out, NEF_OUT_CAP - 512u, &g, &p) == 0, "good source builds", k);
    w32(s.chunk.b + 12 + 8 + 2 + 4 * 12, 0);               /* clear IFD0's next-IFD pointer */
    ok(nef_build(out, NEF_OUT_CAP - 512u, &g, &p) == 0 && p.thumb_bytes == 0, "no IFD1 -> thumb_bytes 0", k);
    make_chunk(&s, 0, 1, 1, KELVIN_DEF, 1);
    ok(nef_build(0, NEF_OUT_CAP - 512u, &g, &p) == -1, "NULL out -> -1", k);
    e = g; e.area = 2; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -1, "unknown area -> -1", k);
    e = g; e.raw_bytes = 0; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -1, "raw_bytes 0 -> -1", k);
    e = g; e.width = 3000; e.area = 1; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -1, "DX window outside strip -> -1", k);
    e = g; e.exif = s.pv; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -2, "no Exif -> -2", k);
    e = g; e.vga_bytes = 0; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -3, "vga_bytes 0 -> -3", k);
    e = g; e.vga_bytes = 3; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -3, "vga_bytes < 4 -> -3", k);
    e = g; e.vga_bytes = (4u << 20) + 1u; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -3, "vga_bytes > 4 MiB -> -3", k);
    e = g; e.fhd_bytes = 3; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -3, "fhd_bytes 1..3 -> -3", k);
    e = g; e.fhd_bytes = (16u << 20) + 1u; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -3, "fhd_bytes > 16 MiB -> -3", k);
    e = g; ok(nef_build(out, 0x400, &e, &p) == -4, "cap too small -> -4", k);
    e = g; e.raw_bytes = 0xffffffffu; ok(nef_build(out, NEF_OUT_CAP - 512u, &e, &p) == -4, "file_bytes overflow -> -4", k);

    /* every truncation of the chunk and of the MakerNote: never reads past exif_bytes (run under ASan) */
    int trunc_ok = 1;
    for (uint32_t n = 0; n <= s.chunk.n; n++) {
        uint8_t *cut = malloc(n ? n : 1);
        memcpy(cut, s.chunk.b, n);
        e = g; e.exif = cut; e.exif_bytes = n;
        int rc = nef_build(out, NEF_OUT_CAP - 512u, &e, &p);
        trunc_ok &= rc == 0 || rc == -2;
        free(cut);
    }
    ok(trunc_ok, "truncated chunks -> 0 or -2", k);
    int junk_ok = 1;                                      /* random bytes in the MakerNote directory */
    srand(1);
    for (int it = 0; it < 2000; it++) {
        make_chunk(&s, it & 1, 1, it & 1, (it & 2) ? 0u : KELVIN_DEF, 1);
        uint8_t *cut = malloc(s.chunk.n);
        memcpy(cut, s.chunk.b, s.chunk.n);
        for (int j = 0; j < 4; j++) cut[12 + (uint32_t)rand() % 400u] = (uint8_t)rand();
        e = g; e.exif = cut; e.exif_bytes = s.chunk.n;
        int rc = nef_build(out, NEF_OUT_CAP - 512u, &e, &p);
        junk_ok &= rc == 0 || rc == -2;
        free(cut);
    }
    ok(junk_ok, "corrupted Exif -> 0 or -2, no crash", k);

    free(s.pv);
    printf("%s: %d checks, %d failed\n", fails ? "FAIL" : "ok", checks, fails);
    return fails != 0;
}
