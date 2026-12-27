#define _GNU_SOURCE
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
    if (rw && SDL_RWclose(rw)) ok = 0;
    if (fflush(f) || ferror(f) || fsync(fd)) ok = 0;
    if (fclose(f)) ok = 0;
    return ok;
}

/* fallback: a hidden temp file, which a crash can leave behind */
static int write_named(SDL_Surface *s, const char *path, int jpg) {
    char tmp[8400];
    const char *slash = strrchr(path, '/');
    int len = snprintf(tmp, sizeof tmp, "%.*s.basma-XXXXXX", slash ? (int)(slash - path + 1) : 0, path);
    if (len < 0 || len >= (int)sizeof tmp) return 0;
    int fd = mkstemp(tmp);
    if (fd < 0) return 0;
    mode_t um = umask(0);
    umask(um);
    fchmod(fd, 0666 & ~um);
    int r = write_fd(s, fd, jpg);
    if (r && link(tmp, path)) {   /* some filesystems have no hard links */
        if (errno == EEXIST) r = -1;
        else if (renameat2(AT_FDCWD, tmp, AT_FDCWD, path, RENAME_NOREPLACE)) r = errno == EEXIST ? -1 : 0;
    }
    unlink(tmp);
    return r;
}

/* writes a file that has no name until it is complete, so a crash leaves nothing;
   never replaces an existing file */
int write_new(SDL_Surface *s, const char *path, int jpg) {
    struct stat st;
    if (!lstat(path, &st)) return -1;
    char dir[8400], proc[40];
    const char *slash = strrchr(path, '/');
    int len = snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - path + 1) : 1, slash ? path : ".");
    if (len < 0 || len >= (int)sizeof dir) return 0;
    int fd = open(dir, O_TMPFILE | O_WRONLY, 0666);
    if (fd < 0) return write_named(s, path, jpg);   /* not supported here */
    int keep = dup(fd);   /* write_fd closes its descriptor */
    if (keep < 0) { close(fd); return 0; }
    int r = write_fd(s, fd, jpg), err = 0;
    if (r) {
        snprintf(proc, sizeof proc, "/proc/self/fd/%d", keep);
        if (linkat(AT_FDCWD, proc, AT_FDCWD, path, AT_SYMLINK_FOLLOW)) err = errno;
    }
    close(keep);
    if (err == EEXIST) return -1;
    return err ? write_named(s, path, jpg) : r;   /* no /proc or no hard links */
}

static SDL_Surface *rendered(void) {
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, orig->w, orig->h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (s) apply(orig, s, &adj);
    return s;
}

void save_as(void) {
    if (!orig) return;
    char out[4096];
    if (!ask("zenity --file-selection --save --title='Save as (.png / .jpg)'", out, sizeof out)) return;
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
    int ok = s ? write_new(s, out, jpg) : 0;
    SDL_FreeSurface(s);
    if (ok == 1) mark_saved(1);
    else if (ok < 0) error("Not saved", "That file already exists. Basma never replaces files: choose a new name.");
    else error("Save failed", "Could not write the file.");
}

static char pasted[4096];
static void drop_pasted(void) { if (*pasted) unlink(pasted); }

/* private, uniquely named file (0600); exported as $BASMA_CLIP for the shell */
static int temp_file(char *path, int size) {
    const char *dir = getenv("XDG_RUNTIME_DIR");
    int len = snprintf(path, size, "%s/basma-clip-XXXXXX", dir ? dir : "/tmp");
    if (len < 0 || len >= size) return -1;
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
    if (!open_checked(path, 1)) { unlink(path); return; }
    drop_pasted();
    memcpy(pasted, path, sizeof pasted);
    if (!registered) { atexit(drop_pasted); registered = 1; }
    mark_saved(0);
}
