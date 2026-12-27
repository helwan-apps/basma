#include "app.h"

void update_texture(void) {
    if (!tex) return;
    if (compare) SDL_UpdateTexture(tex, NULL, prev->pixels, prev->pitch);
    else { apply(prev, work, &adj); SDL_UpdateTexture(tex, NULL, work->pixels, work->pitch); }
}

/* rebuild preview and texture after load / rotate / flip */
void rebuild(void) {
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
    if (!n) return s;
    for (int y = 0; y < h; y++) {
        const Uint32 *p = (const Uint32 *)((Uint8 *)s->pixels + y * s->pitch);
        for (int x = 0; x < w; x++) {
            int dx = op == 0 ? h - 1 - y : op == 1 ? y : op == 2 ? w - 1 - x : x;
            int dy = op == 0 ? x : op == 1 ? w - 1 - x : op == 2 ? y : h - 1 - y;
            ((Uint32 *)((Uint8 *)n->pixels + dy * n->pitch))[dx] = p[x];
        }
    }
    SDL_FreeSurface(s);
    return n;
}

SDL_Surface *oriented(SDL_Surface *s, const char *path) {
    ExifData *d = exif_data_new_from_file(path);
    if (!d) return s;
    ExifEntry *e = exif_content_get_entry(d->ifd[EXIF_IFD_0], EXIF_TAG_ORIENTATION);
    int o = e ? exif_get_short(e->data, exif_data_get_byte_order(d)) : 1;
    exif_data_unref(d);
    if (o == 2 || o == 5 || o == 7) s = rotated(s, 2);
    if (o == 3) s = rotated(rotated(s, 0), 0);
    if (o == 4) s = rotated(s, 3);
    if (o == 6 || o == 7) s = rotated(s, 0);
    if (o == 8 || o == 5) s = rotated(s, 1);
    return s;
}

void transform(int op) {
    if (!orig) return;
    orig = rotated(orig, op);
    rebuild();
}

int gen;

void load(int i) {
    SDL_FreeSurface(orig); orig = NULL;
    adj = (Adjust){0};
    fit = 1; panx = pany = 0;
    history_clear();
    gen++;
    cropping = 0;
    if (nfiles) {
        cur = (i % nfiles + nfiles) % nfiles;
        SDL_Surface *s = IMG_Load(files[cur]);
        if (s) { orig = SDL_ConvertSurfaceFormat(s, SDL_PIXELFORMAT_ARGB8888, 0); SDL_FreeSurface(s); }
        if (orig) orig = oriented(orig, files[cur]);
        else error("Cannot open image", IMG_GetError());
    }
    rebuild();
}

