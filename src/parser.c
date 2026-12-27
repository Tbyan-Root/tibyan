#include "parser.h"
#include "diag.h"
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_PARSE_DEPTH 128

/* استرداد المحلل: حتى ٣ أخطاء في الملف، كل خطأ بسطره وإصلاحه،
   ثم تخطٍّ إلى حد الجملة التالية بدل الوقوف عند أول خطأ. */
typedef struct Recover {
    jmp_buf jb;
    int depth;
    struct Recover *prev;
} Recover;
typedef struct {
    Token *toks;
    size_t pos, n;
    int depth;
    int errors;
    Recover *recover;
} Parser;
static void parse_error(Parser *p, const char *file, int line,
                        const char *what, const char *fix) {
    /* خادم اللغة: يُسجَّل الخطأ ويُستأنف من حد الجملة التالية، حتى ثلاثة
       أخطاء في الملف، ثم يُقفز إلى المستدعي ليكمل بالمدقق */
    if (tibn_diag_active()) {
        Token *here = &p->toks[p->pos];
        int col = (here->line == line) ? here->col : 0;
        tibn_diag_add(TBN_SEV_ERROR, file, line > 0 ? line : 1, col, what, fix);
        p->errors++;
        if (p->errors >= 3 || !p->recover) {
            if (tibn_diag_jmp()) longjmp(*tibn_diag_jmp(), 1);
        }
        p->depth = p->recover->depth;
        longjmp(p->recover->jb, 1);
    }
    if (!p->recover) tibyan_error(file, line, what, fix);
    char ln[64];
    tibyan_arabic_number(line > 0 ? line : 1, ln, sizeof ln);
    fprintf(stderr, "خطأ في ملف «%s»، في السطر %s: %s\nالإصلاح: %s\n",
            file ? file : "?", ln, what, fix);
    p->errors++;
    if (p->errors >= 3) {
        fprintf(stderr, "توقف التحليل بعد ٣ أخطاء: صحّحها ثم أعد المحاولة\n");
        tibyan_arena_end();
        exit(1);
    }
    p->depth = p->recover->depth;
    longjmp(p->recover->jb, 1);
}
/* حد الجملة التالية: كلمة تبدأ جملة/تصريحًا، أو ; أو } */
static bool at_stmt_boundary(Parser *p) {
    switch (p->toks[p->pos].kind) {
    case TK_EOF: case TK_SEMI: case TK_RBRACE:
    case TK_NEWLINE: case TK_INDENT: case TK_DEDENT:
    case TK_ELSE: case TK_CATCH: case TK_CASE: case TK_DEFAULT:
    case TK_VAR: case TK_CONST: case TK_FUNC: case TK_EXTERN:
    case TK_STRUCT: case TK_ENUM: case TK_IMPORT:
    case TK_PRINT: case TK_WRITE: case TK_IF: case TK_WHILE:
    case TK_DO: case TK_FOREACH: case TK_SWITCH: case TK_TRY:
    case TK_RETURN: case TK_BREAK: case TK_CONTINUE:
        return true;
    default: return false;
    }
}
static void synchronize(Parser *p) {
    size_t start = p->pos;
    while (!at_stmt_boundary(p)) p->pos++;
    if (p->toks[p->pos].kind == TK_SEMI ||
        p->toks[p->pos].kind == TK_NEWLINE) p->pos++;
    /* تقدّم مضمون: خطأ عند حدّ نفسه لا يعلّقنا، إلا } يغلق الكتلة
       وEOF ينهي، وكلمة البداية تستهلكها الجملة التالية */
    if (p->pos == start && !p->recover->prev &&
        (p->toks[p->pos].kind == TK_RBRACE ||
         p->toks[p->pos].kind == TK_DEDENT ||
         p->toks[p->pos].kind == TK_INDENT))
        p->pos++; /* رمز إغلاق زائد على المستوى الأعلى */
}

static Token *cur(Parser *p) { return &p->toks[p->pos]; }
static Token *advance(Parser *p) {
    Token *t = cur(p);
    if (p->pos + 1 < p->n) p->pos++;
    return t;
}
static bool accept(Parser *p, TokenKind k) {
    if (cur(p)->kind == k) { advance(p); return true; }
    return false;
}
static Token *expect(Parser *p, TokenKind k, const char *fix) {
    if (cur(p)->kind != k) {
        char msg[160];
        snprintf(msg, sizeof msg, "توقعت %s لكن وجدت %s",
                 token_kind_ar(k), token_kind_ar(cur(p)->kind));
        parse_error(p, cur(p)->file, cur(p)->line, msg, fix);
    }
    return advance(p);
}
static void enter(Parser *p, Token *t) {
    if (++p->depth > MAX_PARSE_DEPTH)
        parse_error(p, t->file, t->line, "التعبير متداخل بعمق زائد",
                     "قسّم التعبير إلى متغيرات وسيطة أبسط");
}
static void leave(Parser *p) { p->depth--; }
/* نهاية جملة: سطر جديد أو ؛ */
static void skip_terms(Parser *p) {
    while (cur(p)->kind == TK_NEWLINE || cur(p)->kind == TK_SEMI) advance(p);
}
static bool accept_term(Parser *p) {
    if (cur(p)->kind == TK_NEWLINE || cur(p)->kind == TK_SEMI) {
        advance(p); return true;
    }
    return false;
}
/* وإلا/التقط قد تأتي في أول السطر التالي بعد كتلة سطر واحد */
static bool accept_clause(Parser *p, TokenKind k) {
    if (cur(p)->kind == k) { advance(p); return true; }
    if (cur(p)->kind == TK_NEWLINE && p->pos + 1 < p->n &&
        p->toks[p->pos + 1].kind == k) {
        advance(p); advance(p); return true;
    }
    return false;
}

/* الصيغة القديمة بالأقواس أُزيلت: الكتل بالمسافة البادئة فقط،
   والأقواس المعقوفة للقاموس فقط. المحلّل ما زال يقرأ الشكل القديم
   ويسجّله حتى يستطيع fmt --from-braces تحويل ملف قديم، لكن
   tibyan_reject_legacy_syntax ترفضه قبل فحص الأنواع والتشغيل. */
static void warn_braces(Token *t) {
    tibyan_legacy_record(t->file, t->line, "كتلة بالأقواس المعقوفة");
}
void tibyan_reject_legacy_syntax(void) {
    const char *file, *what;
    int line;
    if (!tibyan_legacy_used(&file, &line, &what)) return;
    char msg[512], fix[512];
    snprintf(msg, sizeof msg,
             "صيغة قديمة لم تعد مقبولة: %s", what);
    snprintf(fix, sizeof fix,
             "حوّل الملف كله إلى الصيغة الحالية بالأمر: "
             "tibyan fmt --from-braces %s ثم أعد المحاولة",
             file ? file : "<ملف>");
    tibyan_error(file, line, msg, fix);
}
static Expr *new_expr(ExprKind k, Token *t) {
    Expr *e = tibyan_xmalloc(sizeof *e);
    memset(e, 0, sizeof *e);
    e->kind = k; e->type = TY_UNKNOWN; e->file = t->file; e->line = t->line;
    e->col = t->col;
    return e;
}
static Stmt *new_stmt(StmtKind k, Token *t) {
    Stmt *s = tibyan_xmalloc(sizeof *s);
    memset(s, 0, sizeof *s);
    s->kind = k; s->file = t->file; s->line = t->line; s->col = t->col;
    s->decl_type = TY_UNKNOWN;
    return s;
}
static void expr_add_arg(Expr *e, Expr *a) {
    if (e->nargs == e->capargs) {
        e->capargs = e->capargs ? e->capargs * 2 : 4;
        e->args = tibyan_xrealloc(e->args, e->capargs * sizeof(Expr *));
    }
    e->args[e->nargs++] = a;
}
static void stmt_add_arg(Stmt *s, Expr *a) {
    if (s->nargs == s->capargs) {
        s->capargs = s->capargs ? s->capargs * 2 : 4;
        s->args = tibyan_xrealloc(s->args, s->capargs * sizeof(Expr *));
    }
    s->args[s->nargs++] = a;
}

static Expr *parse_expr(Parser *p);
static Stmt *parse_block(Parser *p);
static Stmt *parse_stmt(Parser *p);

static Expr *parse_expr(Parser *p);
static Expr *parse_interp(Parser *p, Token *t) {
    /* $"أهلًا {اسم}، عمرك {عمر}" -> دمج نصوص وتحويل_نص */
    const char *src = t->text;
    Expr *result = NULL;
    size_t i = 0, start = 0;
    for (;;) {
        if ((src[i] == '{' && src[i+1] == '{') ||
            (src[i] == '}' && src[i+1] == '}')) { i += 2; continue; }
        bool at_expr = src[i] == '{' && src[i+1] != '{' &&
                       src[i+1] != '"' && src[i+1] != '}' && src[i+1] != 0;
        if (src[i] == 0 || at_expr) {
            if (i > start || !result) {
                Expr *lit = new_expr(EX_STRING, t);
                /* فك {{ و }} */
                char *buf = tibyan_xmalloc(i - start + 1);
                size_t w = 0;
                for (size_t k = start; k < i; k++) {
                    if ((src[k] == '{' && src[k+1] == '{') ||
                        (src[k] == '}' && src[k+1] == '}')) k++;
                    buf[w++] = src[k];
                }
                buf[w] = 0;
                lit->str = buf;
                if (!result) result = lit;
                else {
                    Expr *cat = new_expr(EX_BINARY, t);
                    cat->str = tibyan_xstrdup("+");
                    cat->left = result; cat->right = lit;
                    result = cat;
                }
            }
            if (src[i] == 0) break;
            /* find matching } */
            size_t j = i + 1; int depth = 1;
            while (src[j] && depth > 0) {
                if (src[j] == '{') depth++;
                else if (src[j] == '}') depth--;
                if (depth > 0) j++;
            }
            if (depth != 0)
                parse_error(p, t->file, t->line, "قوس { غير مغلق في النص المدمج",
                             "أغلق التعبير بـ }");
            char *code = tibyan_xstrndup(src + i + 1, j - i - 1);
            TokenList sub = lex_source(t->file, code);
            Parser sp = {sub.toks, 0, sub.n, 0, 0, NULL};
            Expr *inner = parse_expr(&sp);
            Expr *call = new_expr(EX_CALL, t);
            call->str = tibyan_xstrdup("تحويل_نص");
            expr_add_arg(call, inner);
            Expr *cat = new_expr(EX_BINARY, t);
            cat->str = tibyan_xstrdup("+");
            cat->left = result; cat->right = call;
            result = cat;
            i = j + 1; start = i;
            continue;
        }
        i++;
    }
    (void)p;
    return result;
}
static Expr *parse_primary(Parser *p) {
    Token *t = cur(p);
    enter(p, t);
    Expr *e;
    switch (t->kind) {
    case TK_INT:
        advance(p);
        if (t->int_min_mag)
            parse_error(p, t->file, t->line, "عدد صحيح خارج النطاق",
                        "أكبر صحيح ٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٧، وأصغره يُكتب "
                        "-٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٨ بالسالب قبله مباشرة");
        e = new_expr(EX_INT, t); e->ival = t->ival; break;
    case TK_DOUBLE: advance(p); e = new_expr(EX_DOUBLE, t); e->dval = t->dval; break;
    case TK_TRUE: advance(p); e = new_expr(EX_BOOL, t); e->bval = true; break;
    case TK_FALSE: advance(p); e = new_expr(EX_BOOL, t); e->bval = false; break;
    case TK_STRING: {
        advance(p);
        /* الدمج في النص العادي: "أهلًا {اسم}" بلا أي علامة قبل النص.
           {{ و }} قوسان حرفيان، و{"..."} نص JSON يبقى حرفيًا. */
        bool interp = false;
        for (const char *q = t->text; *q; q++) {
            if ((q[0] == '{' && q[1] == '{') ||
                (q[0] == '}' && q[1] == '}')) { interp = true; break; }
            if (q[0] == '{' && q[1] && q[1] != '"' && q[1] != '}' &&
                strchr(q, '}')) { interp = true; break; }
        }
        if (interp) e = parse_interp(p, t);
        else { e = new_expr(EX_STRING, t); e->str = t->text; }
        break;
    }
    case TK_NULL: advance(p); e = new_expr(EX_NULL, t); break;
    case TK_INTERP_STRING: {
        advance(p);
        e = parse_interp(p, t);
        break;
    }
    case TK_LBRACE: {
        advance(p);
        e = new_expr(EX_MAP, t);
        if (cur(p)->kind != TK_RBRACE) {
            for (;;) {
                expr_add_arg(e, parse_expr(p));       /* المفتاح */
                expect(p, TK_COLON, "اكتب : بين مفتاح القاموس وقيمته");
                expr_add_arg(e, parse_expr(p));       /* القيمة */
                if (!accept(p, TK_COMMA)) break;
            }
        }
        expect(p, TK_RBRACE, "أغلق القاموس بـ }");
        break;
    }
    case TK_IDENT: {
        advance(p);
        if (accept(p, TK_LPAREN)) {
            e = new_expr(EX_CALL, t); e->str = t->text;
            if (cur(p)->kind != TK_RPAREN) {
                for (;;) {
                    expr_add_arg(e, parse_expr(p));
                    if (!accept(p, TK_COMMA)) break;
                }
            }
            expect(p, TK_RPAREN, "أغلق قوس استدعاء الدالة بـ )");
        } else {
            e = new_expr(EX_VAR, t); e->str = t->text;
        }
        break;
    }
    case TK_LPAREN:
        advance(p);
        e = parse_expr(p);
        expect(p, TK_RPAREN, "أضف قوسًا مغلقًا ) لمطابقة القوس المفتوح");
        break;
    case TK_LBRACKET:
        advance(p);
        e = new_expr(EX_LIST, t);
        if (cur(p)->kind != TK_RBRACKET) {
            for (;;) {
                expr_add_arg(e, parse_expr(p));
                if (!accept(p, TK_COMMA)) break;
            }
        }
        expect(p, TK_RBRACKET, "أغلق القائمة بـ ]");
        break;
    default: {
        char msg[160];
        snprintf(msg, sizeof msg, "توقعت قيمة أو اسمًا لكن وجدت %s", token_kind_ar(t->kind));
        parse_error(p, t->file, t->line, msg, "اكتب عددًا أو اسم متغير أو تعبيرًا بين قوسين");
        e = NULL;
    }
    }
    leave(p);
    return e;
}

static Expr *parse_unary(Parser *p);
static Expr *parse_postfix(Parser *p) {
    Expr *e = parse_primary(p);
    for (;;) {
        if (cur(p)->kind == TK_LBRACKET) {
            Token *t = advance(p);
            Expr *first = NULL;
            if (cur(p)->kind != TK_DOTDOT) first = parse_expr(p);
            if (accept(p, TK_DOTDOT)) {
                Expr *sl = new_expr(EX_SLICE, t);
                sl->left = e;
                expr_add_arg(sl, first); /* قد يكون NULL = من البداية */
                if (cur(p)->kind != TK_RBRACKET) expr_add_arg(sl, parse_expr(p));
                else expr_add_arg(sl, NULL);
                expect(p, TK_RBRACKET, "أغلق الشريحة بـ ]");
                e = sl;
            } else {
                Expr *idx = new_expr(EX_INDEX, t);
                idx->left = e;
                idx->right = first;
                expect(p, TK_RBRACKET, "أغلق الفهرس بـ ]");
                e = idx;
            }
        } else if (cur(p)->kind == TK_DOT) {
            Token *t = advance(p);
            Token *field = expect(p, TK_IDENT, "اكتب اسم الحقل بعد النقطة");
            Expr *fe = new_expr(EX_FIELD, t);
            fe->left = e;
            fe->str = field->text;
            e = fe;
        } else break;
    }
    return e;
}
static Expr *parse_power(Parser *p) {
    Expr *base = parse_postfix(p);
    if (cur(p)->kind == TK_CARET) {
        Token *t = advance(p);
        Expr *e = new_expr(EX_BINARY, t);
        e->str = tibyan_xstrdup("^");
        e->left = base;
        e->right = parse_unary(p); /* right-associative */
        return e;
    }
    return base;
}
static Expr *parse_unary(Parser *p) {
    Token *t = cur(p);
    if (t->kind == TK_MINUS && p->pos + 1 < p->n &&
        p->toks[p->pos + 1].kind == TK_INT &&
        p->toks[p->pos + 1].int_min_mag) {
        /* -٩٢٢٣٣٧٢٠٣٦٨٥٤٧٧٥٨٠٨ أصغر صحيح، وإن كان المقدار وحده
           خارج النطاق: السالب والمقدار حرفي واحد هنا */
        advance(p);
        Token *lit = advance(p);
        Expr *e = new_expr(EX_INT, t);
        e->ival = lit->ival; /* INT64_MIN */
        return e;
    }
    if (t->kind == TK_MINUS || t->kind == TK_NOT || t->kind == TK_PLUS || t->kind == TK_TILDE) {
        advance(p);
        enter(p, t);
        Expr *e = new_expr(EX_UNARY, t);
        e->str = tibyan_xstrdup(t->kind == TK_MINUS ? "-" : t->kind == TK_NOT ? "!" : t->kind == TK_TILDE ? "~" : "+");
        e->left = parse_unary(p);
        leave(p);
        return e;
    }
    return parse_power(p);
}

typedef Expr *(*ParseFn)(Parser *);
/* سلسلة عمليات في سطر واحد تُبنى شجرة يسارية عميقة، وكل مرحلة بعد
   المحلل (فحص الأنواع، توليد الكود) تنزل عليها بالعودية، فسلسلة بلا
   حد تُفجّر المكدس بلا رسالة. الحد هنا أعلى من أي سطر واقعي وأقل من
   الانفجار بمسافة أمان. */
#define MAX_CHAIN_OPS 12000

static Expr *parse_binary_level(Parser *p, ParseFn sub,
                                const TokenKind *kinds, const char **ops, size_t nops) {
    Expr *left = sub(p);
    int chain = 0;
    for (;;) {
        size_t k;
        for (k = 0; k < nops; k++) if (cur(p)->kind == kinds[k]) break;
        if (k == nops) return left;
        if (++chain > MAX_CHAIN_OPS) {
            char msg[192], lim[32];
            tibyan_arabic_number(MAX_CHAIN_OPS, lim, sizeof lim);
            snprintf(msg, sizeof msg,
                     "سطر فيه أكثر من %s عملية متتالية: أطول من أن يُترجم", lim);
            parse_error(p, cur(p)->file, cur(p)->line, msg,
                        "قسّم التعبير على متغيرات وسيطة أو أسطر، أو استخدم قائمة واجمعها في حلقة");
        }
        Token *t = advance(p);
        Expr *e = new_expr(EX_BINARY, t);
        e->str = tibyan_xstrdup(ops[k]);
        e->left = left;
        e->right = sub(p);
        left = e;
    }
}
static Expr *parse_mul(Parser *p) {
    static const TokenKind k[] = {TK_STAR, TK_SLASH, TK_PERCENT};
    static const char *o[] = {"*", "/", "%"};
    return parse_binary_level(p, parse_unary, k, o, 3);
}
static Expr *parse_add(Parser *p);
static Expr *parse_shift(Parser *p) {
    static const TokenKind k[] = {TK_SHL, TK_SHR};
    static const char *o[] = {"<<", ">>"};
    return parse_binary_level(p, parse_add, k, o, 2);
}
static Expr *parse_add(Parser *p) {
    static const TokenKind k[] = {TK_PLUS, TK_MINUS};
    static const char *o[] = {"+", "-"};
    return parse_binary_level(p, parse_mul, k, o, 2);
}
static Expr *parse_cmp(Parser *p) {
    /* مقارنة متسلسلة مثل بايثون: ١ < س < ١٠، وعضوية: س في قائمة /
       س ليس في قاموس. الحد الأوسط المشترك يُقيَّم مرتين إن كان نداءً،
       فالأفضل وضعه في متغير أولًا عندها. */
    Expr *left = parse_shift(p);
    Expr *result = NULL;
    for (;;) {
        const char *op = NULL;
        bool not_in = false;
        Token *t = cur(p);
        switch (t->kind) {
        case TK_LT: op = "<"; break;
        case TK_LE: op = "<="; break;
        case TK_GT: op = ">"; break;
        case TK_GE: op = ">="; break;
        case TK_IN: op = "في"; break;
        case TK_NOT:
            if (p->pos + 1 < p->n && p->toks[p->pos + 1].kind == TK_IN) { op = "في"; not_in = true; }
            break;
        default: break;
        }
        if (!op) break;
        advance(p);
        if (not_in) advance(p);
        Expr *right = parse_shift(p);
        Expr *e = new_expr(EX_BINARY, t);
        e->str = tibyan_xstrdup(not_in ? "ليس_في" : op);
        e->left = left; e->right = right;
        if (result) {
            Expr *both = new_expr(EX_BINARY, t);
            both->str = tibyan_xstrdup("&&");
            both->left = result; both->right = e;
            result = both;
        } else result = e;
        left = right;
    }
    return result ? result : left;
}
static Expr *parse_eq(Parser *p);
static Expr *parse_bitand(Parser *p) {
    static const TokenKind k[] = {TK_AMP};
    static const char *o[] = {"&"};
    return parse_binary_level(p, parse_eq, k, o, 1);
}
/* ^^ أو الحصرية: بين & و | كما في C (حيث ^ هناك)، ولأن ^ في تبيان
   هو الأس فقد أخذت ^^ مكانها في جدول الأسبقية. */
static Expr *parse_bitxor(Parser *p) {
    static const TokenKind k[] = {TK_XOR};
    static const char *o[] = {"^^"};
    return parse_binary_level(p, parse_bitand, k, o, 1);
}
static Expr *parse_bitor(Parser *p) {
    static const TokenKind k[] = {TK_PIPE};
    static const char *o[] = {"|"};
    return parse_binary_level(p, parse_bitxor, k, o, 1);
}
static Expr *parse_eq(Parser *p) {
    static const TokenKind k[] = {TK_EQ, TK_NE};
    static const char *o[] = {"==", "!="};
    return parse_binary_level(p, parse_cmp, k, o, 2);
}
static Expr *parse_and(Parser *p) {
    static const TokenKind k[] = {TK_AND};
    static const char *o[] = {"&&"};
    return parse_binary_level(p, parse_bitor, k, o, 1);
}
static Expr *parse_or(Parser *p) {
    static const TokenKind k[] = {TK_OR};
    static const char *o[] = {"||"};
    return parse_binary_level(p, parse_and, k, o, 1);
}
static Expr *parse_expr(Parser *p) {
    Expr *cond = parse_or(p);
    if (cur(p)->kind == TK_IF_EXPR) {
        /* ثلاثي عربي مثل بايثون: قيمة إذا شرط وإلا قيمة_أخرى */
        Token *t = advance(p);
        Expr *e = new_expr(EX_TERNARY, t);
        e->left = parse_or(p);
        expect(p, TK_ELSE, "اكتب «وإلا» ثم القيمة الأخرى: قيمة إذا شرط وإلا أخرى");
        expr_add_arg(e, cond);
        expr_add_arg(e, parse_expr(p));
        return e;
    }
    if (cur(p)->kind == TK_QUESTION) {
        Token *t = advance(p);
        Expr *e = new_expr(EX_TERNARY, t);
        e->left = cond;
        expr_add_arg(e, parse_expr(p));
        expect(p, TK_COLON, "اكتب : بين قيمتي الشرط الثلاثي");
        expr_add_arg(e, parse_expr(p));
        return e;
    }
    return cond;
}

static Type parse_type_named(Parser *p, char **name_out) {
    if (name_out) *name_out = NULL;
    if (cur(p)->kind == TK_IDENT) { /* اسم بنية */
        Token *t = advance(p);
        if (name_out) *name_out = t->text;
        return TY_STRUCT;
    }
    Token *t = expect(p, TK_TYPE,
        "اكتب نوعًا: صحيح أو عشري أو منطقي أو نص أو قائمة أو قاموس أو أي أو اسم بنية أو فراغ");
    return t->type;
}
static Type parse_type(Parser *p) { return parse_type_named(p, NULL); }

/* كتلة: مسافة بادئة مثل بايثون بعد «:»، أو جملة واحدة على السطر
   نفسه بعد «:». شكل { ... } القديم يُقرأ ويسجَّل للرفض/الترحيل فقط. */
static Stmt *parse_block(Parser *p) {
    Token *t = cur(p);
    enter(p, t);
    Stmt *head = NULL, **volatile tail = &head;
    Recover rec;
    rec.depth = p->depth; rec.prev = p->recover;
    if (cur(p)->kind == TK_LBRACE) warn_braces(t);
    if (accept(p, TK_LBRACE)) {
        p->recover = &rec;
        for (;;) {
            skip_terms(p);
            if (cur(p)->kind == TK_RBRACE) { advance(p); break; }
            if (cur(p)->kind == TK_EOF) {
                p->recover = rec.prev;
                parse_error(p, t->file, t->line, "كتلة غير مغلقة",
                             "أضف } لإغلاق الكتلة");
            }
            if (setjmp(rec.jb) != 0) { synchronize(p); continue; }
            Stmt *s = parse_stmt(p);
            *tail = s;
            while (*tail) tail = &(*tail)->next;
        }
        p->recover = rec.prev;
        leave(p);
        return head;
    }
    if (!accept(p, TK_COLON)) {
        char msg[256], fix[256], line_ar[32];
        tibyan_arabic_number(t->line, line_ar, sizeof line_ar);
        snprintf(msg, sizeof msg,
            "السطر %s ينتهي بلا «:»، وهي التي تفتح الكتلة", line_ar);
        snprintf(fix, sizeof fix,
            "أضف «:» في آخر السطر %s، ثم ابدأ أوامر الكتلة بمسافة بادئة", line_ar);
        parse_error(p, t->file, t->line, msg, fix);
    }
    if (accept(p, TK_NEWLINE)) {
        if (cur(p)->kind != TK_INDENT) {
            parse_error(p, t->file, t->line,
                "كتلة فارغة: لا مسافة بادئة بعد «:»",
                "زوّد مسافة بادئة (٤ مسافات) قبل أوامر الكتلة، أو اكتب «مرّر» إن قصدت كتلة فارغة");
        }
        advance(p);
        p->recover = &rec;
        for (;;) {
            skip_terms(p);
            if (cur(p)->kind == TK_DEDENT) { advance(p); break; }
            if (cur(p)->kind == TK_EOF) break;
            if (setjmp(rec.jb) != 0) { synchronize(p); continue; }
            Stmt *s = parse_stmt(p);
            *tail = s;
            while (*tail) tail = &(*tail)->next;
        }
        p->recover = rec.prev;
        leave(p);
        return head;
    }
    /* جملة واحدة على السطر نفسه: لو س > ٠: اطبع س */
    p->recover = &rec;
    if (setjmp(rec.jb) == 0) {
        Stmt *s = parse_stmt(p);
        *tail = s;
    } else {
        synchronize(p);
    }
    p->recover = rec.prev;
    leave(p);
    return head;
}

static Stmt *parse_stmt(Parser *p) {
    skip_terms(p);
    Token *t = cur(p);
    if (t->kind == TK_INDENT) {
        parse_error(p, t->file, t->line,
            "مسافة زائدة: هذا المستوى يضع السطر داخل كتلة، لكن السطر قبله لم يفتح كتلة أو أغلقها",
            "احذف ٤ مسافات ليخرج السطر من الكتلة، أو أضف «:» في آخر السطر قبله إن قصدت كتلة جديدة");
    }
    if (t->kind == TK_IF_EXPR) {
        parse_error(p, t->file, t->line,
            "«إذا» تعبير شرطي داخل سطر، وليست بداية كتلة",
            "للشرط بكتلة استخدم «لو الشرط:» ثم أوامر بمسافة بادئة، و«وإلا:» للبديل");
    }
    if (t->kind == TK_ELSE) {
        parse_error(p, t->file, t->line,
            "«وإلا» بلا «لو» قبلها في نفس الكتلة",
            "اجعلها بعد كتلة «لو» مباشرة، وبعدها «:» ثم كتلة بمسافة بادئة");
    }
    if (t->kind == TK_PASS) {
        advance(p);
        Stmt *s = new_stmt(ST_BLOCK, t);
        accept_term(p);
        return s;
    }
    if (t->kind == TK_LBRACE) {
        Stmt *s = new_stmt(ST_BLOCK, t);
        s->then_body = parse_block(p);
        return s;
    }
    if (t->kind == TK_VAR || t->kind == TK_CONST) {
        bool is_const = t->kind == TK_CONST;
        advance(p);
        Token *name = expect(p, TK_IDENT, "اكتب اسم المتغير بعد «متغير» أو «ثابت»");
        Stmt *s = new_stmt(ST_VAR, t);
        s->name = name->text;
        s->is_const = is_const;
        if (accept(p, TK_COLON)) {
            s->decl_type = parse_type_named(p, &s->decl_type_name);
            if (s->decl_type == TY_VOID)
                parse_error(p, t->file, t->line, "لا يمكن أن يكون نوع متغير «فراغ»",
                             "استخدم صحيح أو عشري أو منطقي أو نص أو قائمة أو قاموس أو أي");
        } else {
            s->decl_type = TY_UNKNOWN; /* استنتاج النوع من القيمة */
        }
        if (accept(p, TK_ASSIGN)) s->expr = parse_expr(p);
        else if (is_const || s->decl_type == TY_UNKNOWN)
            parse_error(p, t->file, t->line, "الثابت أو المتغير المستنتج يحتاج قيمة ابتدائية",
                         "اكتب = ثم القيمة، مثال: ثابت ط = 3.14");
        accept_term(p);
        return s;
    }
    if (t->kind == TK_BREAK || t->kind == TK_CONTINUE) {
        advance(p);
        Stmt *s = new_stmt(t->kind == TK_BREAK ? ST_BREAK : ST_CONTINUE, t);
        accept_term(p);
        return s;
    }
    if (t->kind == TK_PRINT || t->kind == TK_WRITE) {
        advance(p);
        Stmt *s = new_stmt(t->kind == TK_WRITE ? ST_WRITE : ST_PRINT, t);
        if (accept(p, TK_LPAREN)) {
            if (cur(p)->kind != TK_RPAREN) {
                for (;;) {
                    stmt_add_arg(s, parse_expr(p));
                    if (!accept(p, TK_COMMA)) break;
                }
            }
            expect(p, TK_RPAREN, "أغلق قوس اطبع بـ )");
        } else if (cur(p)->kind != TK_NEWLINE && cur(p)->kind != TK_SEMI &&
                   cur(p)->kind != TK_DEDENT && cur(p)->kind != TK_RBRACE &&
                   cur(p)->kind != TK_EOF) {
            /* اطبع قيمة، قيمة — بلا أقواس مثل بايثون */
            for (;;) {
                stmt_add_arg(s, parse_expr(p));
                if (!accept(p, TK_COMMA)) break;
            }
        }
        accept_term(p);
        return s;
    }
    if (t->kind == TK_IF) {
        advance(p);
        Stmt *s = new_stmt(ST_IF, t);
        s->expr = parse_expr(p);
        s->then_body = parse_block(p);
        if (accept_clause(p, TK_ELSE)) {
            if (cur(p)->kind == TK_IF) s->else_body = parse_stmt(p);
            else s->else_body = parse_block(p);
        }
        return s;
    }
    if (t->kind == TK_WHILE) {
        advance(p);
        Stmt *s = new_stmt(ST_WHILE, t);
        s->expr = parse_expr(p);
        s->then_body = parse_block(p);
        return s;
    }
    if (t->kind == TK_DO) {
        advance(p);
        Stmt *s = new_stmt(ST_DOWHILE, t);
        s->then_body = parse_block(p);
        if (!accept_clause(p, TK_WHILE))
            expect(p, TK_WHILE, "اكتب «طالما» بعد كتلة «افعل»");
        s->expr = parse_expr(p);
        accept_term(p);
        return s;
    }
    if (t->kind == TK_SWITCH) {
        advance(p);
        Stmt *s = new_stmt(ST_SWITCH, t);
        s->expr = parse_expr(p);
        bool brace = accept(p, TK_LBRACE);
        if (brace) warn_braces(t);
        if (!brace) {
            expect(p, TK_COLON, "اكتب «:» بعد قيمة «اختر» ثم الحالات بمسافة بادئة");
            expect(p, TK_NEWLINE, "اكتب كل «حالة» في سطر بمسافة بادئة بعد «اختر ...:»");
            if (cur(p)->kind != TK_INDENT)
                parse_error(p, t->file, t->line, "حالات «اختر» بلا مسافة بادئة",
                             "زوّد مسافة بادئة قبل «حالة»");
            advance(p);
        }
        Stmt **tail = &s->then_body;
        for (;;) {
            skip_terms(p);
            if (brace && cur(p)->kind == TK_RBRACE) { advance(p); break; }
            if (!brace && cur(p)->kind == TK_DEDENT) { advance(p); break; }
            if (cur(p)->kind == TK_EOF)
                parse_error(p, t->file, t->line, "كتلة «اختر» غير مغلقة",
                             "راجع المسافة البادئة للحالات");
            Token *ct = cur(p);
            Stmt *cs = new_stmt(ST_CASE, ct);
            if (accept(p, TK_CASE)) {
                cs->expr = parse_expr(p);
            } else if (!accept(p, TK_DEFAULT)) {
                parse_error(p, ct->file, ct->line, "توقعت «حالة» أو «افتراضي» داخل «اختر»",
                             "اكتب حالة قيمة: ثم الأوامر بمسافة أعمق");
            }
            if (brace) {
                expect(p, TK_COLON, "اكتب : بعد قيمة الحالة");
                Stmt **btail = &cs->then_body;
                while (cur(p)->kind != TK_CASE && cur(p)->kind != TK_DEFAULT &&
                       cur(p)->kind != TK_RBRACE && cur(p)->kind != TK_EOF) {
                    skip_terms(p);
                    if (cur(p)->kind == TK_CASE || cur(p)->kind == TK_DEFAULT ||
                        cur(p)->kind == TK_RBRACE) break;
                    Stmt *bs = parse_stmt(p);
                    *btail = bs;
                    while (*btail) btail = &(*btail)->next;
                }
            } else {
                cs->then_body = parse_block(p);
            }
            *tail = cs;
            tail = &cs->next;
        }
        return s;
    }
    if (t->kind == TK_TRY) {
        advance(p);
        Stmt *s = new_stmt(ST_TRY, t);
        s->then_body = parse_block(p);
        if (!accept_clause(p, TK_CATCH))
            expect(p, TK_CATCH, "اكتب «التقط» بعد كتلة «حاول»");
        s->name = tibyan_xstrdup("خطأ_محتجز");
        if (accept(p, TK_LPAREN)) {
            Token *en = expect(p, TK_IDENT, "اكتب اسم متغير الخطأ");
            s->name = en->text;
            if (accept(p, TK_COLON)) parse_type(p);
            expect(p, TK_RPAREN, "أغلق قوس «التقط» بـ )");
        } else if (cur(p)->kind == TK_IDENT) {
            s->name = advance(p)->text;
        }
        s->else_body = parse_block(p);
        return s;
    }
    if (t->kind == TK_RETURN) {
        advance(p);
        Stmt *s = new_stmt(ST_RETURN, t);
        if (cur(p)->kind != TK_SEMI && cur(p)->kind != TK_RBRACE &&
            cur(p)->kind != TK_NEWLINE && cur(p)->kind != TK_DEDENT &&
            cur(p)->kind != TK_EOF)
            s->expr = parse_expr(p);
        accept_term(p);
        return s;
    }
    if (t->kind == TK_FOREACH) {
        advance(p);
        Token *name = expect(p, TK_IDENT, "اكتب اسم عنصر التكرار بعد «لكل»");
        expect(p, TK_IN, "اكتب «في» ثم القائمة أو المدى، مثال: لكل عنصر في القائمة:");
        Stmt *s = new_stmt(ST_FOREACH, t);
        s->name = name->text;
        s->expr = parse_expr(p);
        if (accept(p, TK_DOTDOT)) {
            /* range: expr .. expr [خطوة expr] stored as args[0]=end args[1]=step */
            stmt_add_arg(s, parse_expr(p));
            if (accept(p, TK_STEP)) stmt_add_arg(s, parse_expr(p));
            s->decl_type = TY_INT;
        } else s->decl_type = TY_ANY;
        s->then_body = parse_block(p);
        return s;
    }
    if (t->kind == TK_IDENT && p->pos + 1 < p->n && p->toks[p->pos + 1].kind == TK_LBRACKET) {
        /* could be index assignment ق[0] = قيمة ; lookahead for ] = */
        size_t save = p->pos;
        Expr *target = parse_expr(p);
        if (target->kind == EX_INDEX && accept(p, TK_ASSIGN)) {
            Stmt *s = new_stmt(ST_INDEX_ASSIGN, t);
            s->args = tibyan_xmalloc(2 * sizeof(Expr *));
            s->capargs = 2; s->nargs = 2;
            s->args[0] = target->left; s->args[1] = target->right;
            s->expr = parse_expr(p);
            accept_term(p);
            return s;
        }
        p->pos = save;
    }
    if (t->kind == TK_INC || t->kind == TK_DEC) {
        advance(p);
        Token *name = expect(p, TK_IDENT, "اكتب اسم المتغير بعد ++ أو --");
        Stmt *s = new_stmt(ST_ASSIGN, t);
        s->name = name->text;
        Expr *bin = new_expr(EX_BINARY, t);
        bin->str = tibyan_xstrdup(t->kind == TK_INC ? "+" : "-");
        Expr *v = new_expr(EX_VAR, name); v->str = name->text;
        Expr *one = new_expr(EX_INT, t); one->ival = 1;
        bin->left = v; bin->right = one;
        s->expr = bin;
        accept_term(p);
        return s;
    }
    if (t->kind == TK_IDENT && p->pos + 3 < p->n &&
        p->toks[p->pos + 1].kind == TK_COLON &&
        p->toks[p->pos + 2].kind == TK_TYPE &&
        p->toks[p->pos + 3].kind == TK_ASSIGN) {
        /* تعريف مكتوب النوع بلا كلمة زائدة: المجموع: أي = ٠ */
        advance(p); advance(p);
        Token *ty = advance(p); advance(p);
        Stmt *s = new_stmt(ST_VAR, t);
        s->name = t->text;
        s->decl_type = ty->type;
        s->expr = parse_expr(p);
        accept_term(p);
        return s;
    }
    if (t->kind == TK_IDENT && p->pos + 1 < p->n) {
        TokenKind nxt = p->toks[p->pos + 1].kind;
        const char *cop = nxt == TK_PLUSEQ ? "+" : nxt == TK_MINUSEQ ? "-" :
                          nxt == TK_STAREQ ? "*" : nxt == TK_SLASHEQ ? "/" :
                          nxt == TK_PERCENTEQ ? "%" : NULL;
        if (nxt == TK_ASSIGN || cop || nxt == TK_INC || nxt == TK_DEC) {
            advance(p); advance(p);
            Stmt *s = new_stmt(ST_ASSIGN, t);
            s->name = t->text;
            if (nxt == TK_ASSIGN) {
                s->maybe_decl = true;
                s->expr = parse_expr(p);
            } else {
                Expr *bin = new_expr(EX_BINARY, t);
                bin->str = tibyan_xstrdup(cop ? cop : (nxt == TK_INC ? "+" : "-"));
                Expr *v = new_expr(EX_VAR, t); v->str = t->text;
                bin->left = v;
                if (cop) bin->right = parse_expr(p);
                else { Expr *one = new_expr(EX_INT, t); one->ival = 1; bin->right = one; }
                s->expr = bin;
            }
            accept_term(p);
            return s;
        }
        if (nxt == TK_DOT) {
            size_t save = p->pos;
            Expr *target = parse_expr(p);
            if (target->kind == EX_FIELD && accept(p, TK_ASSIGN)) {
                Stmt *s = new_stmt(ST_FIELD_ASSIGN, t);
                s->name = target->str;
                stmt_add_arg(s, target->left);
                s->expr = parse_expr(p);
                accept_term(p);
                return s;
            }
            p->pos = save;
        }
    }
    {
        Stmt *s = new_stmt(ST_EXPR, t);
        s->expr = parse_expr(p);
        accept_term(p);
        return s;
    }
}

static Func *parse_func(Parser *p) {
    bool is_extern = accept(p, TK_EXTERN);
    Token *t = expect(p, TK_FUNC, "اكتب «دالة» ثم اسمها");
    Token *name = expect(p, TK_IDENT, "اكتب اسم الدالة بعد «دالة»");
    Func *f = tibyan_xmalloc(sizeof *f);
    memset(f, 0, sizeof *f);
    f->name = name->text; f->file = t->file; f->line = t->line;
    f->ret = TY_ANY; /* بلا نوع إرجاع معلن: أي، فتعمل الدالة بلا أنواع مثل بايثون */
    expect(p, TK_LPAREN, "اكتب معاملات الدالة بين قوسين");
    if (cur(p)->kind != TK_RPAREN) {
        for (;;) {
            Token *pn = expect(p, TK_IDENT, "اكتب اسم المعامل");
            char *ptn = NULL;
            Type pt = TY_ANY; /* النوع اختياري: دالة جمع(أ، ب): */
            if (accept(p, TK_COLON)) pt = parse_type_named(p, &ptn);
            if (pt == TY_VOID)
                parse_error(p, pn->file, pn->line, "لا يمكن أن يكون نوع معامل «فراغ»",
                             "استخدم صحيح أو عشري أو منطقي");
            if (f->nparams == f->capparams) {
                f->capparams = f->capparams ? f->capparams * 2 : 4;
                f->params = tibyan_xrealloc(f->params, f->capparams * sizeof(Param));
            }
            f->params[f->nparams].name = pn->text;
            f->params[f->nparams].type = pt;
            f->params[f->nparams].type_name = ptn;
            f->params[f->nparams].file = pn->file;
            f->params[f->nparams].line = pn->line;
            f->params[f->nparams].col = pn->col;
            f->nparams++;
            if (!accept(p, TK_COMMA)) break;
        }
    }
    expect(p, TK_RPAREN, "أغلق قوس المعاملات بـ )");
    if (accept(p, TK_ARROW)) f->ret = parse_type_named(p, &f->ret_type_name);
    else if (cur(p)->kind == TK_TYPE)
        f->ret = parse_type_named(p, &f->ret_type_name);
    else if (cur(p)->kind == TK_IDENT && p->pos + 1 < p->n &&
             (p->toks[p->pos + 1].kind == TK_COLON ||
              p->toks[p->pos + 1].kind == TK_LBRACE))
        f->ret = parse_type_named(p, &f->ret_type_name);
    if (is_extern) {
        expect(p, TK_ASSIGN, "اكتب = ثم اسم رمز C بين اقتباس، مثال: خارجي دالة ق(س: صحيح) صحيح = \"abs\"");
        Token *sym = expect(p, TK_STRING, "اكتب اسم رمز C بين علامتي اقتباس");
        f->extern_symbol = sym->text;
        accept_term(p);
        return f;
    }
    f->body = parse_block(p);
    return f;
}

Program *parse_tokens(TokenList toks) {
    Parser p = {toks.toks, 0, toks.n, 0, 0, NULL};
    Program *prog = tibyan_xmalloc(sizeof *prog);
    memset(prog, 0, sizeof *prog);
    Func **volatile ftail = &prog->funcs;
    Stmt **volatile stail = &prog->stmts;
    Import **volatile itail = &prog->imports;
    StructDecl **volatile sdtail = &prog->structs;
    EnumDecl **volatile edtail = &prog->enums;
    Stmt **volatile gtail = &prog->globals;
    Recover top_rec;
    top_rec.depth = 0; top_rec.prev = NULL;
    p.recover = &top_rec;
    while (cur(&p)->kind != TK_EOF) {
        if (setjmp(top_rec.jb) != 0) {
            synchronize(&p);
            continue;
        }
        skip_terms(&p);
        if (cur(&p)->kind == TK_DEDENT) { advance(&p); continue; }
        if (cur(&p)->kind == TK_EOF) break;
        if (cur(&p)->kind == TK_INDENT) {
            Token *it = advance(&p);
            parse_error(&p, it->file, it->line,
                "مسافة زائدة: هذا المستوى يضع السطر داخل كتلة، لكن السطر قبله لم يفتح كتلة أو أغلقها",
                "احذف ٤ مسافات ليخرج السطر، أو أضف «:» في آخر السطر قبله إن قصدت كتلة جديدة");
        }
        if (cur(&p)->kind == TK_IMPORT) {
            Token *t = advance(&p);
            Token *m = expect(&p, TK_STRING, "اكتب اسم الوحدة بين علامتي اقتباس: استورد \"مساعد\"");
            Import *im = tibyan_xmalloc(sizeof *im);
            memset(im, 0, sizeof *im);
            im->module = m->text; im->file = t->file; im->line = t->line;
            *itail = im; itail = &im->next;
            accept_term(&p);
        } else if (cur(&p)->kind == TK_STRUCT) {
            Token *t = advance(&p);
            Token *name = expect(&p, TK_IDENT, "اكتب اسم البنية بعد «بنية»");
            StructDecl *sd = tibyan_xmalloc(sizeof *sd);
            memset(sd, 0, sizeof *sd);
            sd->name = name->text; sd->file = t->file; sd->line = t->line;
            bool brace = accept(&p, TK_LBRACE);
            if (brace) warn_braces(t);
            bool indented = false;
            if (!brace) {
                expect(&p, TK_COLON, "اكتب «:» بعد اسم البنية ثم الحقول بمسافة بادئة");
                if (accept(&p, TK_NEWLINE)) {
                    if (cur(&p)->kind != TK_INDENT)
                        parse_error(&p, t->file, t->line, "حقول البنية بلا مسافة بادئة",
                                     "زوّد مسافة بادئة قبل كل حقل");
                    advance(&p);
                    indented = true;
                }
            }
            for (;;) {
                skip_terms(&p);
                if (brace && cur(&p)->kind == TK_RBRACE) { advance(&p); break; }
                if (indented && cur(&p)->kind == TK_DEDENT) { advance(&p); break; }
                if (!brace && !indented &&
                    (cur(&p)->kind == TK_NEWLINE || cur(&p)->kind == TK_EOF)) break;
                if (cur(&p)->kind == TK_EOF)
                    parse_error(&p, t->file, t->line, "تعريف بنية غير مكتمل",
                                 "راجع حقول البنية والمسافة البادئة");
                Token *fn = expect(&p, TK_IDENT, "اكتب اسم الحقل");
                char *ftn = NULL;
                Type ft = TY_ANY;
                if (accept(&p, TK_COLON)) ft = parse_type_named(&p, &ftn);
                if (ft == TY_VOID)
                    parse_error(&p, fn->file, fn->line, "حقل بنية من نوع فراغ",
                                 "استخدم نوعًا حقيقيًا للحقل");
                if (sd->nfields == sd->capfields) {
                    sd->capfields = sd->capfields ? sd->capfields * 2 : 4;
                    sd->fields = tibyan_xrealloc(sd->fields, sd->capfields * sizeof(Param));
                }
                sd->fields[sd->nfields].name = fn->text;
                sd->fields[sd->nfields].type = ft;
                sd->fields[sd->nfields].type_name = ftn;
                sd->fields[sd->nfields].file = fn->file;
                sd->fields[sd->nfields].line = fn->line;
                sd->nfields++;
                accept(&p, TK_COMMA);
            }
            *sdtail = sd; sdtail = &sd->next;
        } else if (cur(&p)->kind == TK_ENUM) {
            Token *t = advance(&p);
            Token *name = expect(&p, TK_IDENT, "اكتب اسم التعداد بعد «تعداد»");
            EnumDecl *ed = tibyan_xmalloc(sizeof *ed);
            memset(ed, 0, sizeof *ed);
            ed->name = name->text; ed->file = t->file; ed->line = t->line;
            bool brace = accept(&p, TK_LBRACE);
            if (brace) warn_braces(t);
            bool indented = false;
            if (!brace) {
                expect(&p, TK_COLON, "اكتب «:» بعد اسم التعداد ثم القيم بمسافة بادئة");
                if (accept(&p, TK_NEWLINE)) {
                    if (cur(&p)->kind != TK_INDENT)
                        parse_error(&p, t->file, t->line, "قيم التعداد بلا مسافة بادئة",
                                     "زوّد مسافة بادئة قبل كل قيمة");
                    advance(&p);
                    indented = true;
                }
            }
            for (;;) {
                skip_terms(&p);
                if (brace && cur(&p)->kind == TK_RBRACE) { advance(&p); break; }
                if (indented && cur(&p)->kind == TK_DEDENT) { advance(&p); break; }
                if (!brace && !indented &&
                    (cur(&p)->kind == TK_NEWLINE || cur(&p)->kind == TK_EOF)) break;
                if (cur(&p)->kind == TK_EOF)
                    parse_error(&p, t->file, t->line, "تعريف تعداد غير مكتمل",
                                 "راجع قيم التعداد والمسافة البادئة");
                Token *v = expect(&p, TK_IDENT, "اكتب قيمة تعداد");
                if (ed->nvalues == ed->capvalues) {
                    ed->capvalues = ed->capvalues ? ed->capvalues * 2 : 4;
                    ed->values = tibyan_xrealloc(ed->values, ed->capvalues * sizeof(char *));
                }
                ed->values[ed->nvalues++] = v->text;
                accept(&p, TK_COMMA);
            }
            *edtail = ed; edtail = &ed->next;
        } else if (cur(&p)->kind == TK_FUNC || cur(&p)->kind == TK_EXTERN) {
            Func *f = parse_func(&p);
            *ftail = f; ftail = &f->next;
        } else if (cur(&p)->kind == TK_CONST) {
            Stmt *s = parse_stmt(&p);
            *gtail = s;
            while (*gtail) gtail = &(*gtail)->next;
        } else {
            Stmt *s = parse_stmt(&p);
            *stail = s;
            while (*stail) stail = &(*stail)->next;
        }
    }
    /* في وضع خادم اللغة نكمل بالشجرة الناقصة بدل الخروج: المحرر يحتاج
       التشخيصات لا موت الخادم */
    if (p.errors > 0 && !tibn_diag_active()) {
        char en[64];
        tibyan_arabic_number(p.errors, en, sizeof en);
        fprintf(stderr, "توقف: %s من أخطاء الصياغة في الملف، صحّحها ثم أعد المحاولة\n", en);
        tibyan_arena_end();
        exit(1);
    }
    return prog;
}
