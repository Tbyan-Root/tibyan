#include "diag.h"
#include <stdlib.h>
#include <string.h>

/* التشخيصات تُحفظ بنسخ نصية بمخصص عادي لا بحوض المترجم: الحوض
   يُفرَّغ بعد كل تحليل، والتشخيصات تُنشر بعده. */
typedef struct {
    TbnDiag *items;
    size_t n, cap;
} DiagList;

static DiagList list;
static bool active = false;
static TbnDiagFrame *frames = NULL;
static int hint_line = 0, hint_col = 0;

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (!p) return NULL;
    memcpy(p, s, n);
    return p;
}

static void free_item(TbnDiag *d) {
    free((void *)d->file);
    free((void *)d->what);
    free((void *)d->fix);
    d->file = d->what = d->fix = NULL;
}

void tibn_diag_clear(void) {
    for (size_t i = 0; i < list.n; i++) free_item(&list.items[i]);
    list.n = 0;
}

void tibn_diag_begin(void) {
    tibn_diag_clear();
    active = true;
    frames = NULL;
    hint_line = 0; hint_col = 0;
}

void tibn_diag_end(void) {
    tibn_diag_clear();
    active = false;
    frames = NULL;
}

bool tibn_diag_active(void) { return active; }

void tibn_diag_add(int severity, const char *file, int line, int col,
                   const char *what, const char *fix) {
    if (list.n == list.cap) {
        size_t ncap = list.cap ? list.cap * 2 : 16;
        TbnDiag *ni = realloc(list.items, ncap * sizeof *ni);
        if (!ni) return;
        list.items = ni;
        list.cap = ncap;
    }
    TbnDiag *d = &list.items[list.n++];
    d->file = dup_str(file);
    d->line = line > 0 ? line : 1;
    d->col = col > 0 ? col : 0;
    d->severity = severity;
    d->what = dup_str(what ? what : "");
    d->fix = dup_str(fix ? fix : "");
}

size_t tibn_diag_count(void) { return list.n; }

const TbnDiag *tibn_diag_at(size_t i) {
    return i < list.n ? &list.items[i] : NULL;
}

void tibn_diag_hint(int line, int col) {
    hint_line = line;
    hint_col = col;
}

int tibn_diag_hint_col(int line) {
    return line == hint_line ? hint_col : 0;
}

void tibn_diag_push_frame(TbnDiagFrame *f) {
    f->prev = frames;
    frames = f;
}

void tibn_diag_pop_frame(TbnDiagFrame *f) {
    /* قفزة للخارج قد تتجاوز إطارات داخلية ماتت مع الدالة التي حجزتها،
       فنصعد حتى إطارنا نحن */
    while (frames && frames != f) frames = frames->prev;
    if (frames == f) frames = f->prev;
}

jmp_buf *tibn_diag_jmp(void) { return frames ? &frames->jb : NULL; }
