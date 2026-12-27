/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"

typedef struct { SDL_Surface *src, *dst; const Adjust *a; const Uint8 *lut; int from, to; } Band;

static int band(void *arg) {
    const Band *bd = arg;
    SDL_Surface *src = bd->src, *dst = bd->dst;
    const Adjust *a = bd->a;
    const Uint8 *lut = bd->lut;
    int sat = a->mono ? 0 : 100 + a->sat;
    for (int y = bd->from; y < bd->to; y++) {
        const Uint32 *s = (const Uint32 *)((Uint8 *)src->pixels + y * src->pitch);
        Uint32 *d = (Uint32 *)((Uint8 *)dst->pixels + y * dst->pitch);
        for (int x = 0; x < src->w; x++) {
            Uint32 p = s[x];
            int r = lut[(p >> 16) & 255], gr = lut[(p >> 8) & 255], b = lut[p & 255];
            if (sat != 100) {
                int l = (r * 77 + gr * 150 + b * 29) >> 8;
                r = clampi(l + (r - l) * sat / 100, 0, 255);
                gr = clampi(l + (gr - l) * sat / 100, 0, 255);
                b = clampi(l + (b - l) * sat / 100, 0, 255);
            }
            if (a->sepia) {
                int nr = (r * 101 + gr * 197 + b * 48) >> 8;
                int ng = (r * 89 + gr * 176 + b * 43) >> 8;
                int nb = (r * 70 + gr * 137 + b * 34) >> 8;
                r = clampi(nr, 0, 255); gr = clampi(ng, 0, 255); b = nb > 255 ? 255 : nb;
            }
            if (a->invert) { r = 255 - r; gr = 255 - gr; b = 255 - b; }
            d[x] = (p & 0xFF000000u) | (Uint32)r << 16 | (Uint32)gr << 8 | (Uint32)b;
        }
    }
    return 0;
}

/* large images are split between the processor cores */
void apply(SDL_Surface *src, SDL_Surface *dst, const Adjust *a) {
    Uint8 lut[256];
    float c = (100 + a->contrast) / 100.0f, g = 100.0f / (100 + a->gamma);
    for (int i = 0; i < 256; i++) {
        float v = (i - 128) * c + 128 + a->bright * 2.55f;
        v = v < 0 ? 0 : v > 255 ? 255 : v;
        lut[i] = (Uint8)(powf(v / 255.0f, g) * 255 + 0.5f);
    }
    int n = (long)src->w * src->h < 500000 ? 1 : clampi(SDL_GetCPUCount(), 1, 16);
    Band b[16];
    SDL_Thread *th[16] = {0};
    for (int i = 0; i < n; i++) {
        b[i] = (Band){src, dst, a, lut, (int)((long)src->h * i / n), (int)((long)src->h * (i + 1) / n)};
        if (i) th[i] = SDL_CreateThread(band, "apply", &b[i]);
    }
    band(&b[0]);
    for (int i = 1; i < n; i++) {
        if (th[i]) SDL_WaitThread(th[i], NULL);
        else band(&b[i]);
    }
}

/* stretch the 0.5%..99.5% luminance range to full scale */
void auto_enhance(void) {
    if (!prev) return;
    long hist[256] = {0}, total = (long)prev->w * prev->h, n = 0;
    for (int y = 0; y < prev->h; y++) {
        const Uint32 *s = (const Uint32 *)((Uint8 *)prev->pixels + y * prev->pitch);
        for (int x = 0; x < prev->w; x++)
            hist[(((s[x] >> 16) & 255) * 77 + ((s[x] >> 8) & 255) * 150 + (s[x] & 255) * 29) >> 8]++;
    }
    int lo = 0, hi = 255;
    while (lo < 255 && (n += hist[lo]) <= total / 200) lo++;
    for (n = 0; hi > 0 && (n += hist[hi]) <= total / 200;) hi--;
    if (hi - lo < 16) return;
    float c = fminf(3.0f, 255.0f / (hi - lo));
    adj.contrast = (int)((c - 1) * 100);
    adj.bright = clampi((int)(((128 - lo) * c - 128) / 2.55f), -100, 100);
}
