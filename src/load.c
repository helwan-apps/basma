/* SPDX-License-Identifier: GPL-3.0-or-later */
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

/* decoded, ARGB8888 and upright; NULL if the file cannot be read.
   An animation decoded on the way is returned in *anim, so it is not read twice. */
SDL_Surface *load_image(const char *path, IMG_Animation **anim) {
    if (anim) *anim = NULL;
    if (is_heif(path)) return load_heif(path, 0);
    if (has_ext(path, ".svg")) return load_svg(path);
    SDL_Surface *l = IMG_Load(path);
    IMG_Animation *a = NULL;   /* IMG_Load refuses animated WebP: take the first frame */
    if (!l && has_ext(path, ".webp") && (a = IMG_LoadAnimation(path)) && a->count) l = a->frames[0];
    SDL_Surface *s = l ? SDL_ConvertSurfaceFormat(l, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
    if (!a) SDL_FreeSurface(l);
    if (a && anim && s) *anim = a;
    else if (a) IMG_FreeAnimation(a);
    return s ? oriented(s, path) : NULL;
}

/* reading ahead costs one more picture of memory: only when there is plenty */
static int memory_is_plenty(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    char line[128];
    long kb = 0;
    while (f && fgets(line, sizeof line, f))
        if (sscanf(line, "MemAvailable: %ld", &kb) == 1) break;
    if (f) fclose(f);
    return kb > 1536 * 1024;
}

static struct { SDL_Thread *thread; char *path; SDL_Surface *s; IMG_Animation *anim; struct stat st; SDL_atomic_t done; } pre;

static int decode_next(void *unused) {
    (void)unused;
    pre.s = load_image(pre.path, &pre.anim);
    SDL_AtomicSet(&pre.done, 1);
    return 0;
}

void preload_stop(void) {
    if (pre.thread) SDL_WaitThread(pre.thread, NULL);
    SDL_FreeSurface(pre.s);
    SDL_free(pre.path);
    if (pre.anim) IMG_FreeAnimation(pre.anim);
    pre.thread = NULL; pre.s = NULL; pre.path = NULL; pre.anim = NULL;
}

void preload_start(const char *path) {
    if (pre.path && !strcmp(pre.path, path)) return;
    if (pre.thread && !SDL_AtomicGet(&pre.done)) return;   /* never block for a guess */
    preload_stop();
    if (!memory_is_plenty()) return;
    if (stat(path, &pre.st) || !(pre.path = SDL_strdup(path))) return;
    SDL_AtomicSet(&pre.done, 0);
    pre.thread = SDL_CreateThread(decode_next, "preload", NULL);
    if (!pre.thread) preload_stop();
}

/* the decoded picture if it is the one wanted and the file has not changed */
SDL_Surface *preload_take(const char *path, IMG_Animation **anim) {
    *anim = NULL;
    struct stat st;
    if (!pre.path || strcmp(pre.path, path)) return NULL;
    if (pre.thread) SDL_WaitThread(pre.thread, NULL);
    pre.thread = NULL;
    SDL_Surface *s = NULL;
    if (!stat(path, &st) && st.st_size == pre.st.st_size && st.st_mtim.tv_sec == pre.st.st_mtim.tv_sec &&
        st.st_mtim.tv_nsec == pre.st.st_mtim.tv_nsec) { s = pre.s; *anim = pre.anim; pre.s = NULL; pre.anim = NULL; }
    preload_stop();
    return s;
}
