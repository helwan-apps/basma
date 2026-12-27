#include "app.h"

static int stale;

/* many changes before a redraw cost one recalculation */
void update_texture(void) { stale = 1; }

void flush_texture(void) {
    if (!stale) return;
    stale = 0;
    if (!tex) return;
    if (compare) SDL_UpdateTexture(tex, NULL, prev->pixels, prev->pitch);
    else { apply(prev, work, &adj); SDL_UpdateTexture(tex, NULL, work->pixels, work->pitch); }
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
    p->prev = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    p->work = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    p->tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    SDL_SetSurfaceBlendMode(src, SDL_BLENDMODE_NONE);
    if (!p->prev || !p->work || !p->tex || SDL_BlitScaled(src, NULL, p->prev, NULL)) {
        preview_free(p);
        return 0;
    }
    SDL_SetTextureBlendMode(p->tex, SDL_BLENDMODE_BLEND);
    return 1;
}

void preview_use(Preview *p) {
    cropping = 0;   /* a selection belongs to the previous pixels */
    SDL_DestroyTexture(tex);
    SDL_FreeSurface(prev);
    SDL_FreeSurface(work);
    tex = p->tex; prev = p->prev; work = p->work;
    update_texture();
}

/* for undo and redo, where orig has already changed */
void rebuild(void) {
    Preview p = {0};
    int ok = orig && preview_make(orig, &p);
    preview_use(&p);   /* on failure: empty view rather than stale pixels */
    if (orig && !ok) error("Preview failed", "Not enough memory to show the image. It can still be saved.");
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

SDL_Surface *oriented(SDL_Surface *s, const char *path) {
    ExifData *d = exif_data_new_from_file(path);
    if (!d) return s;
    ExifEntry *e = exif_content_get_entry(d->ifd[EXIF_IFD_0], EXIF_TAG_ORIENTATION);
    int o = 1;
    /* a damaged file can declare any type and size: read only a real SHORT */
    if (e && e->data && e->size >= 2 && e->format == EXIF_FORMAT_SHORT && e->components >= 1)
        o = exif_get_short(e->data, exif_data_get_byte_order(d));
    exif_data_unref(d);
    if (o == 2 || o == 5 || o == 7) s = take(s, rotated(s, 2));
    if (o == 3) { s = take(s, rotated(s, 0)); s = take(s, rotated(s, 0)); }
    if (o == 4) s = take(s, rotated(s, 3));
    if (o == 6 || o == 7) s = take(s, rotated(s, 0));
    if (o == 8 || o == 5) s = take(s, rotated(s, 1));
    return s;
}

void transform(int op) {
    if (orig) commit(rotated(orig, op));
}

int gen;

int load(int i) {
    if (!nfiles) return 0;
    i = (i % nfiles + nfiles) % nfiles;
    SDL_Surface *l = IMG_Load(files[i]);
    SDL_Surface *s = l ? SDL_ConvertSurfaceFormat(l, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
    SDL_FreeSurface(l);
    if (!s) return 0;   /* nothing has been released yet */
    s = oriented(s, files[i]);
    Preview p;
    if (!preview_make(s, &p)) { SDL_FreeSurface(s); return 0; }
    cur = i;
    SDL_FreeSurface(orig);
    orig = s;
    history_clear();
    gen++;
    adj = (Adjust){0};
    fit = 1; panx = pany = 0;
    preview_use(&p);
    return 1;
}

/* next or previous image, skipping files that do not open */
void step(int d) {
    int skipped = 0;
    for (int k = 1; k <= nfiles; k++) {
        if (load(cur + d * k)) break;
        skipped++;
    }
    if (skipped) {
        char msg[80];
        snprintf(msg, sizeof msg, "%d file(s) could not be opened and were skipped", skipped);
        error("Cannot open image", msg);
    }
}

/* the old list comes back if nothing in the new one opens */
int open_checked(const char *path, int single) {
    char **old = files;
    int n = nfiles, c = cur;
    files = NULL;
    nfiles = cur = 0;
    if (single) add_file(path);
    else open_path(path);
    int ok = load(cur);
    struct stat st;
    if (!ok && !stat(path, &st) && S_ISDIR(st.st_mode))
        for (int i = 1; !ok && i < nfiles; i++) ok = load(i);
    char **drop = ok ? old : files;
    for (int i = 0; i < (ok ? n : nfiles); i++) SDL_free(drop[i]);
    free(drop);
    if (!ok) {
        files = old; nfiles = n; cur = c;
        error("Cannot open image", path);
    }
    return ok;
}
