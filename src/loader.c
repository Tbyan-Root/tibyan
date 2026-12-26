#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "loader.h"
#include "lexer.h"
#include "parser.h"
#include "stdlib.h"
#include "stdlib_tibyan.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *read_entire_file(const char *path, const char *err_file, int err_line) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "لا يمكن فتح الملف: %s", path);
        tibyan_error(err_file ? err_file : path, err_line, msg,
                     "تأكد من وجود الملف ومن صحة المسار");
    }
    size_t cap = 8192, n = 0;
    char *buf = tibyan_xmalloc(cap);
    for (;;) {
        if (n + 4096 + 1 > cap) { cap *= 2; buf = tibyan_xrealloc(buf, cap); }
        size_t r = fread(buf + n, 1, 4096, f);
        n += r;
        if (r < 4096) break;
    }
    fclose(f);
    buf[n] = 0;
    return buf;
}

typedef struct StrNode { char *s; struct StrNode *next; } StrNode;

static bool list_contains(StrNode *l, const char *s) {
    for (; l; l = l->next) if (strcmp(l->s, s) == 0) return true;
    return false;
}
static void list_push(StrNode **l, const char *s) {
    StrNode *n = tibyan_xmalloc(sizeof *n);
    n->s = tibyan_xstrdup(s); n->next = *l; *l = n;
}

static char *canonical(const char *path) {
#ifdef _WIN32
    return tibyan_xstrdup(path);
#else
    char buf[PATH_MAX];
    if (realpath(path, buf)) return tibyan_xstrdup(buf);
    return tibyan_xstrdup(path);
#endif
}

static char *module_path(const char *from_file, const char *module) {
    const char *slash = strrchr(from_file, '/');
    size_t dirlen = slash ? (size_t)(slash - from_file + 1) : 0;
    bool has_ext = strstr(module, ".tbn") != NULL;
    size_t need = dirlen + strlen(module) + 5;
    char *out = tibyan_xmalloc(need);
    memcpy(out, from_file, dirlen);
    memcpy(out + dirlen, module, strlen(module) + 1);
    if (!has_ext) memcpy(out + dirlen + strlen(module), ".tbn", 5);
    return out;
}

static void merge_into(Program *dst, Program *src) {
    if (src->funcs) {
        Func **t = &dst->funcs;
        while (*t) t = &(*t)->next;
        *t = src->funcs;
    }
    for (size_t i = 0; i < src->nlibs; i++) {
        bool seen = false;
        for (size_t j = 0; j < dst->nlibs; j++)
            if (strcmp(dst->libs[j], src->libs[i]) == 0) seen = true;
        if (!seen) {
            if (dst->nlibs == dst->caplibs) {
                dst->caplibs = dst->caplibs ? dst->caplibs * 2 : 8;
                dst->libs = tibyan_xrealloc(dst->libs, dst->caplibs * sizeof(char *));
            }
            dst->libs[dst->nlibs++] = src->libs[i];
        }
    }
    if (src->structs) {
        StructDecl **t = &dst->structs;
        while (*t) t = &(*t)->next;
        *t = src->structs;
    }
    if (src->enums) {
        EnumDecl **t = &dst->enums;
        while (*t) t = &(*t)->next;
        *t = src->enums;
    }
    if (src->globals) {
        Stmt **t = &dst->globals;
        while (*t) t = &(*t)->next;
        *t = src->globals;
    }
    if (src->stmts) {
        Stmt **t = &dst->stmts;
        while (*t) t = &(*t)->next;
        *t = src->stmts;
    }
}

static Program *load_rec(const char *path, StrNode **stack, StrNode **done,
                         const char *err_file, int err_line) {
    char *canon = canonical(path);
    if (list_contains(*stack, canon)) {
        char msg[512];
        snprintf(msg, sizeof msg, "استيراد دائري: %s يستورد نفسه عبر سلسلة ملفات", path);
        tibyan_error(err_file, err_line, msg, "اكسر الدائرة بحذف أحد أوامر «استورد»");
    }
    if (list_contains(*done, canon)) {
        Program *empty = tibyan_xmalloc(sizeof *empty);
        memset(empty, 0, sizeof *empty);
        tibyan_xfree(canon);
        return empty;
    }
    char *src = read_entire_file(path, err_file, err_line);
    TokenList toks = lex_source(tibyan_xstrdup(path), src);
    Program *prog = parse_tokens(toks);
    list_push(stack, canon);
    Program *merged = tibyan_xmalloc(sizeof *merged);
    memset(merged, 0, sizeof *merged);
    for (Import *im = prog->imports; im; im = im->next) {
        if (tibyan_is_stdlib(im->module)) {
            bool seen = false;
            for (size_t i = 0; i < merged->nlibs; i++)
                if (strcmp(merged->libs[i], im->module) == 0) seen = true;
            if (!seen) {
                if (merged->nlibs == merged->caplibs) {
                    merged->caplibs = merged->caplibs ? merged->caplibs * 2 : 8;
                    merged->libs = tibyan_xrealloc(merged->libs,
                                                   merged->caplibs * sizeof(char *));
                }
                merged->libs[merged->nlibs++] = tibyan_xstrdup(im->module);
                /* دوال مكتوبة بتبيان نفسها تُدمج عند الاستيراد */
                for (int li = 0; TIBYAN_LIB_SRCS[li].lib; li++) {
                    if (strcmp(TIBYAN_LIB_SRCS[li].lib, im->module) == 0) {
                        TokenList lt = lex_source(
                            tibyan_xstrdup(im->module),
                            tibyan_xstrdup(TIBYAN_LIB_SRCS[li].src));
                        Program *lp = parse_tokens(lt);
                        merge_into(merged, lp);
                    }
                }
            }
            continue;
        }
        char *mp = module_path(path, im->module);
        Program *sub = load_rec(mp, stack, done, im->file, im->line);
        merge_into(merged, sub);
    }
    /* pop stack */
    StrNode *top = *stack; *stack = top->next; tibyan_xfree(top->s); tibyan_xfree(top);
    list_push(done, canon);
    tibyan_xfree(canon);
    merge_into(merged, prog);
    return merged;
}

Program *load_program(const char *path) {
    StrNode *stack = NULL, *done = NULL;
    return load_rec(path, &stack, &done, path, 1);
}
