#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "app.h"

void error(const char *title, const char *msg) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, msg, win);
}

static int write_fd(SDL_Surface *s, int fd, int jpg) {
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); return 0; }
    SDL_RWops *rw = SDL_RWFromFP(f, SDL_FALSE);
    int ok = rw && !(jpg ? IMG_SaveJPG_RW(s, rw, 0, quality) : IMG_SavePNG_RW(s, rw, 0));
    if (rw) SDL_RWclose(rw);
    if (fclose(f)) ok = 0;
    return ok;
}

int write_new(SDL_Surface *s, const char *path, int jpg) {
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return errno == EEXIST ? -1 : 0;
    int ok = write_fd(s, fd, jpg);
    if (!ok) unlink(path);
    return ok;
}

/* replace a file the user confirmed, only if it is still the same file */
static int write_over(SDL_Surface *s, const char *path, int jpg, const struct stat *seen) {
    char tmp[4200];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", path);
    int fd = mkstemp(tmp);
    if (fd < 0) return 0;
    fchmod(fd, seen->st_mode & 0777);
    struct stat now;
    int ok = write_fd(s, fd, jpg) && !lstat(path, &now) && now.st_ino == seen->st_ino &&
             now.st_dev == seen->st_dev && now.st_size == seen->st_size &&
             now.st_mtim.tv_sec == seen->st_mtim.tv_sec && now.st_mtim.tv_nsec == seen->st_mtim.tv_nsec &&
             !rename(tmp, path);
    if (!ok) unlink(tmp);
    return ok;
}

static SDL_Surface *rendered(void) {
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, orig->w, orig->h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (s) apply(orig, s, &adj);
    return s;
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
    struct stat seen;
    int existed = !lstat(out, &seen);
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
    SDL_Surface *s = rendered();
    int jpg = strcasecmp(d, ".png") != 0;
    int ok = s ? (existed ? write_over(s, out, jpg, &seen) : write_new(s, out, jpg)) : 0;
    SDL_FreeSurface(s);
    if (ok == 1) mark_saved(1);
    else error("Save failed", "Could not write the file, or it changed while saving. Try another name.");
}

static char pasted[4096];
static void drop_pasted(void) { if (*pasted) unlink(pasted); }

/* private, uniquely named file (0600); exported as $BASMA_CLIP for the shell */
static int temp_file(char *path, int size) {
    const char *dir = getenv("XDG_RUNTIME_DIR");
    snprintf(path, size, "%s/basma-clip-XXXXXX", dir ? dir : "/tmp");
    int fd = mkstemp(path);
    if (fd >= 0) setenv("BASMA_CLIP", path, 1);
    return fd;
}

void clip_copy(void) {
    char path[4096];
    if (!orig) return;
    int fd = temp_file(path, sizeof path);
    if (fd < 0) { error("Copy failed", "Cannot create a temporary file"); return; }
    SDL_Surface *s = rendered();
    int ok = 0;
    if (s) ok = write_fd(s, fd, 0);
    else close(fd);
    SDL_FreeSurface(s);
    if (!ok || system(getenv("WAYLAND_DISPLAY") ? "wl-copy -t image/png < \"$BASMA_CLIP\""
                      : "xclip -selection clipboard -t image/png -i \"$BASMA_CLIP\""))
        error("Copy failed", "Install wl-clipboard (Wayland) or xclip (X11)");
    unlink(path);
}

void clip_paste(void) {
    static int registered;
    char path[4096];
    if (!leave_ok()) return;
    int fd = temp_file(path, sizeof path);
    if (fd < 0) { error("Paste failed", "Cannot create a temporary file"); return; }
    close(fd);
    if (system(getenv("WAYLAND_DISPLAY") ? "wl-paste -t image/png > \"$BASMA_CLIP\""
               : "xclip -selection clipboard -t image/png -o > \"$BASMA_CLIP\"")) {
        unlink(path);
        error("Paste failed", "No image in clipboard, or clipboard tool missing");
        return;
    }
    drop_pasted();
    snprintf(pasted, sizeof pasted, "%s", path);
    if (!registered) { atexit(drop_pasted); registered = 1; }
    for (int i = 0; i < nfiles; i++) SDL_free(files[i]);
    nfiles = 0;
    add_file(pasted);
    load(0);
    mark_saved(0);
}
