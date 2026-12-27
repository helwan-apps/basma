#include "app.h"
#define MAX_STEPS 64
#define MAX_IMAGES 12
typedef struct { SDL_Surface *img; Adjust adj; } State;   /* img is NULL for colour-only steps */
typedef struct { State s[MAX_STEPS]; int n, images; } Stack;
static Stack undo, redo;

static void drop_oldest(Stack *k) {
    if (k->s[0].img) { SDL_FreeSurface(k->s[0].img); k->images--; }
    memmove(k->s, k->s + 1, --k->n * sizeof(State));
}

static void clear(Stack *k) { while (k->n) drop_oldest(k); }

static int push(Stack *k, int with_image) {
    if (!orig) return 0;
    SDL_Surface *img = NULL;
    if (with_image) {
        if (!(img = SDL_DuplicateSurface(orig))) return 0;
        while (k->images >= MAX_IMAGES) drop_oldest(k);
    }
    if (k->n == MAX_STEPS) drop_oldest(k);
    k->s[k->n++] = (State){img, adj};
    if (img) k->images++;
    return 1;
}

void history_clear(void) { clear(&undo); clear(&redo); }
void history_push(void) { if (push(&undo, 1)) clear(&redo); }
void history_push_adj(void) { if (push(&undo, 0)) clear(&redo); }

void history_step(int fwd) {
    Stack *from = fwd ? &redo : &undo, *to = fwd ? &undo : &redo;
    if (!from->n || !push(to, from->s[from->n - 1].img != NULL)) return;
    State st = from->s[--from->n];
    adj = st.adj;
    if (st.img) {
        from->images--;
        SDL_FreeSurface(orig);
        orig = st.img;
        rebuild();
    } else update_texture();
}
