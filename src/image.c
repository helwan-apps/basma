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

/* rebuild preview and texture after load / rotate / flip */
void rebuild(void) {
    cropping = 0;   /* a selection belongs to the previous pixels */
    SDL_DestroyTexture(tex); tex = NULL;
    SDL_FreeSurface(prev); SDL_FreeSurface(work); prev = work = NULL;
    if (!orig) return;
    float k = fminf(1.0f, (float)maxtex / SDL_max(orig->w, orig->h));
    int w = SDL_max(1, (int)(orig->w * k)), h = SDL_max(1, (int)(orig->h * k));
    prev = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    work = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!prev || !work) return;
    SDL_SetSurfaceBlendMode(orig, SDL_BLENDMODE_NONE);
    SDL_BlitScaled(orig, NULL, prev, NULL);
    tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, w, h);
    if (tex) SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
    update_texture();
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
    int o = e ? exif_get_short(e->data, exif_data_get_byte_order(d)) : 1;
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
    cur = i;
    SDL_FreeSurface(orig);
    orig = oriented(s, files[cur]);
    history_clear();
    gen++;
    adj = (Adjust){0};
    cropping = 0;
    fit = 1; panx = pany = 0;
    rebuild();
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
