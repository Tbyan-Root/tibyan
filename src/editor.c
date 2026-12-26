#define _POSIX_C_SOURCE 200809L
#include "editor.h"
#include "ast.h"
#include "loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <conio.h>
#include <io.h>
#endif

/* ---------- UTF-8 ---------- */
size_t tibyan_utf8_decode(const char *s, size_t len, uint32_t *cp) {
    if (len == 0) { *cp = 0; return 0; }
    unsigned char c = (unsigned char)s[0];
    if (c < 0x80) { *cp = c; return 1; }
    int need; uint32_t v;
    if ((c & 0xE0) == 0xC0) { need = 2; v = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { need = 3; v = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { need = 4; v = c & 0x07; }
    else { *cp = 0xFFFD; return 1; }
    if (len < (size_t)need) { *cp = 0xFFFD; return 1; }
    for (int i = 1; i < need; i++) {
        unsigned char cc = (unsigned char)s[i];
        if ((cc & 0xC0) != 0x80) { *cp = 0xFFFD; return 1; }
        v = (v << 6) | (cc & 0x3F);
    }
    *cp = v;
    return (size_t)need;
}
size_t tibyan_utf8_encode(uint32_t cp, char out[4]) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}
size_t tibyan_utf8_next(const char *s, size_t len, size_t pos) {
    if (pos >= len) return len;
    uint32_t cp;
    size_t step = tibyan_utf8_decode(s + pos, len - pos, &cp);
    return pos + (step ? step : 1);
}
size_t tibyan_utf8_prev(const char *s, size_t pos) {
    if (pos == 0) return 0;
    size_t i = pos - 1;
    while (i > 0 && ((unsigned char)s[i] & 0xC0) == 0x80) i--;
    return i;
}

/* ---------- Arabic shaping ---------- */
bool tibyan_cp_is_arabic(uint32_t cp) {
    return (cp >= 0x0621 && cp <= 0x064A) || (cp >= 0x0660 && cp <= 0x0669) ||
           cp == 0x060C || cp == 0x061B || cp == 0x061F;
}
static bool is_dual_joining(uint32_t cp) {
    switch (cp) {
    case 0x0626: case 0x0628: case 0x062A: case 0x062B: case 0x062C:
    case 0x062D: case 0x062E: case 0x0633: case 0x0634: case 0x0635:
    case 0x0636: case 0x0637: case 0x0638: case 0x0639: case 0x063A:
    case 0x0641: case 0x0642: case 0x0643: case 0x0644: case 0x0645:
    case 0x0646: case 0x0647: case 0x064A: case 0x0640:
        return true;
    default: return false;
    }
}
static bool is_right_joining(uint32_t cp) {
    switch (cp) {
    case 0x0622: case 0x0623: case 0x0624: case 0x0625: case 0x0627:
    case 0x0629: case 0x062F: case 0x0630: case 0x0631: case 0x0632:
    case 0x0648: case 0x0649:
        return true;
    default: return false;
    }
}
typedef struct { uint32_t cp, iso, fin, ini, med; } ShapeRow;
static const ShapeRow SHAPES[] = {
    {0x0622,0xFE81,0xFE82,0,0},{0x0623,0xFE83,0xFE84,0,0},
    {0x0624,0xFE85,0xFE86,0,0},{0x0625,0xFE87,0xFE88,0,0},
    {0x0626,0xFE89,0xFE8A,0xFE8B,0xFE8C},{0x0627,0xFE8D,0xFE8E,0,0},
    {0x0628,0xFE8F,0xFE90,0xFE91,0xFE92},{0x0629,0xFE93,0xFE94,0,0},
    {0x062A,0xFE95,0xFE96,0xFE97,0xFE98},{0x062B,0xFE99,0xFE9A,0xFE9B,0xFE9C},
    {0x062C,0xFE9D,0xFE9E,0xFE9F,0xFEA0},{0x062D,0xFEA1,0xFEA2,0xFEA3,0xFEA4},
    {0x062E,0xFEA5,0xFEA6,0xFEA7,0xFEA8},{0x062F,0xFEA9,0xFEAA,0,0},
    {0x0630,0xFEAB,0xFEAC,0,0},{0x0631,0xFEAD,0xFEAE,0,0},
    {0x0632,0xFEAF,0xFEB0,0,0},{0x0633,0xFEB1,0xFEB2,0xFEB3,0xFEB4},
    {0x0634,0xFEB5,0xFEB6,0xFEB7,0xFEB8},{0x0635,0xFEB9,0xFEBA,0xFEBB,0xFEBC},
    {0x0636,0xFEBD,0xFEBE,0xFEBF,0xFEC0},{0x0637,0xFEC1,0xFEC2,0xFEC3,0xFEC4},
    {0x0638,0xFEC5,0xFEC6,0xFEC7,0xFEC8},{0x0639,0xFEC9,0xFECA,0xFECB,0xFECC},
    {0x063A,0xFECD,0xFECE,0xFECF,0xFED0},{0x0641,0xFED1,0xFED2,0xFED3,0xFED4},
    {0x0642,0xFED5,0xFED6,0xFED7,0xFED8},{0x0643,0xFED9,0xFEDA,0xFEDB,0xFEDC},
    {0x0644,0xFEDD,0xFEDE,0xFEDF,0xFEE0},{0x0645,0xFEE1,0xFEE2,0xFEE3,0xFEE4},
    {0x0646,0xFEE5,0xFEE6,0xFEE7,0xFEE8},{0x0647,0xFEE9,0xFEEA,0xFEEB,0xFEEC},
    {0x0648,0xFEED,0xFEEE,0,0},{0x0649,0xFEEF,0xFEF0,0,0},
    {0x064A,0xFEF1,0xFEF2,0xFEF3,0xFEF4},
};
uint32_t tibyan_arabic_shape(uint32_t cp, bool join_prev, bool join_next) {
    for (size_t i = 0; i < sizeof SHAPES / sizeof SHAPES[0]; i++) {
        if (SHAPES[i].cp == cp) {
            if (join_prev && join_next && SHAPES[i].med) return SHAPES[i].med;
            if (join_prev) return SHAPES[i].fin;
            if (join_next && SHAPES[i].ini) return SHAPES[i].ini;
            return SHAPES[i].iso;
        }
    }
    return cp;
}
static uint32_t lam_alef(uint32_t alef, bool join_prev) {
    switch (alef) {
    case 0x0622: return join_prev ? 0xFEF6 : 0xFEF5;
    case 0x0623: return join_prev ? 0xFEF8 : 0xFEF7;
    case 0x0625: return join_prev ? 0xFEFA : 0xFEF9;
    case 0x0627: return join_prev ? 0xFEFC : 0xFEFB;
    default: return 0;
    }
}
size_t tibyan_shape_line(const uint32_t *cps, size_t n, uint32_t *out) {
    size_t w = 0;
    for (size_t i = 0; i < n; i++) {
        bool jp = i > 0 && is_dual_joining(cps[i-1]) &&
                  (is_dual_joining(cps[i]) || is_right_joining(cps[i]));
        if (cps[i] == 0x0644 && i + 1 < n && lam_alef(cps[i+1], jp)) {
            out[w++] = lam_alef(cps[i+1], jp);
            i++; /* consume alef */
            continue;
        }
        bool jn = is_dual_joining(cps[i]) && i + 1 < n &&
                  (is_dual_joining(cps[i+1]) || is_right_joining(cps[i+1]));
        out[w++] = tibyan_arabic_shape(cps[i], jp, jn);
    }
    return w;
}

/* ---------- BiDi visual order (lightweight UBA reordering) ---------- */
int tibyan_bidi_class(uint32_t cp) {
    /* الأرقام العربية المشرقية فئتها AN في خوارزمية الاتجاه، لا EN:
       تتحرك ككتلة يسارية داخل النص العربي، والمؤشر داخل العدد
       يقف على الحرف الجاري تحريره لا على الطرف المقابل. */
    if (cp >= 0x0660 && cp <= 0x0669) return TBN_BIDI_AN;
    if (cp == 0x066B || cp == 0x066C) return TBN_BIDI_AN; /* ٫ ٬ مع العدد */
    if (cp >= '0' && cp <= '9') return TBN_BIDI_EN;
    if (tibyan_cp_is_arabic(cp)) return TBN_BIDI_R;
    if ((cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || cp == '_')
        return TBN_BIDI_L;
    return TBN_BIDI_NEUTRAL;
}
uint32_t tibyan_editor_convert_key(int key, bool enabled, bool prev_is_digit) {
    if (!enabled) return (uint32_t)key;
    if (key >= '0' && key <= '9') return 0x0660 + (uint32_t)(key - '0');
    if (key == '.' && prev_is_digit) return 0x066B; /* ٫ */
    return (uint32_t)key;
}
static bool cp_is_rtl_cell(uint32_t cp) {
    /* خلية AN تُحرَّر كعدد يساري الاتجاه، لا كحرف عربي */
    return tibyan_bidi_class(cp) == TBN_BIDI_R;
}
static int cp_level(uint32_t cp, bool rtl_base) {
    int cls = tibyan_bidi_class(cp);
    if (cls == TBN_BIDI_R) return 1;
    if (cls == TBN_BIDI_AN || cls == TBN_BIDI_EN || cls == TBN_BIDI_L)
        return rtl_base ? 2 : 0;
    return -1; /* neutral */
}
uint32_t tibyan_mirror_cp(uint32_t cp) {
    switch (cp) {
    case '(': return ')'; case ')': return '(';
    case '[': return ']'; case ']': return '[';
    case '{': return '}'; case '}': return '{';
    case '<': return '>'; case '>': return '<';
    case 0x00AB: return 0x00BB; case 0x00BB: return 0x00AB;
    case 0x2039: return 0x203A; case 0x203A: return 0x2039;
    default: return cp;
    }
}
/* levels_out (اختياري): مستوى كل حرف بترتيبه المنطقي، لعكس الأقواس */
static size_t visual_order_levels(const uint32_t *cps, size_t n,
                                  size_t *order, int *levels_out) {
    for (size_t i = 0; i < n; i++) order[i] = i;
    if (levels_out) for (size_t i = 0; i < n; i++) levels_out[i] = 0;
    bool rtl = false;
    for (size_t i = 0; i < n; i++) {
        int lv = cp_level(cps[i], true);
        if (lv == 1) { rtl = true; break; }
        if (lv == 2) break;
    }
    if (!rtl || n == 0) return n;
    int *levels = tibyan_xmalloc(n * sizeof(int));
    for (size_t i = 0; i < n; i++) levels[i] = cp_level(cps[i], true);
    /* resolve neutrals */
    for (size_t i = 0; i < n;) {
        if (levels[i] != -1) { i++; continue; }
        size_t j = i;
        while (j < n && levels[j] == -1) j++;
        int before = i > 0 ? levels[i-1] : 1;
        int after = j < n ? levels[j] : 1;
        int fill = (before == after) ? before : 1;
        for (size_t k = i; k < j; k++) levels[k] = fill;
        i = j;
    }
    if (levels_out) memcpy(levels_out, levels, n * sizeof(int));
    int maxlv = 0;
    for (size_t i = 0; i < n; i++) if (levels[i] > maxlv) maxlv = levels[i];
    /* keep levels aligned with order while reversing */
    for (int lv = maxlv; lv >= 1; lv--) {
        for (size_t i = 0; i < n;) {
            if (levels[i] < lv) { i++; continue; }
            size_t j = i;
            while (j < n && levels[j] >= lv) j++;
            for (size_t a = i, b = j - 1; a < b; a++, b--) {
                size_t to = order[a]; order[a] = order[b]; order[b] = to;
                int tl = levels[a]; levels[a] = levels[b]; levels[b] = tl;
            }
            i = j;
        }
    }
    free(levels);
    return n;
}
size_t tibyan_visual_order(const uint32_t *cps, size_t n, size_t *order) {
    return visual_order_levels(cps, n, order, NULL);
}
size_t tibyan_logical_to_visual_col(const uint32_t *cps, size_t n, size_t logical_pos) {
    if (n == 0) return 0;
    if (logical_pos > n) logical_pos = n;
    size_t *order = tibyan_xmalloc(n * sizeof(size_t));
    tibyan_visual_order(cps, n, order);
    size_t col;
    if (logical_pos < n) {
        size_t v = 0;
        while (v < n && order[v] != logical_pos) v++;
        bool rtl_cell = cp_is_rtl_cell(cps[logical_pos]);
        col = rtl_cell ? v + 1 : v;
    } else {
        size_t v = 0;
        while (v < n && order[v] != n - 1) v++;
        bool rtl_cell = cp_is_rtl_cell(cps[n-1]);
        col = rtl_cell ? v : v + 1;
    }
    free(order);
    return col;
}
size_t tibyan_visual_col_to_logical(const uint32_t *cps, size_t n, size_t visual_col) {
    if (n == 0) return 0;
    /* ترتيب السطر مرة واحدة ثم عكسه: O(n) وتخصيص واحد،
       لا malloc لكل موضع (كان O(n^2) في السطر الطويل) */
    size_t *order = tibyan_xmalloc(n * sizeof(size_t));
    size_t *inv = tibyan_xmalloc(n * sizeof(size_t));
    tibyan_visual_order(cps, n, order);
    for (size_t v = 0; v < n; v++) inv[order[v]] = v;
    size_t best = 0, best_dist = (size_t)-1;
    for (size_t pos = 0; pos <= n; pos++) {
        size_t col;
        if (pos < n)
            col = cp_is_rtl_cell(cps[pos]) ? inv[pos] + 1 : inv[pos];
        else
            col = cp_is_rtl_cell(cps[n-1]) ? inv[n-1] : inv[n-1] + 1;
        size_t dist = col > visual_col ? col - visual_col : visual_col - col;
        if (dist < best_dist) { best_dist = dist; best = pos; }
    }
    free(order); free(inv);
    return best;
}

/* ---------- Editor ---------- */
typedef struct {
    char **lines;
    size_t nlines, cap;
    size_t row;        /* logical row */
    size_t col_bytes;  /* logical byte column in line */
    size_t top;        /* first visible row */
    bool dirty;
    bool show_help;
    bool confirm_exit;
    bool digit_convert; /* تحويل الأرقام لعربية عند الكتابة، Ctrl+D يبدّله */
    bool show_ws;       /* علامات الفراغ المرئية، Ctrl+W يبدّلها */
    char *path;
    char *self;
    char status[256];
} Editor;

static size_t line_cps(const char *s, uint32_t **out) {
    size_t len = strlen(s), n = 0, cap = 16;
    uint32_t *buf = tibyan_xmalloc(cap * sizeof(uint32_t));
    size_t i = 0;
    while (i < len) {
        uint32_t cp;
        size_t step = tibyan_utf8_decode(s + i, len - i, &cp);
        if (n == cap) { cap *= 2; buf = tibyan_xrealloc(buf, cap * sizeof(uint32_t)); }
        buf[n++] = cp;
        i += step ? step : 1;
    }
    *out = buf;
    return n;
}
static size_t col_cp_index(Editor *e) {
    const char *s = e->lines[e->row];
    size_t len = strlen(s), i = 0, idx = 0;
    while (i < e->col_bytes && i < len) { i = tibyan_utf8_next(s, len, i); idx++; }
    return idx;
}
static void set_col_cp(Editor *e, size_t idx) {
    const char *s = e->lines[e->row];
    size_t len = strlen(s), i = 0;
    while (idx > 0 && i < len) { i = tibyan_utf8_next(s, len, i); idx--; }
    e->col_bytes = i;
}
static void editor_insert_line(Editor *e, size_t at, char *line) {
    if (e->nlines == e->cap) {
        e->cap = e->cap ? e->cap * 2 : 16;
        e->lines = tibyan_xrealloc(e->lines, e->cap * sizeof(char *));
    }
    memmove(&e->lines[at+1], &e->lines[at], (e->nlines - at) * sizeof(char *));
    e->lines[at] = line;
    e->nlines++;
}
static void editor_load(Editor *e) {
    FILE *f = fopen(e->path, "rb");
    if (!f) {
        editor_insert_line(e, 0, tibyan_xstrdup(""));
        snprintf(e->status, sizeof e->status, "ملف جديد");
        return;
    }
    fclose(f);
    char *src = read_entire_file(e->path, e->path, 1);
    char *p = src;
    for (;;) {
        char *nl = strchr(p, '\n');
        if (!nl) { editor_insert_line(e, e->nlines, tibyan_xstrdup(p)); break; }
        size_t len = (size_t)(nl - p);
        if (len > 0 && p[len-1] == '\r') len--;
        editor_insert_line(e, e->nlines, tibyan_xstrndup(p, len));
        p = nl + 1;
        if (!*p) break; /* trailing newline terminates last line */
    }
    free(src);
    if (e->nlines == 0) editor_insert_line(e, 0, tibyan_xstrdup(""));
}
static bool editor_save(Editor *e) {
    FILE *f = fopen(e->path, "wb");
    if (!f) {
        snprintf(e->status, sizeof e->status, "تعذّر الحفظ: تأكد من صلاحيات الكتابة");
        return false;
    }
    for (size_t i = 0; i < e->nlines; i++) {
        fputs(e->lines[i], f);
        if (i + 1 < e->nlines) fputc('\n', f);
    }
    fputc('\n', f);
    fclose(f);
    e->dirty = false;
    snprintf(e->status, sizeof e->status, "حُفظ %s", e->path);
    return true;
}

static const char *KEYWORD_LIST[] = {
    "متغير","ثابت","صحيح","عشري","منطقي","فراغ","نص","قائمة","قاموس","أي",
    "صح","خطأ","عدم","لا_شيء","دالة","عرّف","عرف","أرجع","أعِد","اعد",
    "لو","إذا","اذا","وإلا","والا","طالما","بينما","افعل","كرّر","كرر",
    "لكل","في","اختر","طابق","حالة","عندما","افتراضي","غير_ذلك",
    "حاول","التقط","عند_حدوث_خطأ","بنية","سجل","تعداد","خيارات",
    "اطبع","اعرض","اكتب","استورد","اجلب","كسر","توقف","اخرج","استمر",
    "تابع","مرّر","مرر","تخطى","و","أو","او","ليس","خطوة","خارجي", NULL
};
/* عدد مسافات/تابات أول السطر (بايتات، كلها ASCII) ومستواها */
static size_t line_indent_bytes(const char *s) {
    size_t i = 0;
    while (s[i] == ' ' || s[i] == '\t') i++;
    return i;
}
static int line_indent_level(const char *s) {
    int spaces = 0;
    for (size_t i = 0; s[i] == ' ' || s[i] == '\t'; i++)
        spaces += s[i] == '\t' ? 4 : 1;
    return spaces / 4;
}
/* color per logical codepoint index */
static void line_colors(const char *s, const uint32_t *cps, size_t n, int *colors) {
    for (size_t i = 0; i < n; i++) colors[i] = 0;
    /* comments and strings by byte scan mapped roughly by cp index */
    size_t byte_i = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[byte_i] == '/' && s[byte_i+1] == '/') {
            for (size_t k = i; k < n; k++) colors[k] = 90;
            return;
        }
        if (s[byte_i] == '"') {
            colors[i] = 33;
            size_t j = i + 1;
            size_t bj = tibyan_utf8_next(s, strlen(s), byte_i);
            while (j < n && s[bj] != '"') {
                colors[j] = 33;
                bj = tibyan_utf8_next(s, strlen(s), bj);
                j++;
            }
            if (j < n) colors[j] = 33;
            i = j;
            byte_i = bj;
        }
        byte_i = tibyan_utf8_next(s, strlen(s), byte_i);
    }
    for (size_t i = 0; i < n;) {
        uint32_t cp = cps[i];
        if ((cp >= '0' && cp <= '9') || (cp >= 0x0660 && cp <= 0x0669)) {
            while (i < n && ((cps[i] >= '0' && cps[i] <= '9') ||
                   (cps[i] >= 0x0660 && cps[i] <= 0x0669) ||
                   cps[i] == '.' || cps[i] == 0x066B))
                colors[i++] = 36;
            continue;
        }
        if (tibyan_cp_is_arabic(cp) || (cp >= 'a' && cp <= 'z') || cp == '_') {
            size_t j = i;
            while (j < n && (tibyan_cp_is_arabic(cps[j]) ||
                   (cps[j] >= 'a' && cps[j] <= 'z') ||
                   (cps[j] >= '0' && cps[j] <= '9') || cps[j] == '_')) j++;
            /* build word */
            char word[128]; size_t w = 0;
            for (size_t k = i; k < j && w + 4 < sizeof word; k++)
                w += tibyan_utf8_encode(cps[k], word + w);
            word[w] = 0;
            for (int k = 0; KEYWORD_LIST[k]; k++) {
                if (strcmp(word, KEYWORD_LIST[k]) == 0) {
                    for (size_t m = i; m < j; m++) colors[m] = 35;
                    break;
                }
            }
            i = j;
            continue;
        }
        if (strchr("+-*/^=<>!&|", (int)cp)) colors[i] = 34;
        i++;
    }
}

static void render(Editor *e) {
    int rows = 24, cols = 80;
#ifdef _WIN32
    CONSOLE_SCREEN_BUFFER_INFO csbi;
    if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
        cols = csbi.srWindow.Right - csbi.srWindow.Left + 1;
        rows = csbi.srWindow.Bottom - csbi.srWindow.Top + 1;
    }
#else
    struct winsize ws;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &ws) == 0 && ws.ws_row > 0) {
        rows = ws.ws_row; cols = ws.ws_col;
    }
#endif
    int text_rows = rows - 3;
    if (text_rows < 1) text_rows = 1;
    if (e->row < e->top) e->top = e->row;
    if (e->row >= e->top + (size_t)text_rows) e->top = e->row - (size_t)text_rows + 1;
    fputs("\x1b[H\x1b[2J", stdout);
    printf("\x1b[7m تبيان: %s%s \x1b[0m\r\n", e->path, e->dirty ? " *" : "");
    /* هامش ثابت على الحافة اليمنى: أرقام الأسطر أقصى اليمين، وقبلها
       دليل عمودي لكل مستوى مسافة. المسافة البادئة لا تُرسم مسافات نص
       (خوارزمية الاتجاه قد تحرّكها)، بل هامشًا على اليمين، فيبقى
       الدليل ظاهرًا حتى لو بدأ السطر برقم أو كلمة لاتينية. */
    int max_level = 1;
    for (size_t i = 0; i < e->nlines; i++) {
        int lv = line_indent_level(e->lines[i]);
        if (lv > max_level) max_level = lv;
    }
    if (max_level > 12) max_level = 12;
    int num_w = 6;
    int guide_w = max_level * 2;
    int margin_w = num_w + guide_w + 1;
    int margin_start = cols - margin_w;
    if (margin_start < 10) margin_start = 10;
    int content_w = margin_start - 1;
    size_t cursor_x = (size_t)margin_start, cursor_y = 2;
    for (int vr = 0; vr < text_rows; vr++) {
        size_t r = e->top + (size_t)vr;
        if (r >= e->nlines) { fputs("\r\n", stdout); continue; }
        const char *line = e->lines[r];
        size_t indent_b = line_indent_bytes(line);
        int level = line_indent_level(line);
        /* أدلة المستويات في الهامش الأيمن */
        for (int k = 1; k <= level && k <= max_level; k++) {
            int gx = margin_start + guide_w - k * 2;
            printf("\x1b[%d;%dH\x1b[90m%s\x1b[0m", vr + 2, gx + 1,
                   e->show_ws ? "··" : "│ ");
        }
        {
            char gutter_ar[64];
            tibyan_arabic_number((long long)(r + 1), gutter_ar, sizeof gutter_ar);
            printf("\x1b[%d;%dH%5s ", vr + 2, cols - num_w + 1, gutter_ar);
        }
        /* النص بلا مسافته البادئة، محاذى لليمين قبل الهامش */
        uint32_t *cps = NULL;
        size_t n = line_cps(line + indent_b, &cps);
        size_t *order = tibyan_xmalloc((n ? n : 1) * sizeof(size_t));
        int *levels = tibyan_xmalloc((n ? n : 1) * sizeof(int));
        visual_order_levels(cps, n, order, levels);
        uint32_t *shaped = tibyan_xmalloc((n ? n : 1) * sizeof(uint32_t));
        for (size_t i = 0; i < n; i++) {
            bool jp = i > 0 && is_dual_joining(cps[i-1]) &&
                      (is_dual_joining(cps[i]) || is_right_joining(cps[i]));
            bool jn = is_dual_joining(cps[i]) && i + 1 < n &&
                      (is_dual_joining(cps[i+1]) || is_right_joining(cps[i+1]));
            if (cps[i] == 0x0644 && i + 1 < n && lam_alef(cps[i+1], jp))
                shaped[i] = lam_alef(cps[i+1], jp);
            else if (i > 0 && cps[i-1] == 0x0644 && lam_alef(cps[i], false))
                shaped[i] = 0;
            else
                shaped[i] = tibyan_arabic_shape(cps[i], jp, jn);
        }
        int *colors = tibyan_xmalloc((n ? n : 1) * sizeof(int));
        line_colors(line + indent_b, cps, n, colors);
        size_t vis_len = 0;
        for (size_t v = 0; v < n; v++) if (shaped[order[v]]) vis_len++;
        int start_x = margin_start - 1 - (int)vis_len;
        if (start_x < 0) start_x = 0;
        printf("\x1b[%d;%dH", vr + 2, start_x + 1);
        size_t drawn = 0;
        for (size_t v = 0; v < n && drawn < (size_t)content_w; v++) {
            size_t li = order[v];
            if (!shaped[li]) continue;
            if (colors[li]) printf("\x1b[%dm", colors[li]);
            char buf[4];
            uint32_t glyph = shaped[li];
            if (e->show_ws && glyph == ' ') glyph = 0x00B7;      /* · */
            else if (e->show_ws && glyph == '\t') glyph = 0x2192; /* → */
            else if (glyph == '\t') glyph = ' ';
            if (levels[li] % 2 == 1) glyph = tibyan_mirror_cp(glyph);
            size_t bl = tibyan_utf8_encode(glyph, buf);
            fwrite(buf, 1, bl, stdout);
            if (colors[li]) fputs("\x1b[0m", stdout);
            drawn++;
        }
        if (r == e->row) {
            size_t idx = col_cp_index(e);
            if (idx <= indent_b) {
                /* المؤشر داخل المسافة البادئة يُرسم في منطقة الأدلة */
                int cx = margin_start + guide_w - (int)(idx / 4) * 2 - 1;
                if (idx % 4) cx--;
                if (cx < margin_start) cx = margin_start;
                cursor_x = (size_t)cx;
            } else {
                size_t sidx = idx - indent_b, vcol = 0;
                if (n > 0 && sidx < n) {
                    size_t v = 0;
                    while (v < n && order[v] != sidx) v++;
                    vcol = cp_is_rtl_cell(cps[sidx]) ? v + 1 : v;
                } else if (n > 0) {
                    size_t v = 0;
                    while (v < n && order[v] != n - 1) v++;
                    vcol = cp_is_rtl_cell(cps[n-1]) ? v : v + 1;
                }
                cursor_x = (size_t)start_x + vcol;
            }
            if (cursor_x >= (size_t)cols) cursor_x = (size_t)cols - 1;
            cursor_y = (size_t)(vr + 2);
        }
        free(cps); free(order); free(levels); free(shaped); free(colors);
        fputs("\r\n", stdout);
    }
    {
        char row_ar[64], col_ar[64], level_ar[64];
        tibyan_arabic_number((long long)(e->row + 1), row_ar, sizeof row_ar);
        tibyan_arabic_number((long long)(col_cp_index(e) + 1), col_ar, sizeof col_ar);
        tibyan_arabic_number((long long)line_indent_level(e->lines[e->row]),
                             level_ar, sizeof level_ar);
        printf("\x1b[%d;1H\x1b[7m سطر %s، عمود %s، مستوى المسافة %s | أرقام: %s (Ctrl+D) %s \x1b[0m\r\n",
               rows - 1, row_ar, col_ar, level_ar,
               e->digit_convert ? "عربية ٠١٢٣" : "غربية 123", e->status);
    }
    if (e->show_help)
        printf("Ctrl+S حفظ | Ctrl+X خروج | Ctrl+R حفظ وتشغيل | Ctrl+D تبديل الأرقام | Ctrl+W علامات الفراغ | Ctrl+G مساعدة");
    else
        printf("Ctrl+G مساعدة");
    printf("\x1b[%zu;%zuH", cursor_y, cursor_x + 1);
    fflush(stdout);
}

static void insert_text(Editor *e, const char *text, size_t len) {
    char *line = e->lines[e->row];
    size_t llen = strlen(line);
    char *nl = tibyan_xmalloc(llen + len + 1);
    memcpy(nl, line, e->col_bytes);
    memcpy(nl + e->col_bytes, text, len);
    memcpy(nl + e->col_bytes + len, line + e->col_bytes, llen - e->col_bytes + 1);
    free(line);
    e->lines[e->row] = nl;
    e->col_bytes += len;
    e->dirty = true;
    e->confirm_exit = false;
}
static void delete_range(Editor *e, size_t from, size_t to) {
    char *line = e->lines[e->row];
    size_t llen = strlen(line);
    memmove(line + from, line + to, llen - to + 1);
    e->dirty = true;
    e->confirm_exit = false;
}

#ifndef _WIN32
static struct termios orig_termios;
#endif
static bool raw_on = false;
#ifdef _WIN32
static DWORD orig_in_mode = 0, orig_out_mode = 0;
#endif
static void raw_enable(void) {
#ifdef _WIN32
    HANDLE hin = GetStdHandle(STD_INPUT_HANDLE);
    HANDLE hout = GetStdHandle(STD_OUTPUT_HANDLE);
    SetConsoleCP(CP_UTF8);
    SetConsoleOutputCP(CP_UTF8);
    DWORD in_mode = 0, out_mode = 0;
    if (GetConsoleMode(hin, &in_mode)) {
        in_mode &= ~(ENABLE_ECHO_INPUT | ENABLE_LINE_INPUT |
                     ENABLE_PROCESSED_INPUT);
        in_mode |= ENABLE_VIRTUAL_TERMINAL_INPUT;
        SetConsoleMode(hin, in_mode);
    }
    if (GetConsoleMode(hout, &out_mode)) {
        out_mode |= ENABLE_VIRTUAL_TERMINAL_PROCESSING;
        SetConsoleMode(hout, out_mode);
    }
#else
    struct termios raw = orig_termios;
    raw.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
    raw.c_oflag &= ~(OPOST);
    raw.c_cflag |= CS8;
    raw.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &raw);
#endif
    raw_on = true;
}
static void raw_disable(void) {
    if (!raw_on) return;
#ifdef _WIN32
    SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), orig_in_mode);
    SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), orig_out_mode);
#else
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &orig_termios);
#endif
    raw_on = false;
}
static int editor_read_byte(void) {
#ifdef _WIN32
    int c = _getch();
    if (c == 0 || c == 0xE0) {
        /* مفتاح خاص: حوّله لتسلسل هروب ANSI */
        int c2 = _getch();
        static const struct { int code; char seq; } keys[] = {
            {72, 'A'}, {80, 'B'}, {77, 'C'}, {75, 'D'},
            {71, 'H'}, {79, 'F'}, {73, '5'}, {81, '6'}, {83, '3'}
        };
        for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
            if (keys[i].code == c2) {
                /* ضع التسلسل في مخزن صغير يُقرأ تباعًا */
                extern int tibyan_editor_pending[4];
                extern int tibyan_editor_pending_n;
                tibyan_editor_pending[0] = '[';
                tibyan_editor_pending[1] = keys[i].seq;
                tibyan_editor_pending_n = 2;
                if (keys[i].seq == '3' || keys[i].seq == '5' ||
                    keys[i].seq == '6') {
                    tibyan_editor_pending[2] = '~';
                    tibyan_editor_pending_n = 3;
                }
                return 27;
            }
        }
        return -2;
    }
    return c;
#else
    char ch;
    ssize_t r = read(STDIN_FILENO, &ch, 1);
    if (r <= 0) return -1;
    return (unsigned char)ch;
#endif
}
int tibyan_editor_pending[4];
int tibyan_editor_pending_n = 0;
static int editor_next_byte(void) {
    if (tibyan_editor_pending_n > 0) {
        int c = tibyan_editor_pending[0];
        memmove(&tibyan_editor_pending[0], &tibyan_editor_pending[1],
                (size_t)(--tibyan_editor_pending_n) * sizeof(int));
        return c;
    }
    return editor_read_byte();
}

static void editor_run_program(Editor *e) {
    if (!editor_save(e)) return;
    raw_disable();
    printf("\x1b[H\x1b[2J--- تشغيل %s ---\n", e->path);
    fflush(stdout);
#ifdef _WIN32
    char cmd[4096];
    snprintf(cmd, sizeof cmd, "\"%s\" run \"%s\"", e->self, e->path);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    if (CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, INFINITE);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    } else {
        snprintf(cmd, sizeof cmd, "tibyan run \"%s\"", e->path);
        if (CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, INFINITE);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
        }
    }
#else
    pid_t pid = fork();
    if (pid == 0) {
        execl(e->self, e->self, "run", e->path, (char *)NULL);
        execlp("tibyan", "tibyan", "run", e->path, (char *)NULL);
        _exit(127);
    }
    int status = 0;
    if (pid > 0) waitpid(pid, &status, 0);
#endif
    printf("\n--- انتهى التشغيل، اضغط أي مفتاح للعودة للمحرر ---\n");
    fflush(stdout);
#ifdef _WIN32
    (void)_getch();
#else
    struct termios t = orig_termios;
    t.c_lflag &= ~(ICANON | ECHO);
    t.c_cc[VMIN] = 1;
    t.c_cc[VTIME] = 0;
    tcsetattr(STDIN_FILENO, TCSAFLUSH, &t);
    char ch;
    ssize_t ignored = read(STDIN_FILENO, &ch, 1);
    (void)ignored;
#endif
    raw_enable();
    snprintf(e->status, sizeof e->status, "عُدت من التشغيل");
}

static void editor_newline(Editor *e) {
    char *line = e->lines[e->row];
    char *rest = tibyan_xstrdup(line + e->col_bytes);
    line[e->col_bytes] = 0;
    /* مسافة تلقائية: مستوى السطر نفسه، ومستوى أعمق بعد فاتح كتلة «:» */
    int spaces = line_indent_level(line) * 4;
    size_t llen = strlen(line);
    while (llen > 0 && (line[llen-1] == ' ' || line[llen-1] == '\t')) llen--;
    if (llen > 0 && line[llen-1] == ':') spaces += 4;
    char *indented = tibyan_xmalloc((size_t)spaces + strlen(rest) + 1);
    memset(indented, ' ', (size_t)spaces);
    strcpy(indented + spaces, rest);
    free(rest);
    editor_insert_line(e, e->row + 1, indented);
    e->row++; e->col_bytes = (size_t)spaces;
    e->dirty = true; e->confirm_exit = false;
}
/* سطر يغلق/يفرّع كتلة (وإلا/التقط/حالة...) ينقص مستوى عند اكتماله بـ«:» */
static void editor_branch_dedent(Editor *e) {
    char *line = e->lines[e->row];
    size_t indent_b = line_indent_bytes(line);
    if (indent_b < 4) return;
    static const char *branch[] = {
        "وإلا", "والا", "التقط", "عند_حدوث_خطأ", "حالة", "عندما",
        "افتراضي", "غير_ذلك", NULL
    };
    const char *body = line + indent_b;
    size_t blen = strlen(body);
    if (blen == 0 || body[blen-1] != ':') return;
    for (int i = 0; branch[i]; i++) {
        size_t wlen = strlen(branch[i]);
        if (strncmp(body, branch[i], wlen) == 0 &&
            (body[wlen] == ':' || body[wlen] == ' ')) {
            memmove(line, line + 4, strlen(line) - 3);
            if (e->col_bytes >= 4) e->col_bytes -= 4;
            e->dirty = true;
            return;
        }
    }
}
/* لصق مؤطّر ESC[200~ ... ESC[201~: النص الملصوق يُدخَل حرفيًا،
   أرقامه الغربية تبقى غربية مهما كان وضع التحويل. */
static void editor_paste(Editor *e) {
    static const char end_seq[] = "\x1b[201~";
    size_t matched = 0;
    for (;;) {
        int rb = editor_next_byte();
        if (rb < 0) return;
        unsigned char c = (unsigned char)rb;
        if (c == (unsigned char)end_seq[matched]) {
            matched++;
            if (end_seq[matched] == 0) return;
            continue;
        }
        if (matched > 0) { /* لم يكن تسلسل النهاية: أدخل ما احتجزناه */
            insert_text(e, end_seq, matched);
            matched = 0;
            if (c == 27) { matched = 1; continue; }
        }
        if (c == '\r' || c == '\n') {
            if (c == '\r') {
                int peek = editor_next_byte();
                if (peek >= 0 && peek != '\n') {
                    /* بايت زائد بعد \r: عالجه في الدورة التالية عبر الاحتجاز */
                    editor_newline(e);
                    if (peek == 27) { matched = 1; continue; }
                    char b = (char)peek;
                    insert_text(e, &b, 1);
                    continue;
                }
            }
            editor_newline(e);
            continue;
        }
        if (c == 27) { matched = 1; continue; }
        if (c < 32 && c != '\t') continue;
        char b = (char)c;
        insert_text(e, &b, 1);
    }
}

int editor_run(const char *path, const char *self_exe) {
#ifdef _WIN32
    if (!_isatty(_fileno(stdin)) || !_isatty(_fileno(stdout))) {
#else
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
#endif
        fprintf(stderr, "خطأ في ملف «%s»، في السطر ١: المحرر يحتاج طرفية تفاعلية\nالإصلاح: شغّل tibyan edit من داخل الطرفية مباشرة\n", path);
        return 1;
    }
    Editor e;
    memset(&e, 0, sizeof e);
    e.digit_convert = true; /* الافتراضي: أرقام عربية عند الكتابة */
    e.path = tibyan_xstrdup(path);
    e.self = tibyan_xstrdup(self_exe ? self_exe : "tibyan");
    editor_load(&e);
#ifdef _WIN32
    GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), &orig_in_mode);
    GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), &orig_out_mode);
#else
    tcgetattr(STDIN_FILENO, &orig_termios);
#endif
    raw_enable();
    fputs("\x1b[?2004h", stdout); /* لصق مؤطّر: الملصوق لا يُحوَّل أبدًا */
    fflush(stdout);
    bool quit = false;
    while (!quit) {
        render(&e);
        int rb = editor_next_byte();
        if (rb == -2) continue;
        if (rb < 0) break;
        unsigned char c = (unsigned char)rb;
        if (c == 19) { editor_save(&e); continue; }          /* Ctrl+S */
        if (c == 4) {                                         /* Ctrl+D */
            e.digit_convert = !e.digit_convert;
            snprintf(e.status, sizeof e.status, "تحويل الأرقام: %s",
                     e.digit_convert ? "مفعّل (عربية)" : "موقوف (غربية)");
            continue;
        }
        if (c == 7) { e.show_help = !e.show_help; continue; } /* Ctrl+G */
        if (c == 23) {                                        /* Ctrl+W */
            e.show_ws = !e.show_ws;
            snprintf(e.status, sizeof e.status, "علامات الفراغ: %s",
                     e.show_ws ? "ظاهرة (· مسافة، → تاب)" : "مخفية");
            continue;
        }
        if (c == '\t') { /* تاب المحرر يُدخل مسافات حتى مضاعف ٤، لا حرف تاب */
            size_t add = 4 - (e.col_bytes % 4);
            insert_text(&e, "    ", add);
            continue;
        }
        if (c == 18) { editor_run_program(&e); continue; }    /* Ctrl+R */
        if (c == 24) {                                        /* Ctrl+X */
            if (e.dirty && !e.confirm_exit) {
                e.confirm_exit = true;
                snprintf(e.status, sizeof e.status,
                         "توجد تعديلات غير محفوظة: Ctrl+S للحفظ أو Ctrl+X مرة أخرى للخروج دون حفظ");
                continue;
            }
            quit = true;
            continue;
        }
        if (c == '\r' || c == '\n') { editor_newline(&e); continue; }
        if (c == 127 || c == 8) { /* Backspace */
            size_t indent_b = line_indent_bytes(e.lines[e.row]);
            if (e.col_bytes > 0 && e.col_bytes <= indent_b) {
                /* داخل المسافة: احذف حتى مستوى سابق دفعة واحدة */
                size_t target = ((e.col_bytes - 1) / 4) * 4;
                delete_range(&e, target, e.col_bytes);
                e.col_bytes = target;
            } else if (e.col_bytes > 0) {
                size_t prev = tibyan_utf8_prev(e.lines[e.row], e.col_bytes);
                delete_range(&e, prev, e.col_bytes);
                e.col_bytes = prev;
            } else if (e.row > 0) {
                size_t prev_len = strlen(e.lines[e.row - 1]);
                size_t cur_len = strlen(e.lines[e.row]);
                char *joined = tibyan_xmalloc(prev_len + cur_len + 1);
                memcpy(joined, e.lines[e.row - 1], prev_len);
                memcpy(joined + prev_len, e.lines[e.row], cur_len + 1);
                free(e.lines[e.row - 1]); free(e.lines[e.row]);
                e.lines[e.row - 1] = joined;
                memmove(&e.lines[e.row], &e.lines[e.row + 1],
                        (e.nlines - e.row - 1) * sizeof(char *));
                e.nlines--; e.row--; e.col_bytes = prev_len; e.dirty = true;
            }
            continue;
        }
        if (c == 27) { /* escape sequence */
            int s0 = editor_next_byte();
            if (s0 < 0) continue;
            char params[16]; size_t pn = 0; int final = -1;
            if (s0 == '[') {
                for (;;) {
                    int b = editor_next_byte();
                    if (b < 0) break;
                    if (b >= 0x40 && b <= 0x7E) { final = b; break; }
                    if (pn + 1 < sizeof params) params[pn++] = (char)b;
                }
            } else if (s0 == 'O') {
                final = editor_next_byte();
            } else continue;
            params[pn] = 0;
            if (final == '~' && strcmp(params, "200") == 0) {
                editor_paste(&e); /* ملصوق: بلا تحويل أرقام */
                continue;
            }
            uint32_t *cps = NULL;
            size_t n = line_cps(e.lines[e.row], &cps);
            size_t idx = col_cp_index(&e);
            size_t vcol = tibyan_logical_to_visual_col(cps, n, idx);
            if (final == '~' && strcmp(params, "3") == 0) { /* Delete */
                size_t len = strlen(e.lines[e.row]);
                if (e.col_bytes < len) {
                    size_t next = tibyan_utf8_next(e.lines[e.row], len, e.col_bytes);
                    delete_range(&e, e.col_bytes, next);
                } else if (e.row + 1 < e.nlines) {
                    size_t next_len = strlen(e.lines[e.row+1]);
                    char *joined = tibyan_xmalloc(len + next_len + 1);
                    memcpy(joined, e.lines[e.row], len);
                    memcpy(joined + len, e.lines[e.row+1], next_len + 1);
                    free(e.lines[e.row]); free(e.lines[e.row+1]);
                    e.lines[e.row] = joined;
                    memmove(&e.lines[e.row+1], &e.lines[e.row+2],
                            (e.nlines - e.row - 2) * sizeof(char *));
                    e.nlines--; e.dirty = true;
                }
            } else if (final == '~' && (strcmp(params, "5") == 0 ||
                                        strcmp(params, "6") == 0)) {
                if (params[0] == '5') e.row = e.row > 10 ? e.row - 10 : 0;
                else { e.row += 10; if (e.row >= e.nlines) e.row = e.nlines - 1; }
                set_col_cp(&e, idx);
            } else switch (final) {
            case 'C': /* visual right */
                set_col_cp(&e, tibyan_visual_col_to_logical(cps, n, vcol + 1));
                break;
            case 'D': /* visual left */
                set_col_cp(&e, tibyan_visual_col_to_logical(cps, n, vcol > 0 ? vcol - 1 : 0));
                break;
            case 'A': if (e.row > 0) { e.row--; set_col_cp(&e, idx); } break;
            case 'B': if (e.row + 1 < e.nlines) { e.row++; set_col_cp(&e, idx); } break;
            case 'H': e.col_bytes = 0; break;
            case 'F': e.col_bytes = strlen(e.lines[e.row]); break;
            default: break;
            }
            free(cps);
            continue;
        }
        if (c < 32 && c != '\t') continue;
        if ((c >= '0' && c <= '9') || c == '.') {
            /* كتابة رقم: يُحوَّل لعربي افتراضيًا، والنقطة بعد رقم إلى ٫
               (نقطة الحقل بعد اسم تبقى نقطة). Ctrl+D يبدّل الوضع. */
            bool prev_digit = false;
            if (e.col_bytes > 0) {
                size_t prev = tibyan_utf8_prev(e.lines[e.row], e.col_bytes);
                uint32_t pcp;
                tibyan_utf8_decode(e.lines[e.row] + prev,
                                   e.col_bytes - prev, &pcp);
                prev_digit = tibyan_bidi_class(pcp) == TBN_BIDI_AN ||
                             tibyan_bidi_class(pcp) == TBN_BIDI_EN;
            }
            uint32_t cp = tibyan_editor_convert_key(c, e.digit_convert, prev_digit);
            char text[4];
            size_t tlen = tibyan_utf8_encode(cp, text);
            insert_text(&e, text, tlen);
            continue;
        }
        /* read rest of UTF-8 sequence */
        char text[4]; text[0] = (char)c; size_t tlen = 1;
        int need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        while ((int)tlen < need) {
            int rr = editor_next_byte();
            if (rr < 0) break;
            text[tlen++] = (char)rr;
        }
        insert_text(&e, text, tlen);
        if (c == ':') editor_branch_dedent(&e);
    }
    fputs("\x1b[?2004l", stdout);
    raw_disable();
    printf("\x1b[H\x1b[2J");
    return 0;
}


#ifdef TIBYAN_EDITOR_TEST
#include <assert.h>
static size_t decode_all(const char *s, uint32_t *out) {
    size_t len = strlen(s), i = 0, n = 0;
    while (i < len) {
        uint32_t cp;
        size_t step = tibyan_utf8_decode(s + i, len - i, &cp);
        out[n++] = cp;
        i += step;
    }
    return n;
}
int main(void) {
    /* UTF-8 cursor movement never splits a character */
    const char *s = "متغير س = 10";
    size_t len = strlen(s), pos = 0, steps = 0;
    while (pos < len) { pos = tibyan_utf8_next(s, len, pos); steps++; }
    assert(steps == 12);
    while (pos > 0) { pos = tibyan_utf8_prev(s, pos); steps--; }
    assert(steps == 0 && pos == 0);

    /* Shaping: ب medial inside كتب, lam-alef ligature */
    uint32_t cps[32], shaped[32];
    size_t n = decode_all("كتب", cps);
    size_t m = tibyan_shape_line(cps, n, shaped);
    assert(m == 3);
    assert(shaped[0] == 0xFEDB); /* ك initial */
    assert(shaped[1] == 0xFE98); /* ت medial */
    assert(shaped[2] == 0xFE90); /* ب final */
    n = decode_all("لا", cps);
    m = tibyan_shape_line(cps, n, shaped);
    assert(m == 1 && shaped[0] == 0xFEFB);
    n = decode_all("سلام", cps);
    m = tibyan_shape_line(cps, n, shaped);
    assert(m == 3); /* س + لا + م */

    /* Visual order + cursor mapping on mixed Arabic/digits/parens */
    n = decode_all("متغير س: صحيح = 10", cps);
    size_t order[64];
    tibyan_visual_order(cps, n, order);
    /* digits keep LTR order at the visual left end */
    assert(cps[order[0]] == '1' && cps[order[1]] == '0');
    /* first logical char (م) is at visual right end */
    assert(order[n-1] == 0);
    for (size_t p = 0; p <= n; p++) {
        size_t vcol = tibyan_logical_to_visual_col(cps, n, p);
        size_t back = tibyan_visual_col_to_logical(cps, n, vcol);
        assert(tibyan_logical_to_visual_col(cps, n, back) == vcol);
    }
    n = decode_all("اطبع(جمع(2, 3))", cps);
    tibyan_visual_order(cps, n, order);
    /* the digit 2 appears visually before 3 (LTR inside) */
    size_t v2 = (size_t)-1, v3 = (size_t)-1;
    for (size_t v = 0; v < n; v++) {
        if (cps[order[v]] == '2') v2 = v;
        if (cps[order[v]] == '3') v3 = v;
    }
    assert(v2 < v3);
    /* Bidi mirroring of brackets in RTL context */
    assert(tibyan_mirror_cp('(') == ')' && tibyan_mirror_cp(')') == '(');
    assert(tibyan_mirror_cp('[') == ']' && tibyan_mirror_cp('{') == '}');
    assert(tibyan_mirror_cp('<') == '>' && tibyan_mirror_cp('x') == 'x');
    n = decode_all("لو (س > 10) { اطبع(س) }", cps);
    {
        int levels[64];
        tibyan_visual_order(cps, n, order);
        visual_order_levels(cps, n, order, levels);
        /* logical '(' and ')' sit at odd (RTL) level -> mirrored glyphs */
        for (size_t i = 0; i < n; i++)
            if (cps[i] == '(' || cps[i] == ')')
                assert(levels[i] % 2 == 1);
    }
    /* Long line: visual->logical stays correct (and linear) */
    {
        static uint32_t big[4000];
        static size_t border[4000];
        size_t bn = 0;
        const char *unit = "متغير س = 123 + ";
        uint32_t ucps[32];
        size_t un = decode_all(unit, ucps);
        while (bn + un <= 4000) {
            memcpy(big + bn, ucps, un * sizeof(uint32_t));
            bn += un;
        }
        tibyan_visual_order(big, bn, border);
        for (size_t pos = 0; pos <= bn; pos += 97) {
            size_t vcol = tibyan_logical_to_visual_col(big, bn, pos);
            size_t back = tibyan_visual_col_to_logical(big, bn, vcol);
            assert(tibyan_logical_to_visual_col(big, bn, back) == vcol);
        }
    }
    /* AN: الأرقام العربية فئة AN لا EN، والغربية EN */
    assert(tibyan_bidi_class(0x0664) == TBN_BIDI_AN); /* ٤ */
    assert(tibyan_bidi_class('4') == TBN_BIDI_EN);
    assert(tibyan_bidi_class(0x0633) == TBN_BIDI_R);  /* س */
    /* تحويل الكتابة: رقم إلى عربي، نقطة بعد رقم إلى ٫، والإيقاف يعيد الغربي */
    assert(tibyan_editor_convert_key('4', true, false) == 0x0664);
    assert(tibyan_editor_convert_key('.', true, true) == 0x066B);
    assert(tibyan_editor_convert_key('.', true, false) == '.');
    assert(tibyan_editor_convert_key('4', false, false) == '4');
    /* المؤشر داخل عدد عربي: مواضع الإدخال حول ٤٢٣ متتابعة بصريًا
       من اليسار لليمين كعدد، لا معكوسة كحروف عربية */
    n = decode_all("س = ٤٢٣", cps);
    {
        /* logical: س(0) space(1) =(2) space(3) ٤(4) ٢(5) ٣(6) */
        size_t c4 = tibyan_logical_to_visual_col(cps, n, 4);
        size_t c5 = tibyan_logical_to_visual_col(cps, n, 5);
        size_t c6 = tibyan_logical_to_visual_col(cps, n, 6);
        size_t c7 = tibyan_logical_to_visual_col(cps, n, 7);
        assert(c5 == c4 + 1 && c6 == c5 + 1 && c7 == c6 + 1);
        assert(tibyan_visual_col_to_logical(cps, n, c5) == 5);
        assert(tibyan_visual_col_to_logical(cps, n, c6) == 6);
    }
    printf("editor tests: OK\n");
    return 0;
}
#endif
