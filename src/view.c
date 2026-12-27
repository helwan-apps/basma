#include "app.h"

static const struct { const char *label; int key; } btn[] = {
    {"Open", SDL_SCANCODE_O}, {"<", SDL_SCANCODE_LEFT}, {">", SDL_SCANCODE_RIGHT},
    {"-", SDL_SCANCODE_MINUS}, {"+", SDL_SCANCODE_EQUALS}, {"Fit", SDL_SCANCODE_F},
    {"Full", SDL_SCANCODE_F11}, {"Auto", SDL_SCANCODE_A}, {"Rotate", SDL_SCANCODE_R},
    {"Undo", SDL_SCANCODE_Z}, {"Redo", SDL_SCANCODE_Y}, {"Save", SDL_SCANCODE_W}, {"Crop", SDL_SCANCODE_X}, {"Resize", SDL_SCANCODE_L},
    {"Batch", SDL_SCANCODE_K}, {"Edit", SDL_SCANCODE_E}, {"Info", SDL_SCANCODE_D}, {"Thumbs", SDL_SCANCODE_N}};
#define NBTN (int)(sizeof btn / sizeof *btn)
static SDL_Texture *label[NBTN];
static SDL_Rect box[NBTN];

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
    }
}

int toolbar_hit(int x, int y) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    for (int i = 0; i < NBTN; i++)
        if (y >= H - BAR && x >= box[i].x && x < box[i].x + box[i].w) return btn[i].key;
    return 0;
}

void zoom_at(float f, float mx, float my) {
    float z = fminf(40.0f, fmaxf(0.02f, zoom * f)), k = z / zoom;
    panx = mx - (mx - panx) * k;
    pany = my - (my - pany) * k;
    zoom = z; fit = 0;
}

int view_h(void) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    return H - BAR - (thumbs ? STRIP : 0);
}

SDL_FRect img_rect(void) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    return (SDL_FRect){(W - orig->w * zoom) / 2 + panx, (view_h() - orig->h * zoom) / 2 + pany,
                       orig->w * zoom, orig->h * zoom};
}

void draw(void) {
    int W, H;
    SDL_GetRendererOutputSize(ren, &W, &H);
    SDL_SetRenderDrawColor(ren, 24, 24, 28, 255);
    SDL_RenderClear(ren);
    char t[4600] = "basma";
    if (tex) {
        if (fit) { zoom = fminf(1.0f, fminf((float)W / orig->w, (float)view_h() / orig->h)); panx = pany = 0; }
        SDL_FRect r = img_rect();
        SDL_RenderCopyF(ren, tex, NULL, &r);
        snprintf(t, sizeof t, "basma [%d/%d] %s  %dx%d %.0f%%", cur + 1, nfiles, files[cur], orig->w, orig->h, zoom * 100);
    }
    overlays();
    SDL_Rect bar = {0, H - BAR, W, BAR};
    SDL_SetRenderDrawColor(ren, 40, 40, 48, 255);
    SDL_RenderFillRect(ren, &bar);
    for (int i = 0; i < NBTN; i++) {
        SDL_Rect b = {box[i].x, H - BAR + 4, box[i].w, box[i].h};
        SDL_SetRenderDrawColor(ren, 66, 66, 78, 255);
        SDL_RenderFillRect(ren, &b);
        SDL_Rect l = {b.x + 5, b.y + (b.h - box[i].y) / 2, b.w - 10, box[i].y};
        if (label[i]) SDL_RenderCopy(ren, label[i], NULL, &l);
    }
    SDL_SetWindowTitle(win, t);
    SDL_RenderPresent(ren);
}
