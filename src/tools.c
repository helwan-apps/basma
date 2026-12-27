#include <unistd.h>
#include "app.h"

int ask(const char *cmd, char *out, int size) {
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    /* read everything: a path may contain newlines, only the last one is zenity's */
    size_t n = fread(out, 1, size - 1, p);
    out[n] = 0;
    int cut = fgetc(p) != EOF;
    int rc = pclose(p);
    if (cut || !n || out[n - 1] != '\n') return 0;   /* too long: never use a cut path */
    out[n - 1] = 0;
    return !rc && *out;
}

/* these never free the input and return NULL on failure */
SDL_Surface *cropped(SDL_Surface *s, SDL_Rect r) {
    SDL_Surface *n = SDL_CreateRGBSurfaceWithFormat(0, r.w, r.h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!n) return NULL;
    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_NONE);
    if (SDL_BlitSurface(s, &r, n, NULL)) { SDL_FreeSurface(n); return NULL; }
    return n;
}

static SDL_Surface *stretch(SDL_Surface *s, int w, int h) {
    SDL_Surface *n = SDL_CreateRGBSurfaceWithFormat(0, w, h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (n && SDL_SoftStretchLinear(s, NULL, n, NULL)) { SDL_FreeSurface(n); n = NULL; }
    return n;
}

/* halve in steps first, so large reductions stay smooth */
SDL_Surface *scaled(SDL_Surface *s, int w, int h) {
    SDL_Surface *src = s;
    while (src->w / 2 >= w && src->h / 2 >= h) {
        SDL_Surface *half = stretch(src, src->w / 2, src->h / 2);
        if (src != s) SDL_FreeSurface(src);
        if (!half) return NULL;
        src = half;
    }
    SDL_Surface *n = stretch(src, w, h);
    if (src != s) SDL_FreeSurface(src);
    return n;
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

/* turns the request into the exact output size, then checks the limits */
static int final_size(const SDL_Surface *s, int *w, int *h) {
    double fw = *w, fh = *h;
    if (!*w && !*h) { fw = s->w; fh = s->h; }
    else if (!*w) fw = SDL_max(1.0, floor((double)s->w * *h / s->h));
    else if (!*h) fh = SDL_max(1.0, floor((double)s->h * *w / s->w));
    if (fw > 20000 || fh > 20000 || fw * fh > 100e6) return 0;
    *w = (int)fw;
    *h = (int)fh;
    return 1;
}

void resize_dialog(void) {
    int w, h;
    if (!orig || !ask_size(&w, &h) || (!w && !h)) return;
    if (!final_size(orig, &w, &h)) { error("Resize", "Result is too large (max 20000 px per side, 100 MP)"); return; }
    commit(scaled(orig, w, h));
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
            SDL_Surface *c = cropped(s, (SDL_Rect){(s->w - cw) / 2, (s->h - ch) / 2, SDL_max(1, cw), SDL_max(1, ch)});
            SDL_FreeSurface(s);
            if (!(s = c)) { failed++; continue; }
        }
        if (w || h) {
            int ow = w, oh = h;
            SDL_Surface *r2 = final_size(s, &ow, &oh) ? scaled(s, ow, oh) : NULL;
            SDL_FreeSurface(s);
            if (!(s = r2)) { failed++; continue; }
        }
        apply(s, s, &adj);
        const char *name = strrchr(files[i], '/');
        name = name ? name + 1 : files[i];
        const char *dot = strrchr(name, '.');
        int len = dot ? (int)(dot - name) : (int)strlen(name);
        int jpg = dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"));
        int n = 0, r;
        if (strlen(dir) + len + 16 >= sizeof out) { failed++; SDL_FreeSurface(s); continue; }
        do {
            if (n) snprintf(out, sizeof out, "%s/%.*s_%d.%s", dir, len, name, n, jpg ? "jpg" : "png");
            else snprintf(out, sizeof out, "%s/%.*s.%s", dir, len, name, jpg ? "jpg" : "png");
        } while ((r = write_new(s, out, jpg)) < 0 && ++n < 10000);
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
    int full = (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) != 0;
    if (save) {
        /* write a copy, then swap it in: the old settings survive a crash */
        char *real = realpath(path, NULL);   /* keep a symlinked config a symlink */
        const char *to = real ? real : path;
        char tmp[4200];
        struct stat st;
        int len = snprintf(tmp, sizeof tmp, "%s.XXXXXX", to);
        int fd = len > 0 && len < (int)sizeof tmp ? mkstemp(tmp) : -1;
        FILE *f = fd < 0 ? NULL : fdopen(fd, "w");
        if (f) {
            fchmod(fd, stat(to, &st) ? 0644 : st.st_mode & 0777);
            int ok = fprintf(f, "%d %d %d %d\n", full, slide_secs, thumbs, quality) > 0;
            if (fflush(f) || fsync(fd)) ok = 0;
            if (fclose(f)) ok = 0;
            if (!ok || rename(tmp, to)) unlink(tmp);
        } else if (fd >= 0) { close(fd); unlink(tmp); }
        free(real);
    } else {
        FILE *f = fopen(path, "r");
        if (!f) return;
        /* clamp even after a partial read: fscanf keeps the values it got */
        int got = fscanf(f, "%d %d %d %d", &full, &slide_secs, &thumbs, &quality);
        slide_secs = clampi(slide_secs, 1, 60);
        quality = clampi(quality, 1, 100);
        thumbs = !!thumbs;
        if (got == 4 && full) SDL_SetWindowFullscreen(win, SDL_WINDOW_FULLSCREEN_DESKTOP);
        fclose(f);
    }
}
