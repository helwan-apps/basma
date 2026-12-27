/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app.h"
#define MAX_STEPS 64
#define LIMIT ((size_t)512 << 20)   /* undo/redo snapshots only, not the whole program */
typedef struct { SDL_Surface *img; Adjust adj; int rev, orient; } State;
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

static int push(Stack *k, int with_image) {
    if (!orig) return 0;
    SDL_Surface *img = NULL;
    if (with_image) {
        size_t need = size_of(orig);
        /* copy first: nothing old is dropped unless the new snapshot exists */
        if (need > LIMIT || !(img = SDL_DuplicateSurface(orig))) return 0;
        need = size_of(img);
        while (undo.bytes + redo.bytes && undo.bytes + redo.bytes + need > LIMIT)
            drop_oldest(undo.bytes >= redo.bytes ? &undo : &redo);
    }
    if (k->n == MAX_STEPS) drop_oldest(k);
    k->s[k->n++] = (State){img, adj, rev, orient};
    k->bytes += size_of(img);
    return 1;
}

static int confirm_no_undo(void) {
    const SDL_MessageBoxButtonData b[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "Cancel"},
        {0, 1, "Continue"}};
    const SDL_MessageBoxData d = {SDL_MESSAGEBOX_WARNING, win, "Not enough memory for undo",
        "This change cannot be undone, and earlier history will be cleared. Continue?", 2, b, NULL};
    int hit = 0;
    return !SDL_ShowMessageBox(&d, &hit) && hit == 1;
}

static int change(int with_image) {
    if (!orig) return 0;
    if (push(&undo, with_image)) clear(&redo);
    else if (confirm_no_undo()) { clear(&undo); clear(&redo); }
    else return 0;
    rev = ++last;
    return 1;
}

int history_push(void) { return change(1); }
int history_push_adj(void) { return change(0); }

int commit(SDL_Surface *n) {
    Preview p;
    if (!n || !preview_make(n, &p)) {
        SDL_FreeSurface(n);
        error("Edit failed", "Not enough memory. The image was not changed.");
        return 0;
    }
    if (!history_push()) { preview_free(&p); SDL_FreeSurface(n); return 0; }
    SDL_FreeSurface(orig);
    orig = n;
    preview_use(&p);
    return 1;
}

void history_clear(void) { clear(&undo); clear(&redo); rev = saved = last = 0; }
int dirty(void) { return orig && rev != saved; }
int history_rev(void) { return rev; }
void mark_saved(int yes) { saved = yes ? rev : -1; }

void history_step(int fwd) {
    Stack *from = fwd ? &redo : &undo, *to = fwd ? &undo : &redo;
    if (!from->n) return;
    /* build the preview first: if it fails, history and image stay as they are */
    Preview p;
    SDL_Surface *img = from->s[from->n - 1].img;
    if (img && !preview_make(img, &p)) {
        error("History", "Not enough memory. The image was not changed.");
        return;
    }
    State st = from->s[--from->n];   /* popped first, so trimming cannot free it */
    from->bytes -= size_of(st.img);
    /* if the current image cannot be kept, still step, but say so */
    if (!push(to, st.img != NULL)) {
        clear(to);
        error("History", fwd ? "Not enough memory: this redo cannot be undone."
                             : "Not enough memory: this undo cannot be redone.");
    }
    adj = st.adj;
    orient = st.orient;
    rev = st.rev;
    if (st.img) {
        SDL_FreeSurface(orig);
        orig = st.img;
        preview_use(&p);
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
