/* بلاي جراوند تبيان: خادم HTTP محلي صغير يشغّل المترجم الحقيقي.
   مقابس فقط، بلا مكتبات خارجية. يخدم صفحة واحدة، ويستقبل الكود على
   /run و/check ويُرجع ما طبعه البرنامج وما قاله المترجم كما هو. */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdbool.h>

static char *b64_encode(const unsigned char *d, size_t n);

#define MAX_BODY (512 * 1024)
#define PORT_DEFAULT 8787

static const char *g_root = ".";
static const char *g_tibyan = "./tibyan";
static char g_tibyan_abs[PATH_MAX * 2];   /* مسار مطلق: التشغيل يحدث داخل مجلد مؤقت */
static const char *g_key = NULL;   /* مفتاح اختياري: حين يُضبط، لا يعمل إلا به */
static int g_public = 0;           /* الاستماع على كل العناوين، للاستضافة */

/* ---------- مخزن نصّي متنامٍ ---------- */

typedef struct { char *p; size_t n, cap; } Buf;

static void buf_need(Buf *b, size_t extra) {
    if (b->n + extra + 1 <= b->cap) return;
    size_t cap = b->cap ? b->cap : 4096;
    while (cap < b->n + extra + 1) cap *= 2;
    char *np = realloc(b->p, cap);
    if (!np) { fprintf(stderr, "نفدت الذاكرة\n"); exit(1); }
    b->p = np; b->cap = cap;
}
static void buf_add(Buf *b, const char *s, size_t n) {
    buf_need(b, n);
    memcpy(b->p + b->n, s, n);
    b->n += n; b->p[b->n] = 0;
}
static void buf_puts(Buf *b, const char *s) { buf_add(b, s, strlen(s)); }
static void buf_printf(Buf *b, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    char tmp[1024];
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0) buf_add(b, tmp, (size_t)n < sizeof tmp ? (size_t)n : sizeof tmp - 1);
}
static void json_escape(Buf *b, const char *s) {
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        switch (*p) {
        case '"': buf_puts(b, "\\\""); break;
        case '\\': buf_puts(b, "\\\\"); break;
        case '\n': buf_puts(b, "\\n"); break;
        case '\r': buf_puts(b, "\\r"); break;
        case '\t': buf_puts(b, "\\t"); break;
        default:
            if (*p < 0x20) buf_printf(b, "\\u%04x", *p);
            else buf_add(b, (const char *)p, 1);
        }
    }
}

static char *read_all(const char *path, size_t *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long n = ftell(f);
    if (n < 0) { fclose(f); return NULL; }
    rewind(f);
    char *buf = malloc((size_t)n + 1);
    if (!buf) { fclose(f); return NULL; }
    size_t got = fread(buf, 1, (size_t)n, f);
    fclose(f);
    buf[got] = 0;
    if (len) *len = got;
    return buf;
}

/* ---------- تشغيل المترجم ---------- */

/* الكود يُكتب في ملف مؤقت باسم من عندنا، ولا يمرّ على الصدفة أبدًا. */
static int run_tibyan(const char *code, const char *mode, char **out_o, char **out_e, char **out_files) {
    char dir[] = "/tmp/tibyan-pg-XXXXXX";
    if (!mkdtemp(dir)) { *out_o = strdup(""); *out_e = strdup(""); return -1; }
    char src[300], so[300], se[300];
    snprintf(src, sizeof src, "%s/main.tbn", dir);
    snprintf(so, sizeof so, "%s/out.txt", dir);
    snprintf(se, sizeof se, "%s/err.txt", dir);
    FILE *f = fopen(src, "wb");
    if (!f) { *out_o = strdup(""); *out_e = strdup(""); return -1; }
    fwrite(code, 1, strlen(code), f);
    fclose(f);

    /* أمثلة الإخوة: ننسخ ملفات examples/ إلى المجلد المؤقت حتى يعمل
       «استورد» بين الأمثلة. الملف الرئيسي لا يُنسخ فوق كود المستخدم. */
    char exdir[512];
    snprintf(exdir, sizeof exdir, "%s/examples", g_root);
    DIR *ed = opendir(exdir);
    if (ed) {
        struct dirent *de;
        while ((de = readdir(ed))) {
            size_t ln = strlen(de->d_name);
            if (ln < 5 || strcmp(de->d_name + ln - 4, ".tbn") != 0) continue;
            if (!strcmp(de->d_name, "main.tbn")) continue;
            char from[900], to[900];
            snprintf(from, sizeof from, "%s/%s", exdir, de->d_name);
            snprintf(to, sizeof to, "%s/%s", dir, de->d_name);
            FILE *fi = fopen(from, "rb");
            if (!fi) continue;
            FILE *fo = fopen(to, "wb");
            if (fo) {
                char buf2[4096];
                size_t r2;
                while ((r2 = fread(buf2, 1, sizeof buf2, fi)) > 0) fwrite(buf2, 1, r2, fo);
                fclose(fo);
            }
            fclose(fi);
        }
        closedir(ed);
    }

    /* نشتغل داخل المجلد المؤقت: الملفات التي يكتبها البرنامج تُولد هنا
       فلا تلوّث مجلد المستودع، ونستطيع عرضها بعد التشغيل */
    char cmd[PATH_MAX * 2 + 256];
    snprintf(cmd, sizeof cmd, "cd '%s' && '%s' %s 'main.tbn' > 'out.txt' 2> 'err.txt'",
             dir, g_tibyan_abs[0] ? g_tibyan_abs : g_tibyan, mode);
    int rc = system(cmd);
    int status = (rc >= 0 && WIFEXITED(rc)) ? WEXITSTATUS(rc) : -1;
    *out_o = read_all(so, NULL); if (!*out_o) *out_o = strdup("");
    *out_e = read_all(se, NULL); if (!*out_e) *out_e = strdup("");
    /* نخفي مسار الملف المؤقت: الرسالة تعنيه بـ main.tbn */
    {
        char pref[320];
        snprintf(pref, sizeof pref, "%s/", dir);
        size_t pl = strlen(pref);
        for (int which = 0; which < 2; which++) {
            char *r = which ? *out_e : *out_o, *w = r;
            while (*r) {
                if (strncmp(r, pref, pl) == 0) { r += pl; continue; }
                *w++ = *r++;
            }
            *w = 0;
        }
    }
    /* الملفات التي أنشأها البرنامج: نقرأ صفحات HTML لنعرضها في الصفحة */
    {
        Buf fj = {0};
        buf_puts(&fj, "[");
        int firstf = 1;
        DIR *gd = opendir(dir);
        if (gd) {
            struct dirent *de;
            while ((de = readdir(gd))) {
                size_t ln = strlen(de->d_name);
                bool is_html = ln >= 6 && strcmp(de->d_name + ln - 5, ".html") == 0;
                bool is_png = ln >= 5 && strcmp(de->d_name + ln - 4, ".png") == 0;
                if (!is_html && !is_png) continue;
                char gp[900];
                snprintf(gp, sizeof gp, "%s/%s", dir, de->d_name);
                size_t glen = 0;
                char *gc = read_all(gp, &glen);
                if (!gc) continue;
                if (is_png) {
                    if (glen > 4000000) { free(gc); unlink(gp); continue; }
                    char *b64 = b64_encode((const unsigned char *)gc, glen);
                    free(gc);
                    if (!b64) { unlink(gp); continue; }
                    buf_puts(&fj, firstf ? "{\"name\":\"" : ",{\"name\":\"");
                    json_escape(&fj, de->d_name);
                    buf_puts(&fj, "\",\"html\":\"<html dir='rtl'><body style='margin:0;background:#fff;display:flex;align-items:center;justify-content:center'><img style='max-width:100%;image-rendering:pixelated' src='data:image/png;base64,");
                    buf_puts(&fj, b64);
                    buf_puts(&fj, "'></body></html>\"}");
                    free(b64);
                    firstf = 0;
                    unlink(gp);
                    continue;
                }
                if (glen > 400000) { free(gc); unlink(gp); continue; }
                buf_puts(&fj, firstf ? "{\"name\":\"" : ",{\"name\":\"");
                json_escape(&fj, de->d_name);
                buf_puts(&fj, "\",\"html\":\"");
                json_escape(&fj, gc);
                buf_puts(&fj, "\"}");
                free(gc);
                firstf = 0;
                unlink(gp);
            }
            closedir(gd);
        }
        buf_puts(&fj, "]");
        *out_files = fj.p ? fj.p : strdup("[]");
    }
    unlink(src); unlink(so); unlink(se);
    /* تنظيف نسخ الأمثلة قبل حذف المجلد */
    {
        char exdir2[512];
        snprintf(exdir2, sizeof exdir2, "%s/examples", g_root);
        DIR *ed2 = opendir(exdir2);
        if (ed2) {
            struct dirent *de;
            while ((de = readdir(ed2))) {
                size_t ln = strlen(de->d_name);
                if (ln < 5 || strcmp(de->d_name + ln - 4, ".tbn") != 0) continue;
                if (!strcmp(de->d_name, "main.tbn")) continue;
                char p2[900];
                snprintf(p2, sizeof p2, "%s/%s", dir, de->d_name);
                unlink(p2);
            }
            closedir(ed2);
        }
    }
    rmdir(dir);
    return status;
}

/* ---------- الردود ---------- */

static void send_all(int fd, const char *d, size_t n) {
    while (n) {
        ssize_t w = write(fd, d, n);
        if (w <= 0) return;
        d += w; n -= (size_t)w;
    }
}
static void respond(int fd, int code, const char *ctype, const char *body, size_t len) {
    char head[400];
    int h = snprintf(head, sizeof head,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Cache-Control: no-store\r\nConnection: close\r\n\r\n",
        code, code == 200 ? "OK" : "Error", ctype, len);
    send_all(fd, head, (size_t)h);
    send_all(fd, body, len);
}
static void respond_text(int fd, int code, const char *msg) {
    respond(fd, code, "text/plain; charset=utf-8", msg, strlen(msg));
}

/* ترميز base64: نعرض صور PNG التي يرسمها البرنامج داخل المعاينة */
static char *b64_encode(const unsigned char *d, size_t n) {
    static const char *T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t olen = ((n + 2) / 3) * 4;
    char *out = (char *)malloc(olen + 1);
    if (!out) return NULL;
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = d[i] << 16;
        if (i + 1 < n) v |= d[i + 1] << 8;
        if (i + 2 < n) v |= d[i + 2];
        out[o++] = T[(v >> 18) & 63];
        out[o++] = T[(v >> 12) & 63];
        out[o++] = (i + 1 < n) ? T[(v >> 6) & 63] : '=';
        out[o++] = (i + 2 < n) ? T[v & 63] : '=';
    }
    out[o] = 0;
    return out;
}

static void serve_file(int fd, const char *rel, const char *ctype) {
    char path[512];
    snprintf(path, sizeof path, "%s/%s", g_root, rel);
    size_t len = 0;
    char *data = read_all(path, &len);
    if (!data) { respond_text(fd, 404, "الملف غير موجود"); return; }
    respond(fd, 200, ctype, data, len);
    free(data);
}

/* ترتيب القائمة: أمثلة التعلّم أولًا بأرقامها، ثم الباقي أبجديًا */
static int cmp_example(const void *a, const void *b) {
    const char *x = *(const char *const *)a;
    const char *y = *(const char *const *)b;
    int lx = strncmp(x, "تعلم", strlen("تعلم")) == 0;
    int ly = strncmp(y, "تعلم", strlen("تعلم")) == 0;
    if (lx != ly) return ly - lx;
    return strcmp(x, y);
}

static void serve_examples(int fd) {
    char dirpath[512];
    snprintf(dirpath, sizeof dirpath, "%s/examples", g_root);
    DIR *d = opendir(dirpath);
    char *names[512];
    size_t nnames = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            size_t n = strlen(e->d_name);
            if (n < 5 || strcmp(e->d_name + n - 4, ".tbn") != 0) continue;
            if (nnames < sizeof names / sizeof names[0]) names[nnames++] = strdup(e->d_name);
        }
        closedir(d);
    }
    qsort(names, nnames, sizeof names[0], cmp_example);
    Buf b = {0};
    buf_puts(&b, "[");
    int first = 1;
    for (size_t i = 0; i < nnames; i++) {
        char path[700];
        snprintf(path, sizeof path, "%s/%s", dirpath, names[i]);
        size_t clen = 0;
        char *code = read_all(path, &clen);
        if (code) {
            buf_puts(&b, first ? "{\"name\":\"" : ",{\"name\":\"");
            json_escape(&b, names[i]);
            buf_puts(&b, "\",\"code\":\"");
            json_escape(&b, code);
            buf_puts(&b, "\"}");
            free(code);
            first = 0;
        }
        free(names[i]);
    }
    buf_puts(&b, "]");
    respond(fd, 200, "application/json; charset=utf-8", b.p ? b.p : "[]", b.n);
    free(b.p);
}

/* المفتاح يأتي في الاستعلام: /run?k=... */
static int key_ok(const char *path) {
    if (!g_key) return 1;
    const char *q = strstr(path, "?k=");
    if (!q) return 0;
    q += 3;
    size_t n = strlen(g_key);
    return strncmp(q, g_key, n) == 0 && (q[n] == 0 || q[n] == '&');
}

static const char *find_header(const char *buf, const char *name, size_t *val) {
    size_t nl = strlen(name);
    for (const char *p = buf; *p; p++) {
        int match = 1;
        for (size_t i = 0; i < nl; i++)
            if (tolower((unsigned char)p[i]) != tolower((unsigned char)name[i])) { match = 0; break; }
        if (match && p[nl] == ':') {
            *val = (size_t)atol(p + nl + 1);
            return p;
        }
    }
    return NULL;
}

int main(int argc, char **argv) {
    int port = PORT_DEFAULT;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--root") && i + 1 < argc) g_root = argv[++i];
        else if (!strcmp(argv[i], "--tibyan") && i + 1 < argc) g_tibyan = argv[++i];
        else if (!strcmp(argv[i], "--key") && i + 1 < argc) g_key = argv[++i];
        else if (!strcmp(argv[i], "--key-env") && i + 1 < argc) g_key = getenv(argv[++i]);
        else if (!strcmp(argv[i], "--public")) g_public = 1;
        else if (!strcmp(argv[i], "--port-env") && i + 1 < argc) {
            const char *v = getenv(argv[++i]);
            if (v) port = atoi(v);
        }
    }
    signal(SIGPIPE, SIG_IGN);

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    if (srv < 0) { perror("socket"); return 1; }
    int one = 1;
    setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    /* محلي افتراضيًا. الاستضافة تحتاج --public، ولا تُقبل بلا مفتاح:
       الصفحة تنفّذ ما يُلصق فيها، فلا تُترك مفتوحة للعالم. */
    /* مسار مطلق بلا realpath: realpath غير معلنة تحت _POSIX_C_SOURCE وحدها */
    {
        char cwd[PATH_MAX];
        const char *base = g_tibyan;
        size_t bl = strlen(base);
        if (base[0] != '/' && getcwd(cwd, sizeof cwd)) {
            size_t cl = strlen(cwd);
            if (cl + 1 + bl + 1 < sizeof g_tibyan_abs) {
                memcpy(g_tibyan_abs, cwd, cl);
                g_tibyan_abs[cl] = '/';
                memcpy(g_tibyan_abs + cl + 1, base, bl + 1);
            }
        } else if (bl + 1 < sizeof g_tibyan_abs) {
            memcpy(g_tibyan_abs, base, bl + 1);
        }
    }
    if (g_public && !g_key) {
        fprintf(stderr, "رفض: --public يحتاج مفتاحًا (--key أو --key-env)\n");
        return 1;
    }
    addr.sin_addr.s_addr = g_public ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) < 0) { perror("bind"); return 1; }
    if (listen(srv, 16) < 0) { perror("listen"); return 1; }

    printf("بلاي جراوند تبيان: http://127.0.0.1:%d\n", port);
    printf("للإيقاف: Ctrl+C\n");
    fflush(stdout);

    char *buf = malloc(MAX_BODY + 16384);
    if (!buf) return 1;

    for (;;) {
        int fd = accept(srv, NULL, NULL);
        if (fd < 0) continue;
        size_t got = 0, need = 0;
        int have_headers = 0;
        for (;;) {
            ssize_t r = read(fd, buf + got, MAX_BODY + 16384 - 1 - got);
            if (r <= 0) break;
            got += (size_t)r;
            buf[got] = 0;
            if (!have_headers) {
                char *hdr_end = strstr(buf, "\r\n\r\n");
                if (hdr_end) {
                    have_headers = 1;
                    find_header(buf, "Content-Length", &need);
                    size_t have = got - (size_t)(hdr_end + 4 - buf);
                    if (have >= need) break;
                }
            } else if (got >= need + (size_t)(strstr(buf, "\r\n\r\n") + 4 - buf)) break;
        }
        if (got == 0) { close(fd); continue; }

        char method[8] = {0}, target[512] = {0}, path[512] = {0};
        sscanf(buf, "%7s %511s", method, target);
        snprintf(path, sizeof path, "%s", target);
        char *body = strstr(buf, "\r\n\r\n");
        body = body ? body + 4 : buf + got;

        char *qmark = strchr(path, '?');
        if (qmark) *qmark = 0;   /* المسار وحده للتوجيه */

        /* فحص صحة الخدمة: قبل المفتاح، حتى تستطيع منصات الاستضافة قراءته */
        if (!strcmp(path, "/health")) {
            respond_text(fd, 200, "ok");
            close(fd);
            continue;
        }

        if (!key_ok(target)) {
            respond_text(fd, 403, "مفتاح غير صحيح");
            close(fd);
            continue;
        }

        if (!strcmp(method, "GET") && !strcmp(path, "/")) {
            serve_file(fd, "playground/index.html", "text/html; charset=utf-8");
        } else if (!strcmp(method, "GET") && !strcmp(path, "/words.json")) {
            serve_file(fd, "playground/words.json", "application/json; charset=utf-8");
        } else if (!strcmp(method, "GET") && !strcmp(path, "/examples")) {
            serve_examples(fd);
        } else if (!strcmp(method, "POST") &&
                   (!strncmp(path, "/run", 4) || !strncmp(path, "/check", 6) ||
                    !strncmp(path, "/fmt", 4))) {
            const char *mode = !strncmp(path, "/check", 6) ? "check"
                             : !strncmp(path, "/fmt", 4)   ? "fmt --stdout"
                                                           : "run";
            char *o = NULL, *e = NULL, *files = NULL;
            int rc = run_tibyan(body, mode, &o, &e, &files);
            Buf b = {0};
            buf_printf(&b, "{\"code\":%d,\"stdout\":\"", rc);
            json_escape(&b, o);
            buf_puts(&b, "\",\"stderr\":\"");
            json_escape(&b, e);
            buf_puts(&b, "\",\"files\":");
            buf_puts(&b, files ? files : "[]");
            buf_puts(&b, "}");
            respond(fd, 200, "application/json; charset=utf-8", b.p, b.n);
            free(b.p); free(o); free(e);
        } else {
            respond_text(fd, 404, "غير موجود");
        }
        close(fd);
    }
}
