/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <unistd.h>
#include <errno.h>
#include <unistd.h>
#include <poll.h>
#include "app.h"

/* waits for the dialog while the window keeps repainting */
int ask(const char *cmd, char *out, int size) {
    if (quick) { quick = 0; update_texture(); }   /* the key release goes to the dialog */
    FILE *p = popen(cmd, "r");
    if (!p) return 0;
    struct pollfd pf = {fileno(p), POLLIN, 0};
    size_t n = 0;
    int cut = 0, quit = 0;
    /* read everything: a path may contain newlines, only the last one is zenity's */
    for (;;) {
        int ready = poll(&pf, 1, 30);
        if (ready > 0) {
            char buf[512];
            ssize_t got = read(pf.fd, buf, sizeof buf);
            if (got < 0 && errno == EINTR) continue;
            if (got <= 0) break;
            size_t room = size - 1 - n, take = (size_t)got < room ? (size_t)got : room;
            memcpy(out + n, buf, take);
            n += take;
            if (take < (size_t)got) cut = 1;
            continue;
        }
        if (ready < 0 && errno != EINTR) break;
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) quit = 1;
            if (e.type == SDL_DROPFILE) SDL_free(e.drop.file);
        }
        draw();
    }
    out[n] = 0;
    int rc = pclose(p);
    if (quit) SDL_PushEvent(&(SDL_Event){.type = SDL_QUIT});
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
int ask_size(int *w, int *h) {
    char out[64];
    if (!ask("zenity --forms --title=Resize --text='Leave one side empty to keep aspect ratio' "
             "--add-entry=Width --add-entry=Height", out, sizeof out)) return 0;
    char *bar = strchr(out, '|');
    *w = clampi(atoi(out), 0, 20000);
    *h = bar ? clampi(atoi(bar + 1), 0, 20000) : 0;
    return 1;
}

/* turns the request into the exact output size, then checks the limits */
int final_size(const SDL_Surface *s, int *w, int *h) {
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
