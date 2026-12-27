#include "app.h"
#define MAX 12
typedef struct { SDL_Surface *img; Adjust adj; } State;
typedef struct { State s[MAX]; int n; } Stack;
static Stack undo, redo;

static void clear(Stack *k) { while (k->n) SDL_FreeSurface(k->s[--k->n].img); }

static void push(Stack *k) {
    if (!orig) return;
    if (k->n == MAX) {
        SDL_FreeSurface(k->s[0].img);
        memmove(k->s, k->s + 1, (MAX - 1) * sizeof(State));
        k->n--;
    }
    k->s[k->n++] = (State){SDL_DuplicateSurface(orig), adj};
}

void history_clear(void) { clear(&undo); clear(&redo); }
void history_push(void) { push(&undo); clear(&redo); }

void history_step(int fwd) {
    Stack *from = fwd ? &redo : &undo, *to = fwd ? &undo : &redo;
    if (!from->n || !from->s[from->n - 1].img) return;
    push(to);
    State st = from->s[--from->n];
    SDL_FreeSurface(orig);
    orig = st.img;
    adj = st.adj;
    rebuild();
}
