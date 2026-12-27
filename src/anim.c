/* SPDX-License-Identifier: GPL-3.0-or-later */
/* GIF and WebP animation: plays while the picture is unedited */
#include "app.h"

static IMG_Animation *an;
static int frame;
static Uint32 due;

int animated(void) { return an != NULL; }

static Uint32 delay(int i) { return an->delays[i] > 10 ? (Uint32)an->delays[i] : 100; }

void anim_load(const char *path, IMG_Animation *ready) {
    if (an) IMG_FreeAnimation(an);
    an = ready;
    if (!an && !has_ext(path, ".gif") && !has_ext(path, ".webp")) return;
    if (!an) an = IMG_LoadAnimation(path);
    if (an && an->count < 2) { IMG_FreeAnimation(an); an = NULL; }
    if (!an) return;
    int o = orientation(path);
    for (int i = 0; o > 1 && i < an->count; i++) {
        /* rotating works on 32-bit pixels only */
        SDL_Surface *f = SDL_ConvertSurfaceFormat(an->frames[i], SDL_PIXELFORMAT_ARGB8888, 0);
        if (!f) { IMG_FreeAnimation(an); an = NULL; return; }   /* show it still */
        SDL_FreeSurface(an->frames[i]);
        an->frames[i] = orient_by(f, o);
    }
    transparent = 1;   /* a later frame may have holes */
    frame = 0;
    due = SDL_GetTicks() + delay(0);
}

/* an edit freezes the frame on screen: that frame is what gets edited */
int anim_tick(void) {
    if (!an || !orig || dirty() || cropping || compare || orient || orig->w != an->frames[0]->w || orig->h != an->frames[0]->h) return -1;
    Uint32 now = SDL_GetTicks();
    if (!SDL_TICKS_PASSED(now, due)) return (int)(due - now);
    frame = (frame + 1) % an->count;
    due = now + delay(frame);
    SDL_Surface *s = SDL_ConvertSurfaceFormat(an->frames[frame], SDL_PIXELFORMAT_ARGB8888, 0);
    if (s) {
        SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
        SDL_FreeSurface(orig);
        orig = s;
        SDL_BlitScaled(s, NULL, prev, NULL);
        preview_changed();
    }
    return (int)delay(frame);
}
