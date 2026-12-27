#include "app.h"

int is_image(const char *n) {
    const char *ext[] = {".png", ".jpg", ".jpeg", ".bmp", ".gif", ".webp", ".tif", ".tiff", ".ppm", ".tga"};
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
    files[nfiles++] = SDL_strdup(p);
}

int cmp(const void *a, const void *b) { return strcasecmp(*(char *const *)a, *(char *const *)b); }

void add_dir(const char *dir) {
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
    if (S_ISDIR(st.st_mode)) { add_dir(p); return; }
    char dir[4096], full[8192];
    const char *slash = strrchr(p, '/');
    const char *name = slash ? slash + 1 : p;
    if (strlen(p) >= sizeof dir) return;
    if (slash == p) strcpy(dir, "/");
    else if (slash) snprintf(dir, sizeof dir, "%.*s", (int)(slash - p), p);
    else strcpy(dir, ".");
    add_dir(dir);
    snprintf(full, sizeof full, "%s%s%s", dir, dir[strlen(dir) - 1] == '/' ? "" : "/", name);
    for (int i = 0; i < nfiles; i++)
        if (!strcmp(files[i], full)) { cur = i; return; }
    add_file(p);
    cur = nfiles - 1;
}

