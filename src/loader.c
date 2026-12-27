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
#include <sys/stat.h>

char *read_entire_file(const char *path, const char *err_file, int err_line) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        char msg[512];
        snprintf(msg, sizeof msg, "لا يمكن فتح الملف: %s", path);
        tibyan_error(err_file ? err_file : path, err_line, msg,
                     "تأكد من وجود الملف ومن صحة المسار");
    }
    struct stat st;
    if (fstat(fileno(f), &st) == 0 && S_ISDIR(st.st_mode)) {
        fclose(f);
        char msg[512];
        snprintf(msg, sizeof msg, "المسار مجلد لا ملف مصدر: %s", path);
        tibyan_error(err_file ? err_file : path, err_line, msg,
                     "مرّر ملف .tbn، أو استخدم tibyan doc لمجلد كامل");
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
    /* بايت صفر داخل الملف يقطع بقية المصدر عند أول استخدام نصي، فيبدو
       البرنامج ناقصًا وينجح بصمت. نرفضه برسالة بدل ذلك. */
    const char *nul = memchr(buf, 0, n);
    if (nul) {
        char where[32];
        tibyan_arabic_number((long long)(nul - buf + 1), where, sizeof where);
        char msg[512];
        snprintf(msg, sizeof msg, "الملف فيه بايت صفر (NUL) عند البايت %s", where);
        tibyan_error(err_file ? err_file : path, err_line, msg,
                     "الملف نصي UTF-8؛ احذف البايت الصفري أو حوّل الملف من ترميز آخر");
    }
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

static bool file_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && !S_ISDIR(st.st_mode);
}
static char *join3(const char *a, const char *b, const char *c) {
    size_t na = strlen(a), nb = strlen(b), nc = strlen(c);
    char *out = tibyan_xmalloc(na + nb + nc + 3);
    memcpy(out, a, na);
    size_t w = na;
    if (w && out[w - 1] != '/') out[w++] = '/';
    memcpy(out + w, b, nb); w += nb;
    out[w++] = '/';
    memcpy(out + w, c, nc + 1);
    return out;
}
/* استيراد بالاسم المجرد: استورد "حسابيات" (أو اجلب) بعد فشل المسار
   النسبي والمكتبات القياسية (لها الأولوية في load_rec) يبحث عن
   <جذر المشروع>/مكتبات/<الاسم>/<الاسم>.tbn حيث جذر المشروع أقرب
   مجلد أبوي لملف الاستيراد فيه تبيان.حزمة، ثم أي مجلد أبوي فيه
   مكتبات/<الاسم>/، ثم مكتبات/ بجانب مجلد العمل الحالي. ويدعم أيضًا
   "حسابيات/فرعي" -> مكتبات/حسابيات/فرعي.tbn تحت جذر المشروع.
   يعيد NULL إن لم يوجد، فيبقى خطأ الملف المفقود الأصلي. */
static char *package_module_path(const char *from_file, const char *module) {
    if (!module[0] || module[0] == '/' || module[0] == '\\' ||
        strncmp(module, "./", 2) == 0 || strncmp(module, "../", 3) == 0 ||
        strchr(module, ':'))
        return NULL;
    bool has_ext = strstr(module, ".tbn") != NULL;
    /* مرشحا الاسم المجرد ومسار الحزمة الفرعي */
    char *bare = NULL, *sub = NULL;
    if (!strchr(module, '/') && !strchr(module, '\\')) {
        size_t n = strlen(module);
        bare = tibyan_xmalloc(n + n + 16);
        memcpy(bare, module, n);
        bare[n] = '/';
        memcpy(bare + n + 1, module, n);
        memcpy(bare + n + 1 + n, has_ext ? "" : ".tbn", has_ext ? 1 : 5);
    }
    {
        size_t n = strlen(module);
        sub = tibyan_xmalloc(n + 6);
        memcpy(sub, module, n);
        memcpy(sub + n, has_ext ? "" : ".tbn", has_ext ? 1 : 5);
    }
    /* مجلد ملف الاستيراد (أو "." إن كان اسمًا مجردًا) */
    const char *slash = strrchr(from_file, '/');
    const char *bslash = strrchr(from_file, '\\');
    if (bslash > slash) slash = bslash;
    char *dir = slash ? tibyan_xstrndup(from_file, (size_t)(slash - from_file))
                      : tibyan_xstrdup(".");
    if (!dir[0]) { tibyan_xfree(dir); dir = tibyan_xstrdup("/"); }
    char *found = NULL;
    for (int pass = 0; pass < 2 && !found; pass++) {
        char *cur = tibyan_xstrdup(dir);
        for (;;) {
            bool is_root = false;
            if (pass == 0) {
                char *man = join3(cur, ".", "تبيان.حزمة");
                /* join3 بـ "." يعطي cur/./تبيان.حزمة وهو صحيح */
                is_root = file_exists(man);
                tibyan_xfree(man);
            }
            if (pass == 1 || is_root) {
                if (bare) {
                    char *cand = join3(cur, "مكتبات", bare);
                    if (file_exists(cand)) { found = cand; break; }
                    tibyan_xfree(cand);
                }
                char *cand = join3(cur, "مكتبات", sub);
                if (file_exists(cand)) { found = cand; break; }
                tibyan_xfree(cand);
                if (is_root) break; /* جذر المشروع حدّ البحث في المرور الأول */
            }
            char *s1 = strrchr(cur, '/');
            char *s2 = strrchr(cur, '\\');
            char *s = s1 > s2 ? s1 : s2;
            if (!s) {
                if (strcmp(cur, ".") != 0) {
                    tibyan_xfree(cur);
                    cur = tibyan_xstrdup(".");
                    continue;
                }
                break;
            }
            if (s == cur) {
                if (cur[1] == 0) break;
                cur[1] = 0;
            } else *s = 0;
        }
        tibyan_xfree(cur);
    }
    if (!found) { /* مجلد العمل الحالي */
        if (bare) {
            char *cand = join3(".", "مكتبات", bare);
            if (file_exists(cand)) found = cand;
            else tibyan_xfree(cand);
        }
        if (!found) {
            char *cand = join3(".", "مكتبات", sub);
            if (file_exists(cand)) found = cand;
            else tibyan_xfree(cand);
        }
    }
    tibyan_xfree(dir);
    tibyan_xfree(bare);
    tibyan_xfree(sub);
    return found;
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

/* حقن مكتبة قياسية مكتوبة بتبيان مع تبعياتها: مكتبة تستورد مكتبة
   أخرى يجب أن تُحقن دوالها هي أيضًا، وإلا صار الاستيراد داخلها بلا معنى. */
static void inject_lib_src(Program *merged, const char *module, StrNode **libs_done) {
    if (list_contains(*libs_done, module)) return;
    list_push(libs_done, tibyan_xstrdup(module));
    bool seen = false;
    for (size_t j = 0; j < merged->nlibs; j++)
        if (strcmp(merged->libs[j], module) == 0) seen = true;
    if (!seen) {
        if (merged->nlibs == merged->caplibs) {
            merged->caplibs = merged->caplibs ? merged->caplibs * 2 : 8;
            merged->libs = tibyan_xrealloc(merged->libs, merged->caplibs * sizeof(char *));
        }
        merged->libs[merged->nlibs++] = tibyan_xstrdup(module);
    }
    for (int li = 0; TIBYAN_LIB_SRCS[li].lib; li++) {
        if (strcmp(TIBYAN_LIB_SRCS[li].lib, module) != 0) continue;
        TokenList lt = lex_source(tibyan_xstrdup(module),
                                  tibyan_xstrdup(TIBYAN_LIB_SRCS[li].src));
        Program *lp = parse_tokens(lt);
        /* ما تستورده المكتبة يُحقن أولًا، وإلا لم تجد دوالها */
        for (Import *li2 = lp->imports; li2; li2 = li2->next) {
            if (tibyan_is_stdlib(li2->module))
                inject_lib_src(merged, li2->module, libs_done);
        }
        merge_into(merged, lp);
        break;
    }
}


static Program *load_rec(const char *path, StrNode **stack, StrNode **done,
                         StrNode **libs_done,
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
            /* إزالة تكرار عالمية: مكتبة قياسية تُحقن مرة واحدة في
               البرنامج كله مهما تعددت الملفات المستوردة لها */
            /* تُحقن المكتبة ودوالها المكتوبة بتبيان وتَبَعياتها مرة واحدة */
            inject_lib_src(merged, im->module, libs_done);
            continue;
        }
        char *mp = module_path(path, im->module);
        if (!file_exists(mp)) {
            char *pkg = package_module_path(path, im->module);
            if (pkg) { tibyan_xfree(mp); mp = pkg; }
        }
        Program *sub = load_rec(mp, stack, done, libs_done, im->file, im->line);
        merge_into(merged, sub);
    }
    /* pop stack */
    StrNode *top = *stack; *stack = top->next; tibyan_xfree(top->s); tibyan_xfree(top);
    list_push(done, canon);
    tibyan_xfree(canon);
    merge_into(merged, prog);
    return merged;
}

/* حقن مكتبة قياسية (ودوالها المكتوبة بتبيان وتَبَعياتها) في برنامج
   قائم. يستعمله خادم اللغة بدل المحمّل الكامل: نص المحرر يأتي من الذاكرة،
   وما يستورده من مكتبات يأتي من هنا. */
void tibyan_inject_lib(Program *prog, const char *module) {
    StrNode *done = NULL;
    inject_lib_src(prog, module, &done);
    while (done) {
        StrNode *next = done->next;
        tibyan_xfree(done->s);
        tibyan_xfree(done);
        done = next;
    }
}

/* دمج برنامج مستورد في برنامج: يستعمله خادم اللغة ليجمع رموز ملفات
   المشروع فوق نص المحرر، فيعرف الدوال المستوردة بلا بناء. */
void tibyan_merge_program(Program *dst, Program *src) { merge_into(dst, src); }

Program *load_program(const char *path) {
    StrNode *stack = NULL, *done = NULL, *libs_done = NULL;
    return load_rec(path, &stack, &done, &libs_done, path, 1);
}
