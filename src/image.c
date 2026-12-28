/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"

static int stale;
int orient, quick;
static SDL_Surface *qprev, *qwork;
static SDL_Texture *qtex;
static int use_quick;
#define QUICK 1600   /* longest side of the image shown while a value is changing */

/* many changes before a redraw cost one recalculation */
void update_texture(void) { stale = 1; }

/* the shown pixels changed: the small copy is out of date */
void preview_changed(void) {
    SDL_DestroyTexture(qtex);
    SDL_FreeSurface(qprev);
    SDL_FreeSurface(qwork);
    qtex = NULL; qprev = qwork = NULL;
    use_quick = 0;
    stale = 1;
    smooth_drop();
}

static int make_quick(void) {
    if (qtex) return 1;
    int big = SDL_max(prev->w, prev->h);
    if (big <= QUICK) return 0;
    int w = SDL_max(1, (int)((double)prev->w * QUICK / big)), h = SDL_max(1, (int)((double)prev->h * QUICK / big));
    qprev = scaled(prev, w, h);
    qwork = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    qtex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (!qprev || !qwork || !qtex) { preview_changed(); return 0; }
    SDL_SetTextureBlendMode(qtex, SDL_BLENDMODE_BLEND);
    return 1;
}

SDL_Texture *shown_texture(void) { return use_quick ? qtex : tex; }

const SDL_Surface *shown_surface(void) {
    if (use_quick) return NULL;
    if (compare || !memcmp(&adj, &(Adjust){0}, sizeof adj)) return prev;
    return work;
}

void flush_texture(void) {
    if (!stale) return;
    if (!tex) { stale = 0; return; }
    use_quick = quick && !compare && make_quick();
    stale = 0;
    smooth_drop();
    if (compare) SDL_UpdateTexture(tex, NULL, prev->pixels, prev->pitch);
    else if (use_quick) { apply(qprev, qwork, &adj); SDL_UpdateTexture(qtex, NULL, qwork->pixels, qwork->pitch); }
    else if (!memcmp(&adj, &(Adjust){0}, sizeof adj)) {
        SDL_FreeSurface(work);
        work = NULL;
        SDL_UpdateTexture(tex, NULL, prev->pixels, prev->pitch);
    } else {
        if (!work) work = SDL_CreateRGBSurfaceWithFormat(0, prev->w, prev->h, 32, SDL_PIXELFORMAT_ARGB8888);
        if (!work) return;
        apply(prev, work, &adj);
        SDL_UpdateTexture(tex, NULL, work->pixels, work->pitch);
    }
}

void preview_free(Preview *p) {
    SDL_DestroyTexture(p->tex);
    SDL_FreeSurface(p->prev);
    SDL_FreeSurface(p->work);
    *p = (Preview){0};
}

/* build everything first, so a failure leaves the shown image as it is */
int preview_make(SDL_Surface *src, Preview *p) {
    *p = (Preview){0};
    float k = fminf(1.0f, (float)maxtex / SDL_max(src->w, src->h));
    int w = SDL_max(1, (int)(src->w * k)), h = SDL_max(1, (int)(src->h * k));
    p->tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
    if (w == src->w && h == src->h && src->format->format == SDL_PIXELFORMAT_ARGB8888) {
        p->prev = src;   /* same pixels: share them instead of copying */
        src->refcount++;
    } else if (src->format->format == SDL_PIXELFORMAT_ARGB8888) {
        p->prev = scaled(src, w, h);   /* larger than a texture: shrink smoothly */
        if (p->prev) SDL_SetSurfaceBlendMode(p->prev, SDL_BLENDMODE_NONE);
    } else {
        p->prev = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
        if (p->prev && SDL_BlitScaled(src, NULL, p->prev, NULL)) { SDL_FreeSurface(p->prev); p->prev = NULL; }
    }
    if (!p->prev || !p->tex) {
        preview_free(p);
        return 0;
    }
    SDL_SetTextureBlendMode(p->tex, SDL_BLENDMODE_BLEND);
    return 1;
}

int transparent;

int see_through(const SDL_Surface *s) {
    for (int y = 0; y < s->h; y++) {
        const Uint32 *p = (const Uint32 *)((const Uint8 *)s->pixels + y * s->pitch);
        for (int x = 0; x < s->w; x++)
            if (p[x] >> 24 != 255) return 1;
    }
    return 0;
}

void preview_use(Preview *p) {
    cropping = 0;   /* a selection belongs to the previous pixels */
    SDL_DestroyTexture(tex);
    SDL_FreeSurface(prev);
    SDL_FreeSurface(work);
    tex = p->tex; prev = p->prev; work = p->work;
    transparent = see_through(prev);
    preview_changed();
}

/* op: 0 = right, 1 = left, 2 = mirror, 3 = flip vertical. Frees s on success. */
SDL_Surface *rotated(SDL_Surface *s, int op) {
    int w = s->w, h = s->h;
    SDL_Surface *n = SDL_CreateRGBSurfaceWithFormat(0, op < 2 ? h : w, op < 2 ? w : h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!n) return NULL;
    for (int y = 0; y < h; y++) {
        const Uint32 *p = (const Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
        for (int x = 0; x < w; x++) {
            int dx = op == 0 ? h - 1 - y : op == 1 ? y : op == 2 ? w - 1 - x : x;
            int dy = op == 0 ? x : op == 1 ? w - 1 - x : op == 2 ? y : h - 1 - y;
            ((Uint32 *)((Uint8 *)n->pixels + dy * n->pitch))[dx] = p[x];
        }
    }
    return n;
}

/* swap in a result, or keep the old surface if the step failed */
SDL_Surface *take(SDL_Surface *old, SDL_Surface *next) {
    if (!next) return old;
    SDL_FreeSurface(old);
    return next;
}

int orientation(const char *path) {
    if (is_heif(path)) return 1;   /* libheif has already turned the picture */
    ExifData *d = load_exif(path);
    if (!d) return 1;
    ExifEntry *e = exif_content_get_entry(d->ifd[EXIF_IFD_0], EXIF_TAG_ORIENTATION);
    int o = 1;
    /* a damaged file can declare any type and size: read only a real SHORT */
    if (e && e->data && e->size >= 2 && e->format == EXIF_FORMAT_SHORT && e->components >= 1)
        o = exif_get_short(e->data, exif_data_get_byte_order(d));
    exif_data_unref(d);
    return o;
}

SDL_Surface *orient_by(SDL_Surface *s, int o) {
    if (o == 2 || o == 5 || o == 7) s = take(s, rotated(s, 2));
    if (o == 3) { s = take(s, rotated(s, 0)); s = take(s, rotated(s, 0)); }
    if (o == 4) s = take(s, rotated(s, 3));
    if (o == 6 || o == 7) s = take(s, rotated(s, 0));
    if (o == 8 || o == 5) s = take(s, rotated(s, 1));
    return s;
}

SDL_Surface *oriented(SDL_Surface *s, const char *path) { return orient_by(s, orientation(path)); }

void transform(int op) {
    if (!orig) return;
    int r = orient & 3, m = orient >> 2;
    if (!commit(rotated(orig, op))) return;
    if (op == 0) r = (r + 1) % 4;
    else if (op == 1) r = (r + 3) % 4;
    else { r = ((op == 2 ? 4 : 6) - r) % 4; m ^= 1; }
    orient = r | m << 2;
}

int gen, skipped_files;

int load(int i) {
    if (!nfiles) return 0;
    i = (i % nfiles + nfiles) % nfiles;
    IMG_Animation *a;
    SDL_Surface *s = preload_take(files[i], &a);
    if (!s) s = load_image(files[i], &a);
    if (!s) return 0;   /* nothing has been released yet */
    Preview p;
    if (!preview_make(s, &p)) { SDL_FreeSurface(s); if (a) IMG_FreeAnimation(a); return 0; }
    cur = i;
    skipped_files = 0;
    SDL_FreeSurface(orig);
    orig = s;
    history_clear();
    gen++;
    adj = (Adjust){0};
    orient = 0;
    strip_off = 0;
    fit = 1; panx = pany = 0;
    preview_use(&p);
    anim_load(files[i], a);
    return 1;
}

/* nothing left to show */
void close_image(void) {
    cur = 0;
    anim_load("", NULL);
    history_clear();
    preview_changed();
    SDL_DestroyTexture(tex);
    SDL_FreeSurface(orig); SDL_FreeSurface(prev); SDL_FreeSurface(work);
    tex = NULL; orig = prev = work = NULL;
    adj = (Adjust){0};
    cropping = slide = orient = 0;
}

/* next or previous image, skipping files that do not open */
void step(int d) {
    rescan();
    if (nfiles < 2) return;
    int skipped = 0;
    skipped_files = 0;
    for (int k = 1; k < nfiles; k++) {
        if (load(cur + d * k)) break;
        skipped++;
    }
    skipped_files = skipped;   /* shown in the title: no popup on every pass */
    if (nfiles > 1) preload_start(files[((cur + d) % nfiles + nfiles) % nfiles]);
}

/* the old list comes back if nothing in the new one opens */
int open_checked(const char *path) {
    char **old = files, *old_folder = folder;
    int n = nfiles, c = cur;
    files = NULL;
    folder = NULL;
    nfiles = cur = 0;
    open_path(path);
    int ok = load(cur);
    struct stat st;
    if (!ok && !stat(path, &st) && S_ISDIR(st.st_mode))
        for (int i = 1; !ok && i < nfiles; i++) ok = load(i);
    char **drop = ok ? old : files;
    for (int i = 0; i < (ok ? n : nfiles); i++) SDL_free(drop[i]);
    free(drop);
    SDL_free(ok ? old_folder : folder);
    if (!ok) {
        files = old; nfiles = n; cur = c; folder = old_folder;
        error("Cannot open image", path);
    }
    return ok;
}
