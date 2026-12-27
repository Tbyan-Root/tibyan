/* خادم لغة تبيان — JSON-RPC 2.0 على stdio.
 *
 * المبدأ: لا نعيد كتابة اللغة. المحلل المعجمي والمحلل النحوي والمدقق
 * والمنسّق هي نفسها المستعملة في build/run، تُنادى داخل هذه العملية على
 * نص المحرر مباشرة. المترجم لا يموت عند أول خطأ في هذا الوضع: diag.c
 * يجمع الأخطاء ويقفز إلى نقطة استرداد، فيُبلَّغ عن عدة أخطاء في الملف.
 *
 * stdout للبروتوكول وحده. كل ما ليس رسالة JSON-RPC يذهب إلى stderr.
 */
#define _POSIX_C_SOURCE 200809L
#include "lsp.h"
#include "ast.h"
#include "diag.h"
#include "lexer.h"
#include "loader.h"
#include "parser.h"
#include "stdlib.h"
#include "tools.h"
#include "typecheck.h"
#include "version.h"
#include <ctype.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ================= مخزن نصّي ================= */
typedef struct {
    char *buf;
    size_t len, cap;
} Buf;

static void b_reserve(Buf *b, size_t extra) {
    if (b->len + extra + 1 <= b->cap) return;
    size_t ncap = (b->len + extra + 1) * 2 + 64;
    char *p = realloc(b->buf, ncap);
    if (!p) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    b->buf = p;
    b->cap = ncap;
}
static void b_putn(Buf *b, const char *s, size_t n) {
    b_reserve(b, n);
    memcpy(b->buf + b->len, s, n);
    b->len += n;
    b->buf[b->len] = 0;
}
static void b_puts(Buf *b, const char *s) { b_putn(b, s, strlen(s)); }
static void b_putc(Buf *b, char c) { b_putn(b, &c, 1); }
static void b_int(Buf *b, long long v) {
    char tmp[32];
    snprintf(tmp, sizeof tmp, "%lld", v);
    b_puts(b, tmp);
}
static void b_free(Buf *b) { free(b->buf); b->buf = NULL; b->len = b->cap = 0; }

static char *xstrdup(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (!p) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    memcpy(p, s, n);
    return p;
}

/* ================= JSON ================= */
typedef enum { JNULL, JBOOL, JNUM, JSTR, JARR, JOBJ } JKind;

typedef struct JVal {
    JKind k;
    int b;
    double num;
    char *str;              /* JSTR */
    struct JVal **items;    /* JARR / JOBJ */
    char **keys;            /* JOBJ */
    size_t n;
} JVal;

typedef struct {
    const char *p;
    size_t i, n;
    int depth;
    int err;
} JParser;

static void j_free(JVal *v);

static JVal *j_new(JKind k) {
    JVal *v = calloc(1, sizeof *v);
    if (!v) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    v->k = k;
    return v;
}

static void j_skip_ws(JParser *p) {
    while (p->i < p->n) {
        char c = p->p[p->i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') p->i++;
        else break;
    }
}

static int j_hex(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void utf8_put(Buf *b, unsigned cp) {
    char out[4];
    if (cp < 0x80) { out[0] = (char)cp; b_putn(b, out, 1); }
    else if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        b_putn(b, out, 2);
    } else if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        b_putn(b, out, 3);
    } else {
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        b_putn(b, out, 4);
    }
}

static char *j_parse_string(JParser *p) {
    if (p->i >= p->n || p->p[p->i] != '"') { p->err = 1; return NULL; }
    p->i++;
    Buf b = {0};
    while (p->i < p->n) {
        unsigned char c = (unsigned char)p->p[p->i];
        if (c == '"') { p->i++; return b.buf ? b.buf : xstrdup(""); }
        if (c == '\\') {
            p->i++;
            if (p->i >= p->n) break;
            char e = p->p[p->i++];
            switch (e) {
            case '"': b_putc(&b, '"'); break;
            case '\\': b_putc(&b, '\\'); break;
            case '/': b_putc(&b, '/'); break;
            case 'b': b_putc(&b, '\b'); break;
            case 'f': b_putc(&b, '\f'); break;
            case 'n': b_putc(&b, '\n'); break;
            case 'r': b_putc(&b, '\r'); break;
            case 't': b_putc(&b, '\t'); break;
            case 'u': {
                unsigned cp = 0;
                for (int k = 0; k < 4 && p->i < p->n; k++) {
                    int h = j_hex(p->p[p->i++]);
                    if (h < 0) { p->err = 1; b_free(&b); return NULL; }
                    cp = cp * 16 + (unsigned)h;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF && p->i + 1 < p->n &&
                    p->p[p->i] == '\\' && p->p[p->i + 1] == 'u') {
                    p->i += 2;
                    unsigned lo = 0;
                    for (int k = 0; k < 4 && p->i < p->n; k++) {
                        int h = j_hex(p->p[p->i++]);
                        if (h < 0) { p->err = 1; b_free(&b); return NULL; }
                        lo = lo * 16 + (unsigned)h;
                    }
                    if (lo >= 0xDC00 && lo <= 0xDFFF)
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                utf8_put(&b, cp);
                break;
            }
            default: p->err = 1; b_free(&b); return NULL;
            }
            continue;
        }
        b_putc(&b, (char)c);
        p->i++;
    }
    p->err = 1;
    b_free(&b);
    return NULL;
}

static JVal *j_parse_value(JParser *p);

static JVal *j_parse_container(JParser *p, int obj) {
    JVal *v = j_new(obj ? JOBJ : JARR);
    size_t cap = 0;
    p->i++; /* { أو [ */
    j_skip_ws(p);
    char close = obj ? '}' : ']';
    if (p->i < p->n && p->p[p->i] == close) { p->i++; return v; }
    for (;;) {
        char *key = NULL;
        j_skip_ws(p);
        if (obj) {
            key = j_parse_string(p);
            if (p->err) { j_free(v); return NULL; }
            j_skip_ws(p);
            if (p->i >= p->n || p->p[p->i] != ':') { free(key); j_free(v); p->err = 1; return NULL; }
            p->i++;
        }
        JVal *item = j_parse_value(p);
        if (p->err || !item) { free(key); j_free(v); p->err = 1; return NULL; }
        if (v->n == cap) {
            cap = cap ? cap * 2 : 8;
            v->items = realloc(v->items, cap * sizeof *v->items);
            if (obj) v->keys = realloc(v->keys, cap * sizeof *v->keys);
            if (!v->items || (obj && !v->keys)) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
        }
        v->items[v->n] = item;
        if (obj) v->keys[v->n] = key;
        v->n++;
        j_skip_ws(p);
        if (p->i < p->n && p->p[p->i] == ',') { p->i++; continue; }
        if (p->i < p->n && p->p[p->i] == close) { p->i++; return v; }
        j_free(v);
        p->err = 1;
        return NULL;
    }
}

static JVal *j_parse_value(JParser *p) {
    if (p->depth > 64) { p->err = 1; return NULL; }
    j_skip_ws(p);
    if (p->i >= p->n) { p->err = 1; return NULL; }
    char c = p->p[p->i];
    if (c == '{' || c == '[') {
        p->depth++;
        JVal *v = j_parse_container(p, c == '{');
        p->depth--;
        return v;
    }
    if (c == '"') {
        char *s = j_parse_string(p);
        if (!s) return NULL;
        JVal *v = j_new(JSTR);
        v->str = s;
        return v;
    }
    if (c == 't' && p->i + 4 <= p->n && memcmp(p->p + p->i, "true", 4) == 0) {
        p->i += 4;
        JVal *v = j_new(JBOOL);
        v->b = 1;
        return v;
    }
    if (c == 'f' && p->i + 5 <= p->n && memcmp(p->p + p->i, "false", 5) == 0) {
        p->i += 5;
        JVal *v = j_new(JBOOL);
        v->b = 0;
        return v;
    }
    if (c == 'n' && p->i + 4 <= p->n && memcmp(p->p + p->i, "null", 4) == 0) {
        p->i += 4;
        return j_new(JNULL);
    }
    if (c == '-' || (c >= '0' && c <= '9')) {
        size_t start = p->i;
        if (p->p[p->i] == '-') p->i++;
        while (p->i < p->n && ((p->p[p->i] >= '0' && p->p[p->i] <= '9') ||
                               p->p[p->i] == '.' || p->p[p->i] == 'e' ||
                               p->p[p->i] == 'E' || p->p[p->i] == '+' ||
                               p->p[p->i] == '-'))
            p->i++;
        char tmp[64];
        size_t len = p->i - start;
        if (len >= sizeof tmp) { p->err = 1; return NULL; }
        memcpy(tmp, p->p + start, len);
        tmp[len] = 0;
        JVal *v = j_new(JNUM);
        v->num = strtod(tmp, NULL);
        return v;
    }
    p->err = 1;
    return NULL;
}

static void j_free(JVal *v) {
    if (!v) return;
    free(v->str);
    for (size_t i = 0; i < v->n; i++) {
        j_free(v->items[i]);
        if (v->keys) free(v->keys[i]);
    }
    free(v->items);
    free(v->keys);
    free(v);
}

static JVal *j_get(JVal *obj, const char *key) {
    if (!obj || obj->k != JOBJ || !key) return NULL;
    for (size_t i = 0; i < obj->n; i++)
        if (obj->keys[i] && strcmp(obj->keys[i], key) == 0) return obj->items[i];
    return NULL;
}

/* ================= كتابة JSON ================= */
/* بايتات UTF-8 غير صالحة (محرر يرسل نصًا تالفًا) تُستبدل بـU+FFFD:
   JSON يجب أن يبقى UTF-8 صالحًا، وإلا رفضه العميل كله. */
static size_t utf8_valid_len(const unsigned char *p) {
    unsigned char c = p[0];
    if (c < 0x80) return 1;
    int n;
    unsigned cp;
    if ((c & 0xE0) == 0xC0) { n = 2; cp = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { n = 3; cp = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { n = 4; cp = c & 0x07; }
    else return 0;
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xC0) != 0x80) return 0;
        cp = (cp << 6) | (p[i] & 0x3F);
    }
    if (n == 2 && cp < 0x80) return 0;
    if (n == 3 && cp < 0x800) return 0;
    if (n == 4 && (cp < 0x10000 || cp > 0x10FFFF)) return 0;
    if (cp >= 0xD800 && cp <= 0xDFFF) return 0;
    return (size_t)n;
}

static void jw_escaped(Buf *b, const char *s) {
    b_putc(b, '"');
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p;) {
        unsigned char c = *p;
        if (c >= 0x80) {
            size_t n = utf8_valid_len(p);
            if (n == 0) { b_puts(b, "\ufffd"); p++; continue; }
            b_putn(b, (const char *)p, n);
            p += n;
            continue;
        }
        p++;
        switch (c) {
        case '"': b_puts(b, "\\\""); break;
        case '\\': b_puts(b, "\\\\"); break;
        case '\n': b_puts(b, "\\n"); break;
        case '\r': b_puts(b, "\\r"); break;
        case '\t': b_puts(b, "\\t"); break;
        default:
            if (c < 0x20) {
                char tmp[8];
                snprintf(tmp, sizeof tmp, "\\u%04x", c);
                b_puts(b, tmp);
            } else {
                b_putc(b, (char)c);
            }
        }
    }
    b_putc(b, '"');
}
static void jw_key(Buf *b, const char *k) {
    jw_escaped(b, k);
    b_putc(b, ':');
}
static void jw_id(Buf *b, JVal *id) {
    if (!id || id->k == JNULL) { b_puts(b, "null"); return; }
    if (id->k == JSTR) { jw_escaped(b, id->str); return; }
    if (id->k == JNUM) {
        char tmp[64];
        if (id->num == (double)(long long)id->num)
            snprintf(tmp, sizeof tmp, "%lld", (long long)id->num);
        else
            snprintf(tmp, sizeof tmp, "%g", id->num);
        b_puts(b, tmp);
        return;
    }
    b_puts(b, "null");
}

/* ================= نص المستند: سطور وأعمدة ================= */
static const char *line_start(const char *text, int line1) {
    if (line1 <= 1) return text;
    const char *p = text;
    for (int l = 1; l < line1 && *p; l++) {
        const char *nl = strchr(p, '\n');
        if (!nl) return p + strlen(p);
        p = nl + 1;
    }
    return p;
}
static size_t line_bytes(const char *text, int line1) {
    const char *s = line_start(text, line1);
    const char *nl = strchr(s, '\n');
    size_t n = nl ? (size_t)(nl - s) : strlen(s);
    while (n > 0 && (s[n - 1] == '\r')) n--;
    return n;
}
static int text_lines(const char *text) {
    int n = 1;
    for (const char *p = text; *p; p++) if (*p == '\n') n++;
    return n;
}
/* عدد وحدات UTF-16 في بايتات معطاة */
static int utf16_units(const char *s, size_t n) {
    int u = 0;
    for (size_t i = 0; i < n;) {
        unsigned char c = (unsigned char)s[i];
        int len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2
                : ((c & 0xF0) == 0xE0) ? 3 : 4;
        u += (len == 4) ? 2 : 1;
        i += (size_t)len;
    }
    return u;
}
/* موضع LSP (سطر صفري، عمود بوحدات UTF-16) ← إزاحة بايت */
static size_t byte_of_pos(const char *text, int line0, int ch0) {
    const char *s = line_start(text, line0 + 1);
    int want = ch0 < 0 ? 0 : ch0;
    size_t i = 0;
    int u = 0;
    while (s[i] && s[i] != '\n' && u < want) {
        unsigned char c = (unsigned char)s[i];
        int len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2
                : ((c & 0xF0) == 0xE0) ? 3 : 4;
        u += (len == 4) ? 2 : 1;
        i += (size_t)len;
    }
    return (size_t)(s - text) + i;
}
/* أول عمود غير مسافة في سطر (١ إن كان كله مسافات) */
static int first_nonspace_col(const char *text, int line1) {
    const char *s = line_start(text, line1);
    size_t n = line_bytes(text, line1), i = 0;
    while (i < n && (s[i] == ' ' || s[i] == '\t')) i++;
    return utf16_units(s, i) + 1;
}

/* ================= الرموز المخزّنة لكل مستند ================= */
typedef enum { SYM_FUNC, SYM_STRUCT, SYM_ENUM, SYM_VAR } SymKind;

typedef struct {
    char *name;
    SymKind kind;
    int line;   /* يبدأ من ١ */
    int col;    /* يبدأ من ١ */
    char *sig;  /* التوقيع أو نوع المتغير */
    char *doc;  /* تعليق فوق التعريف، أو "" */
} Sym;

typedef struct Doc {
    char *uri;
    char *path;
    char *text;
    long long version;
    Sym *syms;
    size_t nsyms, capsyms;
    struct Doc *next;
} Doc;

static Doc *docs = NULL;

static void syms_clear(Doc *d) {
    for (size_t i = 0; i < d->nsyms; i++) {
        free(d->syms[i].name);
        free(d->syms[i].sig);
        free(d->syms[i].doc);
    }
    d->nsyms = 0;
}

static void sym_add(Doc *d, SymKind k, const char *name, int line, int col,
                    const char *sig, const char *doc) {
    if (!name || !*name) return;
    if (d->nsyms == d->capsyms) {
        size_t nc = d->capsyms ? d->capsyms * 2 : 32;
        Sym *ns = realloc(d->syms, nc * sizeof *ns);
        if (!ns) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
        d->syms = ns;
        d->capsyms = nc;
    }
    Sym *s = &d->syms[d->nsyms++];
    s->name = xstrdup(name);
    s->kind = k;
    s->line = line;
    s->col = col;
    s->sig = xstrdup(sig ? sig : "");
    s->doc = xstrdup(doc ? doc : "");
}

static const Sym *sym_find(const Doc *d, const char *name) {
    if (!name || !*name) return NULL;
    for (size_t i = 0; i < d->nsyms; i++)
        if (tibyan_name_eq(d->syms[i].name, name)) return &d->syms[i];
    return NULL;
}

/* عمود اسم داخل سطر: أول ظهور له في نص السطر، وإلا ١ */
static int col_of_name(const Doc *d, int line1, const char *name) {
    const char *s = line_start(d->text, line1);
    size_t n = line_bytes(d->text, line1);
    size_t nn = name ? strlen(name) : 0;
    if (!nn || n < nn) return first_nonspace_col(d->text, line1);
    for (size_t i = 0; i + nn <= n; i++)
        if (memcmp(s + i, name, nn) == 0) return utf16_units(s, i) + 1;
    return first_nonspace_col(d->text, line1);
}

/* تعليق فوق سطر: أسطر # أو // متتالية بلا سطر فارغ بينها */
static char *doc_above(const Doc *d, int line1) {
    Buf b = {0};
    char **lines = NULL;
    size_t n = 0, cap = 0;
    for (int l = line1 - 1; l >= 1; l--) {
        const char *s = line_start(d->text, l);
        size_t len = line_bytes(d->text, l), i = 0;
        while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
        bool comment = false;
        size_t skip = 0;
        if (i < len && s[i] == '#') {
            comment = true;
            while (i + skip < len && s[i + skip] == '#') skip++;
        } else if (i + 1 < len && s[i] == '/' && s[i + 1] == '/') {
            comment = true;
            skip = 2;
        }
        if (!comment) break;
        size_t from = i + skip;
        while (from < len && (s[from] == ' ' || s[from] == '\t')) from++;
        if (n == cap) {
            cap = cap ? cap * 2 : 8;
            lines = realloc(lines, cap * sizeof *lines);
            if (!lines) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
        }
        lines[n] = malloc(len - from + 1);
        if (!lines[n]) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
        memcpy(lines[n], s + from, len - from);
        lines[n][len - from] = 0;
        n++;
    }
    for (size_t i = n; i > 0; i--) {
        if (b.len) b_putc(&b, '\n');
        b_puts(&b, lines[i - 1]);
        free(lines[i - 1]);
    }
    free(lines);
    if (!b.buf) return xstrdup("");
    return b.buf;
}

static const char *type_text(Type t, const char *tn, char *out, size_t cap) {
    if (t == TY_STRUCT && tn && *tn) snprintf(out, cap, "%s", tn);
    else snprintf(out, cap, "%s", type_name_ar(t));
    return out;
}

static char *sig_of_func(Func *f) {
    Buf b = {0};
    char t1[128];
    b_puts(&b, "دالة ");
    b_puts(&b, f->name ? f->name : "?");
    b_putc(&b, '(');
    for (size_t i = 0; i < f->nparams; i++) {
        if (i) b_puts(&b, "، ");
        b_puts(&b, f->params[i].name ? f->params[i].name : "?");
        b_puts(&b, ": ");
        b_puts(&b, type_text(f->params[i].type, f->params[i].type_name, t1, sizeof t1));
    }
    b_putc(&b, ')');
    if (f->ret != TY_VOID) {
        b_putc(&b, ' ');
        b_puts(&b, type_text(f->ret, f->ret_type_name, t1, sizeof t1));
    }
    return b.buf;
}

/* ================= بناء رموز المستند من شجرة التحليل ================= */
static void walk_stmt_syms(Doc *d, Stmt *s) {
    for (; s; s = s->next) {
        if (s->kind == ST_VAR && s->name && s->file &&
            strcmp(s->file, d->path) == 0) {
            char t1[128], sig[320];
            type_text(s->decl_type, s->decl_type_name, t1, sizeof t1);
            snprintf(sig, sizeof sig, "متغير %s: %s", s->name, t1);
            sym_add(d, SYM_VAR, s->name, s->line,
                    col_of_name(d, s->line, s->name), sig,
                    doc_above(d, s->line));
        }
        if (s->kind == ST_FOREACH && s->name && s->file &&
            strcmp(s->file, d->path) == 0) {
            char sig[320];
            snprintf(sig, sizeof sig, "متغير %s (متغير حلقة لكل)", s->name);
            sym_add(d, SYM_VAR, s->name, s->line,
                    col_of_name(d, s->line, s->name), sig, "");
        }
        walk_stmt_syms(d, s->then_body);
        walk_stmt_syms(d, s->else_body);
    }
}

static void build_syms(Doc *d, Program *prog) {
    for (Func *f = prog->funcs; f; f = f->next) {
        if (!f->file || strcmp(f->file, d->path) != 0) continue;
        char *sig = sig_of_func(f);
        sym_add(d, SYM_FUNC, f->name, f->line, col_of_name(d, f->line, f->name),
                sig, doc_above(d, f->line));
        free(sig);
        for (size_t i = 0; i < f->nparams; i++) {
            char t1[128], psig[320];
            type_text(f->params[i].type, f->params[i].type_name, t1, sizeof t1);
            snprintf(psig, sizeof psig, "معامل %s: %s",
                     f->params[i].name ? f->params[i].name : "?", t1);
            sym_add(d, SYM_VAR, f->params[i].name, f->params[i].line,
                    col_of_name(d, f->params[i].line, f->params[i].name),
                    psig, "");
        }
        walk_stmt_syms(d, f->body);
    }
    for (StructDecl *sd = prog->structs; sd; sd = sd->next) {
        if (!sd->file || strcmp(sd->file, d->path) != 0) continue;
        Buf b = {0};
        char t1[128];
        b_puts(&b, "بنية ");
        b_puts(&b, sd->name ? sd->name : "?");
        b_puts(&b, " (");
        b_int(&b, (long long)sd->nfields);
        b_puts(&b, " حقول)");
        sym_add(d, SYM_STRUCT, sd->name, sd->line,
                col_of_name(d, sd->line, sd->name), b.buf, doc_above(d, sd->line));
        b_free(&b);
        for (size_t i = 0; i < sd->nfields; i++) {
            char fsig[320];
            type_text(sd->fields[i].type, sd->fields[i].type_name, t1, sizeof t1);
            snprintf(fsig, sizeof fsig, "حقل %s: %s",
                     sd->fields[i].name ? sd->fields[i].name : "?", t1);
            sym_add(d, SYM_VAR, sd->fields[i].name, sd->fields[i].line,
                    col_of_name(d, sd->fields[i].line, sd->fields[i].name),
                    fsig, "");
        }
    }
    for (EnumDecl *ed = prog->enums; ed; ed = ed->next) {
        if (!ed->file || strcmp(ed->file, d->path) != 0) continue;
        Buf b = {0};
        b_puts(&b, "خيارات ");
        b_puts(&b, ed->name ? ed->name : "?");
        b_puts(&b, ": ");
        for (size_t i = 0; i < ed->nvalues; i++) {
            if (i) b_puts(&b, "، ");
            b_puts(&b, ed->values[i]);
        }
        sym_add(d, SYM_ENUM, ed->name, ed->line,
                col_of_name(d, ed->line, ed->name), b.buf, doc_above(d, ed->line));
        b_free(&b);
        for (size_t i = 0; i < ed->nvalues; i++)
            sym_add(d, SYM_VAR, ed->values[i], ed->line,
                    col_of_name(d, ed->line, ed->values[i]),
                    "قيمة من تعداد", "");
    }
    for (Stmt *g = prog->globals; g; g = g->next) {
        if (!g->file || strcmp(g->file, d->path) != 0) continue;
        char t1[128], sig[320];
        type_text(g->decl_type, g->decl_type_name, t1, sizeof t1);
        snprintf(sig, sizeof sig, "ثابت %s: %s", g->name ? g->name : "?", t1);
        sym_add(d, SYM_VAR, g->name, g->line, col_of_name(d, g->line, g->name),
                sig, doc_above(d, g->line));
    }
    walk_stmt_syms(d, prog->stmts);
}

/* ================= تنبيه: متغير معرّف ولا يُستخدم ================= */
typedef struct {
    char **names;
    size_t n, cap;
} NameSet;

static void ns_add(NameSet *s, const char *name) {
    if (!name || !*name) return;
    if (s->n == s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 32;
        char **nn = realloc(s->names, nc * sizeof *nn);
        if (!nn) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
        s->names = nn;
        s->cap = nc;
    }
    s->names[s->n++] = xstrdup(name);
}
static bool ns_has(const NameSet *s, const char *name) {
    for (size_t i = 0; i < s->n; i++)
        if (tibyan_name_eq(s->names[i], name)) return true;
    return false;
}
static void ns_free(NameSet *s) {
    for (size_t i = 0; i < s->n; i++) free(s->names[i]);
    free(s->names);
    s->names = NULL;
    s->n = s->cap = 0;
}

static void uses_in_expr(NameSet *s, Expr *e) {
    if (!e) return;
    if (e->kind == EX_VAR) ns_add(s, e->str);
    uses_in_expr(s, e->left);
    uses_in_expr(s, e->right);
    for (size_t i = 0; i < e->nargs; i++) uses_in_expr(s, e->args[i]);
}
static void uses_in_stmt(NameSet *s, Stmt *st) {
    for (; st; st = st->next) {
        if (st->kind == ST_ASSIGN) ns_add(s, st->name);
        if (st->kind == ST_FOREACH) ns_add(s, st->name);
        uses_in_expr(s, st->expr);
        for (size_t i = 0; i < st->nargs; i++) uses_in_expr(s, st->args[i]);
        uses_in_stmt(s, st->then_body);
        uses_in_stmt(s, st->else_body);
    }
}
static void warn_unused_stmt(Doc *d, Stmt *st, const NameSet *s) {
    for (; st; st = st->next) {
        if (st->kind == ST_VAR && st->name && st->file &&
            strcmp(st->file, d->path) == 0 && !ns_has(s, st->name)) {
            char msg[320];
            snprintf(msg, sizeof msg, "المتغير %s معرّف ولا يُستخدم", st->name);
            tibn_diag_add(TBN_SEV_WARNING, d->path, st->line,
                          col_of_name(d, st->line, st->name), msg,
                          "احذف التعريف إن لم تحتجه، أو استخدم المتغير");
        }
        warn_unused_stmt(d, st->then_body, s);
        warn_unused_stmt(d, st->else_body, s);
    }
}
static void collect_warnings(Doc *d, Program *prog) {
    NameSet used = {0};
    for (Func *f = prog->funcs; f; f = f->next) {
        if (!f->file || strcmp(f->file, d->path) != 0) continue;
        for (size_t i = 0; i < f->nparams; i++) ns_add(&used, f->params[i].name);
        uses_in_stmt(&used, f->body);
    }
    uses_in_stmt(&used, prog->stmts);
    for (Func *f = prog->funcs; f; f = f->next) {
        if (!f->file || strcmp(f->file, d->path) != 0) continue;
        warn_unused_stmt(d, f->body, &used);
    }
    warn_unused_stmt(d, prog->stmts, &used);
    ns_free(&used);
}

/* ================= مسار وحدة محلية ================= */
static bool file_readable(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fclose(f);
    return true;
}
static char *import_path(const char *doc_path, const char *module) {
    const char *slash = strrchr(doc_path, '/');
    size_t dirlen = slash ? (size_t)(slash - doc_path + 1) : 0;
    bool has_ext = strstr(module, ".tbn") != NULL;
    const char *ext = has_ext ? "" : ".tbn";
    size_t need = dirlen + strlen(module) + strlen(ext) + 2;
    char *out = malloc(need);
    if (!out) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    snprintf(out, need, "%.*s%s%s", (int)dirlen, doc_path, module, ext);
    if (file_readable(out)) return out;
    free(out);
    return NULL;
}

/* ================= نشر التشخيصات ================= */
static size_t diag_errors_for(const char *path) {
    size_t k = 0;
    for (size_t i = 0; i < tibn_diag_count(); i++) {
        const TbnDiag *g = tibn_diag_at(i);
        if (g->severity != TBN_SEV_ERROR) continue;
        if (g->file && path && strcmp(g->file, path) != 0) continue;
        k++;
    }
    return k;
}

static int diag_cmp(const void *a, const void *b) {
    const TbnDiag *x = *(const TbnDiag *const *)a;
    const TbnDiag *y = *(const TbnDiag *const *)b;
    if (x->line != y->line) return x->line < y->line ? -1 : 1;
    if (x->col != y->col) return x->col < y->col ? -1 : 1;
    return 0;
}

static void send_raw(const char *body, size_t len);
static void send_json(Buf *b) {
    send_raw(b->buf ? b->buf : "", b->len);
    b_free(b);
}

static void publish_diagnostics(Doc *d) {
    size_t n = tibn_diag_count(), k = 0;
    const TbnDiag **arr = n ? malloc(n * sizeof *arr) : NULL;
    for (size_t i = 0; i < n; i++) {
        const TbnDiag *g = tibn_diag_at(i);
        if (g->file && strcmp(g->file, d->path) != 0) continue;
        arr[k++] = g;
    }
    if (k > 1) qsort(arr, k, sizeof *arr, diag_cmp);
    Buf b = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{");
    jw_key(&b, "uri");
    jw_escaped(&b, d->uri);
    b_puts(&b, ",\"diagnostics\":[");
    for (size_t i = 0; i < k; i++) {
        const TbnDiag *g = arr[i];
        int line = g->line > 0 ? g->line : 1;
        int col = g->col > 0 ? g->col : first_nonspace_col(d->text, line);
        int endcol = utf16_units(line_start(d->text, line), line_bytes(d->text, line)) + 1;
        if (endcol < col) endcol = col;
        if (i) b_putc(&b, ',');
        b_putc(&b, '{');
        jw_key(&b, "range");
        b_puts(&b, "{\"start\":{\"line\":");
        b_int(&b, line - 1);
        b_puts(&b, ",\"character\":");
        b_int(&b, col - 1);
        b_puts(&b, "},\"end\":{\"line\":");
        b_int(&b, line - 1);
        b_puts(&b, ",\"character\":");
        b_int(&b, endcol - 1);
        b_puts(&b, "}},");
        jw_key(&b, "severity");
        b_int(&b, g->severity);
        b_putc(&b, ',');
        jw_key(&b, "source");
        jw_escaped(&b, "تبيان");
        b_putc(&b, ',');
        jw_key(&b, "message");
        Buf m = {0};
        b_puts(&m, g->what ? g->what : "");
        if (g->fix && *g->fix) {
            b_puts(&m, "\nالإصلاح: ");
            b_puts(&m, g->fix);
        }
        jw_escaped(&b, m.buf ? m.buf : "");
        b_free(&m);
        b_putc(&b, '}');
    }
    b_puts(&b, "]}}");
    free(arr);
    send_json(&b);
}

/* ================= تحليل مستند ================= */
static void doc_analyze(Doc *d) {
    syms_clear(d);
    tibn_diag_begin();
    tibyan_arena_begin();
    Program *volatile prog = NULL;
    TbnDiagFrame frame;
    tibn_diag_push_frame(&frame);
    if (setjmp(frame.jb) == 0) {
        TokenList toks = lex_source(tibyan_xstrdup(d->path),
                                    tibyan_xstrdup(d->text));
        Program *p = parse_tokens(toks);
        prog = p;
        for (Import *volatile im = p->imports; im; im = im->next) {
            if (!im->module) continue;
            if (tibyan_is_stdlib(im->module)) {
                tibyan_inject_lib(p, im->module);
                continue;
            }
            char *mp = import_path(d->path, im->module);
            if (!mp) continue;
            TbnDiagFrame f2;
            tibn_diag_push_frame(&f2);
            if (setjmp(f2.jb) == 0) {
                Program *sub = load_program(mp);
                tibyan_merge_program(p, sub);
            }
            tibn_diag_pop_frame(&f2);
            free(mp);
        }
        if (diag_errors_for(d->path) == 0) typecheck_program(p);
    }
    tibn_diag_pop_frame(&frame);
    if (prog) {
        build_syms(d, prog);
        collect_warnings(d, prog);
    }
    tibyan_arena_end();
    publish_diagnostics(d);
}

/* ================= المستندات ================= */
static char *path_from_uri(const char *uri) {
    const char *p = uri ? uri : "";
    if (strncmp(p, "file://", 7) == 0) p += 7;
    Buf b = {0};
    for (; *p; p++) {
        if (*p == '%' && isxdigit((unsigned char)p[1]) && isxdigit((unsigned char)p[2])) {
            int hi = isdigit((unsigned char)p[1]) ? p[1] - '0'
                   : (tolower((unsigned char)p[1]) - 'a' + 10);
            int lo = isdigit((unsigned char)p[2]) ? p[2] - '0'
                   : (tolower((unsigned char)p[2]) - 'a' + 10);
            b_putc(&b, (char)(hi * 16 + lo));
            p += 2;
        } else {
            b_putc(&b, *p);
        }
    }
#ifdef _WIN32
    if (b.len >= 3 && b.buf[0] == '/' && isalpha((unsigned char)b.buf[1]) &&
        b.buf[2] == ':') {
        memmove(b.buf, b.buf + 1, b.len);
    }
#endif
    if (!b.buf) return xstrdup("");
    return b.buf;
}

static Doc *doc_find(const char *uri) {
    for (Doc *d = docs; d; d = d->next)
        if (strcmp(d->uri, uri) == 0) return d;
    return NULL;
}

static Doc *doc_open(const char *uri, const char *text, long long version) {
    Doc *d = doc_find(uri);
    if (d) {
        free(d->text);
        d->text = xstrdup(text ? text : "");
        d->version = version;
        return d;
    }
    d = calloc(1, sizeof *d);
    if (!d) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    d->uri = xstrdup(uri);
    d->path = path_from_uri(uri);
    d->text = xstrdup(text ? text : "");
    d->version = version;
    d->next = docs;
    docs = d;
    return d;
}

static void doc_forget(Doc *target) {
    Doc **pp = &docs;
    while (*pp) {
        if (*pp == target) { *pp = target->next; break; }
        pp = &(*pp)->next;
    }
    syms_clear(target);
    free(target->syms);
    free(target->uri);
    free(target->path);
    free(target->text);
    free(target);
}

static void doc_apply_change(Doc *d, JVal *ch) {
    JVal *tv = j_get(ch, "text");
    const char *newtext = tv && tv->k == JSTR ? tv->str : "";
    JVal *range = j_get(ch, "range");
    if (!range) {
        free(d->text);
        d->text = xstrdup(newtext);
        return;
    }
    JVal *st = j_get(range, "start"), *en = j_get(range, "end");
    JVal *sline = j_get(st, "line"), *schar = j_get(st, "character");
    JVal *eline = j_get(en, "line"), *echar = j_get(en, "character");
    int sl = sline && sline->k == JNUM ? (int)sline->num : 0;
    int sc = schar && schar->k == JNUM ? (int)schar->num : 0;
    int el = eline && eline->k == JNUM ? (int)eline->num : sl;
    int ec = echar && echar->k == JNUM ? (int)echar->num : sc;
    size_t a = byte_of_pos(d->text, sl, sc);
    size_t b = byte_of_pos(d->text, el, ec);
    size_t total = strlen(d->text);
    if (a > total) a = total;
    if (b > total) b = total;
    if (b < a) b = a;
    size_t nl = strlen(newtext);
    char *out = malloc(a + nl + (total - b) + 1);
    if (!out) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    memcpy(out, d->text, a);
    memcpy(out + a, newtext, nl);
    memcpy(out + a + nl, d->text + b, total - b);
    out[a + nl + total - b] = 0;
    free(d->text);
    d->text = out;
}

/* كلمة حول موضع: حروف عربية أو لاتينية أو أرقام أو _ */
static char *word_at_pos(const Doc *d, int line0, int ch0, int *out_col) {
    size_t off = byte_of_pos(d->text, line0, ch0);
    size_t total = strlen(d->text);
    if (off > total) off = total;
    size_t start = off, end = off;
    while (start > 0) {
        unsigned char c = (unsigned char)d->text[start - 1];
        if (c >= 0x80 || isalnum(c) || c == '_') start--;
        else break;
    }
    while (end < total) {
        unsigned char c = (unsigned char)d->text[end];
        if (c >= 0x80 || isalnum(c) || c == '_') end++;
        else break;
    }
    if (end <= start) return NULL;
    if (out_col) {
        const char *ls = line_start(d->text, line0 + 1);
        *out_col = utf16_units(ls, start - (size_t)(ls - d->text)) + 1;
    }
    char *w = malloc(end - start + 1);
    if (!w) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    memcpy(w, d->text + start, end - start);
    w[end - start] = 0;
    return w;
}

static char *word_at(const Doc *d, int line0, int ch0) {
    return word_at_pos(d, line0, ch0, NULL);
}

static int pos_line(JVal *pos) {
    JVal *v = j_get(pos, "line");
    return v && v->k == JNUM ? (int)v->num : 0;
}
static int pos_char(JVal *pos) {
    JVal *v = j_get(pos, "character");
    return v && v->k == JNUM ? (int)v->num : 0;
}

/* ================= الميزات ================= */
static const Builtin *builtin_by_name(const char *name) {
    if (!name || !*name) return NULL;
    for (size_t i = 0, n = tibyan_builtin_total(); i < n; i++) {
        const Builtin *b = tibyan_builtin_index(i);
        if (b && tibyan_name_eq(b->name, name)) return b;
    }
    return NULL;
}

static void builtin_signature(const Builtin *b, Buf *out) {
    b_puts(out, b->name);
    b_putc(out, '(');
    for (int i = 0; i < b->nparams; i++) {
        if (i) b_puts(out, "، ");
        b_puts(out, type_name_ar(b->params[i]));
    }
    b_putc(out, ')');
    if (b->ret != TY_VOID) {
        b_puts(out, " ← ");
        b_puts(out, type_name_ar(b->ret));
    }
}

static int sym_completion_kind(SymKind k) {
    switch (k) {
    case SYM_FUNC: return 3;    /* Function */
    case SYM_STRUCT: return 22; /* Struct */
    case SYM_ENUM: return 13;   /* Enum */
    default: return 6;          /* Variable */
    }
}

static int sym_symbol_kind(SymKind k) {
    switch (k) {
    case SYM_FUNC: return 12;   /* Function */
    case SYM_STRUCT: return 23; /* Struct */
    case SYM_ENUM: return 10;   /* Enum */
    default: return 13;         /* Variable */
    }
}

static void handle_completion(Doc *d, JVal *id) {
    Buf b = {0};
    NameSet seen = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    jw_id(&b, id);
    b_puts(&b, ",\"result\":{\"isIncomplete\":false,\"items\":[");
    bool first = true;
    for (size_t i = 0; i < d->nsyms; i++) {
        const Sym *s = &d->syms[i];
        if (ns_has(&seen, s->name)) continue;
        ns_add(&seen, s->name);
        if (!first) b_putc(&b, ',');
        first = false;
        b_putc(&b, '{');
        jw_key(&b, "label");
        jw_escaped(&b, s->name);
        b_putc(&b, ',');
        jw_key(&b, "kind");
        b_int(&b, sym_completion_kind(s->kind));
        b_putc(&b, ',');
        jw_key(&b, "detail");
        jw_escaped(&b, s->sig);
        b_putc(&b, '}');
    }
    for (size_t i = 0, n = tibyan_builtin_total(); i < n; i++) {
        const Builtin *bi = tibyan_builtin_index(i);
        if (!bi || !bi->name || ns_has(&seen, bi->name)) continue;
        ns_add(&seen, bi->name);
        Buf sig = {0};
        builtin_signature(bi, &sig);
        if (!first) b_putc(&b, ',');
        first = false;
        b_putc(&b, '{');
        jw_key(&b, "label");
        jw_escaped(&b, bi->name);
        b_putc(&b, ',');
        jw_key(&b, "kind");
        b_int(&b, 3);
        b_putc(&b, ',');
        jw_key(&b, "detail");
        Buf det = {0};
        b_puts(&det, sig.buf ? sig.buf : "");
        b_puts(&det, bi->lib ? " — دالة قياسية من مكتبة «" : " — دالة قياسية متاحة دائمًا");
        if (bi->lib) {
            b_puts(&det, bi->lib);
            b_puts(&det, "»");
        }
        jw_escaped(&b, det.buf ? det.buf : "");
        b_putc(&b, '}');
        b_free(&det);
        b_free(&sig);
    }
    for (size_t i = 0, n = tibyan_keyword_count(); i < n; i++) {
        const char *kw = tibyan_keyword_at(i);
        if (!kw || ns_has(&seen, kw)) continue;
        ns_add(&seen, kw);
        if (!first) b_putc(&b, ',');
        first = false;
        b_putc(&b, '{');
        jw_key(&b, "label");
        jw_escaped(&b, kw);
        b_putc(&b, ',');
        jw_key(&b, "kind");
        b_int(&b, 14); /* Keyword */
        b_putc(&b, ',');
        jw_key(&b, "detail");
        jw_escaped(&b, "كلمة محجوزة");
        b_putc(&b, '}');
    }
    ns_free(&seen);
    b_puts(&b, "]}}");
    send_json(&b);
}

static void hover_range(Buf *b, const Doc *d, const Sym *s, const char *name) {
    int line = s->line > 0 ? s->line : 1;
    int col = s->col > 0 ? s->col : col_of_name(d, line, name);
    int len = tibyan_utf8_count(name);
    b_puts(b, "\"range\":{\"start\":{\"line\":");
    b_int(b, line - 1);
    b_puts(b, ",\"character\":");
    b_int(b, col - 1);
    b_puts(b, "},\"end\":{\"line\":");
    b_int(b, line - 1);
    b_puts(b, ",\"character\":");
    b_int(b, col - 1 + len);
    b_puts(b, "}}");
}

static void handle_hover(Doc *d, JVal *id, JVal *params) {
    JVal *pos = j_get(params, "position");
    int wcol = 1;
    char *word = word_at_pos(d, pos_line(pos), pos_char(pos), &wcol);
    const Sym *s = word ? sym_find(d, word) : NULL;
    const Builtin *bi = word ? builtin_by_name(word) : NULL;
    Buf b = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    jw_id(&b, id);
    if (!s && !bi) {
        b_puts(&b, ",\"result\":null}");
    } else {
        Buf md = {0};
        b_puts(&md, "```tibyan\n");
        if (s) {
            b_puts(&md, s->sig);
        } else {
            builtin_signature(bi, &md);
        }
        b_puts(&md, "\n```\n\n");
        if (s && s->doc && *s->doc) {
            b_puts(&md, s->doc);
        } else if (s) {
            switch (s->kind) {
            case SYM_FUNC: b_puts(&md, "دالة معرّفة في هذا الملف"); break;
            case SYM_STRUCT: b_puts(&md, "بنية معرّفة في هذا الملف"); break;
            case SYM_ENUM: b_puts(&md, "تعداد معرّف في هذا الملف"); break;
            default: b_puts(&md, "رمز معرّف في هذا الملف"); break;
            }
        } else {
            b_puts(&md, bi->lib ? "دالة قياسية من مكتبة «" : "دالة قياسية متاحة دائمًا");
            if (bi->lib) {
                b_puts(&md, bi->lib);
                b_puts(&md, "» — أضف: استورد \"");
                b_puts(&md, bi->lib);
                b_puts(&md, "\"");
            }
        }
        b_puts(&b, ",\"result\":{\"contents\":{\"kind\":\"markdown\",\"value\":");
        jw_escaped(&b, md.buf ? md.buf : "");
        b_puts(&b, "},");
        if (s) {
            hover_range(&b, d, s, word);
        } else {
            int len = tibyan_utf8_count(word);
            b_puts(&b, "\"range\":{\"start\":{\"line\":");
            b_int(&b, pos_line(pos));
            b_puts(&b, ",\"character\":");
            b_int(&b, wcol - 1);
            b_puts(&b, "},\"end\":{\"line\":");
            b_int(&b, pos_line(pos));
            b_puts(&b, ",\"character\":");
            b_int(&b, wcol - 1 + len);
            b_puts(&b, "}}");
        }
        b_putc(&b, '}');
        b_putc(&b, '}');
        b_free(&md);
    }
    free(word);
    send_json(&b);
}

static void handle_definition(Doc *d, JVal *id, JVal *params) {
    JVal *pos = j_get(params, "position");
    char *word = word_at(d, pos_line(pos), pos_char(pos));
    const Sym *s = word ? sym_find(d, word) : NULL;
    Buf b = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    jw_id(&b, id);
    if (!s) {
        b_puts(&b, ",\"result\":null}");
    } else {
        b_puts(&b, ",\"result\":{\"uri\":");
        jw_escaped(&b, d->uri);
        b_putc(&b, ',');
        hover_range(&b, d, s, word);
        b_putc(&b, '}');
        b_putc(&b, '}');
    }
    free(word);
    send_json(&b);
}

static void handle_symbols(Doc *d, JVal *id) {
    Buf b = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    jw_id(&b, id);
    b_puts(&b, ",\"result\":[");
    bool first = true;
    for (size_t i = 0; i < d->nsyms; i++) {
        const Sym *s = &d->syms[i];
        if (s->kind == SYM_VAR) continue; /* الرموز: الدوال والبنى والتعدادات */
        int line = s->line > 0 ? s->line : 1;
        int col = s->col > 0 ? s->col : 1;
        int len = tibyan_utf8_count(s->name);
        int endcol = utf16_units(line_start(d->text, line), line_bytes(d->text, line)) + 1;
        if (!first) b_putc(&b, ',');
        first = false;
        b_putc(&b, '{');
        jw_key(&b, "name");
        jw_escaped(&b, s->name);
        b_putc(&b, ',');
        jw_key(&b, "detail");
        jw_escaped(&b, s->sig);
        b_putc(&b, ',');
        jw_key(&b, "kind");
        b_int(&b, sym_symbol_kind(s->kind));
        b_puts(&b, ",\"range\":{\"start\":{\"line\":");
        b_int(&b, line - 1);
        b_puts(&b, ",\"character\":0},\"end\":{\"line\":");
        b_int(&b, line - 1);
        b_puts(&b, ",\"character\":");
        b_int(&b, endcol - 1);
        b_puts(&b, "}},\"selectionRange\":{\"start\":{\"line\":");
        b_int(&b, line - 1);
        b_puts(&b, ",\"character\":");
        b_int(&b, col - 1);
        b_puts(&b, "},\"end\":{\"line\":");
        b_int(&b, line - 1);
        b_puts(&b, ",\"character\":");
        b_int(&b, col - 1 + len);
        b_puts(&b, "}}}");
    }
    b_puts(&b, "]}");
    send_json(&b);
}

static void handle_formatting(Doc *d, JVal *id) {
    volatile bool ok = true;
    tibn_diag_begin();
    tibyan_arena_begin();
    TbnDiagFrame frame;
    tibn_diag_push_frame(&frame);
    if (setjmp(frame.jb) == 0) {
        TokenList toks = lex_source(tibyan_xstrdup(d->path),
                                    tibyan_xstrdup(d->text));
        (void)parse_tokens(toks);
    } else {
        ok = false;
    }
    tibn_diag_pop_frame(&frame);
    char *formatted = NULL;
    if (ok && diag_errors_for(d->path) == 0) formatted = tool_fmt_text(d->text);
    tibyan_arena_end();
    Buf b = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    jw_id(&b, id);
    b_puts(&b, ",\"result\":[");
    if (formatted && strcmp(formatted, d->text) != 0) {
        int lines = text_lines(d->text);
        b_puts(&b, "{\"range\":{\"start\":{\"line\":0,\"character\":0},\"end\":{\"line\":");
        b_int(&b, lines - 1);
        b_puts(&b, ",\"character\":");
        b_int(&b, utf16_units(line_start(d->text, lines), line_bytes(d->text, lines)));
        b_puts(&b, "}},\"newText\":");
        jw_escaped(&b, formatted);
        b_putc(&b, '}');
    }
    b_puts(&b, "]}");
    free(formatted);
    send_json(&b);
}

/* ================= الإرسال والاستقبال ================= */
static void send_raw(const char *body, size_t len) {
    fprintf(stdout, "Content-Length: %zu\r\n\r\n", len);
    fwrite(body, 1, len, stdout);
    fflush(stdout);
}

static void send_error(JVal *id, int code, const char *message) {
    Buf b = {0};
    b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
    jw_id(&b, id);
    b_puts(&b, ",\"error\":{\"code\":");
    b_int(&b, code);
    b_puts(&b, ",\"message\":");
    jw_escaped(&b, message);
    b_puts(&b, "}}");
    send_json(&b);
}

/* يقرأ رسالة واحدة؛ NULL عند نهاية الدخل */
static char *read_message(size_t *outlen) {
    long long content_length = -1;
    char line[512];
    for (;;) {
        int c, i = 0;
        while ((c = getchar()) != EOF && c != '\n' && i < (int)sizeof line - 1)
            line[i++] = (char)c;
        if (c == EOF && i == 0) return NULL;
        line[i] = 0;
        size_t l = strlen(line);
        while (l && (line[l - 1] == '\r' || line[l - 1] == '\n')) line[--l] = 0;
        if (l == 0) {
            if (content_length < 0) continue; /* ترويسة فارغة بلا طول: نتجاهل */
            break;
        }
        char low[512];
        for (size_t k = 0; k <= l && k < sizeof low; k++)
            low[k] = (char)tolower((unsigned char)line[k]);
        if (strncmp(low, "content-length:", 15) == 0) {
            content_length = strtoll(line + 15, NULL, 10);
        }
        if (c == EOF) return NULL;
    }
    if (content_length < 0) return NULL;
    char *body = malloc((size_t)content_length + 1);
    if (!body) { fprintf(stderr, "lsp: نفدت الذاكرة\n"); exit(1); }
    size_t got = fread(body, 1, (size_t)content_length, stdin);
    body[got] = 0;
    if (outlen) *outlen = got;
    return body;
}

static void handle_message(const char *body, size_t len) {
    JParser p = {body, 0, len, 0, 0};
    JVal *msg = j_parse_value(&p);
    if (!msg || p.err || msg->k != JOBJ) {
        j_free(msg);
        send_error(NULL, -32700, "رسالة JSON غير صالحة");
        return;
    }
    JVal *mv = j_get(msg, "method");
    const char *method = mv && mv->k == JSTR ? mv->str : NULL;
    JVal *id = j_get(msg, "id");
    JVal *params = j_get(msg, "params");
    if (!method) { /* رد على طلب منا: لا نطلب شيئًا، نتجاهل */
        j_free(msg);
        return;
    }
    if (strcmp(method, "initialize") == 0) {
        Buf b = {0};
        b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
        jw_id(&b, id);
        b_puts(&b, ",\"result\":{\"capabilities\":{"
                   "\"textDocumentSync\":{\"openClose\":true,\"change\":2,"
                   "\"save\":{\"includeText\":false}},"
                   "\"completionProvider\":{\"resolveProvider\":false},"
                   "\"hoverProvider\":true,"
                   "\"definitionProvider\":true,"
                   "\"documentSymbolProvider\":true,"
                   "\"documentFormattingProvider\":true},"
                   "\"serverInfo\":{\"name\":\"tibyan-lsp\",\"version\":\"");
        b_puts(&b, TIBYAN_VERSION);
        b_puts(&b, "\"}}}");
        send_json(&b);
    } else if (strcmp(method, "initialized") == 0 ||
               strcmp(method, "$/setTrace") == 0 ||
               strcmp(method, "$/cancelRequest") == 0 ||
               strcmp(method, "workspace/didChangeConfiguration") == 0 ||
               strcmp(method, "workspace/didChangeWatchedFiles") == 0) {
        /* إشعارات لا تحتاج عملًا */
    } else if (strcmp(method, "shutdown") == 0) {
        Buf b = {0};
        b_puts(&b, "{\"jsonrpc\":\"2.0\",\"id\":");
        jw_id(&b, id);
        b_puts(&b, ",\"result\":null}");
        send_json(&b);
    } else if (strcmp(method, "exit") == 0) {
        j_free(msg);
        fflush(stdout);
        exit(0);
    } else if (strcmp(method, "textDocument/didOpen") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        JVal *text = j_get(td, "text");
        JVal *ver = j_get(td, "version");
        if (uri && uri->k == JSTR) {
            Doc *d = doc_open(uri->str, text && text->k == JSTR ? text->str : "",
                              ver && ver->k == JNUM ? (long long)ver->num : 0);
            doc_analyze(d);
        }
    } else if (strcmp(method, "textDocument/didChange") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) {
            JVal *ver = j_get(td, "version");
            if (ver && ver->k == JNUM) d->version = (long long)ver->num;
            JVal *changes = j_get(params, "contentChanges");
            if (changes && changes->k == JARR)
                for (size_t i = 0; i < changes->n; i++)
                    doc_apply_change(d, changes->items[i]);
            doc_analyze(d);
        }
    } else if (strcmp(method, "textDocument/didSave") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        JVal *text = j_get(params, "text");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) {
            if (text && text->k == JSTR) {
                free(d->text);
                d->text = xstrdup(text->str);
            }
            doc_analyze(d);
        }
    } else if (strcmp(method, "textDocument/didClose") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) {
            Buf b = {0};
            b_puts(&b, "{\"jsonrpc\":\"2.0\",\"method\":\"textDocument/publishDiagnostics\",\"params\":{\"uri\":");
            jw_escaped(&b, d->uri);
            b_puts(&b, ",\"diagnostics\":[]}}");
            send_json(&b);
            doc_forget(d);
        }
    } else if (strcmp(method, "textDocument/completion") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) handle_completion(d, id);
        else send_error(id, -32602, "مستند غير مفتوح");
    } else if (strcmp(method, "textDocument/hover") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) handle_hover(d, id, params);
        else send_error(id, -32602, "مستند غير مفتوح");
    } else if (strcmp(method, "textDocument/definition") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) handle_definition(d, id, params);
        else send_error(id, -32602, "مستند غير مفتوح");
    } else if (strcmp(method, "textDocument/documentSymbol") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) handle_symbols(d, id);
        else send_error(id, -32602, "مستند غير مفتوح");
    } else if (strcmp(method, "textDocument/formatting") == 0) {
        JVal *td = j_get(params, "textDocument");
        JVal *uri = j_get(td, "uri");
        Doc *d = uri && uri->k == JSTR ? doc_find(uri->str) : NULL;
        if (d) handle_formatting(d, id);
        else send_error(id, -32602, "مستند غير مفتوح");
    } else {
        if (id) send_error(id, -32601, "طريقة غير معروفة");
    }
    j_free(msg);
}

int lsp_run(void) {
    /* سجل واحد على stderr عند البدء: stdout للبروتوكول وحده */
    fprintf(stderr, "tibyan-lsp %s: جاهز على stdio\n", TIBYAN_VERSION);
    for (;;) {
        size_t len = 0;
        char *body = read_message(&len);
        if (!body) break;
        handle_message(body, len);
        free(body);
    }
    for (Doc *d = docs; d;) {
        Doc *next = d->next;
        doc_forget(d);
        d = next;
    }
    return 0;
}
