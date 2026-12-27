/* batch processing on its own thread, so the window stays usable */
#include "app.h"

static const float ratios[] = {0, 1, 16.0f / 9, 4.0f / 3};
static struct {
    SDL_Thread *thread;
    SDL_atomic_t at, cancel, finished;
    char **list, dir[4096];
    int n, w, h, ratio, orient, done, failed, skipped;
    Adjust adj;
} job;

static int is_animation(const char *path) {
    if (!has_ext(path, ".gif") && !has_ext(path, ".webp")) return 0;
    IMG_Animation *a = IMG_LoadAnimation(path);
    int yes = a && a->count > 1;
    if (a) IMG_FreeAnimation(a);
    return yes;
}

static int one(const char *path) {
    char out[8300];
    SDL_Surface *l = IMG_Load(path);
    SDL_Surface *s = l ? SDL_ConvertSurfaceFormat(l, SDL_PIXELFORMAT_ARGB8888, 0) : NULL;
    SDL_FreeSurface(l);
    if (!s) return 0;
    s = oriented(s, path);
    /* the same mirroring and rotation as on screen */
    int turns = job.orient & 3;
    if (job.orient >> 2) {
        SDL_Surface *m = rotated(s, 2);
        SDL_FreeSurface(s);
        if (!(s = m)) return 0;
    }
    while (turns--) {
        SDL_Surface *r = rotated(s, 0);
        SDL_FreeSurface(s);
        if (!(s = r)) return 0;
    }
    float k = ratios[job.ratio];
    if (k > 0) {
        int cw = SDL_min(s->w, (int)(s->h * k)), ch = SDL_min(s->h, (int)(s->w / k));
        SDL_Surface *c = cropped(s, (SDL_Rect){(s->w - cw) / 2, (s->h - ch) / 2, SDL_max(1, cw), SDL_max(1, ch)});
        SDL_FreeSurface(s);
        if (!(s = c)) return 0;
    }
    if (job.w || job.h) {
        int ow = job.w, oh = job.h;
        SDL_Surface *r2 = final_size(s, &ow, &oh) ? scaled(s, ow, oh) : NULL;
        SDL_FreeSurface(s);
        if (!(s = r2)) return 0;
    }
    apply(s, s, &job.adj);
    const char *name = strrchr(path, '/');
    name = name ? name + 1 : path;
    const char *dot = strrchr(name, '.');
    int len = dot ? (int)(dot - name) : (int)strlen(name);
    int jpg = has_ext(path, ".jpg") || has_ext(path, ".jpeg");
    int n = 0, r = 0;
    if (strlen(job.dir) + len + 16 < sizeof out)
        do {
            if (n) snprintf(out, sizeof out, "%s/%.*s_%d.%s", job.dir, len, name, n, jpg ? "jpg" : "png");
            else snprintf(out, sizeof out, "%s/%.*s.%s", job.dir, len, name, jpg ? "jpg" : "png");
        } while ((r = write_new(s, out, jpg, path)) < 0 && ++n < 10000);
    SDL_FreeSurface(s);
    return r == 1;
}

static int work_all(void *unused) {
    (void)unused;
    for (int i = 0; i < job.n && !SDL_AtomicGet(&job.cancel); i++) {
        SDL_AtomicSet(&job.at, i);
        if (is_animation(job.list[i])) job.skipped++;   /* a still copy would lose the animation */
        else if (one(job.list[i])) job.done++;
        else job.failed++;
    }
    SDL_AtomicSet(&job.finished, 1);
    return 0;
}

int batch_running(void) { return job.thread != NULL; }
void batch_cancel(void) { if (job.thread) SDL_AtomicSet(&job.cancel, 1); }
void batch_progress(int *at, int *total) { *at = SDL_AtomicGet(&job.at); *total = job.n; }

void batch_stop(void) {
    if (!job.thread) return;
    SDL_WaitThread(job.thread, NULL);
    job.thread = NULL;
    for (int i = 0; i < job.n; i++) SDL_free(job.list[i]);
    free(job.list);
}

void batch_poll(void) {
    if (!job.thread || !SDL_AtomicGet(&job.finished)) return;
    int stopped = SDL_AtomicGet(&job.cancel);
    batch_stop();
    char msg[160];
    snprintf(msg, sizeof msg, "%sSaved: %d\nFailed: %d\nAnimated images skipped: %d",
             stopped ? "Cancelled.\n" : "", job.done, job.failed, job.skipped);
    rescan();
    draw();   /* take the progress bar off before the summary */
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_INFORMATION, "Batch", msg, win);
}

/* applies colour, rotation / flip, crop ratio (centred) and size to every listed image */
void batch(void) {
    if (job.thread) { error("Batch", "A batch is already running"); return; }
    rescan();
    if (!nfiles) return;
    if (!ask("zenity --file-selection --directory --title='Batch output folder'", job.dir, sizeof job.dir)) return;
    if (!ask_size(&job.w, &job.h)) return;
    static const char *names[] = {"none", "1:1", "16:9", "4:3"};
    Adjust none = {0};
    char size[40] = "unchanged", msg[400];
    if (job.w && job.h) snprintf(size, sizeof size, "%d x %d", job.w, job.h);
    else if (job.w) snprintf(size, sizeof size, "width %d", job.w);
    else if (job.h) snprintf(size, sizeof size, "height %d", job.h);
    snprintf(msg, sizeof msg, "%d image(s)\nColour changes: %s\nRotation / flip: %s\nCrop ratio: %s\nSize: %s\n\n"
             "A hand-drawn crop is not applied to other images.",
             nfiles, memcmp(&adj, &none, sizeof adj) ? "yes" : "no", orient ? "yes" : "no", names[ratio], size);
    if (!confirm("Start batch?", msg, "Start")) return;
    job.list = calloc(nfiles, sizeof *job.list);
    if (!job.list) { error("Batch", "Not enough memory. Nothing was processed."); return; }
    for (int i = 0; i < nfiles; i++)
        if (!(job.list[i] = SDL_strdup(files[i]))) {
            while (i--) SDL_free(job.list[i]);
            free(job.list);
            error("Batch", "Not enough memory. Nothing was processed.");
            return;
        }
    job.n = nfiles;
    job.ratio = ratio;
    job.adj = adj;
    job.orient = orient;
    job.done = job.failed = job.skipped = 0;
    SDL_AtomicSet(&job.at, 0);
    SDL_AtomicSet(&job.cancel, 0);
    SDL_AtomicSet(&job.finished, 0);
    job.thread = SDL_CreateThread(work_all, "batch", NULL);
    if (!job.thread) {
        for (int i = 0; i < job.n; i++) SDL_free(job.list[i]);
        free(job.list);
        error("Batch", "Could not start");
    }
}
