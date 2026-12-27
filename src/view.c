/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"

#define CTRL 0x10000
static const struct { const char *label; int key; } btn[] = {
    {"Open", SDL_SCANCODE_O}, {"?", SDL_SCANCODE_F1}, {"<", SDL_SCANCODE_LEFT}, {">", SDL_SCANCODE_RIGHT},
    {"-", SDL_SCANCODE_MINUS}, {"+", SDL_SCANCODE_EQUALS}, {"Fit", SDL_SCANCODE_F},
    {"Full", SDL_SCANCODE_F11}, {"Auto", SDL_SCANCODE_A}, {"Rotate", SDL_SCANCODE_R},
    {"Undo", SDL_SCANCODE_Z}, {"Redo", SDL_SCANCODE_Y}, {"Save", SDL_SCANCODE_W}, {"Crop", SDL_SCANCODE_X}, {"Resize", SDL_SCANCODE_L},
    {"Batch", SDL_SCANCODE_K}, {"Edit", SDL_SCANCODE_E}, {"Info", SDL_SCANCODE_D}, {"Thumbs", SDL_SCANCODE_N},
    {"Flip H", SDL_SCANCODE_H}, {"Flip V", SDL_SCANCODE_V}, {"Gray", SDL_SCANCODE_M}, {"Sepia", SDL_SCANCODE_P},
    {"Invert", SDL_SCANCODE_I}, {"Copy", CTRL | SDL_SCANCODE_C}, {"Paste", CTRL | SDL_SCANCODE_V},
    {"Slideshow", SDL_SCANCODE_SPACE}, {"Trash", SDL_SCANCODE_DELETE}};
#define NBTN (int)(sizeof btn / sizeof *btn)
static SDL_Texture *label[NBTN];
static SDL_Rect box[NBTN];   /* x in the bar, y = text height, w */
static SDL_Texture *more_label;
static int more_w = 50, more_h, menu_w = 50;
int menu_open;
static int scroll;
void menu_scroll_by(int d) { scroll += d; }

void ui_init(void) {
    char path[4096] = "";
    FILE *p = popen("fc-match -f '%{file}' sans", "r");
    if (p) { if (!fgets(path, sizeof path, p)) path[0] = 0; pclose(p); }
    TTF_Font *f = font = TTF_Init() ? NULL : TTF_OpenFont(path, 13);
    if (!f) error("basma", "No font found: toolbar labels are hidden");
    for (int i = 0, x = 4; i < NBTN; i++) {
        int w = 24, h = 0;
        SDL_Surface *s = f ? TTF_RenderUTF8_Blended(f, btn[i].label, (SDL_Color){230, 230, 230, 255}) : NULL;
        if (s) { label[i] = SDL_CreateTextureFromSurface(ren, s); w = s->w + 10; h = s->h; SDL_FreeSurface(s); }
        box[i] = (SDL_Rect){x, h, w, BAR - 8};
        x += w + 3;
        if (w > menu_w) menu_w = w;
    }
    SDL_Surface *m = f ? TTF_RenderUTF8_Blended(f, "More", (SDL_Color){230, 230, 230, 255}) : NULL;
    if (m) { more_label = SDL_CreateTextureFromSurface(ren, m); more_w = m->w + 10; more_h = m->h; SDL_FreeSurface(m); }
}

/* number of buttons that fit in the bar; the rest go under "More" */
static int visible(int W) {
    if (box[NBTN - 1].x + box[NBTN - 1].w + 4 <= W) return NBTN;
    int n = 0;
    while (n < NBTN && box[n].x + box[n].w + 3 + more_w + 4 <= W) n++;
    return n;
}

/* screen rectangle of button i; i == NBTN is "More" */
static SDL_Rect place(int i, int W, int H) {
    int n = visible(W);
    if (i == NBTN) return (SDL_Rect){n ? box[n - 1].x + box[n - 1].w + 3 : 4, H - BAR + 4, more_w, BAR - 8};
    if (i < n) return (SDL_Rect){box[i].x, H - BAR + 4, box[i].w, BAR - 8};
    /* menu: grid that stays inside the window; the wheel scrolls the overflow */
    int cw = SDL_max(1, SDL_min(menu_w + 3, W)), ch = BAR - 6;
    int rows = SDL_max(1, (H - BAR) / ch), cols = SDL_max(1, W / cw), count = NBTN - n;
    scroll = clampi(scroll, 0, SDL_max(0, count - rows * cols));
    int k = i - n - scroll, shown = SDL_min(rows * cols, count);
    if (k < 0 || k >= shown) return (SDL_Rect){0, 0, 0, 0};
    int col = k / rows, in_col = SDL_min(rows, shown - col * rows);
    return (SDL_Rect){W - (col + 1) * cw, SDL_max(0, H - BAR - (in_col - k % rows) * ch), cw - 3, ch - 2};
}

int toolbar_hit(int x, int y) {
    int W, H, n;
    SDL_GetRendererOutputSize(ren, &W, &H);
    n = visible(W);
    SDL_Point p = {x, y};
    for (int i = 0; i <= NBTN; i++) {
        if ((i == NBTN && n == NBTN) || (i >= n && i < NBTN && !menu_open)) continue;
        SDL_Rect r = place(i, W, H);
        if (!SDL_PointInRect(&p, &r)) continue;
        if (i == NBTN) { menu_open = !menu_open; scroll = 0; return 0; }
        menu_open = 0;
        return btn[i].key;
    }
    menu_open = 0;
    return 0;
}

static void button(SDL_Rect b, SDL_Texture *t, int th) {
    if (!b.w) return;
    SDL_SetRenderDrawColor(ren, 66, 66, 78, 255);
    SDL_RenderFillRect(ren, &b);
    SDL_Rect l = {b.x + 5, b.y + (b.h - th) / 2, 0, th};
    if (t) { SDL_QueryTexture(t, NULL, NULL, &l.w, NULL); SDL_RenderCopy(ren, t, NULL, &l); }
}

void zoom_at(float f, float mx, float my) {
    float z = fminf(40.0f, fmaxf(0.02f, zoom * f)), k = z / zoom;
    panx = mx - (mx - panx) * k;
    pany = my - (my - pany) * k;
    zoom = z; fit = 0;
}

int thumbs_on(void) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    return thumbs && H >= BAR + STRIP + 64;   /* hidden in very short windows */
}

int view_h(void) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    return SDL_max(1, H - BAR - (thumbs_on() ? STRIP : 0));
}

SDL_FRect img_rect(void) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    return (SDL_FRect){(W - orig->w * zoom) / 2 + panx, (view_h() - orig->h * zoom) / 2 + pany,
                       orig->w * zoom, orig->h * zoom};
}

void draw(void) {
    flush_texture();
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    SDL_SetRenderDrawColor(ren, 24, 24, 28, 255);
    SDL_RenderClear(ren);
    char t[4600] = "basma";
    if (tex) {
        if (fit) { zoom = fminf(1.0f, fminf((float)W / orig->w, (float)view_h() / orig->h)); panx = pany = 0; }
        SDL_FRect r = img_rect();
        if (transparent) checker(r, W, view_h());
        SDL_RenderCopyF(ren, shown_texture(), NULL, &r);
        char note[48] = "";
        if (skipped_files) snprintf(note, sizeof note, "  [skipped %d unreadable]", skipped_files);
        snprintf(t, sizeof t, "%sbasma [%d/%d] %s  %dx%d %.0f%%%s%s", dirty() ? "* " : "", cur + 1, nfiles,
                 strcmp(files[cur], pasted) ? files[cur] : "(pasted)", orig->w, orig->h, zoom * 100,
                 slide ? "  [slideshow]" : "", note);
    }
    overlays();
    SDL_Rect bar = {0, H - BAR, W, BAR};
    SDL_SetRenderDrawColor(ren, 40, 40, 48, 255);
    SDL_RenderFillRect(ren, &bar);
    int n = visible(W);
    if (n == NBTN) menu_open = 0;
    for (int i = 0; i < NBTN; i++)
        if (i < n || menu_open) button(place(i, W, H), label[i], box[i].y);
    if (n < NBTN) button(place(NBTN, W, H), more_label, more_h);
    SDL_SetWindowTitle(win, t);
    SDL_RenderPresent(ren);
}
