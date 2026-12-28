/* SPDX-License-Identifier: GPL-3.0-or-later */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include "meta.h"

void error(const char *title, const char *msg) {
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, msg, win);
}

int confirm(const char *title, const char *msg, const char *yes) {
    const SDL_MessageBoxButtonData b[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "Cancel"},
        {0, 1, yes}};
    const SDL_MessageBoxData d = {SDL_MESSAGEBOX_WARNING, win, title, msg, 2, b, NULL};
    int hit = 0;
    return !SDL_ShowMessageBox(&d, &hit) && hit == 1;
}

int has_ext(const char *path, const char *ext) {
    const char *d = strrchr(path, '.');
    return d && !strcasecmp(d, ext);
}

/* WebP keeps it in an "EXIF" RIFF chunk, with or without the "Exif\0\0" prefix */
static ExifData *webp_exif(FILE *f) {
    unsigned char h[8];
    ExifData *d = NULL;
    if (fseek(f, 12, SEEK_SET)) return NULL;
    while (!d && fread(h, 1, 8, f) == 8) {
        Uint32 n = h[4] | (Uint32)h[5] << 8 | (Uint32)h[6] << 16 | (Uint32)h[7] << 24;
        if (n > 0x7FFFFFF0u) break;
        if (!memcmp(h, "EXIF", 4)) {
            unsigned char *b = n >= 8 && n <= 1u << 20 ? malloc(n + 6) : NULL;
            if (b && fread(b + 6, 1, n, f) == n) {
                int has = !memcmp(b + 6, "Exif\0\0", 6);
                memcpy(b, "Exif\0\0", 6);
                d = exif_data_new();
                if (d) exif_data_load_data(d, has ? b + 6 : b, has ? n : n + 6);
            }
            free(b);
            break;
        }
        if (fseek(f, (long)(n + (n & 1)), SEEK_CUR)) break;
    }
    return d;
}

/* libexif reads JPEG only: PNG keeps the same data in an eXIf chunk */
ExifData *load_exif(const char *path) {
    if (is_heif(path)) return heif_exif(path);
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    unsigned char h[12];
    if (fread(h, 1, 12, f) == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WEBP", 4)) {
        ExifData *w = webp_exif(f);
        fclose(f);
        return w;
    }
    rewind(f);
    if (fread(h, 1, 8, f) != 8 || memcmp(h, "\x89PNG\r\n\x1a\n", 8)) {
        fclose(f);
        return exif_data_new_from_file(path);
    }
    ExifData *d = NULL;
    while (fread(h, 1, 8, f) == 8) {
        Uint32 n = (Uint32)h[0] << 24 | (Uint32)h[1] << 16 | (Uint32)h[2] << 8 | h[3];
        if (n > 0x7FFFFFFFu || !memcmp(h + 4, "IEND", 4)) break;
        if (!memcmp(h + 4, "eXIf", 4)) {
            unsigned char *b = n && n <= 1u << 20 ? malloc(n + 6) : NULL;
            if (b && fread(b + 6, 1, n, f) == n) {
                memcpy(b, "Exif\0\0", 6);
                d = exif_data_new();
                if (d) exif_data_load_data(d, b, n + 6);
            }
            free(b);
            break;
        }
        if (fseek(f, (long)n + 4, SEEK_CUR)) break;
    }
    fclose(f);
    return d;
}

/* the camera data of meta, made to match the new pixels; NULL if it has none */
static unsigned char *exif_block(const char *meta, int w, int h, unsigned *len) {
    ExifData *d = meta ? load_exif(meta) : NULL;
    if (!d) return NULL;
    unsigned char *out = NULL;
    *len = 0;
    if (d->ifd[EXIF_IFD_0]->count || d->ifd[EXIF_IFD_EXIF]->count || d->ifd[EXIF_IFD_GPS]->count) {
        ExifByteOrder o = exif_data_get_byte_order(d);
        ExifEntry *e = exif_content_get_entry(d->ifd[EXIF_IFD_0], EXIF_TAG_ORIENTATION);
        if (e && e->format == EXIF_FORMAT_SHORT && e->size >= 2) exif_set_short(e->data, o, 1);
        const ExifTag tags[] = {EXIF_TAG_PIXEL_X_DIMENSION, EXIF_TAG_PIXEL_Y_DIMENSION};
        for (int i = 0; i < 2; i++) {
            e = exif_content_get_entry(d->ifd[EXIF_IFD_EXIF], tags[i]);
            if (!e) continue;
            if (e->format == EXIF_FORMAT_SHORT && e->size >= 2) exif_set_short(e->data, o, (ExifShort)(i ? h : w));
            else if (e->format == EXIF_FORMAT_LONG && e->size >= 4) exif_set_long(e->data, o, (ExifLong)(i ? h : w));
        }
        /* the embedded thumbnail still shows the old picture */
        free(d->data);
        d->data = NULL;
        d->size = 0;
        while (d->ifd[EXIF_IFD_1]->count) exif_content_remove_entry(d->ifd[EXIF_IFD_1], d->ifd[EXIF_IFD_1]->entries[0]);
        exif_data_unset_option(d, EXIF_DATA_OPTION_FOLLOW_SPECIFICATION);
        exif_data_save_data(d, &out, len);
    }
    exif_data_unref(d);
    return out;
}

/* JPEG has no transparency: put the picture on white, not on black */
static SDL_Surface *flattened(SDL_Surface *s) {
    SDL_Surface *n = SDL_CreateRGBSurfaceWithFormat(0, s->w, s->h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (!n) return NULL;
    SDL_BlendMode old;
    SDL_GetSurfaceBlendMode(s, &old);
    SDL_SetSurfaceBlendMode(s, SDL_BLENDMODE_BLEND);
    int bad = SDL_FillRect(n, NULL, 0xFFFFFFFFu) || SDL_BlitSurface(s, NULL, n, NULL);
    SDL_SetSurfaceBlendMode(s, old);
    if (bad) { SDL_FreeSurface(n); return NULL; }
    return n;
}

static int encode(SDL_Surface *s, FILE *f, int jpg) {
    SDL_Surface *flat = jpg ? flattened(s) : NULL;
    if (jpg && !flat) return 0;
    SDL_RWops *rw = SDL_RWFromFP(f, SDL_FALSE);
    int ok = rw && !(jpg ? IMG_SaveJPG_RW(flat, rw, 0, quality) : IMG_SavePNG_RW(s, rw, 0));
    if (rw && SDL_RWclose(rw)) ok = 0;
    SDL_FreeSurface(flat);
    return ok;
}

/* encodes aside, then copies to f with EXIF, colour profile and resolution in place */
static int encode_with_meta(SDL_Surface *s, FILE *f, int jpg, const char *meta) {
    unsigned len = 0;
    unsigned char *x = exif_block(meta, s->w, s->h, &len), *buf = NULL;
    Meta m;
    meta_read(meta, &m);
    if (len < 6) { free(x); x = NULL; }
    if (!x && !m.icc && m.xdpi <= 0) return encode(s, f, jpg);
    FILE *t = tmpfile();
    long n = 0;
    int ok = t && encode(s, t, jpg) && !fflush(t) && !fseek(t, 0, SEEK_END) && (n = ftell(t)) > 0;
    if (ok) {
        rewind(t);
        ok = (buf = malloc(n)) && fread(buf, 1, n, t) == (size_t)n && meta_write(f, buf, n, jpg, x, len, &m);
    }
    if (t) fclose(t);
    free(buf);
    free(x);
    meta_free(&m);
    return ok;
}

static int write_fd(SDL_Surface *s, int fd, int jpg, const char *meta) {
    FILE *f = fdopen(fd, "wb");
    if (!f) { close(fd); return 0; }
    int ok = encode_with_meta(s, f, jpg, meta);
    if (fflush(f) || ferror(f) || fsync(fd)) ok = 0;
    if (fclose(f)) ok = 0;
    return ok;
}

/* replaces an existing file only once the new one is complete */
static int write_replace(SDL_Surface *s, const char *path, int jpg, const char *meta) {
    char *real = realpath(path, NULL), tmp[8400];
    struct stat st;
    int r = 0;
    if (real && !stat(real, &st) && S_ISREG(st.st_mode)) {
        const char *slash = strrchr(real, '/');
        int len = snprintf(tmp, sizeof tmp, "%.*s.basma-XXXXXX", (int)(slash - real + 1), real);
        int fd = len > 0 && len < (int)sizeof tmp ? mkstemp(tmp) : -1;
        if (fd >= 0) {
            fchmod(fd, st.st_mode & 0777);
            r = write_fd(s, fd, jpg, meta) && !rename(tmp, real);
            if (!r) unlink(tmp);
        }
    }
    free(real);
    return r;
}

/* fallback: a hidden temp file, which a crash can leave behind */
static int write_named(SDL_Surface *s, const char *path, int jpg, const char *meta) {
    char tmp[8400];
    const char *slash = strrchr(path, '/');
    int len = snprintf(tmp, sizeof tmp, "%.*s.basma-XXXXXX", slash ? (int)(slash - path + 1) : 0, path);
    if (len < 0 || len >= (int)sizeof tmp) return 0;
    int fd = mkstemp(tmp);
    if (fd < 0) return 0;
    mode_t um = umask(0);
    umask(um);
    fchmod(fd, 0666 & ~um);
    int r = write_fd(s, fd, jpg, meta);
    if (r && link(tmp, path)) {   /* some filesystems have no hard links */
        if (errno == EEXIST) r = -1;
        else if (renameat2(AT_FDCWD, tmp, AT_FDCWD, path, RENAME_NOREPLACE)) r = errno == EEXIST ? -1 : 0;
    }
    unlink(tmp);
    return r;
}

/* writes a file that has no name until it is complete, so a crash leaves nothing;
   never replaces an existing file */
int write_new(SDL_Surface *s, const char *path, int jpg, const char *meta) {
    struct stat st;
    if (!lstat(path, &st)) return -1;
    char dir[8400], proc[40];
    const char *slash = strrchr(path, '/');
    int len = snprintf(dir, sizeof dir, "%.*s", slash ? (int)(slash - path + 1) : 1, slash ? path : ".");
    if (len < 0 || len >= (int)sizeof dir) return 0;
    int fd = open(dir, O_TMPFILE | O_WRONLY, 0666);
    if (fd < 0) return write_named(s, path, jpg, meta);   /* not supported here */
    int keep = dup(fd);   /* write_fd closes its descriptor */
    if (keep < 0) { close(fd); return 0; }
    int r = write_fd(s, fd, jpg, meta), err = 0;
    if (r) {
        snprintf(proc, sizeof proc, "/proc/self/fd/%d", keep);
        if (linkat(AT_FDCWD, proc, AT_FDCWD, path, AT_SYMLINK_FOLLOW)) err = errno;
    }
    close(keep);
    if (err == EEXIST) return -1;
    return err ? write_named(s, path, jpg, meta) : r;   /* no /proc or no hard links */
}

static SDL_Surface *rendered(void) {
    SDL_Surface *s = SDL_CreateRGBSurfaceWithFormat(0, orig->w, orig->h, 32, SDL_PIXELFORMAT_ARGB8888);
    if (s) apply(orig, s, &adj);
    return s;
}

/* "name-edited.ext" beside the picture, numbered so it never names an existing file;
   exported as $BASMA_SAVE so no file name is ever parsed by the shell */
static void suggest_name(void) {
    char out[4096], name[256] = "pasted", dir[4096] = ".";
    const char *ext = "png", *home = getenv("HOME");
    int real = nfiles && strcmp(files[cur], pasted);
    if (real) {
        const char *slash = strrchr(files[cur], '/'), *base = slash ? slash + 1 : files[cur];
        const char *dot = strrchr(base, '.');
        snprintf(name, sizeof name - 24, "%.*s", dot && dot != base ? (int)(dot - base) : (int)strlen(base), base);
        strcat(name, "-edited");
        if (slash) snprintf(dir, sizeof dir, "%.*s", slash == files[cur] ? 1 : (int)(slash - files[cur]), files[cur]);
        if (has_ext(base, ".jpg") || has_ext(base, ".jpeg")) ext = "jpg";
    } else if (folder) snprintf(dir, sizeof dir, "%s", folder);
    else if (home) snprintf(dir, sizeof dir, "%s", home);
    char *full = realpath(dir, NULL);
    struct stat st;
    for (int n = 1; n < 1000; n++) {
        char num[8] = "";
        if (n > 1) snprintf(num, sizeof num, "-%d", n);
        int len = snprintf(out, sizeof out, "%s/%s%s.%s", full ? full : dir, name, num, ext);
        if (len < 0 || len >= (int)sizeof out || stat(out, &st)) break;
    }
    free(full);
    setenv("BASMA_SAVE", out, 1);
}

void save_as(void) {
    if (!orig) return;
    if (animated() && !confirm("Animated image", "Only the frame on screen will be saved, without animation.", "Save frame")) return;
    char out[4100];
    suggest_name();
    if (!ask("zenity --file-selection --save --confirm-overwrite --title='Save as (.png / .jpg)' --filename=\"$BASMA_SAVE\"", out, 4096)) return;
    const char *slash = strrchr(out, '/'), *name = slash ? slash + 1 : out;
    const char *d = strrchr(name, '.');
    int added = !d || d == name;   /* no extension typed: save as PNG */
    if (added) strcat(out, ".png");
    if (!has_ext(out, ".png") && !has_ext(out, ".jpg") && !has_ext(out, ".jpeg")) {
        error("Not saved", "Only .png and .jpg can be written");
        return;
    }
    struct stat a, b;
    int exists = !stat(out, &a);
    int original = exists && nfiles && strcmp(files[cur], pasted) && !stat(files[cur], &b) &&
                   a.st_ino == b.st_ino && a.st_dev == b.st_dev;
    if (original) {
        if (!confirm("Replace the original?", "The original picture will be overwritten. This cannot be undone.", "Replace")) return;
    } else if (exists && added) {   /* the file dialog only asked about the name as typed */
        if (!confirm("Replace file?", out, "Replace")) return;
    }
    int jpg = !has_ext(out, ".png");
    if (jpg) {
        char cmd[200], q[16];
        snprintf(cmd, sizeof cmd, "zenity --scale --title='JPEG quality' --min-value=1 --max-value=100 --value=%d", quality);
        if (!ask(cmd, q, sizeof q)) return;
        quality = clampi(atoi(q), 1, 100);
    }
    SDL_Surface *s = rendered();
    const char *meta = nfiles ? files[cur] : NULL;
    int ok = !s ? 0 : exists ? write_replace(s, out, jpg, meta) : write_new(s, out, jpg, meta);
    SDL_FreeSurface(s);
    if (ok == 1) {
        mark_saved(1);
        if (original) load(cur);   /* what is shown is now what is on disk */
        rescan();
    } else if (ok < 0) error("Not saved", "A file with that name appeared meanwhile. Try again.");
    else error("Save failed", "Could not write the file.");
}

char pasted[4096];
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
    if (s) ok = write_fd(s, fd, 0, NULL);
    else close(fd);
    SDL_FreeSurface(s);
    if (!ok || system(getenv("WAYLAND_DISPLAY") ? "wl-copy -t image/png < \"$BASMA_CLIP\""
                      : "xclip -selection clipboard -t image/png -i \"$BASMA_CLIP\""))
        error("Copy failed", "Install wl-clipboard (Wayland) or xclip (X11)");
    unlink(path);
}

/* the pasted picture joins the list after the current one: the folder stays */
void clip_paste(void) {
    static int registered;
    if (batch_running()) { error("Paste", "Wait for the batch to finish, or cancel it with Esc"); return; }
    char path[4096];
    int fd = temp_file(path, sizeof path);
    if (fd < 0) { error("Paste failed", "Cannot create a temporary file"); return; }
    close(fd);
    if (system(getenv("WAYLAND_DISPLAY") ? "wl-paste -t image/png > \"$BASMA_CLIP\""
               : "xclip -selection clipboard -t image/png -o > \"$BASMA_CLIP\"")) {
        unlink(path);
        error("Paste failed", "No image in clipboard, or clipboard tool missing");
        return;
    }
    if (!leave_ok()) { unlink(path); return; }
    int at = nfiles ? cur + 1 : 0;
    add_file(path);
    char *added = files[nfiles - 1];
    memmove(files + at + 1, files + at, (nfiles - 1 - at) * sizeof *files);
    files[at] = added;
    if (!load(at)) {
        SDL_free(added);
        memmove(files + at, files + at + 1, (--nfiles - at) * sizeof *files);
        unlink(path);
        error("Paste failed", "The clipboard does not hold a readable image");
        return;
    }
    for (int i = 0; i < nfiles; i++)   /* an earlier paste leaves the list */
        if (i != cur && !strcmp(files[i], pasted)) {
            SDL_free(files[i]);
            memmove(files + i, files + i + 1, (--nfiles - i) * sizeof *files);
            if (i < cur) cur--;
            break;
        }
    drop_pasted();
    memcpy(pasted, path, sizeof pasted);
    if (!registered) { atexit(drop_pasted); registered = 1; }
    mark_saved(0);
}
