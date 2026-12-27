/* thumbnails, sliders, EXIF info and crop selection */
#include "app.h"
#define CACHE 64
#define PW 260
static struct { char *path; SDL_Texture *t; int w, h; struct timespec mtime; off_t size; } cache[CACHE];
static int next, drag = -1, selecting;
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

static int thumb(const char *path) {
    struct stat st = {0};
    stat(path, &st);
    int i = 0;
    while (i < CACHE && !(cache[i].path && !strcmp(cache[i].path, path))) i++;
    if (i < CACHE && cache[i].size == st.st_size && cache[i].mtime.tv_sec == st.st_mtim.tv_sec &&
        cache[i].mtime.tv_nsec == st.st_mtim.tv_nsec) return i;
    if (i == CACHE) { i = next; next = (next + 1) % CACHE; }
    SDL_free(cache[i].path);
    SDL_DestroyTexture(cache[i].t);
    cache[i].path = SDL_strdup(path);
    cache[i].t = NULL;
    cache[i].w = cache[i].h = 0;
    cache[i].mtime = st.st_mtim;
    cache[i].size = st.st_size;
    /* prefer the small preview inside the EXIF data; skip very large files without one */
    SDL_Surface *l = NULL;
    ExifData *d = exif_data_new_from_file(path);
    if (d && d->data && d->size) l = IMG_Load_RW(SDL_RWFromMem(d->data, d->size), 1);
    if (d) exif_data_unref(d);
    if (!l && st.st_size <= 8 << 20) l = IMG_Load(path);
    SDL_Surface *s = l ? SDL_ConvertSurfaceFormat(l, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
    SDL_FreeSurface(l);
    if (s) {
        float k = fminf((STRIP - 8.0f) / s->w, (STRIP - 8.0f) / s->h);
        s = take(s, scaled(s, SDL_max(1, (int)(s->w * k)), SDL_max(1, (int)(s->h * k))));
        s = oriented(s, path);
        cache[i].t = SDL_CreateTextureFromSurface(ren, s);
        cache[i].w = s->w;
        cache[i].h = s->h;
        SDL_FreeSurface(s);
    }
    return i;
}

static int first_thumb(int W) { return clampi(cur - W / STRIP / 2, 0, SDL_max(0, nfiles - W / STRIP)); }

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
    const char *dot = strrchr(files[cur], '.');
    snprintf(lines[0], sizeof lines[0], "File: %.1f KB   Format: %s", st.st_size / 1024.0, dot ? dot + 1 : "?");
    nlines = 1;
    ExifData *d = exif_data_new_from_file(files[cur]);
    if (d) { exif_data_foreach_content(d, exif_line, NULL); exif_data_unref(d); }
    if (nlines == 1) strcpy(lines[nlines++], "No EXIF data");
    info_gen = gen;
}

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
        int top = H - BAR - STRIP, first = first_thumb(W);
        fill(0, top, W, STRIP, 16, 16, 20, 255);
        for (int i = first, x = 0; i < nfiles && x < W; i++, x += STRIP) {
            int c = thumb(files[i]);
            SDL_Rect r = {x + (STRIP - cache[c].w) / 2, top + (STRIP - cache[c].h) / 2, cache[c].w, cache[c].h};
            if (i == cur) fill(x, top, STRIP, STRIP, 43, 95, 217, 255);
            if (cache[c].t) SDL_RenderCopy(ren, cache[c].t, NULL, &r);
            else fill(x + 8, top + 8, STRIP - 16, STRIP - 16, 90, 90, 100, 255);
        }
    }
}

static void slide_to(int x, int W) {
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
    if (e->type == SDL_MOUSEBUTTONUP && (drag >= 0 || selecting)) { drag = -1; selecting = 0; return 1; }
    if (e->type == SDL_MOUSEMOTION) {
        if (drag >= 0) { slide_to(e->motion.x, W); return 1; }
        if (selecting && orig) { select_to(e->motion.x, e->motion.y); return 1; }
        return 0;
    }
    if (e->type != SDL_MOUSEBUTTONDOWN || e->button.button != SDL_BUTTON_LEFT) return 0;
    int x = e->button.x, y = e->button.y;
    if (menu_open) return 0;   /* the More menu gets the click first */
    if (y >= H - BAR) return 0;   /* toolbar */
    if (thumbs_on() && y >= view_h()) {
        int i = first_thumb(W) + x / STRIP;
        if (i < nfiles && i != cur && leave_ok() && !load(i)) error("Cannot open image", files[i]);
        return 1;
    }
    if (sliders && x >= W - PW && y < 190) {
        int i = clampi((y - 10) / 45, 0, 3);
        if (!history_push_adj()) return 1;
        if (x >= W - 34) { *values[i] = 0; update_texture(); }
        else { drag = i; slide_to(x, W); }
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
