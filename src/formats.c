/* SPDX-License-Identifier: GPL-3.0-or-later */
/* HEIC / AVIF through libheif, SVG through librsvg: decoded in this process */
#include <libheif/heif.h>
#include <librsvg/rsvg.h>
#include "app.h"

int is_heif(const char *p) { return has_ext(p, ".heic") || has_ext(p, ".heif") || has_ext(p, ".avif"); }

static struct heif_image_handle *primary(struct heif_context *c, const char *path) {
    struct heif_image_handle *h = NULL;
    if (!c || heif_context_read_from_file(c, path, NULL).code) return NULL;
    return heif_context_get_primary_image_handle(c, &h).code ? NULL : h;
}

/* libheif applies the rotation and mirroring stored in the file itself */
static SDL_Surface *decode_handle(struct heif_image_handle *h) {
    struct heif_image *img = NULL;
    if (heif_decode_image(h, &img, heif_colorspace_RGB, heif_chroma_interleaved_RGBA, NULL).code) return NULL;
    int stride = 0, w = heif_image_get_width(img, heif_channel_interleaved), ht = heif_image_get_height(img, heif_channel_interleaved);
    const uint8_t *px = heif_image_get_plane_readonly(img, heif_channel_interleaved, &stride);
    SDL_Surface *s = NULL, *v = px ? SDL_CreateRGBSurfaceWithFormatFrom((void *)px, w, ht, 32, stride, SDL_PIXELFORMAT_RGBA32) : NULL;
    if (v) s = SDL_ConvertSurfaceFormat(v, SDL_PIXELFORMAT_ARGB8888, 0);
    SDL_FreeSurface(v);
    heif_image_release(img);
    return s;
}

/* small != 0: the preview stored in the file, when there is one */
SDL_Surface *load_heif(const char *path, int small) {
    struct heif_context *c = heif_context_alloc();
    struct heif_image_handle *h = primary(c, path), *t = NULL;
    heif_item_id id;
    SDL_Surface *s = NULL;
    if (h && small && heif_image_handle_get_list_of_thumbnail_IDs(h, &id, 1) == 1 &&
        !heif_image_handle_get_thumbnail(h, id, &t).code) s = decode_handle(t);
    if (h && !s) s = decode_handle(h);
    if (t) heif_image_handle_release(t);
    if (h) heif_image_handle_release(h);
    heif_context_free(c);
    return s;
}

/* the camera data, so it survives saving as PNG or JPEG */
ExifData *heif_exif(const char *path) {
    struct heif_context *c = heif_context_alloc();
    struct heif_image_handle *h = primary(c, path);
    heif_item_id id;
    ExifData *d = NULL;
    if (h && heif_image_handle_get_list_of_metadata_block_IDs(h, "Exif", &id, 1) == 1) {
        size_t n = heif_image_handle_get_metadata_size(h, id);
        unsigned char *b = n > 8 && n <= 1u << 20 ? malloc(n + 6) : NULL;
        if (b && !heif_image_handle_get_metadata(h, id, b + 6).code) {
            /* 4 bytes give the distance to the TIFF header */
            size_t off = (size_t)b[6] << 24 | (size_t)b[7] << 16 | (size_t)b[8] << 8 | b[9];
            if (off < n - 4) {
                size_t len = n - 4 - off;
                unsigned char *tiff = b + 10 + off;
                memmove(b + 6, tiff, len);
                memcpy(b, "Exif\0\0", 6);
                d = exif_data_new();
                if (d) exif_data_load_data(d, b, len + 6);
            }
        }
        free(b);
    }
    if (h) heif_image_handle_release(h);
    heif_context_free(c);
    return d;
}

SDL_Surface *load_svg(const char *path) {
    RsvgHandle *h = rsvg_handle_new_from_file(path, NULL);
    if (!h) return NULL;
    double w = 0, ht = 0;
    if (!rsvg_handle_get_intrinsic_size_in_pixels(h, &w, &ht)) {
        gboolean hw, hh, hv;
        RsvgLength lw, lh;
        RsvgRectangle box;
        rsvg_handle_get_intrinsic_dimensions(h, &hw, &lw, &hh, &lh, &hv, &box);
        w = hv ? box.width : 1024;
        ht = hv ? box.height : 768;
    }
    double k = SDL_min(1.0, 4096.0 / SDL_max(w, ht));
    int pw = SDL_max(1, (int)(w * k + 0.5)), ph = SDL_max(1, (int)(ht * k + 0.5));
    SDL_Surface *s = w > 0 && ht > 0 ? SDL_CreateRGBSurfaceWithFormat(0, pw, ph, 32, SDL_PIXELFORMAT_ARGB8888) : NULL;
    if (s) {
        cairo_surface_t *cs = cairo_image_surface_create_for_data(s->pixels, CAIRO_FORMAT_ARGB32, pw, ph, s->pitch);
        cairo_t *cr = cairo_create(cs);
        RsvgRectangle view = {0, 0, pw, ph};
        int ok = rsvg_handle_render_document(h, cr, &view, NULL);
        cairo_destroy(cr);
        cairo_surface_destroy(cs);
        /* cairo multiplies colour by alpha, SDL does not */
        for (int y = 0; ok && y < ph; y++) {
            Uint32 *p = (Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
            for (int x = 0; x < pw; x++) {
                Uint32 v = p[x], a = v >> 24;
                if (a && a < 255)
                    p[x] = a << 24 | SDL_min(255, (v >> 16 & 255) * 255 / a) << 16 |
                           SDL_min(255, (v >> 8 & 255) * 255 / a) << 8 | SDL_min(255, (v & 255) * 255 / a);
            }
        }
        if (!ok) { SDL_FreeSurface(s); s = NULL; }
    }
    g_object_unref(h);
    return s;
}
