#include "app.h"

void error(const char *title, const char *msg) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, msg, win);
}

static int write_image(const char *path) {
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, orig->w, orig->h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!s) return 0;
    apply(orig, s, &adj);
    const char *d = strrchr(path, '.');
    int rc = d && (!strcasecmp(d, ".jpg") || !strcasecmp(d, ".jpeg")) ? IMG_SaveJPG(s, path, quality) : IMG_SavePNG(s, path);
    SDL_FreeSurface(s);
    return !rc;
}

void save_as(void) {
    if (!orig) return;
    FILE *p = popen("zenity --file-selection --save --confirm-overwrite --title='Save as (.png / .jpg)'", "r");
    if (!p) return;
    char out[4096] = "";
    if (!fgets(out, sizeof out, p)) out[0] = 0;
    pclose(p);
    out[strcspn(out, "\n")] = 0;
    if (!*out) return;
    const char *d = strrchr(out, '.');
    if (!d || (strcasecmp(d, ".png") && strcasecmp(d, ".jpg") && strcasecmp(d, ".jpeg"))) {
        error("Not saved", "End the file name with .png or .jpg");
        return;
    }
    struct stat a, b;
    if (nfiles && !stat(out, &a) && !stat(files[cur], &b) && a.st_ino == b.st_ino && a.st_dev == b.st_dev) {
        error("Not saved", "That is the original file. Choose another name.");
        return;
    }
    d = strrchr(out, '.');
    if (strcasecmp(d, ".png")) {
        char cmd[200], q[16];
        snprintf(cmd, sizeof cmd, "zenity --scale --title='JPEG quality' --min-value=1 --max-value=100 --value=%d", quality);
        if (!ask(cmd, q, sizeof q)) return;
        quality = clampi(atoi(q), 1, 100);
    }
    if (!write_image(out)) error("Save failed", IMG_GetError());
}

static const char *clip_file(void) {
    static char f[4096];
    const char *dir = getenv("XDG_RUNTIME_DIR");
    snprintf(f, sizeof f, "%s/basma-clip.png", dir ? dir : "/tmp");
    setenv("BASMA_CLIP", f, 1);
    return f;
}

void clip_copy(void) {
    if (!orig || !write_image(clip_file())) return;
    if (system(getenv("WAYLAND_DISPLAY") ? "wl-copy -t image/png < \"$BASMA_CLIP\""
               : "xclip -selection clipboard -t image/png -i \"$BASMA_CLIP\""))
        error("Copy failed", "Install wl-clipboard (Wayland) or xclip (X11)");
}

void clip_paste(void) {
    const char *f = clip_file();
    if (system(getenv("WAYLAND_DISPLAY") ? "wl-paste -t image/png > \"$BASMA_CLIP\""
               : "xclip -selection clipboard -t image/png -o > \"$BASMA_CLIP\"")) {
        error("Paste failed", "No image in clipboard, or clipboard tool missing");
        return;
    }
    open_path(f);
    /* show only the pasted image, not the rest of the runtime folder */
    for (int i = 0; i < nfiles; i++) SDL_free(files[i]);
    nfiles = 0;
    add_file(f);
    load(0);
}
