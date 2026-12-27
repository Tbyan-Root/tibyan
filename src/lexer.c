#include "lexer.h"
#include "diag.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---------- سجل تتبع تخصيصات المترجم (arena) ----------
   جدول تجزئة بمجموعة مؤشرات: كل تخصيص أثناء الترجمة مسجّل،
   وtibyan_arena_end تحرر الباقي كله دفعة واحدة. المحرر لا يفعّله. */
static void **arena_table = NULL;
static size_t arena_cap = 0, arena_len = 0;
static bool arena_on = false;
#define ARENA_TOMB ((void *)(uintptr_t)1)
static size_t arena_hash(void *p) {
    uintptr_t x = (uintptr_t)p >> 4;
    x ^= x >> 16; x *= (uintptr_t)0x9E3779B97F4A7C15ULL; x ^= x >> 29;
    return (size_t)x;
}
static void arena_grow(void) {
    size_t ncap = arena_cap ? arena_cap * 2 : 1024;
    void **nt = calloc(ncap, sizeof(void *));
    if (!nt) { fprintf(stderr, "خطأ: نفدت الذاكرة\n"); exit(1); }
    for (size_t i = 0; i < arena_cap; i++) {
        void *p = arena_table[i];
        if (!p || p == ARENA_TOMB) continue;
        size_t j = arena_hash(p) & (ncap - 1);
        while (nt[j]) j = (j + 1) & (ncap - 1);
        nt[j] = p;
    }
    free(arena_table);
    arena_table = nt; arena_cap = ncap;
}
static void arena_add(void *p) {
    if (!arena_on || !p) return;
    if ((arena_len + 1) * 10 >= arena_cap * 7) arena_grow();
    size_t j = arena_hash(p) & (arena_cap - 1);
    size_t tomb = (size_t)-1;
    while (arena_table[j]) {
        if (arena_table[j] == p) return;
        if (arena_table[j] == ARENA_TOMB && tomb == (size_t)-1) tomb = j;
        j = (j + 1) & (arena_cap - 1);
    }
    arena_table[tomb != (size_t)-1 ? tomb : j] = p;
    arena_len++;
}
static void arena_remove(void *p) {
    if (!arena_on || !p || !arena_cap) return;
    size_t j = arena_hash(p) & (arena_cap - 1);
    while (arena_table[j]) {
        if (arena_table[j] == p) {
            arena_table[j] = ARENA_TOMB;
            arena_len--;
            return;
        }
        j = (j + 1) & (arena_cap - 1);
    }
}
void tibyan_arena_begin(void) { arena_on = true; }
void tibyan_arena_end(void) {
    for (size_t i = 0; i < arena_cap; i++) {
        void *p = arena_table[i];
        if (p && p != ARENA_TOMB) free(p);
    }
    free(arena_table);
    arena_table = NULL; arena_cap = 0; arena_len = 0; arena_on = false;
}
/* رقم سطر/عمود بالأرقام العربية المشرقية (قاعدة الأرقام) */
void tibyan_arabic_number(long long v, char *out, size_t cap) {
    char tmp[32]; int n = 0; bool neg = v < 0;
    unsigned long long u = neg ? (unsigned long long)(-(v + 1)) + 1 : (unsigned long long)v;
    if (u == 0) tmp[n++] = '0';
    while (u) { tmp[n++] = (char)('0' + (u % 10)); u /= 10; }
    size_t w = 0;
    if (neg && w + 1 < cap) out[w++] = '-';
    while (n > 0 && w + 3 < cap) {
        int d = tmp[--n] - '0';
        out[w++] = (char)0xD9; out[w++] = (char)(0xA0 + d);
    }
    if (cap) out[w] = 0;
}
void tibyan_error(const char *file, int line, const char *what, const char *fix) {
    /* خادم اللغة يجمع الأخطاء بدل الموت عند أولها */
    if (tibn_diag_active() && tibn_diag_jmp()) {
        int ln = line > 0 ? line : 1;
        tibn_diag_add(TBN_SEV_ERROR, file, ln, tibn_diag_hint_col(ln), what, fix);
        longjmp(*tibn_diag_jmp(), 1);
    }
    char ln[64]; tibyan_arabic_number(line > 0 ? line : 1, ln, sizeof ln);
    fprintf(stderr, "خطأ في ملف «%s»، في السطر %s: %s\nالإصلاح: %s\n",
            file ? file : "?", ln, what, fix);
    tibyan_arena_end(); /* لا تسرب حتى في مسار الخطأ */
    exit(1);
}
void *tibyan_xmalloc(size_t n) {
    void *p = malloc(n ? n : 1);
    if (!p) { fprintf(stderr, "خطأ: نفدت الذاكرة\n"); exit(1); }
    arena_add(p);
    return p;
}
void *tibyan_xrealloc(void *p, size_t n) {
    arena_remove(p);
    void *q = realloc(p, n ? n : 1);
    if (!q) { fprintf(stderr, "خطأ: نفدت الذاكرة\n"); exit(1); }
    arena_add(q);
    return q;
}
void tibyan_xfree(void *p) {
    arena_remove(p);
    free(p);
}
char *tibyan_xstrdup(const char *s) { return tibyan_xstrndup(s, strlen(s)); }

/* سجل أول استعمال للصيغة القديمة في هذه الترجمة (انظر lexer.h).
   لا يُصفَّر تلقائيًا بين الملفات المستورَدة حتى لا يضيع استعمال في
   ملف سابق، وأداة الترحيل تصفّره صراحة عند إعادة تحليل ناتجها. */
static const char *legacy_file = NULL;
static int legacy_line = 0;
static const char *legacy_what = NULL;
void tibyan_legacy_record(const char *file, int line, const char *what) {
    if (legacy_what) return;
    legacy_file = file; legacy_line = line; legacy_what = what;
}
void tibyan_legacy_reset(void) {
    legacy_file = NULL; legacy_line = 0; legacy_what = NULL;
}
bool tibyan_legacy_used(const char **file, int *line, const char **what) {
    if (!legacy_what) return false;
    if (file) *file = legacy_file;
    if (line) *line = legacy_line;
    if (what) *what = legacy_what;
    return true;
}
char *tibyan_xstrndup(const char *s, size_t n) {
    char *p = tibyan_xmalloc(n + 1);
    memcpy(p, s, n); p[n] = 0;
    return p;
}

const char *token_kind_ar(TokenKind k) {
    switch (k) {
    case TK_EOF: return "نهاية الملف";
    case TK_IDENT: return "اسم";
    case TK_INT: case TK_DOUBLE: return "عدد";
    case TK_STRING: return "نص";
    case TK_LPAREN: return "«(»";
    case TK_RPAREN: return "«)»";
    case TK_LBRACE: return "«{»";
    case TK_RBRACE: return "«}»";
    case TK_COMMA: return "فاصلة";
    case TK_COLON: return "«:»";
    case TK_ASSIGN: return "«=»";
    case TK_ARROW: return "«->»";
    case TK_VAR: return "«متغير»";
    case TK_CONST: return "«ثابت»";
    case TK_FUNC: return "«دالة»";
    case TK_RETURN: return "«الراجع»";
    case TK_IF: return "«لو»";
    case TK_ELSE: return "«وإلا»";
    case TK_WHILE: return "«طالما»";
    case TK_PRINT: return "«اطبع»";
    case TK_WRITE: return "«اكتب»";
    case TK_IMPORT: return "«استورد»";
    case TK_FOREACH: return "«لكل»";
    case TK_IN: return "«في»";
    case TK_TYPE: return "نوع";
    case TK_TRUE: return "«صح»";
    case TK_FALSE: return "«خطأ»";
    case TK_NULL: return "«عدم»";
    case TK_LBRACKET: return "«[»";
    case TK_RBRACKET: return "«]»";
    case TK_SEMI: return "«؛»";
    case TK_NEWLINE: return "نهاية السطر";
    case TK_INDENT: return "مسافة بادئة";
    case TK_DEDENT: return "نهاية كتلة المسافة البادئة";
    case TK_EXTERN: return "«خارجي»";
    case TK_BREAK: return "«كسر»";
    case TK_CONTINUE: return "«استمر»";
    case TK_SWITCH: return "«اختر»";
    case TK_CASE: return "«حالة»";
    case TK_DEFAULT: return "«افتراضي»";
    case TK_TRY: return "«حاول»";
    case TK_CATCH: return "«التقط»";
    case TK_DO: return "«افعل»";
    case TK_STRUCT: return "«بنية»";
    case TK_ENUM: return "«تعداد»";
    case TK_STEP: return "«خطوة»";
    case TK_XOR: return "«^^»";
    case TK_IF_EXPR: return "«إذا»";
    default: return "رمز";
    }
}

/* حالة المسافة البادئة (أسلوب بايثون): داخل الأقواس ()[]{} لا تُولَّد
   رموز سطر/مسافة، فتعمل القوائم والقواميس متعددة الأسطر، ويبقى ملف
   الأقواس القديم مقروءًا لأداة الترحيل وإن رُفض قبل التشغيل. */
static int lex_bracket_depth = 0;
static bool lex_line_has_tokens = false;
/* موضع الرمز الحالي بالبايت داخل المصدر، وعمود بدايته بوحدات UTF-16
   (ما يتوقعه LSP). يُحسب مرة لكل رمز من بداية سطره. */
static const char *lex_src = NULL;
static size_t lex_off = 0;
static int lex_col_at(const char *src, size_t off) {
    size_t start = off;
    int col = 1;
    if (!src) return col;
    while (start > 0 && src[start - 1] != '\n') start--;
    for (size_t k = start; k < off;) {
        unsigned char c = (unsigned char)src[k];
        int len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2
                : ((c & 0xF0) == 0xE0) ? 3 : 4;
        col += (len == 4) ? 2 : 1; /* ما فوق BMP وحدتان في UTF-16 */
        k += (size_t)len;
    }
    return col;
}
static void push(TokenList *l, Token t) {
    t.col = lex_col_at(lex_src, lex_off);
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 64;
        l->toks = tibyan_xrealloc(l->toks, l->cap * sizeof(Token));
    }
    l->toks[l->n++] = t;
    if (t.kind == TK_LPAREN || t.kind == TK_LBRACKET || t.kind == TK_LBRACE)
        lex_bracket_depth++;
    else if (t.kind == TK_RPAREN || t.kind == TK_RBRACKET || t.kind == TK_RBRACE) {
        if (lex_bracket_depth > 0) lex_bracket_depth--;
    }
    if (t.kind != TK_NEWLINE && t.kind != TK_INDENT && t.kind != TK_DEDENT)
        lex_line_has_tokens = true;
}
static void push_simple(TokenList *l, TokenKind k, const char *file, int line) {
    Token t; memset(&t, 0, sizeof t);
    t.kind = k; t.file = file; t.line = line; t.type = TY_UNKNOWN;
    push(l, t);
}

static bool is_ident_start(unsigned char c) {
    return c >= 0x80 || isalpha(c) || c == '_';
}
static bool is_ident_part(unsigned char c) {
    return c >= 0x80 || isalnum(c) || c == '_';
}

typedef struct { const char *kw; TokenKind kind; Type type; } Keyword;
static const Keyword KEYWORDS[] = {
    {"متغير", TK_VAR, TY_UNKNOWN},
    {"صحيح", TK_TYPE, TY_INT},
    {"عشري", TK_TYPE, TY_DOUBLE},
    {"منطقي", TK_TYPE, TY_BOOL},
    {"فراغ", TK_TYPE, TY_VOID},
    {"نص", TK_TYPE, TY_STRING},
    {"قائمة", TK_TYPE, TY_LIST},
    {"أي", TK_TYPE, TY_ANY},
    {"قاموس", TK_TYPE, TY_MAP},
    {"صح", TK_TRUE, TY_UNKNOWN},
    {"خطأ", TK_FALSE, TY_UNKNOWN},
    {"خطا", TK_FALSE, TY_UNKNOWN},
    {"دالة", TK_FUNC, TY_UNKNOWN},
    {"أرجع", TK_RETURN, TY_UNKNOWN},
    {"ارجع", TK_RETURN, TY_UNKNOWN},
    {"لو", TK_IF, TY_UNKNOWN},
    {"إذا", TK_IF_EXPR, TY_UNKNOWN},
    {"اذا", TK_IF_EXPR, TY_UNKNOWN},
    {"وإلا", TK_ELSE, TY_UNKNOWN},
    {"والا", TK_ELSE, TY_UNKNOWN},
    {"طالما", TK_WHILE, TY_UNKNOWN},
    {"اطبع", TK_PRINT, TY_UNKNOWN},
    {"استورد", TK_IMPORT, TY_UNKNOWN},
    {"لكل", TK_FOREACH, TY_UNKNOWN},
    {"في", TK_IN, TY_UNKNOWN},
    {"خارجي", TK_EXTERN, TY_UNKNOWN},
    {"كسر", TK_BREAK, TY_UNKNOWN},
    {"استمر", TK_CONTINUE, TY_UNKNOWN},
    {"ثابت", TK_CONST, TY_UNKNOWN},
    {"اختر", TK_SWITCH, TY_UNKNOWN},
    {"حالة", TK_CASE, TY_UNKNOWN},
    {"افتراضي", TK_DEFAULT, TY_UNKNOWN},
    {"حاول", TK_TRY, TY_UNKNOWN},
    {"التقط", TK_CATCH, TY_UNKNOWN},
    {"افعل", TK_DO, TY_UNKNOWN},
    {"بنية", TK_STRUCT, TY_UNKNOWN},
    {"تعداد", TK_ENUM, TY_UNKNOWN},
    {"عدم", TK_NULL, TY_UNKNOWN},
    {"اكتب", TK_WRITE, TY_UNKNOWN},
    {"خطوة", TK_STEP, TY_UNKNOWN},
    {"و", TK_AND, TY_UNKNOWN},
    {"أو", TK_OR, TY_UNKNOWN},
    {"او", TK_OR, TY_UNKNOWN},
    {"ليس", TK_NOT, TY_UNKNOWN},
    {"مرر", TK_PASS, TY_UNKNOWN},
    /* كلمات بمعنى عربي يُفهم من أول نظرة، لا ترجمة حرفية:
       عرّف جمع(أ، ب): / بينما الشرط: / كرّر: ... بينما / توقف / تابع /
       طابق القيمة: عندما ٨: / عند_حدوث_خطأ رسالة: / سجل طالب: /
       خيارات وضع: / لا_شيء / اجلب "وحدة" / اعرض قيمة / أعِد قيمة */
    {"عرف", TK_FUNC, TY_UNKNOWN},
    {"بينما", TK_WHILE, TY_UNKNOWN},
    {"كرر", TK_DO, TY_UNKNOWN},
    {"توقف", TK_BREAK, TY_UNKNOWN},
    {"اخرج", TK_BREAK, TY_UNKNOWN},
    {"تابع", TK_CONTINUE, TY_UNKNOWN},
    {"طابق", TK_SWITCH, TY_UNKNOWN},
    {"عندما", TK_CASE, TY_UNKNOWN},
    {"غير_ذلك", TK_DEFAULT, TY_UNKNOWN},
    {"عند_حدوث_خطأ", TK_CATCH, TY_UNKNOWN},
    {"سجل", TK_STRUCT, TY_UNKNOWN},
    {"خيارات", TK_ENUM, TY_UNKNOWN},
    {"لا_شيء", TK_NULL, TY_UNKNOWN},
    {"فارغ", TK_NULL, TY_UNKNOWN},
    {"اجلب", TK_IMPORT, TY_UNKNOWN},
    {"اعرض", TK_PRINT, TY_UNKNOWN},
    {"أعد", TK_RETURN, TY_UNKNOWN},
    {"الراجع", TK_RETURN, TY_UNKNOWN},
    {"اعد", TK_RETURN, TY_UNKNOWN},
    {"تخطى", TK_PASS, TY_UNKNOWN},
    {NULL, TK_EOF, TY_UNKNOWN}
};

/* وضع متسامح للمنسّق فقط: يقبل أي مسافة بادئة ويحوّل التاب إلى ٤ مسافات،
   لأن مهمة fmt تصحيح البادئة لا رفض الملف بسببها. */
static bool lex_lenient = false;

TokenList lex_source_lenient(const char *file, const char *src) {
    lex_lenient = true;
    TokenList l = lex_source(file, src);
    lex_lenient = false;
    return l;
}

/* توحيد للمقارنة فقط: يزيل التشكيل والتطويل ويوحّد الألف والهمزات والياء
   والتاء المربوطة، حتى لا تعتمد الكلمات المحجوزة ولا أسماء المتغيرات على
   شكل الحروف. لا همزات ولا تشكيل: «أعد» و«اعد» و«أعِد» شيء واحد. */
void tibyan_norm_ar(const char *in, char *out, size_t cap) {
    const unsigned char *p = (const unsigned char *)in;
    size_t o = 0;
    while (*p && o + 3 <= cap) {
        /* التشكيل كله والتطويل والألف الخنجرية: تُحذف */
        if (p[0] == 0xD9 && p[1] >= 0x8B && p[1] <= 0x9F) { p += 2; continue; }
        if (p[0] == 0xD9 && (p[1] == 0x80 || p[1] == 0xB0)) { p += 2; continue; }
        /* همزات الألف: آ أ إ ٱ ← ا */
        if (p[0] == 0xD8 && (p[1] == 0xA2 || p[1] == 0xA3 || p[1] == 0xA5)) {
            out[o++] = (char)0xD8; out[o++] = (char)0xA7; p += 2; continue;
        }
        if (p[0] == 0xD9 && p[1] == 0xB1) {
            out[o++] = (char)0xD8; out[o++] = (char)0xA7; p += 2; continue;
        }
        /* همزة على واو ← و */
        if (p[0] == 0xD8 && p[1] == 0xA4) {
            out[o++] = (char)0xD9; out[o++] = (char)0x88; p += 2; continue;
        }
        /* همزة على ياء ← ي */
        if (p[0] == 0xD8 && p[1] == 0xA6) {
            out[o++] = (char)0xD9; out[o++] = (char)0x8A; p += 2; continue;
        }
        /* همزة مفردة: تُحذف، فلا نقف عليها */
        if (p[0] == 0xD8 && p[1] == 0xA1) { p += 2; continue; }
        /* ألف مقصورة ← ياء */
        if (p[0] == 0xD9 && p[1] == 0x89) {
            out[o++] = (char)0xD9; out[o++] = (char)0x8A; p += 2; continue;
        }
        /* تاء مربوطة ← هاء */
        if (p[0] == 0xD8 && p[1] == 0xA9) {
            out[o++] = (char)0xD9; out[o++] = (char)0x87; p += 2; continue;
        }
        out[o++] = (char)*p++;
    }
    out[o] = 0;
}

/* اسمان متساويان إن اتفقا بعد إزالة الهمزات والتشكيل */
bool tibyan_name_eq(const char *a, const char *b) {
    if (!a || !b) return a == b;
    if (strcmp(a, b) == 0) return true;
    size_t la = strlen(a), lb = strlen(b);
    if (la > 200 || lb > 200) return false;
    char na[208], nb[208];
    tibyan_norm_ar(a, na, sizeof na);
    tibyan_norm_ar(b, nb, sizeof nb);
    return strcmp(na, nb) == 0;
}

/* فك ترميز UTF-8 إلى حروف: نعدّ الحروف لا البايتات، فلا تُحسب الحروف
   العربية ثلاثة أضعاف الإنجليزية في مسافة «هل تقصد» */
static int utf8_to_cps(const char *s, unsigned int *out, int cap) {
    const unsigned char *p = (const unsigned char *)s;
    int n = 0;
    while (*p && n < cap) {
        unsigned int cp;
        int len;
        if (p[0] < 0x80) { cp = p[0]; len = 1; }
        else if ((p[0] & 0xE0) == 0xC0) { cp = p[0] & 0x1F; len = 2; }
        else if ((p[0] & 0xF0) == 0xE0) { cp = p[0] & 0x0F; len = 3; }
        else { cp = p[0] & 0x07; len = 4; }
        for (int i = 1; i < len; i++) {
            if ((p[i] & 0xC0) != 0x80) { len = i; break; }
            cp = (cp << 6) | (p[i] & 0x3F);
        }
        out[n++] = cp;
        p += len;
    }
    return n;
}

int tibyan_utf8_count(const char *s) {
    int n = 0;
    const unsigned char *p = (const unsigned char *)s;
    while (*p) {
        int len = (*p < 0x80) ? 1 : ((*p & 0xE0) == 0xC0) ? 2 : ((*p & 0xF0) == 0xE0) ? 3 : 4;
        p += len;
        n++;
    }
    return n;
}

/* مسافة ليفنشتاين بالحروف، بعد توحيد الهمزات والتشكيل */
int tibyan_name_distance(const char *a, const char *b) {
    if (!a || !b) return 1000;
    char na[208], nb[208];
    tibyan_norm_ar(a, na, sizeof na);
    tibyan_norm_ar(b, nb, sizeof nb);
    unsigned int ca[96], cb[96];
    int la = utf8_to_cps(na, ca, 96);
    int lb = utf8_to_cps(nb, cb, 96);
    if (la == 0) return lb;
    if (lb == 0) return la;
    int prev[97], cur[97];
    for (int j = 0; j <= lb; j++) prev[j] = j;
    for (int i = 1; i <= la; i++) {
        cur[0] = i;
        for (int j = 1; j <= lb; j++) {
            int sub = prev[j - 1] + (ca[i - 1] == cb[j - 1] ? 0 : 1);
            int del = prev[j] + 1;
            int ins = cur[j - 1] + 1;
            int m = sub < del ? sub : del;
            cur[j] = m < ins ? m : ins;
        }
        for (int j = 0; j <= lb; j++) prev[j] = cur[j];
    }
    return prev[lb];
}

TokenList lex_source(const char *file, const char *src) {
    TokenList l = {0};
    const unsigned char *s = (const unsigned char *)src;
    size_t i = 0;
    lex_src = src; lex_off = 0;
    int line = 1;
    lex_bracket_depth = 0;
    lex_line_has_tokens = false;
    int indent_stack[TIBYAN_MAX_NEST]; int indent_sp = 0;
    indent_stack[0] = 0;
    bool at_line_start = true;
    /* skip UTF-8 BOM */
    if (s[0] == 0xEF && s[1] == 0xBB && s[2] == 0xBF) i = 3;
    while (s[i]) {
        unsigned char c = s[i];
        lex_off = i;
        if (tibn_diag_active()) tibn_diag_hint(line, lex_col_at(src, i));
        if (at_line_start && lex_bracket_depth == 0) {
            /* قياس المسافة البادئة في أول السطر المنطقي */
            size_t j = i; int col = 0; bool has_tab = false; int tab_col = 0;
            while (s[j] == ' ' || s[j] == '\t' || s[j] == '\r') {
                if (s[j] == '\t') {
                    if (!has_tab) tab_col = col;
                    has_tab = true; col += 4 - (col % 4);
                }
                else if (s[j] == ' ') col++;
                j++;
            }
            bool blank = s[j] == '\n' || s[j] == 0 ||
                s[j] == '#' || (s[j] == '/' && s[j+1] == '/');
            if (!blank) {
                if (has_tab) {
                    char msg[256], col_ar[64];
                    tibyan_arabic_number(tab_col + 1, col_ar, sizeof col_ar);
                    snprintf(msg, sizeof msg,
                        "تاب في المسافة البادئة عند العمود %s: الأسطر فوق تستخدم مسافات",
                        col_ar);
                    tibyan_error(file, line, msg,
                        "استخدم مسافات فقط: ٤ مسافات لكل مستوى، بلا تاب أبدًا");
                }
                if (col % 4 != 0 && !lex_lenient) {
                    char msg[256], col_ar[64], sp_ar[64];
                    tibyan_arabic_number(col + 1, col_ar, sizeof col_ar);
                    tibyan_arabic_number(col, sp_ar, sizeof sp_ar);
                    snprintf(msg, sizeof msg,
                        "مسافة بادئة %s مسافات عند العمود %s: يجب أن تكون من مضاعفات ٤",
                        sp_ar, col_ar);
                    tibyan_error(file, line, msg,
                        "اجعلها ٤ أو ٨ أو ١٢ مسافة حسب مستوى الكتلة");
                }
                if (col > indent_stack[indent_sp]) {
                    if (indent_sp + 1 >= TIBYAN_MAX_NEST)
                        tibyan_error(file, line, "مسافة بادئة عميقة جدًا",
                                     "قلّل تداخل الكتل");
                    indent_stack[++indent_sp] = col;
                    push_simple(&l, TK_INDENT, file, line);
                } else {
                    while (col < indent_stack[indent_sp]) {
                        indent_sp--;
                        push_simple(&l, TK_DEDENT, file, line);
                    }
                    if (col != indent_stack[indent_sp]) {
                        if (lex_lenient) { indent_stack[indent_sp] = col; i = j;
                            at_line_start = false; continue; }
                        char msg[256], col_ar[64];
                        tibyan_arabic_number(col + 1, col_ar, sizeof col_ar);
                        snprintf(msg, sizeof msg,
                            "رجوع بالمسافة عند العمود %s لا يطابق أي كتلة مفتوحة",
                            col_ar);
                        tibyan_error(file, line, msg,
                            "حاذِ أول السطر مع كتلة موجودة: ٠ أو ٤ أو ٨ مسافات");
                    }
                }
                i = j;
                at_line_start = false;
                continue;
            }
            /* سطر فارغ أو تعليق وحده: لا يغيّر المسافة ولا ينهي جملة */
            i = j;
            if (s[i] == '#'|| (s[i] == '/' && s[i+1] == '/'))
                while (s[i] && s[i] != '\n') i++;
            if (s[i] == '\n') { line++; i++; }
            continue;
        }
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n')
            at_line_start = false;
        if (c == '\\' && (s[i+1] == '\n' || (s[i+1] == '\r' && s[i+2] == '\n'))) {
            /* استمرار سطر صريح مثل بايثون */
            i += s[i+1] == '\n' ? 2 : 3;
            line++;
            continue;
        }
        if (c == '\n') {
            if (lex_bracket_depth == 0 && lex_line_has_tokens)
                push_simple(&l, TK_NEWLINE, file, line);
            lex_line_has_tokens = false;
            line++; i++;
            at_line_start = true;
            continue;
        }
        if (c == ' ' || c == '\t' || c == '\r') { i++; continue; }
        if ((c == '/' && s[i+1] == '/') || c == '#') { while (s[i] && s[i] != '\n') i++; continue; }
        if (c == '/' && s[i+1] == '*') {
            int start = line; i += 2;
            while (s[i] && !(s[i] == '*' && s[i+1] == '/')) { if (s[i] == '\n') line++; i++; }
            if (!s[i]) tibyan_error(file, start, "تعليق غير مغلق", "أغلق التعليق بـ */");
            i += 2; continue;
        }
        Token t; memset(&t, 0, sizeof t); t.file = file; t.line = line; t.type = TY_UNKNOWN;
        /* Arabic comma ، (U+060C) and semicolon ؛ (U+061B) */
        if (c == 0xD8 && s[i+1] == 0x8C) { t.kind = TK_COMMA; i += 2; push(&l, t); continue; }
        if (c == 0xD8 && s[i+1] == 0x9B) { t.kind = TK_SEMI; i += 2; push(&l, t); continue; }
        /* أرقام (قاعدة الأرقام): العربية المشرقية ٠-٩ هي الافتراضية،
           والغربية 0-9 مقبولة دائمًا، ويجوز الخلط في الملف نفسه.
           الفاصلة العشرية ٫، وفاصل الآلاف ٬ يُهمَل، و٪ نسبة مئوية
           لاحقة (٥٠٪ = ٠٫٥)، وبادئتا 0x/٠x و0b/٠b. الكل يُحوَّل هنا
           إلى تمثيل داخلي واحد قبل توليد C. */
        bool arabic_digit = (c == 0xD9 && s[i+1] >= 0xA0 && s[i+1] <= 0xA9);
        if (isdigit(c) || arabic_digit) {
            char norm[128]; size_t nn = 0; bool isdbl = false;
            bool digits_dropped = false;
            /* قيمة الرقم عند الموضع أو -1، وطوله بالبايتات */
            #define DIGIT_AT(pos) (isdigit(s[pos]) ? s[pos] - '0' : \
                (s[pos] == 0xD9 && s[pos+1] >= 0xA0 && s[pos+1] <= 0xA9) \
                    ? s[pos+1] - 0xA0 : -1)
            #define DIGIT_LEN(pos) (isdigit(s[pos]) ? 1 : 2)
            int first = DIGIT_AT(i);
            size_t after_first = i + (size_t)DIGIT_LEN(i);
            if (first == 0 && (s[after_first] == 'x' || s[after_first] == 'X' ||
                               s[after_first] == 'b' || s[after_first] == 'B')) {
                int base = (s[after_first] == 'x' || s[after_first] == 'X') ? 16 : 2;
                i = after_first + 1;
                bool any = false;
                for (;;) {
                    int d = DIGIT_AT(i);
                    if (d >= 0) {
                        if (base == 2 && d > 1)
                            tibyan_error(file, line, "رقم ثنائي غير صالح", "استخدم ٠ و١ فقط بعد ٠b");
                        if (nn + 1 < sizeof norm) norm[nn++] = (char)('0' + d);
                        i += (size_t)DIGIT_LEN(i); any = true;
                    } else if (base == 16 && isxdigit(s[i]) && !isdigit(s[i])) {
                        if (nn + 1 < sizeof norm) norm[nn++] = (char)s[i];
                        i++; any = true;
                    } else if (s[i] == '_' || (s[i] == 0xD9 && s[i+1] == 0xAC)) {
                        i += s[i] == '_' ? 1 : 2; /* فاصل آلاف يُهمَل */
                    } else break;
                }
                if (!any) tibyan_error(file, line, "عدد ناقص بعد ٠x/٠b", "اكتب أرقامًا بعد البادئة");
                norm[nn] = 0;
                errno = 0;
                unsigned long long uv = strtoull(norm, NULL, base);
                if (errno == ERANGE || uv > 9223372036854775808ULL)
                    tibyan_error(file, line, "عدد صحيح خارج النطاق", "استخدم عددًا أصغر");
                t.kind = TK_INT;
                if (uv == 9223372036854775808ULL) {
                    t.ival = INT64_MIN; t.int_min_mag = true;
                } else t.ival = (int64_t)uv;
                push(&l, t); continue;
            }
            for (;;) {
                int d = DIGIT_AT(i);
                if (d >= 0) {
                    if (nn + 1 < sizeof norm) norm[nn++] = (char)('0' + d);
                    else digits_dropped = true;
                    i += (size_t)DIGIT_LEN(i);
                } else if (s[i] == '_' || (s[i] == 0xD9 && s[i+1] == 0xAC)) {
                    i += s[i] == '_' ? 1 : 2; /* ٬ فاصل آلاف مقبول ومُهمَل */
                } else break;
            }
            bool arabic_dot = (s[i] == 0xD9 && s[i+1] == 0xAB); /* ٫ */
            if ((s[i] == '.' && DIGIT_AT(i + 1) >= 0) || arabic_dot) {
                isdbl = true;
                if (nn + 1 < sizeof norm) norm[nn++] = '.';
                i += arabic_dot ? 2 : 1;
                for (;;) {
                    int d = DIGIT_AT(i);
                    if (d >= 0) {
                        if (nn + 1 < sizeof norm) norm[nn++] = (char)('0' + d);
                        i += (size_t)DIGIT_LEN(i);
                    } else if (s[i] == '_' || (s[i] == 0xD9 && s[i+1] == 0xAC)) {
                        i += s[i] == '_' ? 1 : 2;
                    } else break;
                }
            }
            if (s[i] == 'e' || s[i] == 'E') {
                size_t j = i + 1;
                if (s[j] == '+' || s[j] == '-') j++;
                if (DIGIT_AT(j) >= 0) {
                    isdbl = true;
                    if (nn + 1 < sizeof norm) norm[nn++] = 'e';
                    i++;
                    if (s[i] == '+' || s[i] == '-') {
                        if (nn + 1 < sizeof norm) norm[nn++] = (char)s[i];
                        i++;
                    }
                    while (DIGIT_AT(i) >= 0) {
                        if (nn + 1 < sizeof norm)
                            norm[nn++] = (char)('0' + DIGIT_AT(i));
                        i += (size_t)DIGIT_LEN(i);
                    }
                }
            }
            bool percent = (s[i] == 0xD9 && s[i+1] == 0xAA); /* ٪ */
            if (percent) { isdbl = true; i += 2; }
            norm[nn] = 0;
            errno = 0;
            if (isdbl) {
                t.kind = TK_DOUBLE; t.dval = strtod(norm, NULL);
                if (percent) t.dval /= 100.0;
                if (errno == ERANGE || !isfinite(t.dval))
                    tibyan_error(file, line, "عدد عشري خارج النطاق", "استخدم عددًا عشريًا أصغر");
            } else {
                t.kind = TK_INT;
                unsigned long long uv = strtoull(norm, NULL, 10);
                if (errno == ERANGE || digits_dropped ||
                    uv > 9223372036854775808ULL)
                    tibyan_error(file, line, "عدد صحيح خارج النطاق", "استخدم عددًا صحيحًا أصغر أو نوع عشري");
                if (uv == 9223372036854775808ULL) {
                    /* المقدار وحده خارج النطاق، لكن -٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٨
                       أصغر صحيح مشروع: المحلّل يقبله بعد سالب أحادي فقط */
                    t.ival = INT64_MIN; t.int_min_mag = true;
                } else t.ival = (int64_t)uv;
            }
            #undef DIGIT_AT
            #undef DIGIT_LEN
            push(&l, t); continue;
        }
        if ((c == '$' && (s[i+1] == '"' || s[i+1] == '\'')) ||
            c == '"' || c == '\'') {
            /* نص: "..." أو '...' أو ثلاثي متعدد الأسطر. الدمج {قيمة}
               يعمل في النص العادي بلا أي علامة قبله؛ $ القديمة تُسجَّل
               صيغة قديمة وتُرفض قبل التشغيل (انظر lexer.h). */
            bool interp = c == '$';
            if (interp) {
                tibyan_legacy_record(file, line,
                    "علامة $ قبل النص المدمج");
                i++;
            }
            unsigned char quote = s[i];
            bool triple = s[i+1] == quote && s[i+2] == quote;
            i += triple ? 3 : 1;
            size_t cap = 64, n = 0; char *buf = tibyan_xmalloc(cap);
            for (;;) {
                if (!s[i])
                    tibyan_error(file, line, "نص غير مغلق",
                                 "أضف علامة اقتباس لإغلاق النص");
                if (triple && s[i] == quote && s[i+1] == quote && s[i+2] == quote) {
                    i += 3; break;
                }
                if (!triple && s[i] == quote) { i++; break; }
                unsigned char ch = s[i];
                if (ch == '\n') {
                    if (!triple)
                        tibyan_error(file, line, "نص غير مغلق",
                            "أغلق النص قبل نهاية السطر أو استخدم اقتباسًا ثلاثيًا");
                    line++;
                }
                if (ch == '\\' && s[i+1]) {
                    i++;
                    ch = s[i] == 'n' ? '\n' : s[i] == 't' ? '\t' :
                         s[i] == 'r' ? '\r' : s[i];
                    if (s[i] == '\n') line++;
                }
                if (n + 2 > cap) { cap *= 2; buf = tibyan_xrealloc(buf, cap); }
                buf[n++] = (char)ch; i++;
            }
            buf[n] = 0;
            t.kind = interp ? TK_INTERP_STRING : TK_STRING;
            t.text = buf; push(&l, t); continue;
        }
        if (is_ident_start(c)) {
            size_t start = i;
            while (is_ident_part(s[i])) {
                /* Arabic punctuation ، ؛ ؟ ends an identifier */
                if (s[i] == 0xD8 && (s[i+1] == 0x8C || s[i+1] == 0x9B)) break;
                if (s[i] == 0xD8 && s[i+1] == 0x9F) break;
                i++;
            }
            size_t n = i - start;
            char *txt = tibyan_xstrndup((const char *)s + start, n);
            /* الاسم الموحّد: بلا همزات ولا تشكيل، للمقارنة فقط. النص كما
               كتبه المستخدم يبقى هو المعروض في الرسائل والمخرجات. */
            char *key = tibyan_xmalloc(n + 2);
            tibyan_norm_ar(txt, key, n + 2);
            bool found = false;
            for (int k = 0; KEYWORDS[k].kw; k++) {
                if (strcmp(key, KEYWORDS[k].kw) == 0) {
                    t.kind = KEYWORDS[k].kind; t.type = KEYWORDS[k].type; found = true; break;
                }
            }
            if (!found) {
                /* مطابقة بلا تشكيل ولا همزات: «أعد» و«أعِد» و«اعد» كلمة واحدة */
                char b[128];
                for (int k = 0; KEYWORDS[k].kw; k++) {
                    tibyan_norm_ar(KEYWORDS[k].kw, b, sizeof b);
                    if (strcmp(key, b) == 0) {
                        t.kind = KEYWORDS[k].kind; t.type = KEYWORDS[k].type;
                        found = true; break;
                    }
                }
            }
            tibyan_xfree(key);
            if (!found) { t.kind = TK_IDENT; t.text = txt; }
            else tibyan_xfree(txt);
            push(&l, t); continue;
        }
        /* operators / punctuation */
        struct { const char *op; TokenKind kind; } ops[] = {
            {"->", TK_ARROW}, {"==", TK_EQ}, {"!=", TK_NE}, {"<=", TK_LE}, {"..", TK_DOTDOT},
            {"+=", TK_PLUSEQ}, {"-=", TK_MINUSEQ}, {"*=", TK_STAREQ}, {"/=", TK_SLASHEQ},
            {"%=", TK_PERCENTEQ}, {"++", TK_INC}, {"--", TK_DEC},
            {"<<", TK_SHL}, {">>", TK_SHR},
            {">=", TK_GE}, {"&&", TK_AND}, {"||", TK_OR},
            {"(", TK_LPAREN}, {")", TK_RPAREN}, {"{", TK_LBRACE}, {"}", TK_RBRACE},
            {"[", TK_LBRACKET}, {"]", TK_RBRACKET},
            {",", TK_COMMA}, {";", TK_SEMI}, {":", TK_COLON}, {"=", TK_ASSIGN},
            {"+", TK_PLUS}, {"-", TK_MINUS}, {"*", TK_STAR}, {"/", TK_SLASH},
            {"^^", TK_XOR}, {"^", TK_CARET}, {"<", TK_LT}, {">", TK_GT}, {"!", TK_NOT},
            {"%", TK_PERCENT}, {"&", TK_AMP}, {"|", TK_PIPE}, {"~", TK_TILDE},
            {"?", TK_QUESTION}, {".", TK_DOT},
            {NULL, TK_EOF}
        };
        bool matched = false;
        for (int k = 0; ops[k].op; k++) {
            size_t len = strlen(ops[k].op);
            if (strncmp((const char *)s + i, ops[k].op, len) == 0) {
                t.kind = ops[k].kind; i += len; matched = true; break;
            }
        }
        if (matched && (t.kind == TK_ARROW || t.kind == TK_AND ||
                        t.kind == TK_OR || t.kind == TK_NOT ||
                        t.kind == TK_INC || t.kind == TK_DEC ||
                        t.kind == TK_QUESTION)) {
            /* رموز السطح القديم: تُسجَّل وتُرفض قبل التشغيل، وتبقى
               مقروءة هنا حتى يحوّلها fmt --from-braces. != ليست منها. */
            const char *what =
                t.kind == TK_ARROW ? "السهم -> لنوع الإرجاع" :
                t.kind == TK_AND ? "العامل &&" :
                t.kind == TK_OR ? "العامل ||" :
                t.kind == TK_NOT ? "العامل ! للنفي" :
                t.kind == TK_INC ? "العامل ++" :
                t.kind == TK_DEC ? "العامل --" : "الثلاثي ? :";
            tibyan_legacy_record(file, line, what);
        }
        if (!matched) {
            char msg[96];
            snprintf(msg, sizeof msg, "رمز غير معروف: %c", c >= 32 && c < 127 ? c : '?');
            tibyan_error(file, line, msg, "احذف هذا الرمز أو استبدله برمز صحيح");
        }
        push(&l, t);
    }
    if (lex_line_has_tokens) push_simple(&l, TK_NEWLINE, file, line);
    while (indent_sp > 0) { indent_sp--; push_simple(&l, TK_DEDENT, file, line); }
    Token eof; memset(&eof, 0, sizeof eof);
    eof.kind = TK_EOF; eof.file = file; eof.line = line; eof.type = TY_UNKNOWN;
    push(&l, eof);
    return l;
}

/* وصول للكلمات المحجوزة من خارج المحلل (إكمال خادم اللغة) */
size_t tibyan_keyword_count(void) {
    size_t n = 0;
    while (KEYWORDS[n].kw) n++;
    return n;
}
const char *tibyan_keyword_at(size_t i) {
    return i < tibyan_keyword_count() ? KEYWORDS[i].kw : NULL;
}
