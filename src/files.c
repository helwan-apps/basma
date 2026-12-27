/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <ctype.h>
#include "app.h"
char *folder;   /* the folder the list came from, NULL for a hand-picked list */

int is_image(const char *n) {
    const char *ext[] = {".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp", ".tif", ".tiff", ".ppm", ".tga", ".svg", ".avif", ".heic", ".heif"};
    const char *d = strrchr(n, '.');
    if (d)
        for (size_t i = 0; i < sizeof ext / sizeof *ext; i++)
            if (!strcasecmp(d, ext[i])) return 1;
    return 0;
}

void add_file(const char *p) {
    char **t = realloc(files, (nfiles + 1) * sizeof *files);
    if (!t) exit(1);
    files = t;
    if (!(files[nfiles] = SDL_strdup(p))) exit(1);   /* as above: never list a NULL name */
    nfiles++;
}

/* img2 before img10: digit runs compare by value, letters ignore case */
static int natural(const char *a, const char *b) {
    const char *x = a, *y = b;
    while (*x && *y) {
        if (isdigit((unsigned char)*x) && isdigit((unsigned char)*y)) {
            while (*x == '0') x++;
            while (*y == '0') y++;
            size_t n = strspn(x, "0123456789"), m = strspn(y, "0123456789");
            if (n != m) return n < m ? -1 : 1;
            int r = strncmp(x, y, n);
            if (r) return r;
            x += n; y += m;
        } else {
            int r = tolower((unsigned char)*x) - tolower((unsigned char)*y);
            if (r) return r;
            x++; y++;
        }
    }
    return *x ? 1 : *y ? -1 : strcmp(a, b);
}

static int cmp(const void *a, const void *b) { return natural(*(char *const *)a, *(char *const *)b); }

void sort_files(void) { if (nfiles) qsort(files, nfiles, sizeof *files, cmp); }

static void add_dir(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return;
    int start = nfiles;
    struct dirent *e;
    char path[4096];
    while ((e = readdir(d)))
        if (is_image(e->d_name)) {
            int len = snprintf(path, sizeof path, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", e->d_name);
            /* skip folders, pipes and the like that carry an image extension */
            struct stat st;
            if (len > 0 && len < (int)sizeof path && !stat(path, &st) && S_ISREG(st.st_mode)) add_file(path);
        }
    closedir(d);
    if (nfiles > start) qsort(files + start, nfiles - start, sizeof *files, cmp);
}

/* a single file also loads its folder, so arrows work right away */
void open_path(const char *p) {
    struct stat st;
    for (int i = 0; i < nfiles; i++) SDL_free(files[i]);
    nfiles = cur = 0;
    if (stat(p, &st)) return;
    SDL_free(folder);
    folder = NULL;
    if (S_ISDIR(st.st_mode)) { folder = SDL_strdup(p); add_dir(p); return; }
    char dir[4096], full[8192];
    const char *slash = strrchr(p, '/');
    const char *name = slash ? slash + 1 : p;
    if (strlen(p) >= sizeof dir) return;
    if (slash == p) strcpy(dir, "/");
    else if (slash) snprintf(dir, sizeof dir, "%.*s", (int)(slash - p), p);
    else strcpy(dir, ".");
    folder = SDL_strdup(dir);
    add_dir(dir);
    snprintf(full, sizeof full, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
    for (int i = 0; i < nfiles; i++)
        if (!strcmp(files[i], full)) { cur = i; return; }
    add_file(p);
    cur = nfiles - 1;
}


/* the shown file stays listed, even if it was deleted, until you leave it */
void rescan(void) {
    if (!folder || !nfiles || !strcmp(files[cur], pasted)) return;
    DIR *d = opendir(folder);
    if (!d) return;
    closedir(d);
    char *keep = SDL_strdup(files[cur]);
    if (!keep) return;
    for (int i = 0; i < nfiles; i++) SDL_free(files[i]);
    nfiles = 0;
    add_dir(folder);
    int i = 0;
    while (i < nfiles && strcmp(files[i], keep)) i++;
    if (i == nfiles) {
        add_file(keep);
        sort_files();
        for (i = 0; i < nfiles && strcmp(files[i], keep); i++) {}
    }
    cur = i;
    SDL_free(keep);
}
