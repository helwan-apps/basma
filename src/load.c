/* opening files, and decoding the next picture ahead of time */
#include <sys/wait.h>
#include <unistd.h>
#include "app.h"

int run(char *const argv[]) {
    pid_t p = fork();
    if (p < 0) return 0;
    if (!p) {
        if (!freopen("/dev/null", "w", stdout)) _exit(127);   /* keep the helper quiet */
        execvp(argv[0], argv);
        _exit(127);
    }
    int st;
    return waitpid(p, &st, 0) == p && WIFEXITED(st) && !WEXITSTATUS(st);
}

/* SDL_image cannot read HEIC, and AVIF only on some builds: convert with libheif */
static SDL_Surface *load_heif(const char *path) {
    const char *dir = getenv("XDG_RUNTIME_DIR");
    char tmp[4096], out[4200], in[4200];
    snprintf(tmp, sizeof tmp, "%s/basma-heif-XXXXXX", dir ? dir : "/tmp");
    if (!mkdtemp(tmp)) return NULL;
    snprintf(out, sizeof out, "%s/a.png", tmp);
    snprintf(in, sizeof in, "%s%s", *path == '-' ? "./" : "", path);
    char *argv[] = {"heif-convert", in, out, NULL};
    SDL_Surface *s = run(argv) ? IMG_Load(out) : NULL;
    DIR *d = opendir(tmp);   /* a file may hold several pictures */
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char f[4600];
        snprintf(f, sizeof f, "%s/%s", tmp, e->d_name);
        unlink(f);
    }
    if (d) closedir(d);
    rmdir(tmp);
    return s;
}

/* decoded, ARGB8888 and upright; NULL if the file cannot be read */
SDL_Surface *load_image(const char *path) {
    SDL_Surface *l = IMG_Load(path);
    if (!l && (has_ext(path, ".heic") || has_ext(path, ".heif") || has_ext(path, ".avif"))) l = load_heif(path);
    IMG_Animation *a = NULL;   /* IMG_Load refuses animated WebP: take the first frame */
    if (!l && has_ext(path, ".webp") && (a = IMG_LoadAnimation(path)) && a->count) l = a->frames[0];
    SDL_Surface *s = l ? SDL_ConvertSurfaceFormat(l, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
    if (a) IMG_FreeAnimation(a);
    else SDL_FreeSurface(l);
    return s ? oriented(s, path) : NULL;
}

static struct { SDL_Thread *thread; char *path; SDL_Surface *s; struct stat st; SDL_atomic_t done; } pre;

static int decode_next(void *unused) {
    (void)unused;
    pre.s = load_image(pre.path);
    SDL_AtomicSet(&pre.done, 1);
    return 0;
}

void preload_stop(void) {
    if (pre.thread) SDL_WaitThread(pre.thread, NULL);
    SDL_FreeSurface(pre.s);
    SDL_free(pre.path);
    pre.thread = NULL; pre.s = NULL; pre.path = NULL;
}

void preload_start(const char *path) {
    if (pre.path && !strcmp(pre.path, path)) return;
    if (pre.thread && !SDL_AtomicGet(&pre.done)) return;   /* never block for a guess */
    preload_stop();
    if (stat(path, &pre.st) || !(pre.path = SDL_strdup(path))) return;
    SDL_AtomicSet(&pre.done, 0);
    pre.thread = SDL_CreateThread(decode_next, "preload", NULL);
    if (!pre.thread) preload_stop();
}

/* the decoded picture if it is the one wanted and the file has not changed */
SDL_Surface *preload_take(const char *path) {
    struct stat st;
    if (!pre.path || strcmp(pre.path, path)) return NULL;
    if (pre.thread) SDL_WaitThread(pre.thread, NULL);
    pre.thread = NULL;
    SDL_Surface *s = NULL;
    if (!stat(path, &st) && st.st_size == pre.st.st_size && st.st_mtim.tv_sec == pre.st.st_mtim.tv_sec &&
        st.st_mtim.tv_nsec == pre.st.st_mtim.tv_nsec) { s = pre.s; pre.s = NULL; }
    preload_stop();
    return s;
}
