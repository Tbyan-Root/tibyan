#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include "tools.h"
#include "ast.h"
#include "lexer.h"
#include "parser.h"
#include "stdlib.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifndef _WIN32
#include <dirent.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <io.h>
#endif

/* ---------- مساعدات عامة ---------- */
typedef struct { char *buf; size_t len, cap; } StrBuf;
static void sb_putn(StrBuf *b, const char *s, size_t n) {
    if (b->len + n + 1 > b->cap) {
        b->cap = (b->len + n + 1) * 2 + 64;
        b->buf = tibyan_xrealloc(b->buf, b->cap);
    }
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = 0;
}
static void sb_puts(StrBuf *b, const char *s) { sb_putn(b, s, strlen(s)); }
static void sb_putc(StrBuf *b, char c) { sb_putn(b, &c, 1); }
static char *sb_finish(StrBuf *b) {
    if (!b->buf) return tibyan_xstrdup("");
    return b->buf;
}

static char *read_file_raw(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    StrBuf b = {0};
    char chunk[4096];
    size_t r;
    while ((r = fread(chunk, 1, sizeof chunk, f)) > 0) sb_putn(&b, chunk, r);
    fclose(f);
    return sb_finish(&b);
}
static bool write_file_raw(const char *path, const char *data) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    fwrite(data, 1, strlen(data), f);
    fclose(f);
    return true;
}
static void tool_error(const char *what, const char *fix) {
    fprintf(stderr, "خطأ: %s\nالإصلاح: %s\n", what, fix);
}
/* اقتباس مسار لصدفة POSIX/Windows بعلامات مفردة */
static char *shell_quote(const char *s) {
    StrBuf b = {0};
    sb_putc(&b, '\'');
    for (const char *p = s; *p; p++) {
        if (*p == '\'') sb_puts(&b, "'\\''");
        else sb_putc(&b, *p);
    }
    sb_putc(&b, '\'');
    return sb_finish(&b);
}
static bool starts_with(const char *s, const char *prefix) {
    return strncmp(s, prefix, strlen(prefix)) == 0;
}
static char *trim_dup(const char *s) {
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t n = strlen(s);
    while (n > 0 && (s[n-1] == ' ' || s[n-1] == '\t' || s[n-1] == '\r' ||
                     s[n-1] == '\n')) n--;
    return tibyan_xstrndup(s, n);
}

/* ================= المنسّق tibyan fmt =================
   حتمي ومتطابق عند التكرار (idempotent)، يحفظ التعليقات، ولا يغيّر
   المعنى: تنسيق برامج الاختبار يعطي الناتج نفسه بايتًا ببايت.
   القواعد: جملة في كل سطر، مسافة بادئة ٤ مسافات بلا أقواس معقوفة
   للكتل (تتحول الصيغة القديمة إليها)، مسافة حول العوامل الثنائية،
   الأسماء العربية كما هي، والأرقام تُكتب عربية مشرققية بفاصلة ٫. */
typedef enum { FT_IDENT, FT_NUM, FT_STR, FT_COMMENT, FT_OP } FTokKind;
typedef struct {
    FTokKind kind;
    char *text;
    int line;
    bool blank_before;
    int level; /* مستوى المسافة البادئة لأول رمز في السطر، أو -1 */
} FTok;
typedef struct { FTok *toks; size_t n, cap; } FTokList;
static int ftok_level_next = -1;
static int ftok_bracket_depth = 0;
static void ftok_push(FTokList *l, FTokKind k, const char *text, size_t n,
                      int line, bool blank) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 64;
        l->toks = tibyan_xrealloc(l->toks, l->cap * sizeof(FTok));
    }
    l->toks[l->n].kind = k;
    l->toks[l->n].text = tibyan_xstrndup(text, n);
    l->toks[l->n].line = line;
    l->toks[l->n].blank_before = blank;
    l->toks[l->n].level = ftok_level_next;
    ftok_level_next = -1;
    if (k == FT_OP && n == 1 &&
        (text[0] == '(' || text[0] == '[' || text[0] == '{'))
        ftok_bracket_depth++;
    else if (k == FT_OP && n == 1 &&
             (text[0] == ')' || text[0] == ']' || text[0] == '}')) {
        if (ftok_bracket_depth > 0) ftok_bracket_depth--;
    }
    l->n++;
}
static bool is_ar_digit_at(const unsigned char *s, size_t i) {
    return s[i] == 0xD9 && s[i+1] >= 0xA0 && s[i+1] <= 0xA9;
}
static bool is_digit_at(const unsigned char *s, size_t i) {
    return (s[i] >= '0' && s[i] <= '9') || is_ar_digit_at(s, i);
}
/* تطبيع رقم: أرقام عربية، ٫ عشرية، بلا فواصل آلاف */
static char *normalize_number(const char *text, size_t n) {
    StrBuf b = {0};
    const unsigned char *s = (const unsigned char *)text;
    for (size_t i = 0; i < n;) {
        if (s[i] >= '0' && s[i] <= '9') {
            char d[2] = {(char)0xD9, (char)(0xA0 + (s[i] - '0'))};
            sb_putn(&b, d, 2); i++;
        } else if (s[i] == '.' && i > 0 && i + 1 < n &&
                   is_digit_at(s, i >= 2 && is_ar_digit_at(s, i - 2) ? i - 2 : i - 1) &&
                   is_digit_at(s, i + 1)) {
            char d[2] = {(char)0xD9, (char)0xAB};
            sb_putn(&b, d, 2); i++;
        } else if (s[i] == '_' || (s[i] == 0xD9 && s[i+1] == 0xAC)) {
            i += s[i] == '_' ? 1 : 2;
        } else {
            sb_putc(&b, (char)s[i]); i++;
        }
    }
    return sb_finish(&b);
}
static bool fmt_scan(const char *src, FTokList *out) {
    const unsigned char *s = (const unsigned char *)src;
    size_t i = 0;
    int line = 1, newlines = 0;
    ftok_level_next = -1;
    ftok_bracket_depth = 0;
    int indent_stack[128]; int indent_sp = 0;
    indent_stack[0] = 0;
    bool line_start = true;
    int line_col = 0;
    if (s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF) i = 3;
    while (s[i]) {
        unsigned char c = s[i];
        if (c == '\n') {
            line++; newlines++; i++;
            line_start = true; line_col = 0;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') {
            if (line_start) {
                if (c == '\t') line_col += 4 - (line_col % 4);
                else if (c == ' ') line_col++;
            }
            i++; continue;
        }
        if (line_start) {
            bool comment = c == '#' || (c == '/' && s[i+1] == '/') ||
                           (c == '/' && s[i+1] == '*');
            if (ftok_bracket_depth == 0 && !comment) {
                if (line_col > indent_stack[indent_sp]) {
                    if (indent_sp + 1 < 128)
                        indent_stack[++indent_sp] = line_col;
                } else {
                    while (indent_sp > 0 && line_col < indent_stack[indent_sp])
                        indent_sp--;
                }
                ftok_level_next = indent_sp;
            } else if (comment && ftok_bracket_depth == 0) {
                /* التعليق بمستوى مسافته هو، لا بمستوى الكتلة قبله */
                ftok_level_next = line_col / 4;
            }
            line_start = false;
            line_col = 0;
        }
        bool blank = newlines >= 2;
        newlines = 0;
        int tok_line = line;
        if ((c == '/' && s[i+1] == '/') || c == '#') {
            size_t start = i;
            while (s[i] && s[i] != '\n') i++;
            size_t end = i;
            while (end > start && (s[end-1] == ' ' || s[end-1] == '\t' ||
                                   s[end-1] == '\r')) end--;
            ftok_push(out, FT_COMMENT, (const char *)s + start, end - start,
                      tok_line, blank);
            continue;
        }
        if (c == '/' && s[i+1] == '*') {
            size_t start = i;
            i += 2;
            while (s[i] && !(s[i] == '*' && s[i+1] == '/')) {
                if (s[i] == '\n') line++;
                i++;
            }
            if (s[i]) i += 2;
            ftok_push(out, FT_COMMENT, (const char *)s + start, i - start,
                      tok_line, blank);
            continue;
        }
        if (c == '"' || c == '\'' ||
            (c == '$' && (s[i+1] == '"' || s[i+1] == '\''))) {
            /* النص بعلامة مزدوجة أو مفردة، كما يقبله المحلل المعجمي تمامًا:
               المنسّق لا يرفض ملفًا يشغّله المترجم */
            size_t start = i;
            if (c == '$') i++;
            unsigned char quote = s[i];
            i++; /* opening quote */
            while (s[i] && s[i] != quote && s[i] != '\n') {
                if (s[i] == '\\' && s[i+1]) i++;
                i++;
            }
            if (s[i] == quote) i++;
            ftok_push(out, FT_STR, (const char *)s + start, i - start,
                      tok_line, blank);
            continue;
        }
        if (is_digit_at(s, i)) {
            size_t start = i;
            /* بادئة ست عشرية/ثنائية */
            size_t first_len = is_ar_digit_at(s, i) ? 2 : 1;
            bool zero = (c == '0') || (is_ar_digit_at(s, i) && s[i+1] == 0xA0);
            if (zero && (s[i+first_len] == 'x' || s[i+first_len] == 'X' ||
                         s[i+first_len] == 'b' || s[i+first_len] == 'B')) {
                i += first_len + 1;
                while (is_digit_at(s, i) || (s[i] >= 'a' && s[i] <= 'f') ||
                       (s[i] >= 'A' && s[i] <= 'F') || s[i] == '_' ||
                       (s[i] == 0xD9 && s[i+1] == 0xAC))
                    i += s[i] == 0xD9 ? 2 : 1; /* رقم عربي أو ٬: بايتان */
            } else {
                while (is_digit_at(s, i) || s[i] == '_' ||
                       (s[i] == 0xD9 && s[i+1] == 0xAC))
                    i += s[i] == 0xD9 ? 2 : 1; /* رقم عربي أو ٬: بايتان */
                if ((s[i] == '.' && is_digit_at(s, i + 1)) ||
                    (s[i] == 0xD9 && s[i+1] == 0xAB)) {
                    i += s[i] == '.' ? 1 : 2;
                    while (is_digit_at(s, i) || s[i] == '_' ||
                           (s[i] == 0xD9 && s[i+1] == 0xAC))
                        i += s[i] == 0xD9 ? 2 : 1; /* رقم عربي أو ٬: بايتان */
                }
                if (s[i] == 'e' || s[i] == 'E') {
                    size_t j = i + 1;
                    if (s[j] == '+' || s[j] == '-') j++;
                    if (is_digit_at(s, j)) {
                        i = j;
                        while (is_digit_at(s, i))
                            i += s[i] == 0xD9 ? 2 : 1; /* رقم عربي أو ٬: بايتان */
                    }
                }
                if (s[i] == 0xD9 && s[i+1] == 0xAA) i += 2; /* ٪ */
            }
            char *norm = normalize_number((const char *)s + start, i - start);
            ftok_push(out, FT_NUM, norm, strlen(norm), tok_line, blank);
            tibyan_xfree(norm);
            continue;
        }
        if (c >= 0x80 || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            c == '_') {
            /* فاصلة/فاصلة منقوطة/استفهام عربية ليست من الاسم */
            if (c == 0xD8 && s[i+1] == 0x8C) {
                ftok_push(out, FT_OP, "،", strlen("،"), tok_line, blank);
                i += 2; continue;
            }
            if (c == 0xD8 && s[i+1] == 0x9B) {
                ftok_push(out, FT_OP, ";", 1, tok_line, blank);
                i += 2; continue;
            }
            size_t start = i;
            while (s[i] >= 0x80 || (s[i] >= 'a' && s[i] <= 'z') ||
                   (s[i] >= 'A' && s[i] <= 'Z') ||
                   (s[i] >= '0' && s[i] <= '9') || s[i] == '_') {
                if (s[i] == 0xD8 && (s[i+1] == 0x8C || s[i+1] == 0x9B ||
                                     s[i+1] == 0x9F)) break;
                i++;
            }
            ftok_push(out, FT_IDENT, (const char *)s + start, i - start,
                      tok_line, blank);
            continue;
        }
        static const char *ops[] = {
            "->", "==", "!=", "<=", ">=", "&&", "||", "+=", "-=", "*=",
            "/=", "%=", "++", "--", "<<", ">>", "^^", "..", NULL
        };
        bool matched = false;
        for (int k = 0; ops[k]; k++) {
            size_t len = strlen(ops[k]);
            if (strncmp((const char *)s + i, ops[k], len) == 0) {
                ftok_push(out, FT_OP, ops[k], len, tok_line, blank);
                i += len; matched = true; break;
            }
        }
        if (matched) continue;
        if (strchr("(){}[],:;=+-*/^<>!%&|~?.", c)) {
            const char *txt = c == ',' ? "،" : NULL;
            if (txt) ftok_push(out, FT_OP, txt, strlen(txt), tok_line, blank);
            else ftok_push(out, FT_OP, (const char *)s + i, 1, tok_line, blank);
            i++;
            continue;
        }
        return false;
    }
    return true;
}

static bool tok_is(const FTok *t, const char *text) {
    return t && strcmp(t->text, text) == 0;
}
static bool is_stmt_starter(const FTok *t) {
    if (t->kind != FT_IDENT) return false;
    static const char *kw[] = {
        "متغير", "ثابت", "دالة", "خارجي", "بنية", "تعداد", "استورد",
        "اطبع", "اعرض", "اكتب", "لو", "طالما", "بينما", "افعل", "كرّر", "كرر", "لكل", "اختر", "طابق", "حاول", "عرّف", "عرف", "سجل", "خيارات", "اجلب", "أعِد", "اعد", "توقف", "تابع", "مرّر", "مرر",
        "أرجع", "ارجع", "كسر", "استمر", NULL
    };
    for (int i = 0; kw[i]; i++) if (strcmp(t->text, kw[i]) == 0) return true;
    return false;
}
static bool is_keyword(const FTok *t) {
    if (t->kind != FT_IDENT) return false;
    static const char *kw[] = {
        "متغير", "ثابت", "دالة", "عرّف", "عرف", "خارجي", "بنية", "سجل", "تعداد", "خيارات", "استورد", "اجلب",
        "اطبع", "اعرض", "اكتب", "لو", "إذا", "اذا", "وإلا", "والا", "طالما", "بينما", "افعل", "كرّر", "كرر", "لكل", "في",
        "اختر", "طابق", "حالة", "عندما", "افتراضي", "غير_ذلك", "حاول", "التقط", "عند_حدوث_خطأ", "الراجع", "أرجع", "ارجع", "أعِد", "اعد", "أعد", "كسر", "توقف", "اخرج",
        "استمر", "تابع", "مرّر", "مرر", "تخطى", "خطوة", "لا_شيء", "فارغ", "صحيح", "عشري", "منطقي", "فراغ", "نص", "قائمة",
        "قاموس", "أي", "صح", "خطأ", "خطا", "عدم", "و", "أو", "او", "ليس",
        NULL
    };
    for (int i = 0; kw[i]; i++) if (strcmp(t->text, kw[i]) == 0) return true;
    return false;
}
static bool can_end_stmt(const FTok *t) {
    if (!t) return false;
    if (t->kind == FT_NUM || t->kind == FT_STR) return true;
    if (t->kind == FT_IDENT) return !is_keyword(t) || tok_is(t, "صح") ||
        tok_is(t, "خطأ") || tok_is(t, "خطا") || tok_is(t, "عدم") ||
        tok_is(t, "كسر") || tok_is(t, "استمر");
    return tok_is(t, ")") || tok_is(t, "]") || tok_is(t, "}") ||
           tok_is(t, "++") || tok_is(t, "--");
}
typedef enum { BR_BLOCK, BR_MAP, BR_DECL, BR_SWITCH } BraceKind;
typedef struct { BraceKind kind; int indent; } BraceInfo;

/* تحويل الثلاثي القديم «شرط ؟ قيمة : أخرى» إلى «قيمة إذا شرط وإلا أخرى»
   بإعادة ترتيب الرموز، مع تداخل في أي جزء. */
static bool fmt_boundary(const FTok *t) {
    static const char *b[] = {
        "=", "+=", "-=", "*=", "/=", "%=", "،", "(", "[", "{", "}", ";",
        "الراجع", "أرجع", "ارجع", "أعِد", "اعد", "أعد", "اطبع", "اعرض", "اكتب", "لو",
        "طالما", "بينما", "لكل", "اختر", "طابق", "حالة", "عندما",
        "وإلا", "والا", "إذا", "اذا", ":", NULL
    };
    for (int i = 0; b[i]; i++) if (tok_is(t, b[i])) return true;
    return false;
}
static void fmt_ternary_range(FTokList *l, size_t *order, bool *skip,
                              bool *ternary_colon, size_t lo, size_t hi) {
    int depth = 0;
    size_t q = hi;
    for (size_t i = lo; i < hi; i++) {
        FTok *tk = &l->toks[order[i]];
        if (skip[order[i]]) continue;
        if (tok_is(tk, "(") || tok_is(tk, "[") || tok_is(tk, "{")) depth++;
        else if (tok_is(tk, ")") || tok_is(tk, "]") || tok_is(tk, "}")) depth--;
        else if (tok_is(tk, "?")) { q = i; break; }
    }
    if (q == hi) return;
    /* بداية الشرط: رجوعًا حتى حدّ جملة/تعبير */
    size_t cond = q;
    depth = 0;
    while (cond > lo) {
        FTok *tk = &l->toks[order[cond - 1]];
        if (skip[order[cond - 1]]) { cond--; continue; }
        if (tok_is(tk, ")") || tok_is(tk, "]") || tok_is(tk, "}")) depth++;
        else if (tok_is(tk, "(") || tok_is(tk, "[") || tok_is(tk, "{")) {
            if (depth == 0) break;
            depth--;
        } else if (depth == 0 && fmt_boundary(tk)) break;
        cond--;
    }
    /* النقطة المطابقة ونهاية فرع «وإلا» */
    size_t colon = hi;
    depth = 0;
    int nested = 0;
    for (size_t i = q + 1; i < hi; i++) {
        FTok *tk = &l->toks[order[i]];
        if (skip[order[i]]) continue;
        if (tok_is(tk, "(") || tok_is(tk, "[") || tok_is(tk, "{")) depth++;
        else if (tok_is(tk, ")") || tok_is(tk, "]") || tok_is(tk, "}")) {
            if (depth == 0) break;
            depth--;
        } else if (depth == 0 && tok_is(tk, "?")) nested++;
        else if (depth == 0 && tok_is(tk, ":") && nested == 0) {
            colon = i; break;
        } else if (depth == 0 && tok_is(tk, ":") && nested > 0) nested--;
    }
    if (colon == hi) return;
    size_t end = colon + 1;
    depth = 0; nested = 0;
    while (end < hi) {
        FTok *tk = &l->toks[order[end]];
        if (skip[order[end]]) { end++; continue; }
        if (tok_is(tk, "(") || tok_is(tk, "[") || tok_is(tk, "{")) depth++;
        else if (tok_is(tk, ")") || tok_is(tk, "]") || tok_is(tk, "}")) {
            if (depth == 0) break;
            depth--;
        } else if (depth == 0 && tok_is(tk, "?")) nested++;
        else if (depth == 0 && tok_is(tk, ":") && nested > 0) nested--;
        else if (depth == 0 && nested == 0 &&
                 (tok_is(tk, "،") || tok_is(tk, ";") ||
                  tok_is(tk, "وإلا") || tok_is(tk, "والا") ||
                  tok_is(tk, "التقط") || tok_is(tk, "حالة") ||
                  tok_is(tk, "عندما")))
            break;
        else if (depth == 0 && nested == 0 && end > colon + 1) {
            const FTok *pv = &l->toks[order[end - 1]];
            if (tk->line != pv->line && can_end_stmt(pv) &&
                (is_stmt_starter(tk) || tk->kind == FT_IDENT))
                break;
        }
        end++;
    }
    ternary_colon[order[colon]] = true;
    /* الأجزاء الداخلية أولًا، ثم تدوير المقاطع */
    fmt_ternary_range(l, order, skip, ternary_colon, cond, q);
    fmt_ternary_range(l, order, skip, ternary_colon, q + 1, colon);
    fmt_ternary_range(l, order, skip, ternary_colon, colon + 1, end);
    size_t total = end - cond;
    size_t *tmp = tibyan_xmalloc((total ? total : 1) * sizeof(size_t));
    size_t w = 0;
    for (size_t i = q + 1; i < colon; i++) tmp[w++] = order[i];
    tmp[w++] = order[q];
    for (size_t i = cond; i < q; i++) tmp[w++] = order[i];
    tmp[w++] = order[colon];
    for (size_t i = colon + 1; i < end; i++) tmp[w++] = order[i];
    memcpy(order + cond, tmp, total * sizeof(size_t));
    tibyan_xfree(tmp);
    /* ثلاثي آخر بعد هذا في النطاق نفسه */
    fmt_ternary_range(l, order, skip, ternary_colon, end, hi);
}

static char *fmt_print(FTokList *l) {
    /* رموز تُحذف في السطح الجديد: -> وأقواس الشرط/الطباعة و«متغير»
       قبل إسناد مستنتج. وأنواع الأقواس المعقوفة تُحسب مسبقًا. */
    bool *skip = tibyan_xmalloc((l->n ? l->n : 1) * sizeof(bool));
    BraceKind *brace_kind = tibyan_xmalloc((l->n ? l->n : 1) * sizeof(BraceKind));
    bool *ternary_colon = tibyan_xmalloc((l->n ? l->n : 1) * sizeof(bool));
    for (size_t i = 0; i < l->n; i++) {
        skip[i] = false; brace_kind[i] = BR_MAP; ternary_colon[i] = false;
    }
    {
        bool pend_sw = false, pend_decl = false;
        int par = 0;
        BraceKind stack[128]; int sp = 0;
        for (size_t i = 0; i < l->n; i++) {
            FTok *tk = &l->toks[i];
            if (tok_is(tk, "->")) skip[i] = true;
            /* «متغير» لا تُحذف: حذفها يحوّل التصريح إلى إسناد ويغيّر
               معنى الحجب في النطاقات الداخلية */
            if ((tok_is(tk, "اطبع") || tok_is(tk, "اعرض") || tok_is(tk, "اكتب") ||
                 tok_is(tk, "لو") || tok_is(tk, "طالما") || tok_is(tk, "بينما") ||
                 tok_is(tk, "اختر") || tok_is(tk, "طابق") || tok_is(tk, "التقط") ||
                 tok_is(tk, "عند_حدوث_خطأ")) &&
                i + 1 < l->n && tok_is(&l->toks[i+1], "(")) {
                int depth = 0; size_t j = i + 1;
                for (; j < l->n; j++) {
                    if (tok_is(&l->toks[j], "(")) depth++;
                    else if (tok_is(&l->toks[j], ")") && --depth == 0) break;
                }
                /* لا نحذف أقواس الطباعة إن بدأ المعامل بقوس: «اطبع((-١) ^ ٢)»
                   بلا أقواس خارجية تُقرأ خطأ */
                bool print_kw = tok_is(tk, "اطبع") || tok_is(tk, "اعرض") ||
                                tok_is(tk, "اكتب");
                if (j < l->n && !(print_kw && i + 2 < l->n &&
                                  tok_is(&l->toks[i+2], "("))) {
                    skip[i+1] = true; skip[j] = true;
                }
            }
            if (tok_is(tk, "اختر") || tok_is(tk, "طابق")) pend_sw = true;
            if (tok_is(tk, "بنية") || tok_is(tk, "سجل") ||
                tok_is(tk, "تعداد") || tok_is(tk, "خيارات")) pend_decl = true;
            if (tok_is(tk, "(")) par++;
            else if (tok_is(tk, ")")) { if (par > 0) par--; }
            else if (tok_is(tk, ":") && par == 0) pend_sw = pend_decl = false;
            else if (tok_is(tk, "{")) {
                const FTok *pv = i ? &l->toks[i-1] : NULL;
                bool map_ctx = !pv || tok_is(pv, "=") || tok_is(pv, "(") ||
                    tok_is(pv, "،") || tok_is(pv, "[") || tok_is(pv, ":") ||
                    tok_is(pv, "?") || tok_is(pv, "الراجع") || tok_is(pv, "أرجع") || tok_is(pv, "ارجع") ||
                    tok_is(pv, "+") || tok_is(pv, "-") || tok_is(pv, "*") ||
                    tok_is(pv, "/") || tok_is(pv, "%") || tok_is(pv, "==") ||
                    tok_is(pv, "!=") || tok_is(pv, "&&") || tok_is(pv, "||") ||
                    tok_is(pv, "و") || tok_is(pv, "أو");
                BraceKind kind;
                if (pend_sw && par == 0) kind = BR_SWITCH;
                else if (pend_decl && par == 0) kind = BR_DECL;
                else if (map_ctx) kind = BR_MAP;
                else kind = BR_BLOCK;
                /* بنية/اختر فارغة تبقى بالأقواس: لا مرّر صالحة فيها */
                if ((kind == BR_DECL || kind == BR_SWITCH) && i + 1 < l->n &&
                    tok_is(&l->toks[i+1], "}"))
                    kind = BR_MAP;
                pend_sw = pend_decl = false;
                brace_kind[i] = kind;
                if (sp < 128) stack[sp++] = kind;
            } else if (tok_is(tk, "}")) {
                brace_kind[i] = sp ? stack[--sp] : BR_BLOCK;
            }
        }
    }
    size_t *order = tibyan_xmalloc((l->n ? l->n : 1) * sizeof(size_t));
    for (size_t i = 0; i < l->n; i++) order[i] = i;
    fmt_ternary_range(l, order, skip, ternary_colon, 0, l->n);
    StrBuf out = {0};
    int indent = 0, paren = 0, bracket = 0, ternary = 0;
    BraceInfo braces[128];
    int brace_sp = 0;
    bool line_start = true;
    const FTok *prev = NULL, *prevprev = NULL;
    for (size_t oi = 0; oi < l->n; oi++) {
        size_t ti = order[oi];
        FTok *t = &l->toks[ti];
        if (skip[ti]) continue;
        if (tok_is(t, ";")) continue; /* جملة في سطر، لا حاجة لفاصلة منقوطة */
        if (tok_is(t, "}") && brace_kind[ti] != BR_MAP) {
            /* إغلاق كتلة قديمة: لا سطر ولا مسافات، فقط رجوع مستوى */
            if (brace_sp > 0) {
                brace_sp--;
                indent = braces[brace_sp].indent;
            }
            if (!line_start) { sb_putc(&out, '\n'); line_start = true; }
            prevprev = prev; prev = t;
            continue;
        }
        BraceKind cur_brace = brace_sp ? braces[brace_sp-1].kind : BR_BLOCK;
        bool in_block = brace_sp == 0 || cur_brace == BR_BLOCK ||
                        cur_brace == BR_SWITCH;
        /* تعليق */
        if (t->kind == FT_COMMENT) {
            if (!line_start && prev && t->line == prev->line) {
                sb_puts(&out, "  ");
                sb_puts(&out, t->text);
                sb_putc(&out, '\n');
                line_start = true;
            } else {
                if (!line_start) sb_putc(&out, '\n');
                if (t->blank_before && out.len > 0 &&
                    !(out.len >= 2 && out.buf[out.len-2] == '\n'))
                    sb_putc(&out, '\n');
                for (int k = 0; k < (t->level >= 0 ? t->level : indent); k++)
                    sb_puts(&out, "    ");
                sb_puts(&out, t->text);
                sb_putc(&out, '\n');
                line_start = true;
            }
            prevprev = prev; prev = t;
            continue;
        }
        bool newline = false;
        if (!line_start && prev) {
            if (tok_is(t, "}") && cur_brace != BR_MAP && cur_brace != BR_DECL)
                newline = true;
            else if ((tok_is(t, "حالة") || tok_is(t, "افتراضي")) &&
                     cur_brace == BR_SWITCH)
                newline = true;
            else if (paren == 0 && bracket == 0 && cur_brace != BR_MAP &&
                     t->line != prev->line &&
                     (can_end_stmt(prev) || tok_is(prev, ":") ||
                      prev->kind == FT_IDENT || prev->kind == FT_NUM ||
                      prev->kind == FT_STR ||
                      tok_is(t, "وإلا") || tok_is(t, "والا") ||
                      tok_is(t, "التقط") || tok_is(t, "حالة") ||
                      tok_is(t, "افتراضي")))
                newline = true;
            else if (paren == 0 && bracket == 0 && in_block &&
                     can_end_stmt(prev) &&
                     (is_stmt_starter(t) || (t->kind == FT_IDENT && !is_keyword(t))) &&
                     !(tok_is(prev, ")") && t->kind == FT_IDENT &&
                       oi + 1 < l->n &&
                       (tok_is(&l->toks[order[oi+1]], "{") ||
                        tok_is(&l->toks[order[oi+1]], ":"))) &&
                     !tok_is(t, "وإلا") && !tok_is(t, "والا") &&
                     !tok_is(t, "التقط") &&
                     !(tok_is(t, "طالما") && tok_is(prev, "}")))
                newline = true;
        }
        if (newline) {
            sb_putc(&out, '\n');
            line_start = true;
            ternary = 0;
        }
        if (line_start) {
            /* سطر فارغ واحد بين تصريحات المستوى الأعلى، ولا فراغ
               قبل وإلا/التقط/حالة، ولا فراغات في آخر سطر أبدًا */
            bool top_decl = indent == 0 && t->level <= 0 &&
                (tok_is(t, "دالة") || tok_is(t, "عرّف") || tok_is(t, "عرف") ||
                 tok_is(t, "بنية") || tok_is(t, "سجل") || tok_is(t, "تعداد") ||
                 tok_is(t, "خيارات") || tok_is(t, "ثابت") ||
                 tok_is(t, "خارجي"));
            bool want_blank = t->blank_before;
            if (tok_is(t, "وإلا") || tok_is(t, "والا") ||
                tok_is(t, "التقط") || tok_is(t, "عند_حدوث_خطأ") ||
                tok_is(t, "حالة") || tok_is(t, "عندما") ||
                tok_is(t, "افتراضي") || tok_is(t, "غير_ذلك"))
                want_blank = false;
            if (prev && tok_is(prev, "}")) want_blank = top_decl;
            if (top_decl && prev && prev->kind != FT_COMMENT)
                want_blank = true;
            if (want_blank && out.len > 0 &&
                !(out.len >= 2 && out.buf[out.len-2] == '\n') &&
                !tok_is(prev, "{"))
                sb_putc(&out, '\n');
            int use_indent = indent;
            if (t->level >= 0 && !tok_is(t, "}")) {
                use_indent = t->level;
                indent = t->level;
            } else if (tok_is(t, "}") && brace_sp > 0)
                use_indent = braces[brace_sp-1].indent;
            else if ((tok_is(t, "حالة") || tok_is(t, "افتراضي")) &&
                     cur_brace == BR_SWITCH)
                use_indent = braces[brace_sp-1].indent + 1;
            for (int k = 0; k < use_indent; k++) sb_puts(&out, "    ");
            line_start = false;
        } else if (prev) {
            /* مسافة بين رمزَين على السطر نفسه */
            bool space = true;
            /* «!» تُطبع «ليس» كلمة، فتحتاج مسافة بعدها لا التصاقًا */
            bool prev_unary = (tok_is(prev, "-") || tok_is(prev, "+") ||
                               tok_is(prev, "~")) &&
                              !can_end_stmt(prevprev);
            if (tok_is(t, "،") || tok_is(t, ")") || tok_is(t, "]") ||
                tok_is(t, ".") || tok_is(t, "..") ||
                (tok_is(t, "}") && brace_kind[ti] != BR_MAP))
                space = false;
            else if (tok_is(t, "{") && brace_kind[ti] != BR_MAP)
                space = false; /* كتلة: النقطتان تلتصقان بما قبلهما */
            else if (tok_is(t, ":") && ternary == 0)
                space = false;
            else if (tok_is(prev, "(") || tok_is(prev, "[") ||
                     tok_is(prev, ".") || tok_is(prev, ".."))
                space = false;
            else if (prev_unary)
                space = false;
            else if (tok_is(t, "("))
                space = tok_is(prev, "لو") || tok_is(prev, "طالما") ||
                        tok_is(prev, "اختر") || tok_is(prev, "التقط");
            else if (tok_is(t, "["))
                space = !can_end_stmt(prev);
            else if (tok_is(t, "{"))
                space = !tok_is(prev, "(") && !tok_is(prev, "[");
            else if (tok_is(prev, "{"))
                space = cur_brace == BR_DECL;
            else if (tok_is(t, "}") && (cur_brace == BR_MAP))
                space = false;
            if (space) sb_putc(&out, ' ');
        }
        {
    bool suppress = (tok_is(t, "}") && brace_kind[ti] != BR_MAP) ||
        (tok_is(t, "،") && cur_brace == BR_DECL);
    if (!suppress) {
        const char *txt = t->text;
        if (tok_is(t, "{") && brace_kind[ti] != BR_MAP) {
            const FTok *next = oi + 1 < l->n ? &l->toks[order[oi+1]] : NULL;
            txt = (next && tok_is(next, "}")) ? ": مرّر" : ":";
        } else if (tok_is(t, "أرجع") || tok_is(t, "ارجع") ||
                   tok_is(t, "أعِد") || tok_is(t, "اعد") ||
                   tok_is(t, "أعد") || tok_is(t, "الراجع")) txt = "الراجع";
        else if (tok_is(t, "?")) txt = "إذا";
        else if (tok_is(t, ":") && ternary_colon[ti]) txt = "وإلا";
        else if (tok_is(t, "&&")) txt = "و";
        else if (tok_is(t, "||")) txt = "أو";
        else if (tok_is(t, "!")) txt = "ليس";
        else if (tok_is(t, "++") && can_end_stmt(prev)) txt = "+= ١";
        else if (tok_is(t, "--") && can_end_stmt(prev)) txt = "-= ١";
        else if (t->kind == FT_STR && txt[0] == '$') txt++;
        sb_puts(&out, txt);
    }
}
        /* تحديث الحالة */
        if (tok_is(t, "(")) paren++;
        else if (tok_is(t, ")")) { if (paren > 0) paren--; }
        else if (tok_is(t, "[")) bracket++;
        else if (tok_is(t, "]")) { if (bracket > 0) bracket--; }
        else if (tok_is(t, "?")) ternary++;
        else if (tok_is(t, ":") && ternary > 0) ternary--;
        else if (tok_is(t, "،")) ternary = 0;
        if (tok_is(t, "{")) {
            BraceKind kind = brace_kind[ti];
            if (brace_sp < 128) {
                braces[brace_sp].kind = kind;
                braces[brace_sp].indent = indent;
                brace_sp++;
            }
            if (kind != BR_MAP) {
                indent++;
                sb_putc(&out, '\n');
                line_start = true;
                ternary = 0;
            }
        } else if (tok_is(t, "}")) {
            BraceKind kind = brace_sp ? braces[--brace_sp].kind : BR_BLOCK;
            if (kind != BR_MAP) {
                indent = braces[brace_sp].indent;
                sb_putc(&out, '\n');
                line_start = true;
            }
        } else if (tok_is(t, "،") && cur_brace == BR_DECL) {
            indent = braces[brace_sp-1].indent + 1;
            sb_putc(&out, '\n');
            line_start = true;
        } else if (tok_is(t, ":") && cur_brace == BR_SWITCH &&
                   ternary == 0 && prev &&
                   (tok_is(prevprev, "حالة") || tok_is(prev, "افتراضي") ||
                    can_end_stmt(prev))) {
            /* جسم الحالة في سطور أعمق */
            const FTok *next = oi + 1 < l->n ? &l->toks[order[oi+1]] : NULL;
            if (next && !tok_is(next, "حالة") && !tok_is(next, "افتراضي") &&
                !tok_is(next, "}")) {
                indent = braces[brace_sp-1].indent + 2;
                sb_putc(&out, '\n');
                line_start = true;
            }
        }
        if ((tok_is(t, "حالة") || tok_is(t, "افتراضي")) &&
            cur_brace == BR_SWITCH)
            indent = braces[brace_sp-1].indent + 1;
        prevprev = prev;
        prev = t;
    }
    /* سطر جديد واحد في النهاية، بلا أسطر فارغة زائدة */
    while (out.len > 0 && out.buf[out.len-1] == '\n') out.buf[--out.len] = 0;
    if (out.len > 0) sb_putc(&out, '\n');
    tibyan_xfree(skip);
    tibyan_xfree(brace_kind);
    tibyan_xfree(ternary_colon);
    tibyan_xfree(order);
    return sb_finish(&out);
}
static void ftok_free(FTokList *l) {
    for (size_t i = 0; i < l->n; i++) tibyan_xfree(l->toks[i].text);
    tibyan_xfree(l->toks);
}
/* أرقام عربية في تقارير الأدوات */
static void ar_num(char *dst, size_t cap, size_t n) {
    static const char *d[] = {"٠","١","٢","٣","٤","٥","٦","٧","٨","٩"};
    char tmp[32]; int k = 0;
    if (n == 0) tmp[k++] = '0';
    while (n) { tmp[k++] = (char)('0' + n % 10); n /= 10; }
    dst[0] = 0;
    while (k--) strncat(dst, d[tmp[k] - '0'], cap - strlen(dst) - 1);
}
/* تقرير بكل سطر سيغيّره المنسّق، دون إعادة كتابة الملف.
   يعيد عدد الأسطر المختلفة. as_note: تقرير تنبيه لا فشل (يستعمله check)،
   فصياغته تقول إن الصحة سليمة وإن الشكل وحده غير قياسي. */
static int fmt_diff_report(const char *path, const char *src,
                           const char *formatted, bool as_note) {
    if (strcmp(src, formatted) == 0) return 0;
    int diffs = 0;
    const char *a = src, *b = formatted;
    size_t line = 1;
    if (as_note)
        fprintf(stderr, "تنبيه تنسيق في «%s» (لا يمنع النجاح، والشكل غير قياسي):\n", path);
    else
        fprintf(stderr, "المنسّق سيغيّر في «%s»:\n", path);
    while (*a || *b) {
        const char *ae = strchr(a, '\n'); if (!ae) ae = a + strlen(a);
        const char *be = strchr(b, '\n'); if (!be) be = b + strlen(b);
        size_t al = (size_t)(ae - a), bl = (size_t)(be - b);
        if (al != bl || strncmp(a, b, al) != 0) {
            char num[64]; ar_num(num, sizeof num, line);
            fprintf(stderr, "  السطر %s: %.*s\n", num, (int)al, a);
            diffs++;
        }
        a = *ae ? ae + 1 : ae;
        b = *be ? be + 1 : be;
        line++;
        if (!*a && !*b) break;
    }
    if (as_note)
        fprintf(stderr, "لتنسيقه: tibyan fmt %s — وللبوابة في CI: tibyan fmt %s --check\n",
                path, path);
    else
        fprintf(stderr, "الإصلاح: شغّل tibyan fmt %s\n", path);
    return diffs;
}
/* تنسيق نص في الذاكرة (خادم اللغة): يعيد نصًا منسّقًا بمخصص عادي
   يحرره المستدعي، أو NULL إن تعذّر مسح الملف. لا يكتب شيئًا. */
char *tool_fmt_text(const char *src) {
    FTokList l = {0};
    if (!fmt_scan(src, &l)) { ftok_free(&l); return NULL; }
    char *formatted = fmt_print(&l);
    ftok_free(&l);
    if (!formatted) return NULL;
    size_t n = strlen(formatted) + 1;
    char *out = malloc(n);
    if (out) memcpy(out, formatted, n);
    tibyan_xfree(formatted);
    return out;
}

int tool_fmt_check_report(const char *path) {
    char *src = read_file_raw(path);
    if (!src) return 0;
    FTokList l = {0};
    if (!fmt_scan(src, &l)) { ftok_free(&l); tibyan_xfree(src); return 0; }
    char *formatted = fmt_print(&l);
    ftok_free(&l);
    int diffs = fmt_diff_report(path, src, formatted, true);
    tibyan_xfree(formatted);
    tibyan_xfree(src);
    return diffs ? 1 : 0;
}
int tool_fmt(int argc, char **argv) {
    const char *path = NULL;
    bool check = false, to_stdout = false, from_braces = false;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--check") == 0) check = true;
        else if (strcmp(argv[i], "--stdout") == 0) to_stdout = true;
        else if (strcmp(argv[i], "--from-braces") == 0) from_braces = true;
        else if (argv[i][0] != '-' && !path) path = argv[i];
        else {
            tool_error("خيار غير معروف في fmt", "استخدم: tibyan fmt [--from-braces] <ملف.tbn> [--check|--stdout]");
            return 1;
        }
    }
    if (!path) {
        tool_error("fmt يحتاج ملفًا", "استخدم: tibyan fmt [--from-braces] <ملف.tbn> [--check|--stdout]");
        return 1;
    }
    char *src = read_file_raw(path);
    if (!src) {
        char msg[512];
        snprintf(msg, sizeof msg, "لا يمكن فتح الملف: %s", path);
        tool_error(msg, "تأكد من وجود الملف ومن صحة المسار");
        return 1;
    }
    /* لا ننسّق ملفًا لا يصحّ نحويًا، ولا نمسّه عند الخطأ */
    tibyan_arena_begin();
    TokenList toks = lex_source_lenient(tibyan_xstrdup(path), tibyan_xstrdup(src));
    if (from_braces) {
        /* رفض الغموض: خلط كتل مسافة وكتل أقواس في ملف واحد لا يُحوَّل
           تلقائيًا، لأن حدّ كل كتلة يصير موضع تخمين */
        bool has_indent = false, has_brace_block = false;
        for (size_t i = 0; i < toks.n; i++) {
            if (toks.toks[i].kind == TK_INDENT) has_indent = true;
            if (toks.toks[i].kind == TK_LBRACE && i > 0) {
                TokenKind prev = toks.toks[i-1].kind;
                if (prev != TK_ASSIGN && prev != TK_RETURN &&
                    prev != TK_PRINT && prev != TK_COMMA &&
                    prev != TK_LPAREN && prev != TK_LBRACKET &&
                    prev != TK_COLON && prev != TK_PLUS &&
                    prev != TK_LBRACE)
                    has_brace_block = true;
            }
        }
        if (has_indent && has_brace_block) {
            fprintf(stderr,
                "رفض التحويل في «%s»: الملف يخلط كتل مسافة بادئة وكتل "
                "أقواس معقوفة، فحدود الكتل غامضة\n"
                "الإصلاح: حوّل كل كتلة يدويًا إلى المسافة البادئة، أو "
                "افصل الصيغتين في ملفين ثم أعد المحاولة\n", path);
            tibyan_arena_end();
            tibyan_xfree(src);
            return 1;
        }
    }
    (void)parse_tokens(toks);
    tibyan_arena_end();
    FTokList l = {0};
    if (!fmt_scan(src, &l)) {
        tool_error("رمز غير معروف في الملف", "راجع الملف، التنسيق لا يغيّر ملفًا فيه رمز غريب");
        ftok_free(&l);
        tibyan_xfree(src);
        return 1;
    }
    char *formatted = fmt_print(&l);
    ftok_free(&l);
    /* المنسّق لا يكتب أبدًا ما لا يصحّ نحويًا */
    tibyan_arena_begin();
    TokenList check_toks = lex_source(tibyan_xstrdup(path),
                                      tibyan_xstrdup(formatted));
    (void)parse_tokens(check_toks);
    tibyan_arena_end();
    int rc = 0;
    if (to_stdout) {
        fputs(formatted, stdout);
    } else if (check) {
        if (fmt_diff_report(path, src, formatted, false)) rc = 1;
    } else if (strcmp(src, formatted) != 0) {
        if (!write_file_raw(path, formatted)) {
            tool_error("تعذّر كتابة الملف المنسّق", "تأكد من صلاحيات الكتابة");
            rc = 1;
        }
    }
    tibyan_xfree(formatted);
    tibyan_xfree(src);
    return rc;
}

/* ================= التوثيق tibyan doc =================
   تعليق ### فوق التصريح يصير وصفًا، وسطر «### مثال: ...» مثالًا.
   الناتج مرجع ماركداون عربي واحد مجمّع بالوحدات، فيه كل دالة عامة
   بتوقيعها ووصفها ومثالها. */
typedef struct { char **items; size_t n, cap; } StrList;
static void sl_push(StrList *l, char *s) {
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        l->items = tibyan_xrealloc(l->items, l->cap * sizeof(char *));
    }
    l->items[l->n++] = s;
}
static int cmp_str(const void *a, const void *b) {
    return strcmp(*(char *const *)a, *(char *const *)b);
}
static bool has_tbn_suffix(const char *s) {
    size_t n = strlen(s);
    return n > 4 && strcmp(s + n - 4, ".tbn") == 0;
}
static void collect_tbn_files(const char *dir, StrList *out) {
#ifndef _WIN32
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[2048];
        snprintf(path, sizeof path, "%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) collect_tbn_files(path, out);
        else if (has_tbn_suffix(path)) sl_push(out, tibyan_xstrdup(path));
    }
    closedir(d);
#else
    char pattern[2048];
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == '.') continue;
        char path[2048];
        snprintf(path, sizeof path, "%s/%s", dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            collect_tbn_files(path, out);
        else if (has_tbn_suffix(path)) sl_push(out, tibyan_xstrdup(path));
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#endif
}
/* اسم التصريح: أول كلمة بعد الكلمة المفتاحية */
static char *decl_name(const char *sig, const char *kw) {
    const char *p = strstr(sig, kw);
    if (!p) return tibyan_xstrdup("؟");
    p += strlen(kw);
    while (*p == ' ' || *p == '\t') p++;
    const char *start = p;
    while (*p && *p != '(' && *p != ' ' && *p != '\t' && *p != ':' &&
           *p != '=' && *p != '{') p++;
    return tibyan_xstrndup(start, (size_t)(p - start));
}
static void doc_one_file(StrBuf *out, const char *path, const char *module) {
    char *src = read_file_raw(path);
    if (!src) return;
    sb_puts(out, "\n## وحدة: ");
    sb_puts(out, module);
    sb_puts(out, "\n");
    StrList doc = {0};
    char *save = NULL;
    bool any = false;
    for (char *line = strtok_r(src, "\n", &save); line;
         line = strtok_r(NULL, "\n", &save)) {
        char *t = trim_dup(line);
        if (starts_with(t, "###")) {
            char *text = trim_dup(t + 3);
            sl_push(&doc, text);
            tibyan_xfree(t);
            continue;
        }
        const char *kw = NULL;
        bool is_decl = false;
        if (starts_with(t, "خارجي دالة ") || starts_with(t, "دالة ")) {
            kw = "دالة"; is_decl = true;
        } else if (starts_with(t, "بنية ")) { kw = "بنية"; is_decl = true; }
        else if (starts_with(t, "تعداد ")) { kw = "تعداد"; is_decl = true; }
        else if (starts_with(t, "ثابت ")) { kw = "ثابت"; is_decl = true; }
        if (!is_decl) {
            if (t[0] != 0) { /* سطر كود آخر يقطع تعليق التوثيق */
                for (size_t i = 0; i < doc.n; i++) tibyan_xfree(doc.items[i]);
                doc.n = 0;
            }
            tibyan_xfree(t);
            continue;
        }
        /* التوقيع حتى { أو نهاية السطر */
        char *sig = tibyan_xstrdup(t);
        char *brace = strchr(sig, '{');
        if (brace) {
            *brace = 0;
            char *trimmed = trim_dup(sig);
            tibyan_xfree(sig);
            sig = trimmed;
        }
        char *name = decl_name(sig, kw);
        any = true;
        sb_puts(out, "\n### ");
        sb_puts(out, name);
        sb_puts(out, "\n\n```tibyan\n");
        sb_puts(out, sig);
        sb_puts(out, "\n```\n\n");
        const char *example = NULL;
        bool wrote_desc = false;
        for (size_t i = 0; i < doc.n; i++) {
            if (starts_with(doc.items[i], "مثال:")) {
                example = doc.items[i] + strlen("مثال:");
                while (*example == ' ') example++;
            } else if (doc.items[i][0]) {
                sb_puts(out, doc.items[i]);
                sb_puts(out, "\n");
                wrote_desc = true;
            }
        }
        if (!wrote_desc) sb_puts(out, "بلا وصف بعد. أضف تعليق ### فوق التصريح.\n");
        sb_puts(out, "\n**مثال:**\n\n```tibyan\n");
        sb_puts(out, example && example[0] ? example : "—");
        sb_puts(out, "\n```\n");
        tibyan_xfree(name);
        tibyan_xfree(sig);
        for (size_t i = 0; i < doc.n; i++) tibyan_xfree(doc.items[i]);
        doc.n = 0;
        tibyan_xfree(t);
    }
    if (!any) sb_puts(out, "\nلا تصريحات عامة في هذه الوحدة بعد.\n");
    for (size_t i = 0; i < doc.n; i++) tibyan_xfree(doc.items[i]);
    tibyan_xfree(doc.items);
    tibyan_xfree(src);
}
int tool_doc(int argc, char **argv) {
    const char *dir = NULL, *output = NULL;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) output = argv[++i];
        else if (argv[i][0] != '-' && !dir) dir = argv[i];
        else {
            tool_error("خيار غير معروف في doc",
                       "استخدم: tibyan doc <مجلد> -o <مرجع.md>");
            return 1;
        }
    }
    if (!dir) {
        tool_error("doc يحتاج مجلدًا", "استخدم: tibyan doc <مجلد> -o <مرجع.md>");
        return 1;
    }
    StrList files = {0};
    struct stat st;
    if (stat(dir, &st) != 0) {
        char msg[512];
        snprintf(msg, sizeof msg, "لا يوجد هذا المسار: %s", dir);
        tool_error(msg, "مرّر مجلدًا فيه ملفات .tbn أو ملف .tbn واحدًا");
        return 1;
    }
    if (S_ISDIR(st.st_mode)) collect_tbn_files(dir, &files);
    else sl_push(&files, tibyan_xstrdup(dir));
    if (files.n == 0) {
        tool_error("لا ملفات .tbn في هذا المجلد",
                   "ضع ملفات تبيان في المجلد ثم أعد المحاولة");
        tibyan_xfree(files.items);
        return 1;
    }
    qsort(files.items, files.n, sizeof(char *), cmp_str);
    StrBuf out = {0};
    sb_puts(&out, "# مرجع تبيان\n\n"
                  "مرجع مولّد آليًا بـ `tibyan doc` من تعليقات `###` "
                  "فوق التصريحات.\n");
    size_t dir_len = strlen(dir);
    for (size_t i = 0; i < files.n; i++) {
        const char *rel = files.items[i];
        if (starts_with(rel, dir) && rel[dir_len] == '/') rel += dir_len + 1;
        char *module = tibyan_xstrdup(rel);
        size_t ml = strlen(module);
        if (ml > 4 && strcmp(module + ml - 4, ".tbn") == 0) module[ml-4] = 0;
        doc_one_file(&out, files.items[i], module);
        tibyan_xfree(module);
        tibyan_xfree(files.items[i]);
    }
    tibyan_xfree(files.items);
    char *text = sb_finish(&out);
    int rc = 0;
    if (output) {
        if (!write_file_raw(output, text)) {
            tool_error("تعذّر كتابة ملف المرجع", "تأكد من صلاحيات الكتابة في المجلد");
            rc = 1;
        }
    } else fputs(text, stdout);
    tibyan_xfree(text);
    return rc;
}

/* ================= المراقبة tibyan watch =================
   إعادة بناء وتشغيل عند كل حفظ، مع مسح الشاشة وأخطاء عربية،
   ومراقبة الملفات المستوردة لا ملف الدخول وحده. */
typedef struct { char *path; long long mtime; long long size; } WatchFile;
typedef struct { WatchFile *items; size_t n, cap; } WatchList;
static void watch_add(WatchList *l, const char *path) {
    for (size_t i = 0; i < l->n; i++)
        if (strcmp(l->items[i].path, path) == 0) return;
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 16;
        l->items = tibyan_xrealloc(l->items, l->cap * sizeof(WatchFile));
    }
    struct stat st;
    l->items[l->n].path = tibyan_xstrdup(path);
    l->items[l->n].mtime = stat(path, &st) == 0 ? (long long)st.st_mtime : -1;
    l->items[l->n].size = stat(path, &st) == 0 ? (long long)st.st_size : -1;
    l->n++;
}
static void watch_free(WatchList *l) {
    for (size_t i = 0; i < l->n; i++) tibyan_xfree(l->items[i].path);
    tibyan_xfree(l->items);
    l->items = NULL; l->n = l->cap = 0;
}
static void watch_collect(const char *path, WatchList *l, int depth) {
    if (depth > 32) return;
    size_t before = l->n;
    watch_add(l, path);
    if (l->n == before) return; /* زُرناه من قبل */
    char *src = read_file_raw(path);
    if (!src) return;
    const char *p = src;
    while ((p = strstr(p, "استورد")) != NULL) {
        p += strlen("استورد");
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '"') continue;
        p++;
        const char *start = p;
        while (*p && *p != '"' && *p != '\n') p++;
        char *module = tibyan_xstrndup(start, (size_t)(p - start));
        if (!tibyan_is_stdlib(module)) {
            const char *slash = strrchr(path, '/');
            size_t dirlen = slash ? (size_t)(slash - path + 1) : 0;
            bool has_ext = strstr(module, ".tbn") != NULL;
            char *mp = tibyan_xmalloc(dirlen + strlen(module) + 5);
            memcpy(mp, path, dirlen);
            memcpy(mp + dirlen, module, strlen(module) + 1);
            if (!has_ext) memcpy(mp + dirlen + strlen(module), ".tbn", 5);
            watch_collect(mp, l, depth + 1);
            tibyan_xfree(mp);
        }
        tibyan_xfree(module);
    }
    tibyan_xfree(src);
}
static bool watch_changed(WatchList *old_list, const char *entry) {
    WatchList now = {0};
    watch_collect(entry, &now, 0);
    bool changed = now.n != old_list->n;
    if (!changed) {
        for (size_t i = 0; i < now.n && !changed; i++) {
            bool found = false;
            for (size_t j = 0; j < old_list->n; j++) {
                if (strcmp(now.items[i].path, old_list->items[j].path) == 0) {
                    found = true;
                    if (now.items[i].mtime != old_list->items[j].mtime ||
                        now.items[i].size != old_list->items[j].size)
                        changed = true;
                    break;
                }
            }
            if (!found) changed = true;
        }
    }
    if (changed) {
        watch_free(old_list);
        *old_list = now;
    } else watch_free(&now);
    return changed;
}
static void sleep_ms(int ms) {
#ifdef _WIN32
    Sleep((DWORD)ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}
static int watch_run_once(const char *self, const char *path) {
    fputs("\x1b[H\x1b[2J", stdout);
    printf("— مراقبة %s: إعادة بناء وتشغيل عند كل حفظ، Ctrl+C للإيقاف —\n",
           path);
    fflush(stdout);
    char *qs = shell_quote(self);
    char *qp = shell_quote(path);
    StrBuf cmd = {0};
    sb_puts(&cmd, qs);
    sb_puts(&cmd, " run ");
    sb_puts(&cmd, qp);
    char *cmd_text = sb_finish(&cmd);
    int rc = system(cmd_text);
    tibyan_xfree(qs); tibyan_xfree(qp); tibyan_xfree(cmd_text);
    printf("— انتهى التشغيل، بانتظار الحفظ التالي —\n");
    fflush(stdout);
#ifndef _WIN32
    if (rc != -1 && WIFEXITED(rc)) return WEXITSTATUS(rc);
    return rc == 0 ? 0 : 1;
#else
    return rc;
#endif
}
int tool_watch(int argc, char **argv, const char *self_exe) {
    const char *path = NULL;
    bool once = false;
    int interval_ms = 200;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--once") == 0) once = true;
        else if (strcmp(argv[i], "--interval-ms") == 0 && i + 1 < argc)
            interval_ms = atoi(argv[++i]);
        else if (argv[i][0] != '-' && !path) path = argv[i];
        else {
            tool_error("خيار غير معروف في watch",
                       "استخدم: tibyan watch <ملف.tbn> [--once]");
            return 1;
        }
    }
    if (!path) {
        tool_error("watch يحتاج ملفًا", "استخدم: tibyan watch <ملف.tbn>");
        return 1;
    }
    if (interval_ms < 20) interval_ms = 20;
    WatchList watched = {0};
    watch_collect(path, &watched, 0);
    int rc = watch_run_once(self_exe, path);
    if (once) {
        watch_free(&watched);
        return rc;
    }
    for (;;) {
        sleep_ms(interval_ms);
        if (watch_changed(&watched, path)) {
            sleep_ms(100); /* تهدئة: حفظ واحد قد يكتب على دفعات */
            watch_changed(&watched, path);
            watch_run_once(self_exe, path);
        }
    }
}

/* ================= الجلسة tibyan repl =================
   الخلفية مترجم C، فالاستراتيجية: الجلسة كلها ملف .tbn مولّد،
   كل سطر يُلحَق، يُعاد الترجمة والتشغيل، ويُطبع الجديد فقط.
   tcc إن وُجد على PATH (ترجمة في أجزاء من الثانية)، وإلا cc.
   الحالة تبقى بين الأسطر، ولا ملفات مؤقتة تُترَك خلفنا. */
typedef struct {
    char dir[1024];
    char session[1200];
    char prog[1200];
    char out_path[1200];
    char err_path[1200];
    const char *self;
    bool use_tcc;
    StrBuf code;
    char *prev_output;
} Repl;
static bool repl_compile_run(Repl *r, const char *candidate_code,
                             char **output_out, char **error_out) {
    *output_out = NULL;
    *error_out = NULL;
    if (!write_file_raw(r->session, candidate_code)) return false;
    char *qs = shell_quote(r->self);
    char *qsession = shell_quote(r->session);
    char *qprog = shell_quote(r->prog);
    char *qout = shell_quote(r->out_path);
    char *qerr = shell_quote(r->err_path);
    StrBuf cmd = {0};
    sb_puts(&cmd, qs);
    sb_puts(&cmd, " build ");
    sb_puts(&cmd, qsession);
    sb_puts(&cmd, " -o ");
    sb_puts(&cmd, qprog);
    if (r->use_tcc) sb_puts(&cmd, " --cc tcc");
    sb_puts(&cmd, " >");
    sb_puts(&cmd, qout);
    sb_puts(&cmd, " 2>");
    sb_puts(&cmd, qerr);
    char *cmd_text = sb_finish(&cmd);
    int rc = system(cmd_text);
    tibyan_xfree(cmd_text);
    bool ok = rc == 0;
    if (!ok) {
        *error_out = read_file_raw(r->err_path);
        if (!*error_out) *error_out = tibyan_xstrdup("");
    } else {
        StrBuf run = {0};
        sb_puts(&run, qprog);
        sb_puts(&run, " >");
        sb_puts(&run, qout);
        sb_puts(&run, " 2>");
        sb_puts(&run, qerr);
        char *run_text = sb_finish(&run);
        rc = system(run_text);
        tibyan_xfree(run_text);
        char *out = read_file_raw(r->out_path);
        char *err = read_file_raw(r->err_path);
        StrBuf all = {0};
        if (out) sb_puts(&all, out);
        if (err && err[0]) sb_puts(&all, err);
        *output_out = sb_finish(&all);
        tibyan_xfree(out);
        tibyan_xfree(err);
        ok = rc == 0;
        if (!ok) *error_out = tibyan_xstrdup(*output_out);
    }
    tibyan_xfree(qs); tibyan_xfree(qsession); tibyan_xfree(qprog);
    tibyan_xfree(qout); tibyan_xfree(qerr);
    return ok;
}
static void repl_print_new(Repl *r, const char *output) {
    const char *show = output;
    if (r->prev_output &&
        strncmp(output, r->prev_output, strlen(r->prev_output)) == 0)
        show = output + strlen(r->prev_output);
    fputs(show, stdout);
    fflush(stdout);
    tibyan_xfree(r->prev_output);
    r->prev_output = tibyan_xstrdup(output);
}
static void repl_show_error(Repl *r, const char *err) {
    /* لا نُظهر مسار الملف المؤقت للمستخدم */
    const char *p = err;
    size_t slen = strlen(r->session);
    while (*p) {
        if (strncmp(p, r->session, slen) == 0) {
            fputs("الجلسة", stdout);
            p += slen;
        } else fputc(*p++, stdout);
    }
    fflush(stdout);
}
static bool repl_try_append(Repl *r, const char *addition) {
    StrBuf candidate = {0};
    if (r->code.buf) sb_puts(&candidate, r->code.buf);
    sb_puts(&candidate, addition);
    if (addition[0] && addition[strlen(addition)-1] != '\n')
        sb_putc(&candidate, '\n');
    char *candidate_text = sb_finish(&candidate);
    char *output = NULL, *error = NULL;
    bool ok = repl_compile_run(r, candidate_text, &output, &error);
    if (ok) {
        tibyan_xfree(r->code.buf);
        r->code.buf = candidate_text;
        r->code.len = strlen(candidate_text);
        r->code.cap = r->code.len + 1;
        repl_print_new(r, output ? output : "");
    } else {
        if (error && error[0]) repl_show_error(r, error);
        tibyan_xfree(candidate_text);
    }
    tibyan_xfree(output);
    tibyan_xfree(error);
    return ok;
}
static bool line_is_statement(const char *t) {
    static const char *starters[] = {
        "متغير ", "ثابت ", "دالة ", "خارجي ", "بنية ", "تعداد ",
        "استورد ", "اطبع(", "اكتب(", "لو ", "لو(", "طالما ", "طالما(",
        "افعل", "لكل ", "اختر", "حاول", "أرجع", "ارجع", "كسر", "استمر",
        "أرقام_عربية(", "أرقام_غربية(", NULL
    };
    for (int i = 0; starters[i]; i++)
        if (starts_with(t, starters[i])) return true;
    /* إسناد: اسم = ... أو اسم[...] = ... أو اسم.حقل = ... أو اسم++ */
    const char *p = t;
    while (*p && *p != ' ' && *p != '\t' && *p != '(') {
        if (starts_with(p, "++") || starts_with(p, "--")) return true;
        if (*p == '=' && p[1] != '=') return true;
        if (starts_with(p, "+=") || starts_with(p, "-=") ||
            starts_with(p, "*=") || starts_with(p, "/=") ||
            starts_with(p, "%=")) return true;
        p++;
    }
    return false;
}
static int bracket_balance(const char *s) {
    int bal = 0;
    bool in_str = false;
    for (size_t i = 0; s[i]; i++) {
        char c = s[i];
        if (in_str) {
            if (c == '\\') i++;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') in_str = true;
        else if (c == '(' || c == '{' || c == '[') bal++;
        else if (c == ')' || c == '}' || c == ']') bal--;
    }
    return bal;
}
int tool_repl(int argc, char **argv, const char *self_exe) {
    (void)argc; (void)argv;
    Repl r;
    memset(&r, 0, sizeof r);
    r.self = self_exe;
#ifndef _WIN32
    snprintf(r.dir, sizeof r.dir, "/tmp/tibyan-repl-XXXXXX");
    if (!mkdtemp(r.dir)) {
        tool_error("تعذّر إنشاء مجلد مؤقت للجلسة", "تأكد من صلاحية الكتابة في /tmp");
        return 1;
    }
    r.use_tcc = system("command -v tcc >/dev/null 2>&1") == 0;
    bool tty = isatty(STDIN_FILENO);
#else
    const char *tmp = getenv("TEMP");
    snprintf(r.dir, sizeof r.dir, "%s\\tibyan-repl-%lu",
             tmp ? tmp : ".", (unsigned long)GetCurrentProcessId());
    _mkdir(r.dir);
    r.use_tcc = system("where tcc >nul 2>nul") == 0;
    bool tty = _isatty(_fileno(stdin));
#endif
    snprintf(r.session, sizeof r.session, "%s/session.tbn", r.dir);
    snprintf(r.prog, sizeof r.prog, "%s/prog%s", r.dir,
#ifdef _WIN32
             ".exe"
#else
             ""
#endif
    );
    snprintf(r.out_path, sizeof r.out_path, "%s/out.txt", r.dir);
    snprintf(r.err_path, sizeof r.err_path, "%s/err.txt", r.dir);
    r.prev_output = tibyan_xstrdup("");
    if (tty) {
        puts("تبيان — جلسة تفاعلية. :مساعدة للأوامر، :خروج للإنهاء.");
        if (r.use_tcc) puts("(يُستخدم tcc لترجمة سريعة)");
    }
    StrBuf pending = {0};
    char linebuf[8192];
    for (;;) {
        if (tty) {
            fputs(pending.len ? "... " : "تبيان> ", stdout);
            fflush(stdout);
        }
        if (!fgets(linebuf, sizeof linebuf, stdin)) break;
        char *t = trim_dup(linebuf);
        if (pending.len == 0 && t[0] == ':') {
            if (strcmp(t, ":خروج") == 0) { tibyan_xfree(t); break; }
            if (strcmp(t, ":تصفير") == 0) {
                tibyan_xfree(r.code.buf);
                memset(&r.code, 0, sizeof r.code);
                tibyan_xfree(r.prev_output);
                r.prev_output = tibyan_xstrdup("");
                if (tty) puts("صُفّرت الجلسة.");
            } else if (starts_with(t, ":تحميل ")) {
                char *path = trim_dup(t + strlen(":تحميل "));
                char *content = read_file_raw(path);
                if (!content) {
                    char msg[512];
                    snprintf(msg, sizeof msg, "لا يمكن فتح الملف: %s", path);
                    tool_error(msg, "تأكد من وجود الملف ومن صحة المسار");
                } else {
                    repl_try_append(&r, content);
                    tibyan_xfree(content);
                }
                tibyan_xfree(path);
            } else if (strcmp(t, ":مساعدة") == 0) {
                puts(":خروج إنهاء | :تصفير مسح الجلسة | :تحميل ملف تحميل ملف .tbn");
                puts("اكتب تعبيرًا ليُطبع، أو جملة/تصريحًا ليبقى في الجلسة.");
            } else {
                tool_error("أمر جلسة غير معروف", "جرّب :مساعدة");
            }
            tibyan_xfree(t);
            continue;
        }
        if (t[0] == 0 && pending.len == 0) { tibyan_xfree(t); continue; }
        sb_puts(&pending, t);
        sb_putc(&pending, '\n');
        tibyan_xfree(t);
        if (bracket_balance(pending.buf) > 0) continue; /* سطر مكمّل */
        char *unit = trim_dup(pending.buf);
        tibyan_xfree(pending.buf);
        memset(&pending, 0, sizeof pending);
        if (line_is_statement(unit)) {
            repl_try_append(&r, unit);
        } else {
            /* تعبير: اطبعه. إن كان نداء فراغ، جرّبه جملة كما هو. */
            StrBuf wrapped = {0};
            sb_puts(&wrapped, "اطبع(");
            sb_puts(&wrapped, unit);
            sb_puts(&wrapped, ")");
            char *wrapped_text = sb_finish(&wrapped);
            /* محاولة صامتة أولًا حتى لا نطبع خطأين */
            StrBuf candidate = {0};
            if (r.code.buf) sb_puts(&candidate, r.code.buf);
            sb_puts(&candidate, wrapped_text);
            sb_putc(&candidate, '\n');
            char *candidate_text = sb_finish(&candidate);
            char *output = NULL, *error = NULL;
            bool ok = repl_compile_run(&r, candidate_text, &output, &error);
            if (ok) {
                tibyan_xfree(r.code.buf);
                r.code.buf = candidate_text;
                r.code.len = strlen(candidate_text);
                r.code.cap = r.code.len + 1;
                repl_print_new(&r, output ? output : "");
            } else {
                tibyan_xfree(candidate_text);
                if (!repl_try_append(&r, unit) && error && error[0]) {
                    /* الخطأ الأصلي من صيغة الطباعة أوضح عادة */
                }
            }
            tibyan_xfree(output);
            tibyan_xfree(error);
            tibyan_xfree(wrapped_text);
        }
        tibyan_xfree(unit);
    }
    tibyan_xfree(pending.buf);
    tibyan_xfree(r.code.buf);
    tibyan_xfree(r.prev_output);
    remove(r.session);
    remove(r.prog);
    remove(r.out_path);
    remove(r.err_path);
#ifndef _WIN32
    rmdir(r.dir);
#else
    _rmdir(r.dir);
#endif
    return 0;
}

/* ================= حزم تبيان: init/add/update/remove/list/search/vendor =================
   منطق tibyan-pkg المستقل منقول إلى C11 داخل الثنائي: لا اعتماد على
   سكربت صدفة وقت التشغيل، وgit وحده عملية فرعية في add/update فقط.
   البناء والفحص والبحث والقائمة والتوريد لا تلمس الشبكة أبدًا.
   البيان «تبيان.حزمة» هو القفل: اعتماد: الاسم | الرابط | الالتزام
   الكامل (٤٠ حرفًا) | الترخيص | الوسم أو -. الترخيص إلزامي. */
#define PKG_MANIFEST "تبيان.حزمة"
#define PKG_LIBDIR "مكتبات"
#define PKG_PIN ".تبيان-بصمة"

typedef struct {
    char *name, *url, *commit, *license, *tag;
} PkgDep;
typedef struct {
    char *name, *version, *license;
    PkgDep *deps;
    size_t ndeps, capdeps;
} PkgManifest;

static int pkg_error(const char *what, const char *fix) {
    tool_error(what, fix);
    return 1;
}
static char *pkg_join(const char *a, const char *b) {
    StrBuf s = {0};
    sb_puts(&s, a);
    size_t n = strlen(a);
    if (n && a[n - 1] != '/' && a[n - 1] != '\\') sb_putc(&s, '/');
    sb_puts(&s, b);
    return sb_finish(&s);
}
static bool pkg_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}
static bool pkg_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
static bool pkg_mkdir(const char *path) {
#ifdef _WIN32
    return _mkdir(path) == 0 || pkg_is_dir(path);
#else
    return mkdir(path, 0777) == 0 || pkg_is_dir(path);
#endif
}
static bool pkg_remove_tree(const char *path) {
    struct stat st;
#ifdef _WIN32
    if (stat(path, &st) != 0) return true;
    if (!S_ISDIR(st.st_mode)) return remove(path) == 0;
    char *pat = pkg_join(path, "*");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    tibyan_xfree(pat);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (strcmp(fd.cFileName, ".") == 0 ||
                strcmp(fd.cFileName, "..") == 0) continue;
            char *child = pkg_join(path, fd.cFileName);
            pkg_remove_tree(child);
            tibyan_xfree(child);
        } while (FindNextFileA(h, &fd));
        FindClose(h);
    }
    return _rmdir(path) == 0;
#else
    if (lstat(path, &st) != 0) return true;
    if (!S_ISDIR(st.st_mode)) return remove(path) == 0;
    DIR *d = opendir(path);
    if (d) {
        struct dirent *e;
        while ((e = readdir(d)) != NULL) {
            if (strcmp(e->d_name, ".") == 0 || strcmp(e->d_name, "..") == 0)
                continue;
            char *child = pkg_join(path, e->d_name);
            pkg_remove_tree(child);
            tibyan_xfree(child);
        }
        closedir(d);
    }
    return rmdir(path) == 0;
#endif
}
/* تشغيل argv بلا صدفة؛ إن طُلب capture التُقط stdout (stderr يرث). */
static int pkg_run(char *const argv[], char **capture) {
    if (capture) *capture = NULL;
#ifdef _WIN32
    char cmd[8192];
    size_t w = 0;
    for (int i = 0; argv[i]; i++) {
        if (i && w + 1 < sizeof cmd) cmd[w++] = ' ';
        bool quote = strchr(argv[i], ' ') || strchr(argv[i], '\t') ||
                     argv[i][0] == 0;
        if (quote && w + 1 < sizeof cmd) cmd[w++] = '"';
        for (const char *p = argv[i]; *p; p++) {
            if (*p == '"' && w + 1 < sizeof cmd) cmd[w++] = '\\';
            if (w + 1 < sizeof cmd) cmd[w++] = *p;
        }
        if (quote && w + 1 < sizeof cmd) cmd[w++] = '"';
    }
    cmd[w] = 0;
    HANDLE rd = NULL, wr = NULL;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    if (capture && !CreatePipe(&rd, &wr, &sa, 0)) return -1;
    if (capture) SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (capture) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = wr;
        si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    memset(&pi, 0, sizeof pi);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        if (rd) CloseHandle(rd);
        if (wr) CloseHandle(wr);
        return -1;
    }
    if (wr) CloseHandle(wr);
    if (capture) {
        StrBuf b = {0};
        char chunk[4096];
        DWORD r;
        while (ReadFile(rd, chunk, sizeof chunk, &r, NULL) && r > 0)
            sb_putn(&b, chunk, r);
        CloseHandle(rd);
        *capture = sb_finish(&b);
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
#else
    int fds[2] = {-1, -1};
    if (capture && pipe(fds) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        if (fds[0] >= 0) { close(fds[0]); close(fds[1]); }
        return -1;
    }
    if (pid == 0) {
        if (capture) {
            dup2(fds[1], STDOUT_FILENO);
            close(fds[0]);
            close(fds[1]);
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    if (capture) {
        close(fds[1]);
        StrBuf b = {0};
        char chunk[4096];
        ssize_t r;
        while ((r = read(fds[0], chunk, sizeof chunk)) > 0)
            sb_putn(&b, chunk, (size_t)r);
        close(fds[0]);
        *capture = sb_finish(&b);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    return -1;
#endif
}
static bool pkg_valid_name(const char *s) {
    if (!s || !s[0] || s[0] == '.') return false;
    return !strchr(s, '/') && !strchr(s, '\\') && !strchr(s, '|') &&
           !strchr(s, '\n') && !strchr(s, '\r');
}
static bool pkg_bad_value(const char *s) {
    return !s || !s[0] || s[0] == '-' || strchr(s, '|') ||
           strchr(s, '\n') || strchr(s, '\r');
}
static void pkg_free_manifest(PkgManifest *m) {
    tibyan_xfree(m->name);
    tibyan_xfree(m->version);
    tibyan_xfree(m->license);
    for (size_t i = 0; i < m->ndeps; i++) {
        tibyan_xfree(m->deps[i].name);
        tibyan_xfree(m->deps[i].url);
        tibyan_xfree(m->deps[i].commit);
        tibyan_xfree(m->deps[i].license);
        tibyan_xfree(m->deps[i].tag);
    }
    tibyan_xfree(m->deps);
    memset(m, 0, sizeof *m);
}
/* تحليل بيان: أسطر «مفتاح: قيمة» وتعليق #، واعتماد مفصول بـ | */
static bool pkg_parse_manifest(const char *path, PkgManifest *m) {
    memset(m, 0, sizeof *m);
    char *raw = read_file_raw(path);
    if (!raw) return false;
    for (char *line = strtok(raw, "\n"); line; line = strtok(NULL, "\n")) {
        char *t = trim_dup(line);
        if (!t[0] || t[0] == '#') { tibyan_xfree(t); continue; }
        char *colon = strchr(t, ':');
        if (!colon) { tibyan_xfree(t); continue; }
        *colon = 0;
        char *key = trim_dup(t);
        char *val = trim_dup(colon + 1);
        if (strcmp(key, "الاسم") == 0 && !m->name) m->name = tibyan_xstrdup(val);
        else if (strcmp(key, "الإصدار") == 0 && !m->version)
            m->version = tibyan_xstrdup(val);
        else if (strcmp(key, "الترخيص") == 0 && !m->license)
            m->license = tibyan_xstrdup(val);
        else if (strcmp(key, "اعتماد") == 0) {
            char *parts[5] = {0};
            int np = 0;
            char *save = val;
            for (;;) {
                char *bar = strchr(save, '|');
                if (bar) *bar = 0;
                if (np < 5) parts[np++] = trim_dup(save);
                if (!bar) break;
                save = bar + 1;
            }
            while (np < 5) parts[np++] = tibyan_xstrdup("");
            if (m->ndeps == m->capdeps) {
                m->capdeps = m->capdeps ? m->capdeps * 2 : 8;
                m->deps = tibyan_xrealloc(m->deps,
                                          m->capdeps * sizeof(PkgDep));
            }
            m->deps[m->ndeps].name = parts[0];
            m->deps[m->ndeps].url = parts[1];
            m->deps[m->ndeps].commit = parts[2];
            m->deps[m->ndeps].license = parts[3];
            m->deps[m->ndeps].tag = parts[4];
            m->ndeps++;
        }
        tibyan_xfree(key);
        tibyan_xfree(val);
        tibyan_xfree(t);
    }
    tibyan_xfree(raw);
    return true;
}
static int pkg_need_manifest(PkgManifest *m) {
    if (!pkg_exists(PKG_MANIFEST))
        return pkg_error("لا ملف " PKG_MANIFEST " في المجلد الحالي",
                         "شغّل tibyan init من جذر المشروع");
    if (!pkg_parse_manifest(PKG_MANIFEST, m))
        return pkg_error("تعذر قراءة " PKG_MANIFEST,
                         "تأكد من وجود الملف ومن صلاحيات القراءة");
    return 0;
}
static PkgDep *pkg_find_dep(PkgManifest *m, const char *name) {
    for (size_t i = 0; i < m->ndeps; i++)
        if (strcmp(m->deps[i].name, name) == 0) return &m->deps[i];
    return NULL;
}
/* إعادة كتابة البيان: حذف سطر اعتماد بالاسم، وإضافة سطر جديد إن طُلب */
static bool pkg_rewrite_dep(const char *name, const char *url,
                            const char *commit, const char *license,
                            const char *tag) {
    char *raw = read_file_raw(PKG_MANIFEST);
    if (!raw) return false;
    StrBuf out = {0};
    char *cursor = raw;
    while (*cursor) {
        char *nl = strchr(cursor, '\n');
        size_t len = nl ? (size_t)(nl - cursor) : strlen(cursor);
        char *line = tibyan_xstrndup(cursor, len);
        bool drop = false;
        if (starts_with(line, "اعتماد:")) {
            char *bar = strchr(line, '|');
            char *nm = trim_dup(bar ? (char[]){0} : line + strlen("اعتماد:"));
            if (bar) {
                char *tmp = tibyan_xstrndup(line + strlen("اعتماد:"),
                                            (size_t)(bar - line) -
                                                strlen("اعتماد:"));
                tibyan_xfree(nm);
                nm = trim_dup(tmp);
                tibyan_xfree(tmp);
            }
            drop = strcmp(nm, name) == 0;
            tibyan_xfree(nm);
        }
        if (!drop) {
            sb_putn(&out, cursor, len);
            sb_putc(&out, '\n');
        }
        tibyan_xfree(line);
        if (!nl) break;
        cursor = nl + 1;
    }
    tibyan_xfree(raw);
    if (url) {
        char buf[4096];
        snprintf(buf, sizeof buf, "اعتماد: %s | %s | %s | %s | %s\n",
                 name, url, commit, license, tag);
        sb_puts(&out, buf);
    }
    char *text = sb_finish(&out);
    bool ok = write_file_raw(PKG_MANIFEST, text);
    tibyan_xfree(text);
    return ok;
}
/* جلب رابط git إلى مكتبات/<اسم الحزمة> وتثبيته. عند النجاح يملأ
   name/commit/license (يحررها المنادي). الشبكة هنا فقط وبطلب صريح. */
static int pkg_fetch(const char *url, const char *ref, char **name_out,
                     char **commit_out, char **license_out) {
    *name_out = *commit_out = *license_out = NULL;
    char tmp[256];
    long pid =
#ifdef _WIN32
        (long)GetCurrentProcessId();
#else
        (long)getpid();
#endif
    int tries = 0;
    do {
        snprintf(tmp, sizeof tmp, ".تبيان-جلب-%ld-%d", pid, tries++);
    } while (pkg_exists(tmp) && tries < 100);
    if (!pkg_mkdir(tmp))
        return pkg_error("تعذر إنشاء مجلد مؤقت للجلب",
                         "تأكد من صلاحيات الكتابة في جذر المشروع");
    char *repo = pkg_join(tmp, "repo");
    char *clone_argv[] = {"git", "clone", "--quiet", "--",
                          (char *)url, repo, NULL};
    int rc = pkg_run(clone_argv, NULL);
    if (rc != 0) {
        char msg[1024];
        snprintf(msg, sizeof msg, "تعذر جلب الاعتماد من: %s", url);
        pkg_remove_tree(tmp);
        tibyan_xfree(repo);
        return pkg_error(msg, "تأكد من الرابط ومن تثبيت git ومن اتصال "
                              "الشبكة أو المسار المحلي");
    }
    if (ref && ref[0]) {
        char *co_argv[] = {"git", "-C", repo, "checkout", "--quiet",
                           (char *)ref, NULL};
        if (pkg_run(co_argv, NULL) != 0) {
            char msg[1024];
            snprintf(msg, sizeof msg, "لا وسم أو التزام بهذا الاسم: %s", ref);
            pkg_remove_tree(tmp);
            tibyan_xfree(repo);
            return pkg_error(msg, "راجع وسوم المستودع");
        }
    }
    char *mpath = pkg_join(repo, PKG_MANIFEST);
    PkgManifest pm;
    if (!pkg_exists(mpath) || !pkg_parse_manifest(mpath, &pm)) {
        pkg_remove_tree(tmp);
        tibyan_xfree(repo);
        tibyan_xfree(mpath);
        return pkg_error("الاعتماد بلا ملف " PKG_MANIFEST,
                         "كل حزمة تبيان تحمل بيانها في جذرها");
    }
    tibyan_xfree(mpath);
    if (!pkg_valid_name(pm.name)) {
        char msg[1024];
        snprintf(msg, sizeof msg, "اسم حزمة غير صالح: %s",
                 pm.name ? pm.name : "");
        pkg_free_manifest(&pm);
        pkg_remove_tree(tmp);
        tibyan_xfree(repo);
        return pkg_error(msg, "الاسم بلا / ولا | ولا يبدأ بنقطة");
    }
    if (!pm.license || !pm.license[0] || strcmp(pm.license, "-") == 0) {
        char msg[1024];
        snprintf(msg, sizeof msg, "الحزمة %s بلا ترخيص معلن", pm.name);
        pkg_free_manifest(&pm);
        pkg_remove_tree(tmp);
        tibyan_xfree(repo);
        return pkg_error(msg, "أضف «الترخيص: <SPDX>» إلى " PKG_MANIFEST
                              " في الحزمة؛ لا نشحن كودًا بلا حق استعمال");
    }
    char *commit = NULL;
    char *rp_argv[] = {"git", "-C", repo, "rev-parse", "HEAD", NULL};
    if (pkg_run(rp_argv, &commit) != 0 || !commit) {
        tibyan_xfree(commit);
        pkg_free_manifest(&pm);
        pkg_remove_tree(tmp);
        tibyan_xfree(repo);
        return pkg_error("تعذر قراءة التزام الاعتماد المثبّت",
                         "تأكد أن الرابط مستودع git سليم");
    }
    char *commit_t = trim_dup(commit);
    tibyan_xfree(commit);
    if (!pkg_mkdir(PKG_LIBDIR)) {
        tibyan_xfree(commit_t);
        pkg_free_manifest(&pm);
        pkg_remove_tree(tmp);
        tibyan_xfree(repo);
        return pkg_error("تعذر إنشاء مجلد " PKG_LIBDIR,
                         "تأكد من صلاحيات الكتابة في جذر المشروع");
    }
    char *dest = pkg_join(PKG_LIBDIR, pm.name);
    pkg_remove_tree(dest);
    if (rename(repo, dest) != 0) {
        tibyan_xfree(commit_t);
        pkg_free_manifest(&pm);
        pkg_remove_tree(tmp);
        tibyan_xfree(repo);
        tibyan_xfree(dest);
        return pkg_error("تعذر نقل الاعتماد إلى " PKG_LIBDIR,
                         "تأكد من صلاحيات الكتابة في جذر المشروع");
    }
    pkg_remove_tree(tmp);
    char *pin = pkg_join(dest, PKG_PIN);
    StrBuf pb = {0};
    sb_puts(&pb, commit_t);
    sb_putc(&pb, '\n');
    char *pin_text = sb_finish(&pb);
    write_file_raw(pin, pin_text);
    tibyan_xfree(pin_text);
    tibyan_xfree(pin);
    *name_out = tibyan_xstrdup(pm.name);
    *license_out = tibyan_xstrdup(pm.license);
    *commit_out = commit_t;
    pkg_free_manifest(&pm);
    tibyan_xfree(repo);
    tibyan_xfree(dest);
    return 0;
}
static int pkg_cmd_init(int argc, char **argv) {
    if (argc > 1)
        return pkg_error("init يأخذ اسمًا واحدًا اختياريًا",
                         "tibyan init [اسم]");
    if (pkg_exists(PKG_MANIFEST))
        return pkg_error("البيان موجود أصلًا: " PKG_MANIFEST, "حرّره مباشرة");
    char cwd[1024];
    const char *name = argc == 1 ? argv[0] : NULL;
    char *base = NULL;
    if (!name) {
#ifdef _WIN32
        if (!_getcwd(cwd, sizeof cwd)) cwd[0] = 0;
#else
        if (!getcwd(cwd, sizeof cwd)) cwd[0] = 0;
#endif
        const char *s1 = strrchr(cwd, '/');
        const char *s2 = strrchr(cwd, '\\');
        const char *s = s1 > s2 ? s1 : s2;
        base = tibyan_xstrdup(s ? s + 1 : (cwd[0] ? cwd : "مشروع"));
        name = base;
    }
    if (!pkg_valid_name(name)) {
        tibyan_xfree(base);
        return pkg_error("اسم مشروع غير صالح",
                         "الاسم بلا / ولا | ولا يبدأ بنقطة؛ مرّر اسمًا صريحًا");
    }
    StrBuf b = {0};
    sb_puts(&b, "# بيان حزمة تبيان\nالاسم: ");
    sb_puts(&b, name);
    sb_puts(&b, "\nالإصدار: 0.1.0\nالترخيص: MIT\n");
    char *text = sb_finish(&b);
    bool ok = write_file_raw(PKG_MANIFEST, text);
    tibyan_xfree(text);
    if (!ok) {
        tibyan_xfree(base);
        return pkg_error("تعذر كتابة " PKG_MANIFEST,
                         "تأكد من صلاحيات الكتابة في المجلد الحالي");
    }
    printf("أُنشئ %s للمشروع %s\n", PKG_MANIFEST, name);
    tibyan_xfree(base);
    return 0;
}
static int pkg_cmd_add(int argc, char **argv) {
    if (argc < 1 || argc > 2)
        return pkg_error("add يحتاج رابط git ووسمًا اختياريًا",
                         "tibyan add <رابط-git> [وسم|التزام]");
    if (pkg_bad_value(argv[0]) || (argc == 2 && pkg_bad_value(argv[1])))
        return pkg_error("رابط أو وسم غير صالح",
                         "لا يبدأ بـ - ولا يحمل | ؛ راجع الرابط والوسم");
    PkgManifest m;
    int rc = pkg_need_manifest(&m);
    if (rc) return rc;
    pkg_free_manifest(&m);
    char *name = NULL, *commit = NULL, *license = NULL;
    rc = pkg_fetch(argv[0], argc == 2 ? argv[1] : NULL,
                   &name, &commit, &license);
    if (rc) return rc;
    if (!pkg_rewrite_dep(name, argv[0], commit, license,
                         argc == 2 ? argv[1] : "-")) {
        tibyan_xfree(name); tibyan_xfree(commit); tibyan_xfree(license);
        return pkg_error("تعذر تحديث " PKG_MANIFEST,
                         "تأكد من صلاحيات الكتابة");
    }
    printf("أُضيف %s عند %s (%s) إلى %s/%s وثُبّت في %s\n",
           name, commit, license, PKG_LIBDIR, name, PKG_MANIFEST);
    tibyan_xfree(name); tibyan_xfree(commit); tibyan_xfree(license);
    return 0;
}
static int pkg_cmd_update(int argc, char **argv) {
    if (argc > 2)
        return pkg_error("update يأخذ اسمًا ووسمًا اختياريين",
                         "tibyan update [اسم] [وسم|التزام]");
    if ((argc >= 1 && pkg_bad_value(argv[0])) ||
        (argc == 2 && pkg_bad_value(argv[1])))
        return pkg_error("اسم أو وسم غير صالح", "راجع tibyan list");
    PkgManifest m;
    int rc = pkg_need_manifest(&m);
    if (rc) return rc;
    if (m.ndeps == 0) {
        pkg_free_manifest(&m);
        return pkg_error("لا اعتماديات في " PKG_MANIFEST, "أضف أولًا بـ tibyan add");
    }
    if (argc >= 1 && !pkg_find_dep(&m, argv[0])) {
        char msg[1024];
        snprintf(msg, sizeof msg, "لا اعتماد بهذا الاسم: %s", argv[0]);
        pkg_free_manifest(&m);
        return pkg_error(msg, "اعرض القائمة بـ tibyan list");
    }
    /* نسخة من القائمة: إعادة كتابة البيان لا تمس الذاكرة، لكن الجلب
       يستبدل مكتبات/<اسم> فلا نقرأ من القرص أثناء الحلقة. */
    for (size_t i = 0; i < m.ndeps; i++) {
        PkgDep *d = &m.deps[i];
        if (argc >= 1 && strcmp(argv[0], d->name) != 0) continue;
        char *name = NULL, *commit = NULL, *license = NULL;
        rc = pkg_fetch(d->url, argc == 2 ? argv[1] : NULL,
                       &name, &commit, &license);
        if (rc) { pkg_free_manifest(&m); return rc; }
        if (strcmp(name, d->name) != 0) {
            char msg[1024];
            snprintf(msg, sizeof msg, "تغيّر اسم الحزمة: %s أصبح %s",
                     d->name, name);
            tibyan_xfree(name); tibyan_xfree(commit); tibyan_xfree(license);
            pkg_free_manifest(&m);
            return pkg_error(msg, "راجع الرابط");
        }
        if (!pkg_rewrite_dep(d->name, d->url, commit, license,
                             argc == 2 ? argv[1] : "-")) {
            tibyan_xfree(name); tibyan_xfree(commit); tibyan_xfree(license);
            pkg_free_manifest(&m);
            return pkg_error("تعذر تحديث " PKG_MANIFEST,
                             "تأكد من صلاحيات الكتابة");
        }
        if (strcmp(commit, d->commit) == 0)
            printf("%s محدّث أصلًا عند %s\n", d->name, commit);
        else
            printf("حُدّث %s: %s -> %s\n", d->name, d->commit, commit);
        tibyan_xfree(name); tibyan_xfree(commit); tibyan_xfree(license);
    }
    pkg_free_manifest(&m);
    return 0;
}
static int pkg_cmd_remove(int argc, char **argv) {
    if (argc != 1)
        return pkg_error("remove يحتاج اسم اعتماد", "tibyan remove <اسم>");
    if (!pkg_valid_name(argv[0]))
        return pkg_error("اسم اعتماد غير صالح", "اعرض القائمة بـ tibyan list");
    PkgManifest m;
    int rc = pkg_need_manifest(&m);
    if (rc) return rc;
    bool found = pkg_find_dep(&m, argv[0]) != NULL;
    pkg_free_manifest(&m);
    if (!found) {
        char msg[1024];
        snprintf(msg, sizeof msg, "لا اعتماد بهذا الاسم: %s", argv[0]);
        return pkg_error(msg, "اعرض القائمة بـ tibyan list");
    }
    if (!pkg_rewrite_dep(argv[0], NULL, NULL, NULL, NULL))
        return pkg_error("تعذر تحديث " PKG_MANIFEST, "تأكد من صلاحيات الكتابة");
    char *dest = pkg_join(PKG_LIBDIR, argv[0]);
    pkg_remove_tree(dest);
    tibyan_xfree(dest);
    printf("حُذف %s من %s ومن %s/\n", argv[0], PKG_MANIFEST, PKG_LIBDIR);
    return 0;
}
static int pkg_cmd_list(int argc, char **argv) {
    (void)argv;
    if (argc != 0)
        return pkg_error("list بلا وسائط", "tibyan list");
    PkgManifest m;
    int rc = pkg_need_manifest(&m);
    if (rc) return rc;
    if (m.ndeps == 0) puts("لا اعتماديات");
    for (size_t i = 0; i < m.ndeps; i++)
        printf("%s\t%s\t%s\t%s\n", m.deps[i].name, m.deps[i].commit,
               m.deps[i].license, m.deps[i].url);
    pkg_free_manifest(&m);
    return 0;
}
/* استخراج قيمة نصية من كائن JSON في سطر واحد: "مفتاح": "قيمة" */
static char *pkg_json_field(const char *line, const char *key) {
    char pat[128];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(line, pat);
    if (!p) return tibyan_xstrdup("");
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') p++;
    if (*p != '"') return tibyan_xstrdup("");
    p++;
    StrBuf b = {0};
    while (*p && *p != '"') {
        if (*p == '\\' && p[1]) {
            p++;
            if (*p == 'n') sb_putc(&b, '\n');
            else if (*p == 't') sb_putc(&b, '\t');
            else sb_putc(&b, *p);
            p++;
        } else sb_putc(&b, *p++);
    }
    return sb_finish(&b);
}
static int pkg_search_in(const char *index_text, const char *query) {
    char *raw = tibyan_xstrdup(index_text);
    int shown = 0;
    for (char *line = strtok(raw, "\n"); line; line = strtok(NULL, "\n")) {
        if (!strstr(line, "\"الاسم\"")) continue;
        if (query[0] && !strstr(line, query)) continue;
        char *name = pkg_json_field(line, "الاسم");
        char *desc = pkg_json_field(line, "الوصف");
        char *lic = pkg_json_field(line, "الترخيص");
        char *repo = pkg_json_field(line, "المستودع");
        printf("%s — %s [%s] %s\n", name, desc, lic, repo);
        shown++;
        tibyan_xfree(name); tibyan_xfree(desc);
        tibyan_xfree(lic); tibyan_xfree(repo);
    }
    tibyan_xfree(raw);
    if (!shown) puts("لا نتائج في الفهرس");
    return 0;
}
static int pkg_cmd_search(int argc, char **argv, const char *self_exe) {
    if (argc > 1)
        return pkg_error("search يأخذ كلمة واحدة اختيارية", "tibyan search [كلمة]");
    const char *query = argc == 1 ? argv[0] : "";
    const char *index = getenv("TIBYAN_INDEX");
    char *text = NULL;
    if (index && index[0]) {
        text = read_file_raw(index);
        if (!text) {
            char msg[1024];
            snprintf(msg, sizeof msg, "لا فهرس حزم في TIBYAN_INDEX: %s", index);
            return pkg_error(msg, "عيّن TIBYAN_INDEX لمسار index.json موجود");
        }
    } else if ((text = read_file_raw("index.json")) == NULL && self_exe) {
        /* بجانب الثنائي أو في ../share/tibyan عند التثبيت */
        char *exe = tibyan_xstrdup(self_exe);
        char *s1 = strrchr(exe, '/');
        char *s2 = strrchr(exe, '\\');
        char *s = s1 > s2 ? s1 : s2;
        if (s) {
            *s = 0;
            char *cand = pkg_join(exe, "index.json");
            text = read_file_raw(cand);
            tibyan_xfree(cand);
            if (!text) {
                char *share = pkg_join(exe, "../share/tibyan/index.json");
                text = read_file_raw(share);
                tibyan_xfree(share);
            }
        }
        tibyan_xfree(exe);
    }
    if (!text) {
        /* فهرس منسّق مدمج: البحث يعمل بلا خادم وبلا ملف خارجي،
           وTIBYAN_INDEX أو index.json محلي يتجاوزانه. */
        static const char *embedded =
            "{\"الاسم\": \"حسابيات\", \"الوصف\": \"دوال حسابية صغيرة: "
            "مضاعفة الجمع والمربع\", \"الترخيص\": \"MIT\", \"المستودع\": "
            "\"examples/packages-src/حسابيات\"}\n"
            "{\"الاسم\": \"نصيات\", \"الوصف\": \"دوال نصية صغيرة: تحية "
            "وصرخة\", \"الترخيص\": \"MIT\", \"المستودع\": "
            "\"examples/packages-src/نصيات\"}\n";
        return pkg_search_in(embedded, query);
    }
    int rc = pkg_search_in(text, query);
    tibyan_xfree(text);
    return rc;
}
static int pkg_check_license_manifest(PkgManifest *m, bool quiet) {
    int fail = 0;
    if (!m->license || !m->license[0]) {
        fprintf(stderr, "خطأ: المشروع بلا ترخيص في %s\n", PKG_MANIFEST);
        fail = 1;
    }
    for (size_t i = 0; i < m->ndeps; i++) {
        PkgDep *d = &m->deps[i];
        if (!d->license[0] || strcmp(d->license, "-") == 0) {
            fprintf(stderr, "خطأ: الاعتماد %s بلا ترخيص في %s\n",
                    d->name, PKG_MANIFEST);
            fail = 1;
            continue;
        }
        char *dir = pkg_join(PKG_LIBDIR, d->name);
        char *mp = pkg_join(dir, PKG_MANIFEST);
        tibyan_xfree(dir);
        if (pkg_exists(mp)) {
            PkgManifest dm;
            if (pkg_parse_manifest(mp, &dm)) {
                if (!dm.license || !dm.license[0]) {
                    fprintf(stderr, "خطأ: الحزمة %s بلا ترخيص في بيانها\n",
                            d->name);
                    fail = 1;
                } else if (strcmp(dm.license, d->license) != 0) {
                    fprintf(stderr, "خطأ: ترخيص %s في البيان (%s) لا يطابق "
                                    "بيان الحزمة (%s)\n",
                            d->name, d->license, dm.license);
                    fail = 1;
                }
                pkg_free_manifest(&dm);
            }
        }
        tibyan_xfree(mp);
    }
    if (fail)
        return pkg_error("فحص الترخيص فشل",
                         "كل اعتماد يعلن ترخيصه؛ لا نشحن كودًا بلا حق استعمال");
    if (!quiet)
        printf("التراخيص سليمة: المشروع %s وكل الاعتماديات معلنة\n",
               m->license);
    return 0;
}
static int pkg_cmd_check_license(void) {
    PkgManifest m;
    int rc = pkg_need_manifest(&m);
    if (rc) return rc;
    rc = pkg_check_license_manifest(&m, false);
    pkg_free_manifest(&m);
    return rc;
}
static bool pkg_is_commit(const char *s) {
    if (strlen(s) != 40) return false;
    for (int i = 0; i < 40; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F')))
            return false;
    }
    return true;
}
static int pkg_check_all(bool quiet) {
    PkgManifest m;
    int rc = pkg_need_manifest(&m);
    if (rc) return rc;
    if (!m.name || !m.name[0]) {
        pkg_free_manifest(&m);
        return pkg_error("البيان بلا اسم", "أضف «الاسم: ...» إلى " PKG_MANIFEST);
    }
    if (!m.version || !m.version[0]) {
        pkg_free_manifest(&m);
        return pkg_error("البيان بلا إصدار",
                         "أضف «الإصدار: x.y.z» إلى " PKG_MANIFEST);
    }
    rc = pkg_check_license_manifest(&m, true);
    if (rc) { pkg_free_manifest(&m); return rc; }
    for (size_t i = 0; i < m.ndeps; i++) {
        PkgDep *d = &m.deps[i];
        char *dir = pkg_join(PKG_LIBDIR, d->name);
        if (!pkg_is_dir(dir)) {
            char msg[1024], fix[1200];
            snprintf(msg, sizeof msg,
                     "الاعتماد %s غير موجود في %s/ (بناء دون شبكة مستحيل)",
                     d->name, PKG_LIBDIR);
            snprintf(fix, sizeof fix,
                     "tibyan add %s ثم tibyan vendor، وأودع %s/ في المشروع",
                     d->url, PKG_LIBDIR);
            tibyan_xfree(dir);
            pkg_free_manifest(&m);
            return pkg_error(msg, fix);
        }
        if (!pkg_is_commit(d->commit)) {
            char msg[1024];
            snprintf(msg, sizeof msg, "التزام %s غير مثبّت بدقة: %s",
                     d->name, d->commit);
            tibyan_xfree(dir);
            pkg_free_manifest(&m);
            return pkg_error(msg, "أعد الإضافة بـ tibyan add لتثبيت الالتزام الكامل");
        }
        char *pin_path = pkg_join(dir, PKG_PIN);
        char *pin_raw = read_file_raw(pin_path);
        char *pin = pin_raw ? trim_dup(pin_raw) : tibyan_xstrdup("");
        tibyan_xfree(pin_raw);
        tibyan_xfree(pin_path);
        tibyan_xfree(dir);
        if (strcmp(pin, d->commit) != 0) {
            char msg[1200];
            snprintf(msg, sizeof msg,
                     "بصمة %s في %s/ (%s) لا تطابق المثبّت في البيان (%s)",
                     d->name, PKG_LIBDIR, pin, d->commit);
            tibyan_xfree(pin);
            pkg_free_manifest(&m);
            return pkg_error(msg, "أعد tibyan update أو tibyan vendor");
        }
        tibyan_xfree(pin);
    }
    if (!quiet)
        printf("الفحص سليم دون شبكة: %s %s، الاعتماديات مثبّتة ومرخّصة "
               "وموجودة في %s/\n", m.name, m.version, PKG_LIBDIR);
    pkg_free_manifest(&m);
    return 0;
}
static int pkg_cmd_vendor(void) {
    if (pkg_check_all(true) != 0)
        return pkg_error("الفحص فشل قبل التوريد",
                         "أصلح ما أبلغ عنه tibyan check أولًا");
    PkgManifest m;
    int rc = pkg_need_manifest(&m);
    if (rc) return rc;
    StrBuf lock = {0};
    sb_puts(&lock, "# اعتماديات مورّدة — توليد tibyan vendor، لا تحرّر يدويًا\n");
    for (size_t i = 0; i < m.ndeps; i++) {
        PkgDep *d = &m.deps[i];
        char *dir = pkg_join(PKG_LIBDIR, d->name);
        char *git = pkg_join(dir, ".git");
        pkg_remove_tree(git);
        tibyan_xfree(git);
        char *pin = pkg_join(dir, PKG_PIN);
        StrBuf pb = {0};
        sb_puts(&pb, d->commit);
        sb_putc(&pb, '\n');
        char *pin_text = sb_finish(&pb);
        write_file_raw(pin, pin_text);
        tibyan_xfree(pin_text);
        tibyan_xfree(pin);
        tibyan_xfree(dir);
        printf("وُرّد %s عند %s (بلا .git، صالح للإيداع في المشروع)\n",
               d->name, d->commit);
        sb_puts(&lock, d->name);
        sb_putc(&lock, ' ');
        sb_puts(&lock, d->commit);
        sb_putc(&lock, ' ');
        sb_puts(&lock, d->license);
        sb_putc(&lock, '\n');
    }
    if (!pkg_mkdir(PKG_LIBDIR)) {
        tibyan_xfree(lock.buf);
        pkg_free_manifest(&m);
        return pkg_error("تعذر إنشاء مجلد " PKG_LIBDIR,
                         "تأكد من صلاحيات الكتابة");
    }
    char *lock_path = pkg_join(PKG_LIBDIR, "مقفلة.txt");
    char *lock_text = sb_finish(&lock);
    bool ok = write_file_raw(lock_path, lock_text);
    tibyan_xfree(lock_text);
    tibyan_xfree(lock_path);
    pkg_free_manifest(&m);
    if (!ok)
        return pkg_error("تعذر كتابة " PKG_LIBDIR "/مقفلة.txt",
                         "تأكد من صلاحيات الكتابة");
    puts("كُتب " PKG_LIBDIR "/مقفلة.txt — البناء الآن دون شبكة من نسخة نظيفة");
    return 0;
}
int tool_pkg(const char *cmd, int argc, char **argv, const char *self_exe) {
    if (strcmp(cmd, "init") == 0) return pkg_cmd_init(argc, argv);
    if (strcmp(cmd, "add") == 0) return pkg_cmd_add(argc, argv);
    if (strcmp(cmd, "update") == 0) return pkg_cmd_update(argc, argv);
    if (strcmp(cmd, "remove") == 0) return pkg_cmd_remove(argc, argv);
    if (strcmp(cmd, "list") == 0) return pkg_cmd_list(argc, argv);
    if (strcmp(cmd, "search") == 0) return pkg_cmd_search(argc, argv, self_exe);
    if (strcmp(cmd, "vendor") == 0) {
        if (argc != 0) return pkg_error("vendor بلا وسائط", "tibyan vendor");
        return pkg_cmd_vendor();
    }
    if (strcmp(cmd, "check-license") == 0) {
        if (argc != 0)
            return pkg_error("check-license بلا وسائط", "tibyan check-license");
        return pkg_cmd_check_license();
    }
    if (strcmp(cmd, "check") == 0) { /* فحص الحزم دون شبكة */
        if (argc != 0)
            return pkg_error("فحص الحزم بلا وسائط", "tibyan check");
        return pkg_check_all(false);
    }
    return pkg_error("أمر حزم غير معروف", "راجع tibyan --help");
}

/* ---------- tibyan test: اكتشاف ملفات الاختبار وتشغيلها ---------- */
/* الإطار نفسه مكتبة قياسية مكتوبة بتبيان (اختبار.tbn)، وهذا الأمر لا
   يعرف شيئًا عن التوقّعات: يجد الملفات، يشغّل كل واحد في عملية مستقلة،
   ويجمع أكواد الخروج في ملخص واحد. ملف الاختبار يطبع تقريره بنفسه
   ويخرج بـ٠ أو ١، فالكود هنا هو ما يجعل `make test` يحمرّ عند الفشل. */

static const char TEST_SUFFIX[] = ".اختبار.tbn";

static bool test_has_suffix(const char *s) {
    size_t n = strlen(s), k = sizeof TEST_SUFFIX - 1;
    return n >= k && strcmp(s + n - k, TEST_SUFFIX) == 0;
}

/* جمع ملفات الاختبار تحت مجلد، مع حدّ عمق يمنع الدوران في شجرة غريبة */
static void collect_test_files(const char *dir, StrList *out, int depth) {
    if (depth > 8) return;
#ifndef _WIN32
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (ent->d_name[0] == '.') continue;
        char path[2048];
        int w = snprintf(path, sizeof path, "%s/%s", dir, ent->d_name);
        if (w < 0 || (size_t)w >= sizeof path) continue;
        struct stat st;
        if (stat(path, &st) != 0) continue;
        if (S_ISDIR(st.st_mode)) collect_test_files(path, out, depth + 1);
        else if (test_has_suffix(path)) sl_push(out, tibyan_xstrdup(path));
    }
    closedir(d);
#else
    char pattern[2048];
    snprintf(pattern, sizeof pattern, "%s\\*", dir);
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (fd.cFileName[0] == '.') continue;
        char path[2048];
        int w = snprintf(path, sizeof path, "%s/%s", dir, fd.cFileName);
        if (w < 0 || (size_t)w >= sizeof path) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)
            collect_test_files(path, out, depth + 1);
        else if (test_has_suffix(path)) sl_push(out, tibyan_xstrdup(path));
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#endif
}

/* زمن رتيب بالمللي ثانية: قياس مدة التشغيل لا يتأثر بضبط ساعة النظام */
static int64_t test_now_ms(void) {
#ifdef _WIN32
    return (int64_t)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
#endif
}

int tool_test(int argc, char **argv, const char *self_exe) {
    const char *path = NULL;
    bool list_only = false, verbose = false;
    for (int i = 0; i < argc; i++) {
        if (strcmp(argv[i], "--list") == 0) { list_only = true; continue; }
        if (strcmp(argv[i], "-v") == 0 || strcmp(argv[i], "--verbose") == 0) {
            verbose = true; continue;
        }
        if (argv[i][0] == '-' && argv[i][1]) {
            fprintf(stderr,
                    "خطأ: خيار غير معروف: %s\nالإصلاح: tibyan test [مجلد] [--list] [--verbose]\n",
                    argv[i]);
            return 1;
        }
        if (path) {
            fprintf(stderr,
                    "خطأ: مساران في الأمر: «%s» و«%s»\nالإصلاح: مرّر مجلدًا واحدًا أو ملف اختبار واحدًا\n",
                    path, argv[i]);
            return 1;
        }
        path = argv[i];
    }
    if (!path) path = ".";

    struct stat st;
    if (stat(path, &st) != 0) {
        fprintf(stderr,
                "خطأ: لا يوجد مسار «%s»\nالإصلاح: مرّر مجلد المشروع، أو اترك الأمر بلا مسار لفحص المجلد الحالي\n",
                path);
        return 1;
    }
    StrList files = {0};
    if (S_ISDIR(st.st_mode)) collect_test_files(path, &files, 0);
    else sl_push(&files, tibyan_xstrdup(path));
    if (files.n == 0) {
        fprintf(stderr,
                "لم أجد ملفات اختبار في «%s»\nالإصلاح: سمّ ملف الاختبار باسم ينتهي بـ %s، مثل tests/حساب%s\n",
                path, TEST_SUFFIX, TEST_SUFFIX);
        return 1;
    }
    qsort(files.items, files.n, sizeof(char *), cmp_str);

    if (list_only) {
        for (size_t i = 0; i < files.n; i++) puts(files.items[i]);
        return 0;
    }

    StrList bad = {0};
    size_t passed = 0, failed = 0;
    int64_t total_ms = 0;
    for (size_t i = 0; i < files.n; i++) {
        printf("▶ %s\n", files.items[i]);
        if (verbose) printf("   تشغيل: %s run %s\n", self_exe, files.items[i]);
        fflush(stdout); /* لا يتكرر المخزن المؤقت في العملية الابنة */
        char *ra[] = {(char *)self_exe, "run", files.items[i], NULL};
        int64_t t0 = test_now_ms();
        int rc = pkg_run(ra, NULL);
        int64_t dt = test_now_ms() - t0;
        if (dt < 0) dt = 0;
        total_ms += dt;
        char dts[64], rcs[64];
        tibyan_arabic_number((long long)dt, dts, sizeof dts);
        tibyan_arabic_number((long long)rc, rcs, sizeof rcs);
        if (rc == 0) {
            passed++;
            printf("  ✔ نجح (%s مللي ثانية)\n\n", dts);
        } else {
            failed++;
            sl_push(&bad, tibyan_xstrdup(files.items[i]));
            printf("  ✘ فشل (كود الخروج %s)\n\n", rcs);
        }
        fflush(stdout);
    }

    char nf[64], np[64], nq[64], nt[64];
    tibyan_arabic_number((long long)files.n, nf, sizeof nf);
    tibyan_arabic_number((long long)passed, np, sizeof np);
    tibyan_arabic_number((long long)failed, nq, sizeof nq);
    tibyan_arabic_number((long long)total_ms, nt, sizeof nt);
    puts("── tibyan test ──");
    printf("الملفات: %s (ناجحة %s، فاشلة %s) | الزمن: %s مللي ثانية\n",
           nf, np, nq, nt);
    if (failed == 0) {
        puts("✔ كل ملفات الاختبار نجحت");
        return 0;
    }
    puts("✘ ملفات فاشلة:");
    for (size_t i = 0; i < bad.n; i++) printf("   - %s\n", bad.items[i]);
    return 1;
}
