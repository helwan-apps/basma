/* SPDX-License-Identifier: GPL-3.0-or-later */
/* A shrunk picture drawn by the renderer skips pixels and shows false patterns.
   Once the size stops changing, average it down to the exact screen size. */
#include "app.h"
#define SETTLE 100   /* ms without a change before the work is done */

static SDL_Texture *out;
static int ow, oh, ww, wh, pending;   /* made size, wanted size */
static Uint32 due;

void smooth_drop(void) {
    SDL_DestroyTexture(out);
    out = NULL;
    ow = oh = ww = wh = pending = 0;
}

int smooth_wait(void) {
    if (!pending) return -1;
    Uint32 now = SDL_GetTicks();
    return SDL_TICKS_PASSED(now, due) ? 1 : (int)(due - now);
}

typedef struct { const SDL_Surface *s; Uint32 *d; int w, h, from, to; } Part;

/* each target pixel is the area-weighted mean of the source pixels under it */
static int average(void *arg) {
    const Part *p = arg;
    const SDL_Surface *s = p->s;
    double sx = (double)s->w / p->w, sy = (double)s->h / p->h;
    float *row = malloc(sizeof *row * 4 * p->w * 2);
    if (!row) return 1;
    float *sum = row + 4 * p->w;
    for (int y = p->from; y < p->to; y++) {
        double top = y * sy, bottom = top + sy;
        memset(sum, 0, sizeof *sum * 4 * p->w);
        for (int v = (int)top; v < s->h && v < bottom; v++) {
            float wy = (float)(fmin(bottom, v + 1) - fmax(top, v));
            const Uint32 *in = (const Uint32 *)((const Uint8 *)s->pixels + v * s->pitch);
            for (int x = 0; x < p->w; x++) {
                double left = x * sx, right = left + sx;
                float *c = row + 4 * x;
                c[0] = c[1] = c[2] = c[3] = 0;
                for (int u = (int)left; u < s->w && u < right; u++) {
                    Uint32 q = in[u];
                    float wx = (float)(fmin(right, u + 1) - fmax(left, u)), a = wx * (q >> 24);
                    c[0] += a; c[1] += a * ((q >> 16) & 255); c[2] += a * ((q >> 8) & 255); c[3] += a * (q & 255);
                }
                for (int k = 0; k < 4; k++) sum[4 * x + k] += c[k] * wy;
            }
        }
        for (int x = 0; x < p->w; x++) {
            const float *c = sum + 4 * x;
            Uint32 r = 0, g = 0, b = 0, a = (Uint32)SDL_min(255.0, c[0] / (sx * sy) + .5);
            if (c[0] > 0) {   /* weighted by alpha: hidden colours do not bleed into edges */
                r = (Uint32)fminf(255, c[1] / c[0] + .5f);
                g = (Uint32)fminf(255, c[2] / c[0] + .5f);
                b = (Uint32)fminf(255, c[3] / c[0] + .5f);
            }
            p->d[(size_t)y * p->w + x] = a << 24 | r << 16 | g << 8 | b;
        }
    }
    free(row);
    return 0;
}

static void make(const SDL_Surface *s, int w, int h) {
    Uint32 *px = malloc(sizeof *px * w * h);
    if (!px) return;
    int n = clampi(SDL_GetCPUCount(), 1, 16), bad = 0;
    Part part[16];
    SDL_Thread *th[16] = {0};
    for (int i = 0; i < n; i++) {
        part[i] = (Part){s, px, w, h, (int)((long)h * i / n), (int)((long)h * (i + 1) / n)};
        if (i) th[i] = SDL_CreateThread(average, "smooth", &part[i]);
    }
    bad |= average(&part[0]);
    for (int i = 1; i < n; i++) {
        int r = 0;
        if (th[i]) SDL_WaitThread(th[i], &r);
        else r = average(&part[i]);
        bad |= r;
    }
    if (!bad) {
        out = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
        if (out) {
            SDL_SetTextureBlendMode(out, SDL_BLENDMODE_BLEND);
            SDL_UpdateTexture(out, NULL, px, w * 4);
            ow = w; oh = h;
        }
    }
    free(px);
}

/* the smooth copy for a w x h drawing of src, or NULL to draw the full texture */
SDL_Texture *smooth_texture(const SDL_Surface *src, int w, int h) {
    if (!src || w < 1 || h < 1 || w >= src->w * 0.98f) { pending = 0; return NULL; }
    if (out && w == ow && h == oh) { pending = 0; return out; }
    Uint32 now = SDL_GetTicks();
    if (w != ww || h != wh) { ww = w; wh = h; due = now + SETTLE; pending = 1; }
    else if (pending && SDL_TICKS_PASSED(now, due)) {
        pending = 0;
        SDL_DestroyTexture(out);
        out = NULL;
        make(src, w, h);
        return out;
    }
    return NULL;
}
