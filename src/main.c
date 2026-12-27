#define _POSIX_C_SOURCE 200809L
#include "ast.h"
#include "codegen.h"
#include "editor.h"
#include "loader.h"
#include "lsp.h"
#include "typecheck.h"
#include "tools.h"
#include "version.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#else
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

/* أرقام عربية في مخرجات الأدوات أيضًا */
static void arabicize_digits(char *s) {
    char out[256]; size_t w = 0;
    for (size_t i = 0; s[i] && w + 3 < sizeof out; i++) {
        if (s[i] >= '0' && s[i] <= '9') {
            out[w++] = (char)0xD9; out[w++] = (char)(0xA0 + (s[i] - '0'));
        } else if (s[i] == '.' && i > 0 && s[i-1] >= '0' && s[i-1] <= '9' &&
                   s[i+1] >= '0' && s[i+1] <= '9') {
            out[w++] = (char)0xD9; out[w++] = (char)0xAB;
        } else out[w++] = s[i];
    }
    out[w] = 0;
    strcpy(s, out);
}
static void usage(void) {
    puts("تبيان - لغة برمجة عربية أصلية");
    puts("الاستخدام:");
    puts("  tibyan build <ملف.tbn> -o <الناتج> [--cc <مترجم>] [--target linux|windows] [--emit-c <ملف.c>]");
    puts("  tibyan run <ملف.tbn> [وسائط البرنامج...] [-- خيارات المترجم]");
    puts("  tibyan edit <ملف.tbn>                  محرر RTL بهامش أيمن وأدلة مسافة");
    puts("  tibyan check <ملف.tbn>                 فحص النحو والأنواع، وتنبيه تنسيق بلا فشل");
    puts("  tibyan bench <ملف.tbn> [مرات]");
    puts("  tibyan fmt [--from-braces] <ملف.tbn> [--check|--stdout]   منسّق إجباري");
    puts("  tibyan doc <مجلد> -o <مرجع.md>           مرجع من تعليقات ###");
    puts("  tibyan watch <ملف.tbn>                   إعادة بناء وتشغيل عند الحفظ");
    puts("  tibyan repl                              جلسة تفاعلية");
    puts("  tibyan lsp                               خادم لغة JSON-RPC على stdio (للمحررات)");
    puts("  tibyan test [مجلد]                       تشغيل ملفات *.اختبار.tbn وتقرير النتيجة");
    puts("  tibyan init [اسم]                        إنشاء بيان حزمة تبيان.حزمة");
    puts("  tibyan add <رابط-git> [وسم|التزام]       جلب اعتماد إلى مكتبات/ وتثبيت التزامه وترخيصه");
    puts("  tibyan update [اسم] [وسم|التزام]         إعادة حلّ اعتماد (أو الكل) وتحديث التثبيت");
    puts("  tibyan remove <اسم>                      حذف اعتماد من البيان ومن مكتبات/");
    puts("  tibyan list                              عرض الاعتماديات المثبتة");
    puts("  tibyan search [كلمة]                     بحث في فهرس الحزم المنسّق (بلا خادم)");
    puts("  tibyan vendor                            توريد الاعتماديات داخل المشروع بلا .git");
    puts("  tibyan check                             فحص الحزم والتراخيص دون شبكة (بلا ملف)");
    puts("  tibyan check-license                     فشل عند غياب ترخيص المشروع أو أي اعتماد");
    puts("  tibyan --help | --version");
}

/* Run argv (NULL-terminated), return exit status or -1. */
static int run_argv(char *const argv[]) {
#ifdef _WIN32
    /* Build a quoted command line and run via CreateProcess. */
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
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi))
        return -1;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return (int)code;
#else
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) return -1;
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) {
        fprintf(stderr, "خطأ أثناء التشغيل: توقف البرنامج بإشارة %d\n",
                WTERMSIG(status));
        return 128 + WTERMSIG(status);
    }
    return -1;
#endif
}

/* آخر ما قاله مترجم C، وأول عشرة أسطر منه تُعرض عند الفشل: فشل cc ليس
   دائمًا «غير مثبت»، وقد يكون رمزًا ناقصًا أو C مولّدًا تالفًا، وإخفاء
   سببه يحوّل كل عطل إلى رسالة واحدة مضلّلة. */
static char cc_err[4096];
static bool cc_missing;

static void print_cc_err(void) {
    if (!cc_err[0]) return;
    fprintf(stderr, "ما قاله مترجم C (أول عشرة أسطر):\n");
    int lines = 0;
    for (char *line = cc_err; *line && lines < 10; lines++) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = 0;
        fprintf(stderr, "  %s\n", line);
        if (!nl) break;
        line = nl + 1;
    }
}

/* تشغيل مترجم C بصمت: C تفصيلة تنفيذ، وأخطاؤه الخام لا تصل المستخدم
   إلا عند الفشل، وأول أسطرها تُعرض ليُعرف السبب.
   TIBYAN_DEBUG_CC=1 يُظهر كل شيء للتشخيص. */
static int run_cc_quiet(char *const argv[]) {
    cc_err[0] = 0;
    cc_missing = false;
    if (getenv("TIBYAN_DEBUG_CC")) return run_argv(argv);
#ifdef _WIN32
    char cmd[8192];
    size_t w = 0;
    for (int i = 0; argv[i]; i++) {
        if (i && w + 1 < sizeof cmd) cmd[w++] = ' ';
        bool quote = strchr(argv[i], ' ') || argv[i][0] == 0;
        if (quote && w + 1 < sizeof cmd) cmd[w++] = '"';
        for (const char *p = argv[i]; *p; p++) {
            if (*p == '"' && w + 1 < sizeof cmd) cmd[w++] = '\\';
            if (w + 1 < sizeof cmd) cmd[w++] = *p;
        }
        if (quote && w + 1 < sizeof cmd) cmd[w++] = '"';
    }
    cmd[w] = 0;
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE nul = CreateFileA("NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &sa,
                             OPEN_EXISTING, 0, NULL);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (nul != INVALID_HANDLE_VALUE) {
        si.dwFlags = STARTF_USESTDHANDLES;
        si.hStdOutput = nul;
        si.hStdError = nul;
        si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    }
    memset(&pi, 0, sizeof pi);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) {
        if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
        return -1;
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    return (int)code;
#else
    char errpath[] = "/tmp/tibyan-cc-XXXXXX";
    int efd = mkstemp(errpath);
    pid_t pid = fork();
    if (pid < 0) {
        if (efd >= 0) { close(efd); unlink(errpath); }
        return -1;
    }
    if (pid == 0) {
        FILE *nul = fopen("/dev/null", "w");
        if (nul) dup2(fileno(nul), STDOUT_FILENO);
        if (efd >= 0) { dup2(efd, STDERR_FILENO); close(efd); }
        execvp(argv[0], argv);
        _exit(127);
    }
    if (efd >= 0) close(efd);
    int status = 0;
    if (waitpid(pid, &status, 0) < 0) {
        if (efd >= 0) unlink(errpath);
        return -1;
    }
    int rc = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    if (efd >= 0) {
        FILE *ef = fopen(errpath, "rb");
        if (ef) {
            size_t got = fread(cc_err, 1, sizeof cc_err - 1, ef);
            cc_err[got] = 0;
            fclose(ef);
        }
        unlink(errpath);
    }
    if (rc == 127) cc_missing = true;
    return rc;
#endif
}

/* ---- أعلام ربط مكتبات النظام ----
   كل مكتبة تضيف أعلامها إلى قائمة واحدة تُركَّب مرة واحدة بعد وحدات البرنامج:
   لا تكتب تجربةُ مكتبةٍ مكانَ علم مكتبة أخرى، ولا يتكرر علم، ويبقى الترتيب
   صحيحًا (المكتبة بعد من يستخدمها، والمكتبة التابعة بعد من يعتمد عليها). */
#define TBN_LINK_MAX 32
#define TBN_LINK_ARGV 96

typedef struct {
    char *v[TBN_LINK_MAX];
    int n;
} LinkFlags;

static void link_add(LinkFlags *lf, const char *flag) {
    for (int i = 0; i < lf->n; i++)
        if (strcmp(lf->v[i], flag) == 0) return; /* بلا تكرار */
    if (lf->n < TBN_LINK_MAX) lf->v[lf->n++] = (char *)flag;
}

static void link_add_set(LinkFlags *lf, char *const *flags) {
    for (int i = 0; flags[i]; i++) link_add(lf, flags[i]);
}

static bool link_same(const LinkFlags *a, const LinkFlags *b) {
    if (a->n != b->n) return false;
    for (int i = 0; i < a->n; i++)
        if (strcmp(a->v[i], b->v[i]) != 0) return false;
    return true;
}

/* مكتبة نظام يحتاجها برنامج تبيان: مرشحات علم الربط بالترتيب (كل مرشح قائمة
   أعلام)، وبرنامج تحقق يذكر رمزًا منها فيُثبت أنها موجودة وقابلة للربط،
   ونص الإصلاح الذي يظهر في رسالة الخطأ. */
typedef struct {
    const char *name;  /* اسم المكتبة في الرسالة */
    char ***cands;     /* المرشحات، كل مرشح منتهٍ بـNULL */
    const char *probe; /* مصدر C يستدعي رمزًا من المكتبة */
    const char *hint;  /* الإصلاح */
} LinkLib;

#ifdef _WIN32
static char *lk_sqlite_a[] = {"-lsqlite3", NULL};
static char **lk_sqlite[] = {lk_sqlite_a, NULL};
static char *lk_tess_a[] = {"-ltesseract", NULL};
static char **lk_tess[] = {lk_tess_a, NULL};
static char *lk_ssl_a[] = {"-lssl", "-lcrypto", NULL};
static char **lk_ssl[] = {lk_ssl_a, NULL};
static char *lk_zlib_a[] = {"-lz", NULL};
static char **lk_zlib[] = {lk_zlib_a, NULL};
#else
/* قاعدة: الرابط المشترك الجاهز أولًا (بلا حزمة تطوير)، ثم رابط التطوير */
static char *lk_sqlite_a[] = {"-l:libsqlite3.so.0", NULL};
static char *lk_sqlite_b[] = {"-lsqlite3", NULL};
static char **lk_sqlite[] = {lk_sqlite_a, lk_sqlite_b, NULL};
/* تعرف_النص: رابط التطوير إن وُجد، ثم الاسم الكامل 5 ثم 4 */
static char *lk_tess_a[] = {"-ltesseract", NULL};
static char *lk_tess_b[] = {"-l:libtesseract.so.5", NULL};
static char *lk_tess_c[] = {"-l:libtesseract.so.4", NULL};
static char **lk_tess[] = {lk_tess_a, lk_tess_b, lk_tess_c, NULL};
/* شبكة: OpenSSL الجاهزة بلا حزمة تطوير، ثم رابط التطوير، ثم soname أقدم */
static char *lk_ssl_a[] = {"-l:libssl.so.3", "-l:libcrypto.so.3", NULL};
static char *lk_ssl_b[] = {"-lssl", "-lcrypto", NULL};
static char *lk_ssl_c[] = {"-l:libssl.so.1.1", "-l:libcrypto.so.1.1", NULL};
static char **lk_ssl[] = {lk_ssl_a, lk_ssl_b, lk_ssl_c, NULL};
/* zlib: تُربط باسمها المعتاد، وهي في كل توزيعة تقريبًا */
static char *lk_zlib_a[] = {"-lz", NULL};
static char **lk_zlib[] = {lk_zlib_a, NULL};
#endif

static const LinkLib LK_SQLITE = {
    "sqlite3", lk_sqlite,
    "extern int sqlite3_libversion_number(void);\n"
    "int main(void) { return sqlite3_libversion_number() > 0 ? 0 : 1; }\n",
    "(Ubuntu/Debian: sudo apt install libsqlite3-0 أو libsqlite3-dev)"};

static const LinkLib LK_TESS = {
    "tesseract", lk_tess,
    "extern void *TessBaseAPICreate(void);\n"
    "int main(void) { return TessBaseAPICreate() != 0 ? 0 : 1; }\n",
    "(Ubuntu/Debian: sudo apt install libtesseract4 أو libtesseract5)، ثم نزّل "
    "ملف اللغة ara.traineddata إلى مجلد tessdata"};

static const LinkLib LK_SSL = {
    "OpenSSL", lk_ssl,
    "extern void *SSL_CTX_new(void *method);\n"
    "int main(void) { return SSL_CTX_new(0) != 0 ? 0 : 1; }\n",
    "(Ubuntu/Debian: sudo apt install libssl3)"};

static const LinkLib LK_ZLIB = {
    "zlib", lk_zlib,
    "extern const char *zlibVersion(void);\n"
    "int main(void) { return zlibVersion() != 0 ? 0 : 1; }\n",
    "(Ubuntu/Debian: sudo apt install zlib1g)"};

#ifndef _WIN32
/* نُثبت أن مرشح علم الربط يعمل فعلًا: نكتب برنامج C صغيرًا يستدعي رمزًا من
   المكتبة ونربطه بالمرشح وحده. نجاحه يعني مكتبة موجودة وقابلة للربط، وفشله
   يعني أنها هي الناقصة — لا مكتبة أخرى في سطر الربط. */
static bool link_probe(char *const *cc_prefix, int prefix_n,
                       char *const *cand, const char *probe_src) {
    char src[] = "/tmp/tibyan-linkprobe-XXXXXX";
    char bin[] = "/tmp/tibyan-linkprobe-bin-XXXXXX";
    int fd = mkstemp(src);
    int bfd = mkstemp(bin);
    bool ok = false;
    if (fd < 0 || bfd < 0) {
        if (fd >= 0) close(fd);
        if (bfd >= 0) close(bfd);
        return false;
    }
    close(bfd);
    size_t len = strlen(probe_src);
    bool wrote = write(fd, probe_src, len) == (ssize_t)len;
    close(fd);
    if (wrote) {
        char *argv[TBN_LINK_ARGV];
        int n = 0;
        for (int i = 0; i < prefix_n && n < 8; i++) argv[n++] = cc_prefix[i];
        argv[n++] = "-x"; argv[n++] = "c"; /* المصدر بلا امتداد .c */
        argv[n++] = "-o"; argv[n++] = bin;
        argv[n++] = src;
        for (int i = 0; cand[i] && n < TBN_LINK_ARGV - 1; i++) argv[n++] = cand[i];
        argv[n] = NULL;
        ok = run_cc_quiet(argv) == 0;
    }
    remove(src);
    remove(bin);
    return ok;
}
#endif

/* أول مرشح ينجح لبرنامج التحقق، وإلا NULL: مكتبة ناقصة على الجهاز.
   على ويندوز لا نُشغّل برنامج تحقق، فنكتفي بالمرشح الأول ونترك الحكم للمترجم. */
static char *const *link_resolve(const LinkLib *lib, char *const *cc_prefix,
                                 int prefix_n) {
#ifdef _WIN32
    (void)cc_prefix; (void)prefix_n;
    return lib->cands[0];
#else
    for (int i = 0; lib->cands[i]; i++)
        if (link_probe(cc_prefix, prefix_n, lib->cands[i], lib->probe))
            return lib->cands[i];
    return NULL;
#endif
}

/* سطر الربط كاملًا: أساسه ثم أعلام المكتبات المحلولة، ثم NULL. */
static int link_run(char *argv[], int base_n, const LinkFlags *lf) {
    int n = base_n;
    for (int i = 0; i < lf->n && n < TBN_LINK_ARGV - 1; i++) argv[n++] = lf->v[i];
    argv[n] = NULL;
    return run_cc_quiet(argv);
}

/* رسالة المكتبة الناقصة: مكتبة واحدة تسمّى وحدها، وأكثر من واحدة تُسمّى كلها،
   فلا يُنسب الفشل إلى مكتبة ليست السبب. */
static void print_missing_libs(const char *input, const LinkLib *const *missing,
                               int n) {
    if (n == 1) {
        fprintf(stderr,
                "خطأ في ملف «%s»، في السطر ١: مكتبة %s غير مثبتة أو غير قابلة للربط\n"
                "الإصلاح: ثبّتها %s\n",
                input, missing[0]->name, missing[0]->hint);
        return;
    }
    fprintf(stderr,
            "خطأ في ملف «%s»، في السطر ١: مكتبات غير مثبتة أو غير قابلة للربط:",
            input);
    for (int i = 0; i < n; i++)
        fprintf(stderr, "%s%s", i ? "، " : " ", missing[i]->name);
    fprintf(stderr, "\nالإصلاح:\n");
    for (int i = 0; i < n; i++)
        fprintf(stderr, "  %s: ثبّتها %s\n", missing[i]->name, missing[i]->hint);
}

static bool has_suffix(const char *s, const char *suf) {
    size_t a = strlen(s), b = strlen(suf);
    return a >= b && strcmp(s + a - b, suf) == 0;
}

/* عدد يكتبه المستخدم على سطر الأوامر: الأرقام العربية ٠١٢٣ مقبولة كما في
   اللغة نفسها، فلا يصير «tibyan bench prog.tbn ٣» تكرارًا واحدًا بصمت */
static int tbn_count_arg(const char *s) {
    char buf[32];
    size_t o = 0;
    for (const unsigned char *p = (const unsigned char *)s; *p && o + 1 < sizeof buf; p++) {
        if (p[0] == 0xD9 && p[1] >= 0xA0 && p[1] <= 0xA9) { /* ٠..٩ */
            buf[o++] = (char)('0' + (p[1] - 0xA0));
            p++;
        } else if (*p >= '0' && *p <= '9') {
            buf[o++] = (char)*p;
        }
    }
    buf[o] = 0;
    int v = atoi(buf);
    return v < 1 ? 1 : v;
}

static int compile_tbn(const char *input, const char *output,
                       const char *cc, const char *target, const char *emit_c) {
    tibyan_arena_begin();
    Program *prog = load_program(input);
    typecheck_program(prog);

    char cpath[1024];
    bool keep_c = emit_c != NULL;
    int cpath_len = keep_c
        ? snprintf(cpath, sizeof cpath, "%s", emit_c)
        : snprintf(cpath, sizeof cpath, "%s.tibyan-tmp.c", output);
    if (cpath_len < 0 || (size_t)cpath_len >= sizeof cpath) {
        fprintf(stderr, "خطأ: مسار ملف C أطول من الحد المسموح (%zu حرفًا)، من «%s»\nالإصلاح: قصّر مسار الملف أو اسم الناتج\n",
                sizeof cpath - 1, input);
        tibyan_arena_end();
        return 1;
    }
    /* نكتب ملف C إلى مسار مؤقت ثم ننقله بعد نجاح التوليد: لو انتهى
       التوليد بخطأ لا يبقى ملف C مقطوع مكان الملف المطلوب بـ--emit-c */
    char ctmp[1100];
    int ctmp_len = snprintf(ctmp, sizeof ctmp, "%s.part", cpath);
    if (ctmp_len < 0 || (size_t)ctmp_len >= sizeof ctmp) {
        fprintf(stderr, "خطأ: مسار ملف C أطول من الحد المسموح (%zu حرفًا)، من «%s»\nالإصلاح: قصّر مسار الملف أو اسم الناتج\n",
                sizeof ctmp - 1, input);
        tibyan_arena_end();
        return 1;
    }
    FILE *out = fopen(ctmp, "wb");
    if (!out) {
        fprintf(stderr, "خطأ: لا يمكن كتابة ملف C المؤقت «%s» من «%s»\nالإصلاح: تأكد من صلاحيات الكتابة في المجلد\n",
                ctmp, input);
        tibyan_arena_end();
        return 1;
    }
    codegen_program(prog, out);
    if (fclose(out) != 0 || rename(ctmp, cpath) != 0) {
        remove(ctmp);
        fprintf(stderr, "خطأ: تعذّر إتمام كتابة ملف C «%s» من «%s»\nالإصلاح: تأكد من صلاحيات الكتابة والمساحة في المجلد\n",
                cpath, input);
        tibyan_arena_end();
        return 1;
    }

    const char *compiler = cc;
    if (!compiler) compiler = getenv("TIBYAN_CC");
    bool windows = target && strcmp(target, "windows") == 0;
    char *argv[TBN_LINK_ARGV];
    int n = 0;
    if (windows && !compiler) {
        /* Prefer zig cc cross-compiler, fall back to mingw. */
        argv[n++] = "zig"; argv[n++] = "cc";
        argv[n++] = "-target"; argv[n++] = "x86_64-windows-gnu";
    } else if (compiler) {
        /* مترجم بوسائط، مثال TIBYAN_CC="cc -fsanitize=address,undefined" */
        static char ccbuf[512];
        snprintf(ccbuf, sizeof ccbuf, "%s", compiler);
        for (char *tok = strtok(ccbuf, " \t"); tok && n < 8;
             tok = strtok(NULL, " \t"))
            argv[n++] = tok;
        if (windows && strstr(compiler, "zig")) {
            argv[n++] = "cc"; argv[n++] = "-target"; argv[n++] = "x86_64-windows-gnu";
        }
    } else {
        argv[n++] = "cc";
    }
    int cc_n = n; /* أعلام المترجم وحدها: تُعاد كما هي لبرنامج التحقق */
    argv[n++] = "-std=c11";
    argv[n++] = "-Wall"; argv[n++] = "-Wextra"; argv[n++] = "-Werror";
    /* حاول/التقط يُبنى على setjmp/longjmp، وgcc يحذّر أن أي متغير محلي
       يُعدَّل بينهما قد يُستعاد. المتغيرات العددية نعلنها volatile في
       توليد الكود، وما يبقى تحذيرًا زائفًا عن مؤقتات لا تعيش عبر القفزة،
       فنكتمه هنا بدل أن يمنع بناء برنامج سليم. */
    argv[n++] = "-Wno-clobbered";
    argv[n++] = "-O2";
    if (windows) argv[n++] = "-s"; /* بلا PDB: أنظف وأصغر */
    argv[n++] = "-o"; argv[n++] = (char *)output;
    argv[n++] = cpath;
    argv[n++] = "-lm";
#ifdef _WIN32
    argv[n++] = "-lws2_32";
#else
    if (windows) argv[n++] = "-lws2_32";
#endif
    /* أعلام المكتبات تُضاف بعد وحدات البرنامج دائمًا: الرابط يحلّ رموز
       الوحدة من المكتبات التي تليها في السطر، فلا يصحّ تقديمها عليها. */
    int base_n = n;

    /* المرشح المفضّل لكل مكتبة: محاولة واحدة في الحالة الشائعة، بلا ثمن.
       قاعدة: ربط SQLite الجاهزة في النظام، وبلا حزمة تطوير إن وُجد الرابط المشترك. */
    LinkFlags used = {0};
    if (tbn_needs_sqlite) link_add_set(&used, LK_SQLITE.cands[0]);
    /* خيوط: pthread جزء من libc في لينكس وماك، والوسيط يفعّل تعريفاتها */
    if (tbn_needs_threads) link_add(&used, "-pthread");
    /* تعرف_النص: libtesseract بلا حزمة تطوير */
    if (tbn_needs_tesseract) link_add_set(&used, LK_TESS.cands[0]);
    /* شبكة: TLS عبر OpenSSL الجاهزة في النظام */
    if (tbn_needs_ssl && !windows) link_add_set(&used, LK_SSL.cands[0]);
    /* zlib في آخر القائمة: مكتبات أخرى قد تعتمد عليها. بي_دي_إف و صور و
       تعرف_النص تحتاجها لفكّ PNG، والشبكة تحتاجها لفكّ gzip. */
    bool zlib_from_ssl = tbn_needs_ssl && !windows && !tbn_needs_zlib;
    if (tbn_needs_zlib || zlib_from_ssl) link_add_set(&used, LK_ZLIB.cands[0]);

    int rc = link_run(argv, base_n, &used);
    /* نسخة من خطأ أول محاولة: التحقق التالي يمرّ على المترجم فيمحو cc_err */
    char link_err[sizeof cc_err];
    memcpy(link_err, cc_err, sizeof link_err);
    bool cc_gone = cc_missing;
    const LinkLib *missing[4];
    int nmissing = 0;

    if (rc != 0 && !cc_gone) {
        /* فشل الربط. نحلّ أعلام كل مكتبة وحدها ببرنامج تحقق مستقل: نعرف أي
           مكتبة ناقصة بالضبط، ونصحّح العلم الخاطئ (اسم مشترك مقابل رابط
           تطوير) بلا أن تمسّ تجربةُ مكتبةٍ علمَ مكتبة أخرى. */
        char *const *sqlite_ok = NULL;
        char *const *tess_ok = NULL;
        char *const *ssl_ok = NULL;
        char *const *zlib_ok = NULL;
        bool no_tls = false;
        if (tbn_needs_sqlite) {
            sqlite_ok = link_resolve(&LK_SQLITE, argv, cc_n);
            if (!sqlite_ok) missing[nmissing++] = &LK_SQLITE;
        }
        if (tbn_needs_tesseract) {
            tess_ok = link_resolve(&LK_TESS, argv, cc_n);
            if (!tess_ok) missing[nmissing++] = &LK_TESS;
        }
        if (tbn_needs_ssl && !windows) {
            ssl_ok = link_resolve(&LK_SSL, argv, cc_n);
            /* بلا OpenSSL: نبني بلا TLS، وhttps يشرح السبب وقت التشغيل */
            if (!ssl_ok) no_tls = true;
        }
        if ((tbn_needs_zlib || zlib_from_ssl) && !no_tls) {
            zlib_ok = link_resolve(&LK_ZLIB, argv, cc_n);
            if (!zlib_ok) {
                /* gzip في الشبكة يحتاج zlib: بلا zlib لا TLS أيضًا */
                if (tbn_needs_zlib) missing[nmissing++] = &LK_ZLIB;
                else no_tls = true;
            }
        }
        if (nmissing == 0) {
            LinkFlags fixed = {0};
            if (no_tls) {
                link_add(&fixed, "-DTBN_NO_TLS");
                if (!tbn_needs_zlib) link_add(&fixed, "-DTBN_NO_ZLIB");
            }
            if (sqlite_ok) link_add_set(&fixed, sqlite_ok);
            if (tbn_needs_threads) link_add(&fixed, "-pthread");
            if (tess_ok) link_add_set(&fixed, tess_ok);
            if (ssl_ok) link_add_set(&fixed, ssl_ok);
            if (zlib_ok) link_add_set(&fixed, zlib_ok);
            /* لا نعيد محاولة مطابقة لما فشل للتوّ */
            if (!link_same(&fixed, &used)) rc = link_run(argv, base_n, &fixed);
        }
    }
    if (!keep_c) remove(cpath);
    tibyan_arena_end(); /* تحرير كل ذاكرة الترجمة */
    if (rc != 0) {
        /* خطأ أدوات بناء لا خطأ في الكود: لا ننسبه إلى سطر في ملف المصدر */
        if (!cc_err[0]) memcpy(cc_err, link_err, sizeof cc_err);
        if (windows)
            fprintf(stderr, "خطأ في بناء الملف التنفيذي من «%s»: فشل مترجم C لبناء نسخة Windows\nالإصلاح: ثبّت zig أو mingw-w64 أو مرّر --cc بمترجم مناسب\n", input);
        else if (nmissing > 0)
            print_missing_libs(input, missing, nmissing);
        else if (cc_gone)
            fprintf(stderr, "خطأ في بناء الملف التنفيذي من «%s»: مترجم C غير موجود\nالإصلاح: ثبّت cc أو gcc أو clang، أو مرّر --cc بمترجم موجود\n", input);
        else
            fprintf(stderr, "خطأ في بناء الملف التنفيذي من «%s»: مترجم C رفض بناء C المولّد\nالإصلاح: اقرأ ما قاله المترجم تحت، أو احفظ C المولّد بـ--emit-c وأرسله مع البلاغ\n", input);
        if (!windows && !cc_gone && nmissing == 0) print_cc_err();
        return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    if (argc < 2 || strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0) {
        usage();
        return argc < 2 ? 1 : 0;
    }
    if (strcmp(argv[1], "--version") == 0) {
        puts("تبيان " TIBYAN_VERSION);
        return 0;
    }
    if (strcmp(argv[1], "lsp") == 0) return lsp_run();
    if (strcmp(argv[1], "fmt") == 0) return tool_fmt(argc - 2, argv + 2);
    if (strcmp(argv[1], "doc") == 0) return tool_doc(argc - 2, argv + 2);
    if (strcmp(argv[1], "watch") == 0)
        return tool_watch(argc - 2, argv + 2, argv[0]);
    if (strcmp(argv[1], "repl") == 0)
        return tool_repl(argc - 2, argv + 2, argv[0]);
    if (strcmp(argv[1], "edit") == 0) {
        if (argc < 3) { usage(); return 1; }
        return editor_run(argv[2], argv[0]);
    }
    if (strcmp(argv[1], "init") == 0 || strcmp(argv[1], "add") == 0 ||
        strcmp(argv[1], "update") == 0 || strcmp(argv[1], "remove") == 0 ||
        strcmp(argv[1], "list") == 0 || strcmp(argv[1], "search") == 0 ||
        strcmp(argv[1], "vendor") == 0 ||
        strcmp(argv[1], "check-license") == 0)
        return tool_pkg(argv[1], argc - 2, argv + 2, argv[0]);
    if (strcmp(argv[1], "check") == 0) {
        /* بلا ملف (أو --licenses): فحص بيان الحزم والتراخيص دون شبكة؛
           بملف .tbn: فحص الصياغة والأنواع كما كان. */
        if (argc < 3 || strcmp(argv[2], "--licenses") == 0)
            return tool_pkg("check", 0, argv + 2, argv[0]);
        tibyan_arena_begin();
        Program *prog = load_program(argv[2]);
        typecheck_program(prog);
        tibyan_arena_end();
        /* check بوابة صحة لا بوابة شكل: ما يترجم ويصحّ أنواعه سليم حتى لو
           كان المنسّق سيغيّره، لأن المنسّق له بوابته «fmt --check». وإلا رفض
           check ملفًا يقبله run (فاصلة لاتينية، اعرض(س)) فتناقض الأمران. */
        printf("سليم: %s\n", argv[2]);
        fflush(stdout); /* الحكم أولًا، ثم التنبيه، حتى مع إعادة توجيه المخرجات */
        tool_fmt_check_report(argv[2]);
        return 0;
    }
    if (strcmp(argv[1], "bench") == 0) {
        if (argc < 3) { usage(); return 1; }
        int times = argc > 3 ? tbn_count_arg(argv[3]) : 5;
        if (times < 1) times = 1;
        char tmpbin[1024];
#ifdef _WIN32
        snprintf(tmpbin, sizeof tmpbin, "tibyan-bench-tmp.exe");
#else
        snprintf(tmpbin, sizeof tmpbin, "/tmp/tibyan-bench-%ld", (long)getpid());
#endif
        if (compile_tbn(argv[2], tmpbin, NULL, NULL, NULL) != 0) return 1;
        double best = 1e30;
        for (int i = 0; i < times; i++) {
            char *ra[] = {tmpbin, NULL};
#ifdef _WIN32
            DWORD t0 = GetTickCount();
            int rc = run_argv(ra);
            double dt = (GetTickCount() - t0) / 1000.0;
#else
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            int rc = run_argv(ra);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double dt = (t1.tv_sec - t0.tv_sec) +
                        (t1.tv_nsec - t0.tv_nsec) / 1e9;
#endif
            if (rc != 0) { remove(tmpbin); return rc < 0 ? 1 : rc; }
            if (dt < best) best = dt;
        }
        remove(tmpbin);
        {
            char msg[256];
            snprintf(msg, sizeof msg, "تبيان: %.3f ثانية (أفضل من %d)", best, times);
            arabicize_digits(msg);
            puts(msg);
        }
        /* مقارنة اختيارية مع نسخة C مجاورة بنفس الاسم */
        char cfile[1024];
        int cfile_len = snprintf(cfile, sizeof cfile, "%s", argv[2]);
        char *dot = cfile_len >= 0 && (size_t)cfile_len < sizeof cfile
                        ? strrchr(cfile, '.') : NULL;
        if (dot) snprintf(dot, sizeof cfile - (size_t)(dot - cfile), ".c");
        FILE *cf = fopen(cfile, "rb");
        if (cf) {
            fclose(cf);
            char cbin[1100];
            snprintf(cbin, sizeof cbin, "%s-bench", tmpbin);
            char *ca[] = {"cc", "-std=c11", "-O2", "-o", cbin, cfile, "-lm", NULL};
            if (run_argv(ca) == 0) {
                double cbest = 1e30;
                for (int i = 0; i < times; i++) {
                    char *ra[] = {cbin, NULL};
#ifdef _WIN32
                    DWORD t0 = GetTickCount();
                    run_argv(ra);
                    double dt = (GetTickCount() - t0) / 1000.0;
#else
                    struct timespec t0, t1;
                    clock_gettime(CLOCK_MONOTONIC, &t0);
                    run_argv(ra);
                    clock_gettime(CLOCK_MONOTONIC, &t1);
                    double dt = (t1.tv_sec - t0.tv_sec) +
                                (t1.tv_nsec - t0.tv_nsec) / 1e9;
#endif
                    if (dt < cbest) cbest = dt;
                }
                remove(cbin);
                double ratio = cbest > 0 ? best / cbest : 0;
                {
                    char msg[256];
                    snprintf(msg, sizeof msg, "C: %.3f ثانية — النسبة %.2fx", cbest, ratio);
                    arabicize_digits(msg);
                    puts(msg);
                }
                if (ratio <= 5.0)
                    puts("الحكم: ابقَ على تبيان (ضمن ٢-٥x)");
                else if (ratio > 10.0)
                    puts("الحكم: نواة/ربط C لهذا الجزء فقط (>١٠x)");
                else
                    puts("الحكم: راجع — بين ٥x و١٠x، حسّن تبيان أولًا");
            }
        } else {
            puts("لا نسخة C مجاورة للمقارنة — الافتراضي: تبيان");
        }
        return 0;
    }
    if (strcmp(argv[1], "test") == 0)
        return tool_test(argc - 2, argv + 2, argv[0]);
    if (strcmp(argv[1], "build") != 0 && strcmp(argv[1], "run") != 0) {
        fprintf(stderr, "خطأ: أمر غير معروف: %s\nالإصلاح: استخدم build أو run أو edit أو check أو bench أو fmt أو doc أو watch أو repl أو lsp أو test أو init أو add أو update أو remove أو list أو search أو vendor أو check-license\n", argv[1]);
        usage();
        return 1;
    }
    bool is_run = strcmp(argv[1], "run") == 0;
    const char *input = NULL, *output = NULL, *cc = NULL, *target = NULL, *emit_c = NULL;
    /* وسائط البرنامج في run: كل ما بعد اسم الملف، كما في python س.py أ ب.
       خيارات المترجم تُكتب قبل الملف، و`--` يقلب السطر بين المنطقتين:
       قبل الملف يُنهي الخيارات (فيُقرأ التالي اسم ملف)، وبعده يعيد بقية
       السطر لخيارات المترجم. */
    char **prog_args = NULL;
    int prog_argc = 0;
    if (is_run) {
        enum { RS_OPTS, RS_FILE, RS_ARGS } rs = RS_OPTS;
        prog_args = calloc((size_t)argc + 1, sizeof *prog_args);
        if (!prog_args) { fprintf(stderr, "خطأ: نفدت الذاكرة\n"); return 1; }
        for (int i = 2; i < argc; i++) {
            const char *a = argv[i];
            if (rs == RS_ARGS) {
                if (strcmp(a, "--") == 0) rs = RS_OPTS;
                else prog_args[prog_argc++] = argv[i];
                continue;
            }
            if (strcmp(a, "--") == 0) {
                if (rs == RS_OPTS) { rs = RS_FILE; continue; }
                fprintf(stderr, "خطأ: -- بلا اسم ملف بعده\nالإصلاح: اكتب: tibyan run -- ملف.tbn\n");
                free(prog_args);
                return 1;
            }
            if (rs == RS_OPTS) {
                if (strcmp(a, "--cc") == 0 && i + 1 < argc) { cc = argv[++i]; continue; }
                if (strcmp(a, "--target") == 0 && i + 1 < argc) { target = argv[++i]; continue; }
                if (strcmp(a, "--emit-c") == 0 && i + 1 < argc) { emit_c = argv[++i]; continue; }
                if (a[0] == '-' && a[1]) {
                    fprintf(stderr, "خطأ: خيار غير معروف: %s\nالإصلاح: راجع tibyan --help؛ ووسائط البرنامج تُكتب بعد اسم الملف\n", a);
                    free(prog_args);
                    return 1;
                }
            }
            input = a;
            rs = RS_ARGS;
        }
        prog_args[prog_argc] = NULL;
    } else {
        for (int i = 2; i < argc; i++) {
            if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) output = argv[++i];
            else if (strcmp(argv[i], "--cc") == 0 && i + 1 < argc) cc = argv[++i];
            else if (strcmp(argv[i], "--target") == 0 && i + 1 < argc) target = argv[++i];
            else if (strcmp(argv[i], "--emit-c") == 0 && i + 1 < argc) emit_c = argv[++i];
            else if (argv[i][0] != '-' && !input) input = argv[i];
            else {
                fprintf(stderr, "خطأ: خيار غير معروف: %s\nالإصلاح: راجع tibyan --help\n", argv[i]);
                return 1;
            }
        }
    }
    if (!input) { free(prog_args); usage(); return 1; }
    if (!has_suffix(input, ".tbn"))
        fprintf(stderr, "تنبيه: يُفضّل أن ينتهي ملف تبيان بـ .tbn\n");
    if (is_run) {
        char tmpbin[1024];
#ifdef _WIN32
        snprintf(tmpbin, sizeof tmpbin, "tibyan-run-tmp.exe");
#else
        snprintf(tmpbin, sizeof tmpbin, "/tmp/tibyan-run-%ld", (long)getpid());
#endif
        int rc = compile_tbn(input, tmpbin, cc, NULL, emit_c);
        if (rc != 0) { free(prog_args); return rc; }
        char **run_arr = calloc((size_t)prog_argc + 2, sizeof *run_arr);
        if (!run_arr) { remove(tmpbin); free(prog_args); return 1; }
        run_arr[0] = tmpbin;
        for (int i = 0; i < prog_argc; i++) run_arr[i + 1] = prog_args[i];
        rc = run_argv(run_arr);
        free(run_arr);
        free(prog_args);
        remove(tmpbin);
        return rc < 0 ? 1 : rc;
    }
    if (!output) {
        /* default: input basename without .tbn (+ .exe for windows) */
        static char def[1024];
        bool windows = target && strcmp(target, "windows") == 0;
        int def_len = snprintf(def, sizeof def, "%s", input);
        if (def_len < 0 || (size_t)def_len >= sizeof def) {
            fprintf(stderr, "خطأ في ملف «%s»، في السطر ١: المسار أطول من الحد المسموح (%zu حرفًا)\nالإصلاح: قصّر مسار الملف أو مرّر -o باسم أقصر\n",
                    input, sizeof def - 1);
            return 1;
        }
        char *dot = strrchr(def, '.');
        if (dot && strcmp(dot, ".tbn") == 0) *dot = 0;
        if (windows) {
            size_t base = strlen(def);
            if (base + 5 > sizeof def) {
                fprintf(stderr, "خطأ في ملف «%s»، في السطر ١: المسار أطول من الحد المسموح\nالإصلاح: مرّر -o باسم أقصر\n",
                        input);
                return 1;
            }
            memcpy(def + base, ".exe", 5);
        }
        output = def;
    }
    return compile_tbn(input, output, cc, target, emit_c);
}
