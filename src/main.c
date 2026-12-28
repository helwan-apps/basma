/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <signal.h>
#include <unistd.h>
#include "app.h"
char **files;
int nfiles, cur, fit = 1, compare, maxtex = 4096;
SDL_Window *win;
SDL_Renderer *ren;
SDL_Surface *orig, *prev, *work;
SDL_Texture *tex;
Adjust adj;
float zoom = 1, panx, pany;
int thumbs = 1, sliders, info, cropping, ratio, slide_secs = 3, quality = 92;
TTF_Font *font;
int slide;
static int running = 1;
static Uint32 last;

int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void open_dialog(void) {
    char f[4096];
    if (ask("zenity --file-selection --title=Open", f, sizeof f) && leave_ok()) open_checked(f);
}

static void color(int *v, int step, int lo, int hi, int repeat) {
    static int mine, *owner;   /* the undo step and value that key repeats belong to */
    if (clampi(*v + step, lo, hi) == *v) return;   /* at the limit: nothing to undo */
    /* a load, save or undo while the key is held needs a new undo step */
    if (!repeat || v != owner || !dirty() || mine != history_rev()) {
        if (!history_push_adj()) { owner = NULL; return; }
        mine = history_rev();
        owner = v;
    }
    *v = clampi(*v + step, lo, hi);
    if (repeat) quick = 1;   /* rough picture until the key is released */
    update_texture();
}

/* moves the shown file to the desktop trash, so it can be restored */
static void trash(void) {
    if (!orig || !nfiles) return;
    if (batch_running()) { error("Delete", "Wait for the batch to finish, or cancel it with Esc"); return; }
    if (!strcmp(files[cur], pasted)) { error("Delete", "A pasted picture is not a file yet"); return; }
    char msg[4300];
    snprintf(msg, sizeof msg, "%s%s", files[cur], dirty() ? "\n\nYour unsaved changes to this picture will be lost." : "");
    if (!confirm("Move to trash?", msg, "Move to trash")) return;
    char *argv[] = {"gio", "trash", "--", files[cur], NULL};
    if (!run(argv)) { error("Delete failed", "Could not move the file to the trash (needs gio from glib2)"); return; }
    preload_stop();
    int at = cur;
    SDL_free(files[at]);
    memmove(files + at, files + at + 1, (--nfiles - at) * sizeof *files);
    for (int k = 0; k < nfiles; k++)
        if (load(at + k)) return;
    close_image();
}

static int quit_ok(void) {
    if (batch_running() && !confirm("Batch still running", "Quit and stop the batch?", "Quit")) return 0;
    return leave_ok();
}

/* Esc leaves one mode at a time, and quits only when none is open */
static void escape(void) {
    int full = SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP;
    if (menu_open) menu_open = 0;
    else if (batch_running()) batch_cancel();
    else if (cropping) cropping = 0;
    else if (slide) slide = 0;
    else if (full) SDL_SetWindowFullscreen(win, 0);
    else if (sliders || info) sliders = info = 0;
    else running = !quit_ok();
}

/* keys that keep acting while held; toggles and dialogs act once per press */
static int repeats(int key) {
    static const int k[] = {SDL_SCANCODE_B, SDL_SCANCODE_C, SDL_SCANCODE_S, SDL_SCANCODE_G, SDL_SCANCODE_Z,
        SDL_SCANCODE_Y, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_MINUS, SDL_SCANCODE_EQUALS,
        SDL_SCANCODE_KP_MINUS, SDL_SCANCODE_KP_PLUS, SDL_SCANCODE_LEFTBRACKET, SDL_SCANCODE_RIGHTBRACKET};
    for (size_t i = 0; i < sizeof k / sizeof *k; i++)
        if (k[i] == key) return 1;
    return 0;
}

/* records an undo step only when the adjustments really change */
static void set_adj(Adjust next) {
    if (!memcmp(&next, &adj, sizeof adj) || !history_push_adj()) return;
    adj = next;
    update_texture();
}

static void auto_fix(void) {
    Adjust old = adj;
    auto_enhance();
    Adjust next = adj;
    adj = old;
    set_adj(next);
}

static void act(int key, SDL_Keymod mod, int repeat) {
    if (repeat && !repeats(key)) return;
    if (help) { help = 0; return; }
    int shift = mod & KMOD_SHIFT, delta = shift ? -5 : 5;
    if (mod & KMOD_CTRL) {
        if (key == SDL_SCANCODE_C) clip_copy();
        else if (key == SDL_SCANCODE_V) clip_paste();
        else if (key == SDL_SCANCODE_Z) history_step(shift != 0);
        else if (key == SDL_SCANCODE_Y) history_step(1);
        else if (key == SDL_SCANCODE_S) save_as();
        else if (key == SDL_SCANCODE_O) open_dialog();
        return;
    }
    if (key == SDL_SCANCODE_ESCAPE) { escape(); return; }
    if (cropping && key == SDL_SCANCODE_RETURN) { crop_apply(); return; }
    switch (key) {
    case SDL_SCANCODE_DELETE: trash(); slide = 0; break;
    case SDL_SCANCODE_X: cropping = !cropping && orig; break;
    case SDL_SCANCODE_T: ratio = (ratio + 1) % 4; break;
    case SDL_SCANCODE_L: resize_dialog(); break;
    case SDL_SCANCODE_K: batch(); break;
    case SDL_SCANCODE_E: sliders = !sliders; break;
    case SDL_SCANCODE_D: info = !info; break;
    case SDL_SCANCODE_N: thumbs = !thumbs; break;
    case SDL_SCANCODE_LEFTBRACKET: slide_secs = clampi(slide_secs - 1, 1, 60); break;
    case SDL_SCANCODE_RIGHTBRACKET: slide_secs = clampi(slide_secs + 1, 1, 60); break;
    case SDL_SCANCODE_B: color(&adj.bright, delta, -100, 100, repeat); break;
    case SDL_SCANCODE_C: color(&adj.contrast, delta, -90, 200, repeat); break;
    case SDL_SCANCODE_S: color(&adj.sat, delta, -100, 200, repeat); break;
    case SDL_SCANCODE_G: color(&adj.gamma, delta, -80, 200, repeat); break;
    case SDL_SCANCODE_M: if (history_push_adj()) { adj.mono = !adj.mono; update_texture(); } break;
    case SDL_SCANCODE_I: if (history_push_adj()) { adj.invert = !adj.invert; update_texture(); } break;
    case SDL_SCANCODE_P: if (history_push_adj()) { adj.sepia = !adj.sepia; update_texture(); } break;
    case SDL_SCANCODE_0: set_adj((Adjust){0}); break;
    case SDL_SCANCODE_A: auto_fix(); break;
    case SDL_SCANCODE_R: transform(shift != 0); break;
    case SDL_SCANCODE_H: transform(2); break;
    case SDL_SCANCODE_V: transform(3); break;
    case SDL_SCANCODE_Z: history_step(0); break;
    case SDL_SCANCODE_Y: history_step(1); break;
    case SDL_SCANCODE_W: save_as(); break;
    case SDL_SCANCODE_O: open_dialog(); break;
    case SDL_SCANCODE_TAB: compare = 1; update_texture(); break;
    case SDL_SCANCODE_RIGHT: if (leave_ok()) step(1); break;
    case SDL_SCANCODE_LEFT: if (leave_ok()) step(-1); break;
    case SDL_SCANCODE_EQUALS: case SDL_SCANCODE_KP_PLUS: zoom_at(1.2f, 0, 0); break;
    case SDL_SCANCODE_MINUS: case SDL_SCANCODE_KP_MINUS: zoom_at(1 / 1.2f, 0, 0); break;
    case SDL_SCANCODE_F: fit = 1; break;
    case SDL_SCANCODE_1: zoom = 1; fit = 0; panx = pany = 0; break;
    case SDL_SCANCODE_SPACE: slide = !slide; last = SDL_GetTicks(); break;
    case SDL_SCANCODE_F11:
        SDL_SetWindowFullscreen(win, (SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN_DESKTOP) ? 0 : SDL_WINDOW_FULLSCREEN_DESKTOP);
        break;
    case SDL_SCANCODE_F1: help = 1; break;
    case SDL_SCANCODE_Q: running = !quit_ok(); break;
    }
}

/* kill, Ctrl+C and logout end the program at once: no question that nobody answers */
static void stop_now(int sig) {
    if (*pasted) unlink(pasted);
    _exit(128 + sig);
}

static void load_icon(void) {
    char path[4096];
    char *base = SDL_GetBasePath();   /* works for any install prefix */
    SDL_Surface *icon = NULL;
    const char *at[] = {"../share/icons/hicolor/scalable/apps/basma.svg", "data/basma.svg"};
    for (int i = 0; base && !icon && i < 2; i++) {
        snprintf(path, sizeof path, "%s%s", base, at[i]);
        icon = IMG_Load(path);
    }
    SDL_free(base);
    if (icon) { SDL_SetWindowIcon(win, icon); SDL_FreeSurface(icon); }
}

int main(int argc, char **argv) {
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    signal(SIGTERM, stop_now);
    signal(SIGINT, stop_now);
    signal(SIGHUP, stop_now);
    /* app id must match basma.desktop so the taskbar shows the icon */
    setenv("SDL_VIDEO_WAYLAND_WMCLASS", "basma", 0);
    setenv("SDL_VIDEO_X11_WMCLASS", "basma", 0);
    if (SDL_Init(SDL_INIT_VIDEO)) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    IMG_Init(IMG_INIT_PNG | IMG_INIT_JPG | IMG_INIT_WEBP | IMG_INIT_TIF);
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
    win = SDL_CreateWindow("basma", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1000, 700, SDL_WINDOW_RESIZABLE);
    ren = win ? SDL_CreateRenderer(win, -1, 0) : NULL;
    if (!ren) { fprintf(stderr, "%s\n", SDL_GetError()); return 1; }
    load_icon();
    SDL_RendererInfo info;
    if (!SDL_GetRendererInfo(ren, &info) && info.max_texture_width > 0)
        maxtex = SDL_min(8192, SDL_min(info.max_texture_width, info.max_texture_height));
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    ui_init();
    settings(0);

    if (argc == 2) open_checked(argv[1]);
    else {
        /* with no arguments, a folder without images is not an error */
        if (argc < 2) open_path(".");
        for (int i = 1; i < argc; i++) add_file(argv[i]);
        int i = 0;
        while (i < nfiles && !load(i)) i++;
        if (nfiles && i == nfiles) error("Cannot open image", "None of the files could be opened");
    }

    SDL_Event e;
    int panning = 0;   /* only a drag that starts on the image moves it */
    while (running) {
        draw();
        int wait = slide || batch_running() ? 100 : 1000, frame = anim_tick();
        if (frame >= 0 && frame < wait) wait = SDL_max(1, frame);
        int soft = smooth_wait();
        if (soft >= 0 && soft < wait) wait = soft;
        int got = SDL_WaitEventTimeout(&e, wait);
        batch_poll();
        /* checked even while events keep coming, or mouse movement stalls the show */
        if (slide && SDL_GetTicks() - last > (Uint32)slide_secs * 1000) {
            if (dirty()) slide = 0;
            else if (!cropping) step(1);
            last = SDL_GetTicks();
        }
        if (!got) continue;
        do {
        if (e.type == SDL_QUIT) running = !quit_ok();
        else if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_FOCUS_LOST) { compare = 0; quick = 0; update_texture(); }
        else if (e.type == SDL_WINDOWEVENT && e.window.event == SDL_WINDOWEVENT_FOCUS_GAINED) rescan();
        else if (e.type == SDL_MOUSEBUTTONUP && e.button.button == SDL_BUTTON_LEFT) { panning = 0; mouse(&e); }
        else if (e.type == SDL_MOUSEBUTTONDOWN && help) help = 0;
        else if (mouse(&e)) continue;
        else if (e.type == SDL_DROPFILE) { if (leave_ok()) open_checked(e.drop.file); SDL_free(e.drop.file); }
        else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
            int menu = menu_open;
            int key = toolbar_hit(e.button.x, e.button.y);
            panning = !key && !menu && e.button.y < view_h();
            if (key) act(key & 0xFFFF, key & 0x10000 ? KMOD_CTRL : KMOD_NONE, 0);
        } else if (e.type == SDL_MOUSEWHEEL) {
            if (menu_open) { menu_scroll_by(-e.wheel.y); continue; }
            int mx, my, W, H;
            SDL_GetMouseState(&mx, &my);
            SDL_GetRendererOutputSize(ren, &W, &H);
            if (thumbs_on() && my >= view_h() && my < H - BAR) { thumb_scroll(e.wheel.y > 0 ? -3 : 3); continue; }
            zoom_at(e.wheel.y > 0 ? 1.15f : 1 / 1.15f, mx - W / 2.0f, my - view_h() / 2.0f);
        } else if (e.type == SDL_MOUSEMOTION && (e.motion.state & SDL_BUTTON_LMASK) && panning) {
            panx += e.motion.xrel; pany += e.motion.yrel; fit = 0;
        } else if (e.type == SDL_KEYDOWN) act(e.key.keysym.scancode, e.key.keysym.mod, e.key.repeat);
        else if (e.type == SDL_KEYUP && e.key.keysym.scancode == SDL_SCANCODE_TAB) { compare = 0; update_texture(); }
        else if (e.type == SDL_KEYUP && quick) { quick = 0; update_texture(); }
        } while (running && SDL_PollEvent(&e));   /* drain, then redraw once */
    }
    settings(1);
    batch_cancel();
    batch_stop();
    thumbs_stop();
    preload_stop();
    SDL_Quit();
    return 0;
}
