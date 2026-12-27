#include "app.h"

int ask(const char *cmd, char *out, int size) {
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    if (!fgets(out, size, p)) out[0] = 0;
    int rc = pclose(p);
    out[strcspn(out, "\n")] = 0;
    return !rc && *out;
}

SDL_Surface *cropped(SDL_Surface *s, SDL_Rect r) {
    SDL_Surface *n = SDL_CreateRGBSurfaceWithFormat(0, r.w, r.h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!n) return s;
    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
    SDL_BlitSurface(s, &r, n, NULL);
    SDL_FreeSurface(s);
    return n;
}

static SDL_Surface *stretch(SDL_Surface *s, int w, int h) {
    SDL_Surface *n = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!n) return s;
    SDL_SoftStretchLinear(s, NULL, n, NULL);
    SDL_FreeSurface(s);
    return n;
}

/* halve in steps first, so large reductions stay smooth */
SDL_Surface *scaled(SDL_Surface *s, int w, int h) {
    while (s->w / 2 >= w && s->h / 2 >= h) {
        int before = s->w;
        s = stretch(s, s->w / 2, s->h / 2);
        if (s->w == before) break;
    }
    return stretch(s, w, h);
}

/* "W|H": one empty field keeps the aspect ratio; both empty keeps the size */
static int ask_size(int *w, int *h) {
    char out[64];
    if (!ask("zenity --forms --title=Resize --text='Leave one side empty to keep aspect ratio' "
             "--add-entry=Width --add-entry=Height", out, sizeof out)) return 0;
    char *bar = strchr(out, '|');
    *w = clampi(atoi(out), 0, 20000);
    *h = bar ? clampi(atoi(bar + 1), 0, 20000) : 0;
    return 1;
}

/* limits apply to the final size, including the side derived from the ratio */
static int size_ok(const SDL_Surface *s, int w, int h) {
    if (!w && !h) return 1;
    double fw = w ? w : (double)s->w * h / s->h, fh = h ? h : (double)s->h * w / s->w;
    return fw <= 20000 && fh <= 20000 && fw * fh <= 100e6;
}

static SDL_Surface *resized(SDL_Surface *s, int w, int h) {
    if (!w && !h) return s;
    if (!w) w = SDL_max(1, (int)((double)s->w * h / s->h));
    if (!h) h = SDL_max(1, (int)((double)s->h * w / s->w));
    return scaled(s, w, h);
}

void resize_dialog(void) {
    int w, h;
    if (!orig || !ask_size(&w, &h) || (!w && !h)) return;
    if (!size_ok(orig, w, h)) { error("Resize", "Result is too large (max 20000 px per side, 100 MP)"); return; }
    history_push();
    orig = resized(orig, w, h);
    rebuild();
}

/* applies colour sliders, crop ratio (centred) and size to every listed image */
void batch(void) {
    char dir[4096], out[8300];
    int w = 0, h = 0, done = 0, failed = 0;
    if (!nfiles || !ask("zenity --file-selection --directory --title='Batch output folder'", dir, sizeof dir)) return;
    if (!ask_size(&w, &h)) return;
    static const float ratios[] = {0, 1, 16.0f / 9, 4.0f / 3};
    for (int i = 0; i < nfiles; i++) {
        SDL_Surface *l = IMG_Load(files[i]);
        SDL_Surface *s = l ? SDL_ConvertSurfaceFormat(l, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
        SDL_FreeSurface(l);
        if (!s) { failed++; continue; }
        s = oriented(s, files[i]);
        float k = ratios[ratio];
        if (k > 0) {
            int cw = SDL_min(s->w, (int)(s->h * k)), ch = SDL_min(s->h, (int)(s->w / k));
            s = cropped(s, (SDL_Rect){(s->w - cw) / 2, (s->h - ch) / 2, SDL_max(1, cw), SDL_max(1, ch)});
        }
        if (!size_ok(s, w, h)) { SDL_FreeSurface(s); failed++; continue; }
        s = resized(s, w, h);
        apply(s, s, &adj);
        const char *name = strrchr(files[i], '/');
        name = name ? name + 1 : files[i];
        const char *dot = strrchr(name, '.');
        int len = dot ? (int)(dot - name) : (int)strlen(name);
        int jpg = dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"));
        int n = 0, r;
        do {
            if (n++) snprintf(out, sizeof out, "%s/%.*s_%d.%s", dir, len, name, n, jpg ? "jpg" : "png");
            else snprintf(out, sizeof out, "%s/%.*s.%s", dir, len, name, jpg ? "jpg" : "png");
        } while ((r = write_new(s, out, jpg)) < 0 && n < 10000);
        if (r == 1) done++;
        else failed++;
        SDL_FreeSurface(s);
    }
    snprintf(out, sizeof out, "Saved: %d\nFailed: %d", done, failed);
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Batch", out, win);
}

void settings(int save) {
    const char *home = getenv("HOME");
    if (!home) return;
    char path[4096];
    snprintf(path, sizeof path, "%s/.config", home);
    if (save) mkdir(path, 0700);
    snprintf(path, sizeof path, "%s/.config/basma.conf", home);
    FILE *f = fopen(path, save ? "w" : "r");
    if (!f) return;
    int full = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
    if (save) fprintf(f, "%d %d %d %d\n", full, slide_secs, thumbs, quality);
    else if (fscanf(f, "%d %d %d %d", &full, &slide_secs, &thumbs, &quality) == 4) {
        slide_secs = clampi(slide_secs, 1, 60);
        quality = clampi(quality, 1, 100);
        if (full) SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
    }
    fclose(f);
}
