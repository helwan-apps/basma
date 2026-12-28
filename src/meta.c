/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <libheif/heif.h>
#include <zlib.h>
#include "meta.h"

#define ICC_MAX (4u << 20)

static Uint32 be32(const unsigned char *p) { return (Uint32)p[0] << 24 | (Uint32)p[1] << 16 | (Uint32)p[2] << 8 | p[3]; }
static Uint32 le32(const unsigned char *p) { return (Uint32)p[3] << 24 | (Uint32)p[2] << 16 | (Uint32)p[1] << 8 | p[0]; }
static unsigned be16(const unsigned char *p) { return p[0] << 8 | p[1]; }
static void put32(unsigned char *p, Uint32 v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }

static void jpeg_read(FILE *f, Meta *m) {
    unsigned char h[4], *part[256] = {0};
    size_t size[256] = {0}, total = 0;
    int count = 0;
    unsigned char *b = malloc(65536);
    while (b && fread(h, 1, 4, f) == 4 && h[0] == 0xFF) {
        unsigned mark = h[1], len = be16(h + 2);
        if (mark == 0xDA || mark == 0xD9 || len < 2) break;
        len -= 2;
        if (fread(b, 1, len, f) != len) break;
        if (mark == 0xE0 && len >= 12 && !memcmp(b, "JFIF\0", 5) && (b[7] == 1 || b[7] == 2)) {
            double k = b[7] == 2 ? 2.54 : 1;
            m->xdpi = be16(b + 8) * k;
            m->ydpi = be16(b + 10) * k;
        } else if (mark == 0xE2 && len > 14 && !memcmp(b, "ICC_PROFILE\0", 12) && b[12] && !part[b[12]]) {
            size_t n = len - 14;
            if (total + n <= ICC_MAX && (part[b[12]] = malloc(n))) {
                memcpy(part[b[12]], b + 14, n);
                size[b[12]] = n;
                total += n;
                count = b[13];
            }
        }
    }
    free(b);
    int whole = count > 0 && total;
    for (int i = 1; i <= count; i++)
        if (!part[i]) whole = 0;
    if (whole && (m->icc = malloc(total)))
        for (int i = 1; i <= count; i++) { memcpy(m->icc + m->icc_len, part[i], size[i]); m->icc_len += size[i]; }
    for (int i = 0; i < 256; i++) free(part[i]);
}

static void png_icc(const unsigned char *b, size_t n, Meta *m) {
    size_t name = strnlen((const char *)b, n);
    if (name + 2 >= n || b[name + 1]) return;   /* name, 0, compression method 0 */
    unsigned char *out = malloc(ICC_MAX);
    uLongf len = ICC_MAX;
    if (out && !m->icc && uncompress(out, &len, b + name + 2, n - name - 2) == Z_OK && len) { m->icc = out; m->icc_len = len; }
    else free(out);
}

static void png_read(FILE *f, Meta *m) {
    unsigned char h[8];
    while (fread(h, 1, 8, f) == 8) {
        Uint32 n = be32(h);
        if (n > 0x7FFFFFF0u || !memcmp(h + 4, "IDAT", 4)) break;
        int icc = !memcmp(h + 4, "iCCP", 4), phys = !memcmp(h + 4, "pHYs", 4);
        if ((icc && n <= ICC_MAX) || (phys && n == 9)) {
            unsigned char *b = malloc(n + 1);
            if (!b || fread(b, 1, n, f) != n) { free(b); break; }
            if (icc) png_icc(b, n, m);
            else if (b[8] == 1) { m->xdpi = be32(b) * 0.0254; m->ydpi = be32(b + 4) * 0.0254; }
            free(b);
            if (fseek(f, 4, SEEK_CUR)) break;
        } else if (fseek(f, (long)n + 4, SEEK_CUR)) break;
    }
}

static void webp_read(FILE *f, Meta *m) {
    unsigned char h[8];
    while (fread(h, 1, 8, f) == 8) {
        Uint32 n = le32(h + 4);
        if (n > 0x7FFFFFF0u) break;
        if (!memcmp(h, "ICCP", 4)) {
            if (n && n <= ICC_MAX && (m->icc = malloc(n))) {
                if (fread(m->icc, 1, n, f) == n) m->icc_len = n;
            }
            break;
        }
        if (fseek(f, (long)(n + (n & 1)), SEEK_CUR)) break;
    }
}

/* the ICC (34675) and resolution (282, 283, 296) tags of the first directory */
static void tiff_read(FILE *f, int big, Meta *m) {
    unsigned char b[12];
    if (fseek(f, 4, SEEK_SET) || fread(b, 1, 4, f) != 4) return;
    if (fseek(f, (long)(big ? be32(b) : le32(b)), SEEK_SET) || fread(b, 1, 2, f) != 2) return;
    int count = big ? (int)be16(b) : b[0] | b[1] << 8, unit = 2;
    Uint32 res[2] = {0, 0}, icc_at = 0, icc_n = 0;
    for (int i = 0; i < count && fread(b, 1, 12, f) == 12; i++) {
        unsigned tag = big ? be16(b) : (unsigned)(b[0] | b[1] << 8);
        Uint32 n = big ? be32(b + 4) : le32(b + 4), at = big ? be32(b + 8) : le32(b + 8);
        if (tag == 282 || tag == 283) res[tag - 282] = at;
        else if (tag == 296) unit = big ? (int)be16(b + 8) : b[8] | b[9] << 8;
        else if (tag == 34675) { icc_at = at; icc_n = n; }
    }
    for (int i = 0; i < 2 && (unit == 2 || unit == 3); i++) {
        if (!res[i] || fseek(f, (long)res[i], SEEK_SET) || fread(b, 1, 8, f) != 8) continue;
        Uint32 num = big ? be32(b) : le32(b), den = big ? be32(b + 4) : le32(b + 4);
        if (den) *(i ? &m->ydpi : &m->xdpi) = (unit == 3 ? 2.54 : 1) * num / den;
    }
    if (icc_n > 4 && icc_n <= ICC_MAX && !fseek(f, (long)icc_at, SEEK_SET) && (m->icc = malloc(icc_n)) &&
        fread(m->icc, 1, icc_n, f) == icc_n) m->icc_len = icc_n;
}

static void heif_read(const char *path, Meta *m) {
    struct heif_context *c = heif_context_alloc();
    struct heif_image_handle *h = NULL;
    if (c && !heif_context_read_from_file(c, path, NULL).code && !heif_context_get_primary_image_handle(c, &h).code) {
        size_t n = heif_image_handle_get_raw_color_profile_size(h);
        if (n && n <= ICC_MAX && (m->icc = malloc(n)) && !heif_image_handle_get_raw_color_profile(h, m->icc).code) m->icc_len = n;
        heif_image_handle_release(h);
    }
    if (c) heif_context_free(c);
}

/* cameras often give the resolution in EXIF only */
static void exif_dpi(const char *path, Meta *m) {
    ExifData *d = load_exif(path);
    if (!d) return;
    ExifByteOrder o = exif_data_get_byte_order(d);
    ExifEntry *u = exif_content_get_entry(d->ifd[EXIF_IFD_0], EXIF_TAG_RESOLUTION_UNIT);
    double k = u && u->format == EXIF_FORMAT_SHORT && u->size >= 2 && exif_get_short(u->data, o) == 3 ? 2.54 : 1;
    const ExifTag tag[] = {EXIF_TAG_X_RESOLUTION, EXIF_TAG_Y_RESOLUTION};
    for (int i = 0; i < 2; i++) {
        ExifEntry *e = exif_content_get_entry(d->ifd[EXIF_IFD_0], tag[i]);
        if (!e || e->format != EXIF_FORMAT_RATIONAL || e->size < 8) continue;
        ExifRational r = exif_get_rational(e->data, o);
        if (r.denominator) *(i ? &m->ydpi : &m->xdpi) = k * r.numerator / r.denominator;
    }
    exif_data_unref(d);
}

void meta_read(const char *path, Meta *m) {
    *m = (Meta){0};
    if (!path) return;
    unsigned char h[12];
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t got = fread(h, 1, 12, f);
    if (is_heif(path)) heif_read(path, m);
    else if (got >= 2 && h[0] == 0xFF && h[1] == 0xD8) { if (!fseek(f, 2, SEEK_SET)) jpeg_read(f, m); }
    else if (got >= 8 && !memcmp(h, "\x89PNG\r\n\x1a\n", 8)) { if (!fseek(f, 8, SEEK_SET)) png_read(f, m); }
    else if (got == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBP", 4)) webp_read(f, m);
    else if (got >= 4 && (!memcmp(h, "II*\0", 4) || !memcmp(h, "MM\0*", 4))) tiff_read(f, h[0] == 'M', m);
    fclose(f);
    if (m->xdpi <= 0 || m->ydpi <= 0) exif_dpi(path, m);
    if (!(m->xdpi >= 1 && m->xdpi <= 65535 && m->ydpi >= 1 && m->ydpi <= 65535)) m->xdpi = m->ydpi = 0;
    /* the saved pixels are RGB: a CMYK or gray profile would give wrong colours */
    if (m->icc && (m->icc_len < 132 || memcmp(m->icc + 16, "RGB ", 4))) { free(m->icc); m->icc = NULL; m->icc_len = 0; }
}

void meta_free(Meta *m) { free(m->icc); *m = (Meta){0}; }

static int put(FILE *f, const void *p, size_t n) { return fwrite(p, 1, n, f) == n; }

static int chunk(FILE *f, const char *type, const unsigned char *d, size_t n) {
    unsigned char h[8], c[4];
    put32(h, (Uint32)n);
    memcpy(h + 4, type, 4);
    uLong sum = crc32(crc32(0, NULL, 0), h + 4, 4);
    sum = crc32(sum, d, (uInt)n);
    put32(c, (Uint32)sum);
    return put(f, h, 8) && put(f, d, n) && put(f, c, 4);
}

static int jpeg_write(FILE *f, const unsigned char *in, size_t n, const unsigned char *exif, unsigned len, const Meta *m) {
    if (n < 4 || in[0] != 0xFF || in[1] != 0xD8) return 0;
    size_t at = 2;
    if (in[2] == 0xFF && in[3] == 0xE0 && n >= 6) at = 4 + be16(in + 4);   /* replace the encoder's JFIF header */
    if (at > n) return 0;
    unsigned char j[18] = {0xFF, 0xE0, 0, 16, 'J', 'F', 'I', 'F', 0, 1, 1, 0, 0, 1, 0, 1, 0, 0};
    if (m->xdpi > 0) {
        unsigned x = (unsigned)(m->xdpi + .5), y = (unsigned)(m->ydpi + .5);
        j[11] = 1; j[12] = x >> 8; j[13] = x & 255; j[14] = y >> 8; j[15] = y & 255;
    }
    int ok = put(f, in, 2) && put(f, j, 18);
    if (ok && exif && len <= 65533) {
        unsigned char h[4] = {0xFF, 0xE1, (len + 2) >> 8, (len + 2) & 255};
        ok = put(f, h, 4) && put(f, exif, len);
    }
    size_t max = 65519, parts = (m->icc_len + max - 1) / max;
    for (size_t i = 0; ok && i < parts && parts <= 255; i++) {
        size_t k = i + 1 < parts ? max : m->icc_len - i * max;
        unsigned char h[18] = {0xFF, 0xE2, (k + 16) >> 8, (k + 16) & 255, 'I', 'C', 'C', '_', 'P', 'R', 'O', 'F', 'I', 'L', 'E', 0,
                               (unsigned char)(i + 1), (unsigned char)parts};
        ok = put(f, h, 18) && put(f, m->icc + i * max, k);
    }
    return ok && put(f, in + at, n - at);
}

static int png_write(FILE *f, const unsigned char *in, size_t n, const unsigned char *exif, unsigned len, const Meta *m) {
    if (n < 33) return 0;
    int ok = put(f, in, 33);   /* signature and IHDR */
    if (ok && m->icc) {
        uLongf z = compressBound(m->icc_len);
        unsigned char *b = malloc(z + 5);
        ok = b && compress(b + 5, &z, m->icc, m->icc_len) == Z_OK;
        if (ok) { memcpy(b, "icc\0\0", 5); ok = chunk(f, "iCCP", b, z + 5); }
        free(b);
    }
    if (ok && m->xdpi > 0) {
        unsigned char p[9];
        put32(p, (Uint32)(m->xdpi / 0.0254 + .5));
        put32(p + 4, (Uint32)(m->ydpi / 0.0254 + .5));
        p[8] = 1;
        ok = chunk(f, "pHYs", p, 9);
    }
    if (ok && exif && len > 6) ok = chunk(f, "eXIf", exif + 6, len - 6);
    for (size_t at = 33; ok && at + 12 <= n;) {
        size_t size = (size_t)be32(in + at) + 12;
        if (size > n - at) return 0;
        const unsigned char *t = in + at + 4;
        /* drop what the chunks above replace or contradict */
        int skip = (m->icc && (!memcmp(t, "iCCP", 4) || !memcmp(t, "sRGB", 4) || !memcmp(t, "gAMA", 4) || !memcmp(t, "cHRM", 4))) ||
                   (m->xdpi > 0 && !memcmp(t, "pHYs", 4));
        if (!skip) ok = put(f, in + at, size);
        at += size;
    }
    return ok;
}

int meta_write(FILE *out, const unsigned char *in, size_t n, int jpg, const unsigned char *exif, unsigned len, const Meta *m) {
    return jpg ? jpeg_write(out, in, n, exif, len, m) : png_write(out, in, n, exif, len, m);
}
