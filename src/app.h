#ifndef APP_H
#define APP_H
#include <SDL2/SDL.h>
#include <SDL2/SDL_image.h>
#include <SDL2/SDL_ttf.h>
#include <libexif/exif-data.h>
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#define BAR 36
#define STRIP 76
typedef struct { int bright, contrast, sat, gamma, mono, invert, sepia; } Adjust;
typedef struct { SDL_Surface *prev, *work; SDL_Texture *tex; } Preview;
extern char **files;
extern int nfiles, cur, fit, compare, maxtex;
extern SDL_Window *win;
extern SDL_Renderer *ren;
extern SDL_Surface *orig, *prev, *work;
extern SDL_Texture *tex;
extern Adjust adj;
extern float zoom, panx, pany;
int clampi(int v, int lo, int hi);
void add_file(const char *p);
void open_path(const char *p);
void apply(SDL_Surface *src, SDL_Surface *dst, const Adjust *a);
void auto_enhance(void);
void update_texture(void);
void rebuild(void);
int preview_make(SDL_Surface *src, Preview *p);   /* 0: failed, nothing changed */
void preview_use(Preview *p);
void preview_free(Preview *p);
int history_rev(void);
void transform(int op);
int load(int i);   /* 0: failed, current image untouched */
void step(int d);
int open_checked(const char *path, int single);
int history_push(void);   /* 0: do not apply the change */
void commit(SDL_Surface *n);   /* takes a finished result, NULL = failed */
SDL_Surface *take(SDL_Surface *old, SDL_Surface *next);
int history_push_adj(void);
void flush_texture(void);
int thumbs_on(void);
extern int menu_open, gen;
int dirty(void);
int leave_ok(void);
void mark_saved(int saved);
void menu_scroll_by(int d);
int write_new(SDL_Surface *s, const char *path, int jpg);   /* 1 ok, 0 error, -1 exists */
void history_step(int redo);
void history_clear(void);
void save_as(void);
void clip_copy(void);
void clip_paste(void);
void error(const char *title, const char *msg);
void zoom_at(float f, float mx, float my);
void ui_init(void);
void draw(void);
int toolbar_hit(int x, int y);   /* scancode, or 0 */
extern TTF_Font *font;
extern int thumbs, sliders, info, cropping, ratio, slide_secs, quality;
int view_h(void);
SDL_FRect img_rect(void);
SDL_Surface *rotated(SDL_Surface *s, int op);
SDL_Surface *oriented(SDL_Surface *s, const char *path);
SDL_Surface *cropped(SDL_Surface *s, SDL_Rect r);
SDL_Surface *scaled(SDL_Surface *s, int w, int h);
int ask(const char *cmd, char *out, int size);
void crop_apply(void);
void resize_dialog(void);
void batch(void);
void overlays(void);
void thumbs_stop(void);
int mouse(const SDL_Event *e);
void settings(int save);
#endif
