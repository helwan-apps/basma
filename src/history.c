#include "app.h"
#define MAX_STEPS 64
#define BUDGET ((size_t)512 << 20)   /* undo and redo together */
typedef struct { SDL_Surface *img; Adjust adj; int rev; } State;
typedef struct { State s[MAX_STEPS]; int n; size_t bytes; } Stack;
static Stack undo, redo;
static int rev, saved, last;

static size_t size_of(SDL_Surface *s) { return s ? (size_t)s->pitch * s->h : 0; }

static void drop_oldest(Stack *k) {
    k->bytes -= size_of(k->s[0].img);
    SDL_FreeSurface(k->s[0].img);
    memmove(k->s, k->s + 1, --k->n * sizeof(State));
}

static void clear(Stack *k) { while (k->n) drop_oldest(k); }

/* one snapshot is kept even if it alone exceeds the budget */
static int push(Stack *k, int with_image) {
    if (!orig) return 0;
    SDL_Surface *img = NULL;
    if (with_image) {
        size_t need = size_of(orig);
        while (undo.bytes + redo.bytes && undo.bytes + redo.bytes + need > BUDGET)
            drop_oldest(undo.bytes >= redo.bytes ? &undo : &redo);
        if (!(img = SDL_DuplicateSurface(orig))) return 0;
    }
    if (k->n == MAX_STEPS) drop_oldest(k);
    k->s[k->n++] = (State){img, adj, rev};
    k->bytes += size_of(img);
    return 1;
}

static void change(int with_image) {
    if (push(&undo, with_image)) clear(&redo);
    rev = ++last;
}

void history_push(void) { change(1); }
void history_push_adj(void) { change(0); }
void history_clear(void) { clear(&undo); clear(&redo); rev = saved = last = 0; }
int dirty(void) { return orig && rev != saved; }
void mark_saved(int yes) { saved = yes ? rev : -1; }

void history_step(int fwd) {
    Stack *from = fwd ? &redo : &undo, *to = fwd ? &undo : &redo;
    if (!from->n) return;
    State st = from->s[--from->n];   /* popped first, so trimming cannot free it */
    from->bytes -= size_of(st.img);
    if (!push(to, st.img != NULL)) {
        from->s[from->n++] = st;
        from->bytes += size_of(st.img);
        return;
    }
    adj = st.adj;
    rev = st.rev;
    if (st.img) {
        SDL_FreeSurface(orig);
        orig = st.img;
        rebuild();
    } else update_texture();
}

int leave_ok(void) {
    if (!dirty()) return 1;
    const SDL_MessageBoxButtonData b[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "Cancel"},
        {0, 1, "Discard"}};
    const SDL_MessageBoxData d = {SDL_MESSAGEBOX_WARNING, win, "Unsaved changes",
                                  "Discard the changes to this image?", 2, b, NULL};
    int hit = 0;
    return !SDL_ShowMessageBox(&d, &hit) && hit == 1;
}
