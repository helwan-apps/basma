/* SPDX-License-Identifier: GPL-3.0-or-later */
/* thumbnails, sliders, EXIF info and crop selection */
#include "app.h"
#define CACHE 128   /* more than fits across an 8K-wide strip */
#define PW 260
static struct { char *path; SDL_Texture *t; int w, h, fails, holes; Uint32 retry_at; struct timespec mtime; off_t size; } cache[CACHE];
static int next, drag = -1, drag_rev, selecting;
static float ax, ay;
static SDL_Rect sel;

static void text(const char *s, int x, int y) {
    SDL_Surface *f = font ? TTF_RenderUTF8_Blended(font, s, (SDL_Color){235, 235, 235, 255}) : NULL;
    if (!f) return;
    SDL_Texture *t = SDL_CreateTextureFromSurface(ren, f);
    SDL_Rect r = {x, y, f->w, f->h};
    SDL_RenderCopy(ren, t, NULL, &r);
    SDL_DestroyTexture(t);
    SDL_FreeSurface(f);
}

static void fill(int x, int y, int w, int h, int r, int g, int b, int a) {
    SDL_Rect q = {x, y, w, h};
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, r, g, b, a);
    SDL_RenderFillRect(ren, &q);
}

/* light squares behind the picture, so transparent parts can be seen */
void checker(SDL_FRect a, int w, int h) {
    enum { T = 192 };   /* one tile of 16 x 16 squares, made once */
    static SDL_Texture *tile;
    if (!tile) {
        static Uint32 px[T * T];
        for (int i = 0; i < T * T; i++) px[i] = (i % T / 12 + i / T / 12) & 1 ? 0xFF969696u : 0xFFC8C8C8u;
        tile = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STATIC, T, T);
        if (!tile) return;
        SDL_UpdateTexture(tile, NULL, px, T * 4);
    }
    int x0 = SDL_max(0, (int)ceilf(a.x)), y0 = SDL_max(0, (int)ceilf(a.y));
    int x1 = SDL_min(w, (int)(a.x + a.w)), y1 = SDL_min(h, (int)(a.y + a.h));
    for (int y = y0; y < y1; y += T)
        for (int x = x0; x < x1; x += T) {
            SDL_Rect from = {0, 0, SDL_min(T, x1 - x), SDL_min(T, y1 - y)}, to = {x, y, from.w, from.h};
            SDL_RenderCopy(ren, tile, &from, &to);
        }
}

/* one background decode at a time; the worker touches surfaces only, never the renderer */
static struct { SDL_Thread *thread; SDL_atomic_t done; char *path; SDL_Surface *s; struct timespec mtime; off_t size; } job;

static int decode(void *unused) {
    (void)unused;
    /* prefer the small preview inside the EXIF data */
    SDL_Surface *l = NULL;
    ExifData *d = exif_data_new_from_file(job.path);
    if (d && d->data && d->size) l = IMG_Load_RW(SDL_RWFromMem(d->data, d->size), 1);
    if (d) exif_data_unref(d);
    int upright = !l;   /* load_image turns the picture itself */
    if (!l && is_heif(job.path)) l = load_heif(job.path, 1);
    if (!l) l = load_image(job.path, NULL);
    SDL_Surface *s = l ? SDL_ConvertSurfaceFormat(l, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
    SDL_FreeSurface(l);
    if (s) {
        float k = fminf((STRIP - 8.0f) / s->w, (STRIP - 8.0f) / s->h);
        SDL_Surface *small = scaled(s, SDL_max(1, (int)(s->w * k)), SDL_max(1, (int)(s->h * k)));
        SDL_FreeSurface(s);   /* never hand the full image on as a thumbnail */
        s = small && !upright ? oriented(small, job.path) : small;
    }
    job.s = s;
    SDL_AtomicSet(&job.done, 1);
    SDL_PushEvent(&(SDL_Event){.type = SDL_USEREVENT});   /* redraw */
    return 0;
}

static int find(const char *path) {
    int i = 0;
    while (i < CACHE && !(cache[i].path && !strcmp(cache[i].path, path))) i++;
    return i;
}

/* try again later, waiting longer each time: 1 s up to about a minute */
static void failed(int i) {
    cache[i].retry_at = SDL_GetTicks() + (1000u << SDL_min(cache[i].fails, 6));
    cache[i].fails++;
}

/* moves a finished decode into the cache */
static void collect(void) {
    if (!job.thread || !SDL_AtomicGet(&job.done)) return;
    SDL_WaitThread(job.thread, NULL);
    job.thread = NULL;
    int i = find(job.path);   /* the entry may have been reused meanwhile */
    /* drop a result made for an older version of the file */
    if (i < CACHE && cache[i].size == job.size && cache[i].mtime.tv_sec == job.mtime.tv_sec &&
        cache[i].mtime.tv_nsec == job.mtime.tv_nsec) {
        cache[i].t = job.s ? SDL_CreateTextureFromSurface(ren, job.s) : NULL;
        if (cache[i].t) { cache[i].w = job.s->w; cache[i].h = job.s->h; cache[i].holes = see_through(job.s); }
        else failed(i);
    }
    SDL_FreeSurface(job.s);
    SDL_free(job.path);
}

void thumbs_stop(void) {
    if (!job.thread) return;
    SDL_WaitThread(job.thread, NULL);
    job.thread = NULL;
    SDL_FreeSurface(job.s);
    SDL_free(job.path);
}

/* returns the cache slot at once; the picture arrives in a later frame */
static int thumb(const char *path) {
    struct stat st = {0};
    stat(path, &st);
    int i = find(path);
    if (i == CACHE || cache[i].size != st.st_size || cache[i].mtime.tv_sec != st.st_mtim.tv_sec ||
        cache[i].mtime.tv_nsec != st.st_mtim.tv_nsec) {
        if (i == CACHE) { i = next; next = (next + 1) % CACHE; }
        SDL_free(cache[i].path);
        SDL_DestroyTexture(cache[i].t);
        cache[i].path = SDL_strdup(path);
        cache[i].t = NULL;
        cache[i].w = cache[i].h = cache[i].fails = 0;
        cache[i].mtime = st.st_mtim;
        cache[i].size = st.st_size;
    }
    /* a failure may be temporary (memory), so it is never final */
    if (!cache[i].t && (!cache[i].fails || SDL_TICKS_PASSED(SDL_GetTicks(), cache[i].retry_at)) && !job.thread && (job.path = SDL_strdup(path))) {
        job.s = NULL;
        job.mtime = st.st_mtim;
        job.size = st.st_size;
        SDL_AtomicSet(&job.done, 0);
        job.thread = SDL_CreateThread(decode, "thumb", NULL);
        if (!job.thread) { SDL_free(job.path); failed(i); }
    }
    return i;
}

int strip_off, help;   /* strip_off: thumbnails scrolled away from the current one */
int thumb_first(int W) { return clampi(cur - W / STRIP / 2 + strip_off, 0, SDL_max(0, nfiles - W / STRIP)); }

void thumb_scroll(int d) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    int first = clampi(thumb_first(W) + d, 0, SDL_max(0, nfiles - W / STRIP));
    strip_off = first - (cur - W / STRIP / 2);
}

static char lines[12][220];
static int nlines, info_gen = -1;

static void exif_line(ExifContent *c, void *unused) {
    (void)unused;
    for (unsigned i = 0; i < c->count && nlines < 12; i++) {
        ExifEntry *e = c->entries[i];
        ExifTag t = e->tag;
        if (t != EXIF_TAG_MAKE && t != EXIF_TAG_MODEL && t != EXIF_TAG_DATE_TIME_ORIGINAL &&
            t != EXIF_TAG_EXPOSURE_TIME && t != EXIF_TAG_FNUMBER && t != EXIF_TAG_ISO_SPEED_RATINGS &&
            t != EXIF_TAG_FOCAL_LENGTH) continue;
        char v[128];
        exif_entry_get_value(e, v, sizeof v);
        snprintf(lines[nlines++], sizeof lines[0], "%s: %s", exif_tag_get_name_in_ifd(t, exif_content_get_ifd(c)), v);
    }
}

/* reads the disk once per loaded image */
static void read_info(void) {
    struct stat st = {0};
    stat(files[cur], &st);
    const char *slash = strrchr(files[cur], '/');   /* a folder name may have a dot */
    const char *dot = strrchr(slash ? slash : files[cur], '.');
    snprintf(lines[0], sizeof lines[0], "File: %.1f KB   Format: %s", st.st_size / 1024.0, dot ? dot + 1 : "?");
    nlines = 1;
    ExifData *d = load_exif(files[cur]);
    if (d) { exif_data_foreach_content(d, exif_line, NULL); exif_data_unref(d); }
    if (nlines == 1) strcpy(lines[nlines++], "No EXIF data");
    info_gen = gen;
}

static void help_panel(int W);
static int *values[] = {&adj.bright, &adj.contrast, &adj.sat, &adj.gamma};
static const char *names[] = {"Brightness", "Contrast", "Saturation", "Gamma"};
static const int lo[] = {-100, -90, -100, -80}, hi[] = {100, 200, 200, 200};

void overlays(void) {
    int W, H;
    char s[4200];
    SDL_GetRendererOutputSize(ren, &W, &H);
    if (cropping && orig) {
        static const char *r[] = {"Free", "1:1", "16:9", "4:3"};
        SDL_FRect im = img_rect();
        SDL_FRect q = {im.x + sel.x * zoom, im.y + sel.y * zoom, sel.w * zoom, sel.h * zoom};
        SDL_SetRenderDrawColor(ren, 255, 212, 92, 255);
        if (sel.w > 0) SDL_RenderDrawRectF(ren, &q);
        snprintf(s, sizeof s, "Crop %s  %dx%d | T: ratio  Enter: apply  Esc: cancel", r[ratio], sel.w, sel.h);
        fill(0, 0, W, 24, 0, 0, 0, 180);
        text(s, 8, 4);
    } else sel = (SDL_Rect){0};
    if (info && orig && nfiles) {
        if (info_gen != gen) read_info();
        fill(6, 30, 340, 36 + nlines * 20, 0, 0, 0, 190);
        snprintf(s, sizeof s, "Size: %dx%d", orig->w, orig->h);
        text(s, 14, 38);
        for (int i = 0; i < nlines; i++) text(lines[i], 14, 58 + i * 20);
    }
    if (sliders) {
        fill(W - PW, 0, PW, 190, 0, 0, 0, 190);
        for (int i = 0; i < 4; i++) {
            int y = 10 + i * 45;
            snprintf(s, sizeof s, "%s %+d", names[i], *values[i]);
            text(s, W - PW + 12, y);
            fill(W - PW + 12, y + 26, 200, 4, 110, 110, 120, 255);
            fill(W - PW + 8 + 200 * (*values[i] - lo[i]) / (hi[i] - lo[i]), y + 20, 8, 16, 255, 212, 92, 255);
            fill(W - 34, y + 18, 24, 22, 66, 66, 78, 255);
            text("0", W - 26, y + 20);
        }
    }
    if (thumbs_on()) {
        int top = H - BAR - STRIP, first = thumb_first(W);
        fill(0, top, W, STRIP, 16, 16, 20, 255);
        collect();
        for (int i = first, x = 0; i < nfiles && x < W; i++, x += STRIP) {
            int c = thumb(files[i]);
            if (i == cur) fill(x, top, STRIP, STRIP, 43, 95, 217, 255);
            SDL_Rect r = {x + (STRIP - cache[c].w) / 2, top + (STRIP - cache[c].h) / 2, cache[c].w, cache[c].h};
            if (cache[c].t) {
                if (cache[c].holes) checker((SDL_FRect){r.x, r.y, r.w, r.h}, W, H);
                SDL_RenderCopy(ren, cache[c].t, NULL, &r);
            }
            else fill(x + 8, top + 8, STRIP - 16, STRIP - 16, 90, 90, 100, 255);
        }
    }
    if (batch_running()) {
        int at, total;
        batch_progress(&at, &total);
        int y = view_h() - 34;
        fill(0, y, W, 34, 0, 0, 0, 210);
        fill(0, y + 30, total ? W * at / total : 0, 4, 255, 212, 92, 255);
        snprintf(s, sizeof s, "Batch: image %d of %d  |  Esc: cancel", at + 1, total);
        text(s, 10, y + 7);
    }
    if (help) help_panel(W);
}

static void help_panel(int W) {
    static const char *h[] = {
        "Left / Right: previous / next      F11: fullscreen",
        "+  -  wheel: zoom      F: fit      1: actual size",
        "A: auto enhance      0: reset colours",
        "B C S G: brightness, contrast, saturation, gamma",
        "   (hold Shift to decrease)",
        "M: grayscale      P: sepia      I: invert",
        "R / Shift+R: rotate      H / V: flip",
        "X: crop      T: ratio      Enter: apply",
        "L: resize      K: batch      W: save as      O: open",
        "E: sliders      D: info      N: thumbnails",
        "Tab (hold): compare with original",
        "Ctrl+Z / Ctrl+Y: undo / redo",
        "Ctrl+C / Ctrl+V: copy / paste      Del: trash",
        "Space: slideshow      [ ]: its speed",
        "Esc: close panel or mode, then quit      Q: quit",
        "F1: this help (any key or click closes it)"};
    int n = sizeof h / sizeof *h, w = SDL_min(W, 430);
    fill((W - w) / 2, 10, w, n * 20 + 16, 0, 0, 0, 225);
    for (int i = 0; i < n; i++) text(h[i], (W - w) / 2 + 12, 18 + i * 20);
}

static void slide_to(int x, int W) {
    quick = 1;
    float k = fminf(1, fmaxf(0, (x - (W - PW + 12)) / 200.0f));
    *values[drag] = lo[drag] + (int)lroundf(k * (hi[drag] - lo[drag]));
    update_texture();
}

static void select_to(int mx, int my) {
    static const float ratios[] = {0, 1, 16.0f / 9, 4.0f / 3};
    SDL_FRect im = img_rect();
    float x = fminf(orig->w, fmaxf(0, (mx - im.x) / zoom)), y = fminf(orig->h, fmaxf(0, (my - im.y) / zoom));
    float w = fabsf(x - ax), h = fabsf(y - ay), r = ratios[ratio];
    if (r > 0) {
        h = w / r;
        float room = y < ay ? ay : orig->h - ay;
        if (h > room) { h = room; w = h * r; }
    }
    sel = (SDL_Rect){(int)(x < ax ? ax - w : ax), (int)(y < ay ? ay - h : ay), (int)w, (int)h};
}

void crop_apply(void) {
    if (!orig) return;
    SDL_Rect whole = {0, 0, orig->w, orig->h};
    if (!SDL_IntersectRect(&sel, &whole, &sel)) return;
    cropping = 0;
    fit = 1;
    commit(cropped(orig, sel));
}

/* returns 1 when a panel consumed the event */
int mouse(const SDL_Event *e) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    if (e->type == SDL_MOUSEBUTTONUP && (drag >= 0 || selecting)) {
        drag = -1; selecting = 0; quick = 0; update_texture(); return 1;
    }
    if (e->type == SDL_MOUSEMOTION) {
        /* a load, save or undo ended the undo step this drag belongs to */
        if (drag >= 0 && (!dirty() || drag_rev != history_rev())) { drag = -1; quick = 0; update_texture(); }
        if (drag >= 0) { slide_to(e->motion.x, W); return 1; }
        if (selecting && orig) { select_to(e->motion.x, e->motion.y); return 1; }
        return 0;
    }
    if (e->type != SDL_MOUSEBUTTONDOWN || e->button.button != SDL_BUTTON_LEFT) return 0;
    int x = e->button.x, y = e->button.y;
    if (menu_open) return 0;   /* the More menu gets the click first */
    if (y >= H - BAR) return 0;   /* toolbar */
    if (thumbs_on() && y >= view_h()) {
        int i = thumb_first(W) + x / STRIP;
        if (i < nfiles && i != cur && leave_ok() && !load(i)) error("Cannot open image", files[i]);
        return 1;
    }
    if (sliders && x >= W - PW && y < 190) {
        int i = clampi((y - 10) / 45, 0, 3);
        int row = y - 10 - i * 45;   /* the label is above, the controls below */
        if (row < 18 || row >= 40) return 1;
        if (x >= W - 34) {
            if (*values[i] && history_push_adj()) { *values[i] = 0; update_texture(); }
        } else if (x >= W - PW + 4 && x < W - PW + 220 && history_push_adj()) { drag = i; drag_rev = history_rev(); slide_to(x, W); }
        return 1;
    }
    if (cropping && orig) {
        SDL_FRect im = img_rect();
        ax = fminf(orig->w, fmaxf(0, (x - im.x) / zoom));
        ay = fminf(orig->h, fmaxf(0, (y - im.y) / zoom));
        sel = (SDL_Rect){0};
        selecting = 1;
        return 1;
    }
    return 0;
}
